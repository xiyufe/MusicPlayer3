// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// PlayStatsStore implementation.  See play_stats.h for the design notes.

#include "mp3/play_stats.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <random>
#include <string_view>
#include <utility>

#if defined(MP3_HAVE_SQLITE3) && MP3_HAVE_SQLITE3

#include <sqlite3.h>

#include "library_schema.h"
#include "sqlite_util.h"

namespace mp3 {

namespace {

constexpr const char* kSchema = detail::kLibrarySchema;

/// The "counts as a listen" percentage when the setting has never been written.
constexpr int kDefaultThreshold = 50;

std::int64_t now_ms() noexcept
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

Status exec_sql(sqlite3* db, const char* sql)
{
    char* message = nullptr;
    const int rc = sqlite3_exec(db, sql, nullptr, nullptr, &message);
    if (rc == SQLITE_OK) return Status::success();
    std::string text = message != nullptr ? message : "sql error";
    if (message != nullptr) sqlite3_free(message);
    return make_error(ErrorCode::IoError, std::move(text));
}

/// A v4-shaped UUID.  Same construction as playlist.cpp's make_uid(): the
/// counter is what actually guarantees uniqueness on one device, the clock and
/// the entropy only need to make a cross-device collision unlikely.
std::string make_uid()
{
    static std::atomic<std::uint32_t> counter{0};
    const std::uint32_t seq = counter.fetch_add(1, std::memory_order_relaxed);
    const auto stamp = static_cast<std::uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    static std::mt19937_64 rng{std::random_device{}()};
    const std::uint64_t noise = rng();

    char buffer[37];
    std::snprintf(buffer, sizeof(buffer),
                  "%08x-%04x-4%03x-%04x-%012llx", static_cast<unsigned>(stamp & 0xFFFFFFFFu),
                  static_cast<unsigned>((stamp >> 32) & 0xFFFFu),
                  static_cast<unsigned>(seq & 0xFFFu),
                  static_cast<unsigned>((noise >> 48) & 0x3FFFu) | 0x8000u,
                  static_cast<unsigned long long>(noise & 0xFFFFFFFFFFFFull));
    return std::string(buffer);
}

const char* end_reason_text(PlayEndReason reason) noexcept
{
    switch (reason) {
        case PlayEndReason::Completed: return "completed";
        case PlayEndReason::Skipped: return "skipped";
        case PlayEndReason::Stopped: return "stopped";
        case PlayEndReason::Error: return "error";
    }
    return "stopped";
}

PlayEndReason parse_end_reason(std::string_view text) noexcept
{
    if (text == "completed") return PlayEndReason::Completed;
    if (text == "skipped") return PlayEndReason::Skipped;
    if (text == "error") return PlayEndReason::Error;
    return PlayEndReason::Stopped;
}

/// `local_day()` as SQLite sees it.  INTEGER in, INTEGER out.
void local_day_func(sqlite3_context* ctx, int argc, sqlite3_value** argv)
{
    if (argc != 1 || sqlite3_value_type(argv[0]) == SQLITE_NULL) {
        sqlite3_result_null(ctx);
        return;
    }
    sqlite3_result_int64(ctx, local_day_of(sqlite3_value_int64(argv[0])));
}

}  // namespace

std::string_view to_string(PlayEndReason reason) noexcept { return end_reason_text(reason); }

namespace {

/// Days since 1970-01-01 for a civil date, by Howard Hinnant's algorithm.
/// Written out rather than borrowed from <chrono> because the Android branch
/// below has to convert a broken-down `struct tm`, and `year_month_day` is not
/// the type that comes back from `localtime_r`.
constexpr std::int64_t days_from_civil(int y, unsigned m, unsigned d) noexcept
{
    y -= m <= 2 ? 1 : 0;
    const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
    const auto yoe = static_cast<unsigned>(y - era * 400);              // [0, 399]
    const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;  // [0, 365]
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;         // [0, 146096]
    return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

}  // namespace

std::int64_t local_day_of(std::int64_t epoch_ms) noexcept
{
#if defined(__ANDROID__)
    // Android's libc++ ships no C++20 time zone database: `current_zone()` does
    // not exist, and there are no /usr/share/zoneinfo files to read either --
    // tzdata lives in an APEX.  `localtime_r` is the supported route on this
    // platform and is not a shortcut around the DST problem: bionic resolves it
    // against the same device tzdata the system clock uses, so an instant just
    // after a spring-forward still lands on the correct local day.
    const auto seconds = static_cast<std::time_t>(epoch_ms / 1000);
    std::tm broken{};
    if (localtime_r(&seconds, &broken) == nullptr) {
        return epoch_ms / 86400000;
    }
    return days_from_civil(broken.tm_year + 1900, static_cast<unsigned>(broken.tm_mon + 1),
                           static_cast<unsigned>(broken.tm_mday));
#else
    using namespace std::chrono;
    const auto instant = sys_time<milliseconds>{milliseconds{epoch_ms}};
    try {
        const auto* zone = current_zone();
        if (zone != nullptr) {
            // local_days, not sys_days: converting through the zone is the whole
            // point, and passing a sys_time to floor<days> would quietly skip it.
            return floor<days>(zone->to_local(instant)).time_since_epoch().count();
        }
    } catch (...) {
        // A missing tz database must not take the player down.  Falling back to
        // UTC is wrong by a few hours of day boundary, but it is wrong in a way
        // that keeps working and is the same every launch.
    }
    return floor<days>(instant).time_since_epoch().count();
#endif
}

struct PlayStatsStore::Impl {
    sqlite3* db = nullptr;
    std::string path;
    std::string device_id;
};

PlayStatsStore::PlayStatsStore() : impl_(std::make_unique<Impl>()) {}

PlayStatsStore::~PlayStatsStore() { close(); }

Status PlayStatsStore::open(const std::string& db_path)
{
    if (impl_->db != nullptr) close();
    if (db_path.empty()) {
        return make_error(ErrorCode::InvalidArgument, "database path is empty");
    }

    sqlite3* db = nullptr;
    const int rc = sqlite3_open_v2(db_path.c_str(), &db,
                                   SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    if (rc != SQLITE_OK) {
        const std::string message =
            db != nullptr ? sqlite3_errmsg(db) : "cannot open database";
        if (db != nullptr) sqlite3_close_v2(db);
        return make_error(ErrorCode::IoError, message);
    }

    impl_->db = db;
    impl_->path = db_path;
    sqlite3_busy_timeout(db, 2000);

    const Status schema = exec_sql(db, kSchema);
    if (!schema) {
        close();
        return schema;
    }

    // The calendar view needs a real time-zone conversion in SQL; a fixed offset
    // is wrong for every zone with daylight saving (docs/DATA_MODEL.md 2.15.1).
    if (sqlite3_create_function_v2(db, "local_day", 1,
                                   SQLITE_UTF8 | SQLITE_DETERMINISTIC, nullptr,
                                   &local_day_func, nullptr, nullptr, nullptr) != SQLITE_OK) {
        const Status failure = detail::db_error(db, "register local_day()");
        close();
        return failure;
    }

    {
        detail::Stmt st(db, "SELECT value FROM meta WHERE key = 'device_id'");
        if (!st.ok()) {
            const Status failure = detail::db_error(db, "prepare device id read");
            close();
            return failure;
        }
        const int step_rc = st.step();
        if (step_rc == SQLITE_ROW) {
            impl_->device_id = st.text(0);
        } else if (step_rc != SQLITE_DONE) {
            const Status failure = detail::db_error(db, "read device id");
            close();
            return failure;
        }
    }

    return Status::success();
}

void PlayStatsStore::close()
{
    if (impl_->db != nullptr) {
        sqlite3_close_v2(impl_->db);
        impl_->db = nullptr;
    }
    impl_->path.clear();
    impl_->device_id.clear();
}

bool PlayStatsStore::is_open() const noexcept { return impl_->db != nullptr; }

std::string PlayStatsStore::db_path() const { return impl_->path; }

std::string PlayStatsStore::device_id() const { return impl_->device_id; }

Status PlayStatsStore::record_play(const PlayRecord& record, int threshold_percent,
                                   RecordResult& out)
{
    out = RecordResult{};
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "play stats database is not open");
    }
    if (record.track_fingerprint.empty()) {
        return make_error(ErrorCode::InvalidArgument, "play record has no fingerprint");
    }
    if (impl_->device_id.empty()) {
        // Not inventing one: a second device id for the same machine would split
        // its totals into two rows that never merge, and the split is invisible.
        return make_error(ErrorCode::InvalidState,
                          "no device id in the database; open the settings store first");
    }

    const int threshold = threshold_percent < 0    ? 0
                          : threshold_percent > 100 ? 100
                                                    : threshold_percent;

    // The decision is frozen here (docs/DATA_MODEL.md 2.10): a later settings
    // change must not rewrite history, and two devices with different settings
    // must not disagree about the same merged row.
    const bool counted =
        record.duration_ms > 0 &&
        record.played_ms * 100 >= record.duration_ms * static_cast<std::int64_t>(threshold);

    const bool identified = !record.work_key.empty();
    const std::string stats_key = identified ? record.work_key : record.track_fingerprint;
    const std::int64_t stamp = now_ms();
    const std::string uid = make_uid();

    const Status begin = exec_sql(impl_->db, "BEGIN IMMEDIATE");
    if (!begin) return begin;
    const auto rollback = [this](Status status) {
        exec_sql(impl_->db, "ROLLBACK");
        return status;
    };

    {
        detail::Stmt st(impl_->db,
                        "INSERT INTO play_history(uid, track_fingerprint, work_key, played_at, "
                        "played_ms, end_reason, title_snapshot, artist_snapshot, duration_ms, "
                        "device_id, source, counted, count_threshold, updated_at, updated_by) "
                        "VALUES(?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13, ?14, ?15)");
        if (!st.ok()) return rollback(detail::db_error(impl_->db, "prepare history insert"));
        st.bind_text(1, uid);
        st.bind_text(2, record.track_fingerprint);
        if (identified) {
            st.bind_text(3, record.work_key);
        } else {
            st.bind_null(3);
        }
        st.bind_int64(4, record.played_at_ms);
        st.bind_int64(5, record.played_ms);
        st.bind_text(6, std::string(end_reason_text(record.end_reason)));
        st.bind_text(7, record.title);
        st.bind_text(8, record.artist);
        st.bind_int64(9, record.duration_ms);
        st.bind_text(10, impl_->device_id);
        st.bind_text(11, record.source);
        st.bind_int64(12, counted ? 1 : 0);
        st.bind_int64(13, threshold);
        st.bind_int64(14, stamp);
        st.bind_text(15, impl_->device_id);
        if (st.step() != SQLITE_DONE) {
            return rollback(detail::db_error(impl_->db, "write history row"));
        }
    }

    // A hidden entry that is played again comes back, but only with the plays
    // after the removal: `restored_at` is the boundary the view compares against,
    // so this device's old count is dropped rather than resurrected as 51.
    {
        detail::Stmt st(impl_->db, "SELECT restored_at FROM stats_hidden WHERE stats_key = ?1");
        if (!st.ok()) return rollback(detail::db_error(impl_->db, "prepare hidden check"));
        st.bind_text(1, stats_key);
        const int step_rc = st.step();
        if (step_rc == SQLITE_ROW && st.is_null(0)) {
            detail::Stmt restore(impl_->db,
                                 "UPDATE stats_hidden SET restored_at = ?1, updated_at = ?1, "
                                 "updated_by = ?2 WHERE stats_key = ?3");
            if (!restore.ok()) {
                return rollback(detail::db_error(impl_->db, "prepare stats restore"));
            }
            restore.bind_int64(1, stamp);
            restore.bind_text(2, impl_->device_id);
            restore.bind_text(3, stats_key);
            if (restore.step() != SQLITE_DONE) {
                return rollback(detail::db_error(impl_->db, "restore hidden stats"));
            }

            detail::Stmt reset(impl_->db,
                               "DELETE FROM play_stats WHERE stats_key = ?1 AND device_id = ?2");
            if (!reset.ok()) return rollback(detail::db_error(impl_->db, "prepare stats reset"));
            reset.bind_text(1, stats_key);
            reset.bind_text(2, impl_->device_id);
            if (reset.step() != SQLITE_DONE) {
                return rollback(detail::db_error(impl_->db, "reset hidden stats"));
            }
        } else if (step_rc != SQLITE_ROW && step_rc != SQLITE_DONE) {
            return rollback(detail::db_error(impl_->db, "read hidden stats"));
        }
    }

    {
        detail::Stmt st(impl_->db,
                        "INSERT INTO play_stats(stats_key, device_id, identified, play_count, "
                        "total_played_ms, last_played_at, title_snapshot, artist_snapshot, "
                        "updated_at, updated_by) VALUES(?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10) "
                        "ON CONFLICT(stats_key, device_id) DO UPDATE SET "
                        "play_count = play_count + excluded.play_count, "
                        "total_played_ms = total_played_ms + excluded.total_played_ms, "
                        "last_played_at = excluded.last_played_at, "
                        "title_snapshot = COALESCE(excluded.title_snapshot, title_snapshot), "
                        "artist_snapshot = COALESCE(excluded.artist_snapshot, artist_snapshot), "
                        "identified = excluded.identified, "
                        "updated_at = excluded.updated_at, "
                        "updated_by = excluded.updated_by");
        if (!st.ok()) return rollback(detail::db_error(impl_->db, "prepare stats upsert"));
        st.bind_text(1, stats_key);
        st.bind_text(2, impl_->device_id);
        st.bind_int64(3, identified ? 1 : 0);
        st.bind_int64(4, counted ? 1 : 0);
        st.bind_int64(5, record.played_ms);
        st.bind_int64(6, record.played_at_ms);
        st.bind_text(7, record.title);
        st.bind_text(8, record.artist);
        st.bind_int64(9, stamp);
        st.bind_text(10, impl_->device_id);
        if (st.step() != SQLITE_DONE) {
            return rollback(detail::db_error(impl_->db, "write stats row"));
        }
    }

    const Status commit = exec_sql(impl_->db, "COMMIT");
    if (!commit) return rollback(commit);

    out.uid = uid;
    out.counted = counted;
    out.threshold = threshold;
    return Status::success();
}

Status PlayStatsStore::load_history(int offset, int limit, std::vector<PlayHistoryRow>& out,
                                    int& total) const
{
    out.clear();
    total = 0;
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "play stats database is not open");
    }

    {
        detail::Stmt st(impl_->db, "SELECT COUNT(*) FROM play_history");
        if (!st.ok()) return detail::db_error(impl_->db, "prepare history count");
        if (st.step() != SQLITE_ROW) return detail::db_error(impl_->db, "count history");
        total = static_cast<int>(st.int64(0));
    }
    if (total == 0) return Status::success();

    detail::Stmt st(impl_->db,
                    "SELECT uid, track_fingerprint, work_key, played_at, played_ms, end_reason, "
                    "title_snapshot, artist_snapshot, duration_ms, source, counted "
                    "FROM play_history ORDER BY played_at DESC, id DESC LIMIT ?1 OFFSET ?2");
    if (!st.ok()) return detail::db_error(impl_->db, "prepare history list");
    st.bind_int64(1, limit < 0 ? 0 : limit);
    st.bind_int64(2, offset < 0 ? 0 : offset);

    while (st.step() == SQLITE_ROW) {
        PlayHistoryRow row;
        row.uid = st.text(0);
        row.track_fingerprint = st.text(1);
        row.work_key = st.text(2);
        row.played_at_ms = st.int64(3);
        row.played_ms = st.int64(4);
        row.end_reason = parse_end_reason(st.text(5));
        row.title = st.text(6);
        row.artist = st.text(7);
        row.duration_ms = st.int64(8);
        row.source = st.text(9);
        row.counted = st.int64(10) != 0;
        out.push_back(std::move(row));
    }
    return Status::success();
}

Status PlayStatsStore::load_calendar(std::int64_t from_ms, std::int64_t to_ms,
                                     std::vector<PlayCalendarDay>& out) const
{
    out.clear();
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "play stats database is not open");
    }

    detail::Stmt st(impl_->db,
                    "SELECT local_day(played_at) AS d, COUNT(*), SUM(played_ms) "
                    "FROM play_history WHERE played_at >= ?1 AND played_at < ?2 "
                    "GROUP BY d ORDER BY d");
    if (!st.ok()) return detail::db_error(impl_->db, "prepare calendar query");
    st.bind_int64(1, from_ms);
    st.bind_int64(2, to_ms);

    while (st.step() == SQLITE_ROW) {
        PlayCalendarDay day;
        day.day = st.int64(0);
        day.plays = static_cast<int>(st.int64(1));
        day.played_ms = st.int64(2);
        out.push_back(day);
    }
    return Status::success();
}

Status PlayStatsStore::totals(PlayTotals& out) const
{
    out = PlayTotals{};
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "play stats database is not open");
    }

    detail::Stmt st(impl_->db,
                    "SELECT COALESCE(SUM(total_played_ms), 0), COALESCE(SUM(play_count), 0), "
                    "COUNT(*) FROM v_stats");
    if (!st.ok()) return detail::db_error(impl_->db, "prepare totals query");
    if (st.step() != SQLITE_ROW) return detail::db_error(impl_->db, "read totals");
    out.played_ms = st.int64(0);
    out.play_count = st.int64(1);
    out.song_count = st.int64(2);
    return Status::success();
}

Status PlayStatsStore::top_played(int limit, std::vector<PlayTopEntry>& out) const
{
    out.clear();
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "play stats database is not open");
    }

    // Read through v_stats so hidden entries disappear.  `identified = 1` keeps
    // untitled files off the list: "Track 01, 12 plays" tells the user nothing.
    detail::Stmt st(impl_->db,
                    "SELECT v.stats_key, COALESCE(s.title_snapshot, ''), "
                    "COALESCE(s.artist_snapshot, ''), v.play_count, "
                    "COALESCE(MAX(s.last_played_at), 0) "
                    "FROM v_stats v JOIN play_stats s ON s.stats_key = v.stats_key "
                    "WHERE v.identified = 1 AND v.play_count > 0 "
                    "GROUP BY v.stats_key, v.play_count "
                    "ORDER BY v.play_count DESC, MAX(s.last_played_at) DESC LIMIT ?1");
    if (!st.ok()) return detail::db_error(impl_->db, "prepare top played query");
    st.bind_int64(1, limit < 0 ? 0 : limit);

    while (st.step() == SQLITE_ROW) {
        PlayTopEntry entry;
        entry.stats_key = st.text(0);
        entry.title = st.text(1);
        entry.artist = st.text(2);
        entry.play_count = st.int64(3);
        entry.last_played_at_ms = st.int64(4);
        out.push_back(std::move(entry));
    }
    return Status::success();
}

Status PlayStatsStore::hide_from_stats(const std::string& stats_key)
{
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "play stats database is not open");
    }
    if (stats_key.empty()) {
        return make_error(ErrorCode::InvalidArgument, "stats key is empty");
    }
    if (impl_->device_id.empty()) {
        return make_error(ErrorCode::InvalidState, "no device id in the database");
    }

    const std::int64_t stamp = now_ms();
    detail::Stmt st(impl_->db,
                    "INSERT INTO stats_hidden(stats_key, hidden_at, restored_at, updated_at, "
                    "updated_by) VALUES(?1, ?2, NULL, ?2, ?3) "
                    "ON CONFLICT(stats_key) DO UPDATE SET hidden_at = excluded.hidden_at, "
                    "restored_at = NULL, updated_at = excluded.updated_at, "
                    "updated_by = excluded.updated_by");
    if (!st.ok()) return detail::db_error(impl_->db, "prepare stats hide");
    st.bind_text(1, stats_key);
    st.bind_int64(2, stamp);
    st.bind_text(3, impl_->device_id);
    if (st.step() != SQLITE_DONE) return detail::db_error(impl_->db, "write stats hide");
    return Status::success();
}

Status PlayStatsStore::delete_history_entry(const std::string& uid)
{
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "play stats database is not open");
    }
    if (uid.empty()) return make_error(ErrorCode::InvalidArgument, "uid is empty");

    // Local only, by design: totals were accumulated when the play happened, so
    // removing the evidence must not move the numbers (docs/DATA_MODEL.md 2.15).
    detail::Stmt st(impl_->db, "DELETE FROM play_history WHERE uid = ?1");
    if (!st.ok()) return detail::db_error(impl_->db, "prepare history delete");
    st.bind_text(1, uid);
    if (st.step() != SQLITE_DONE) return detail::db_error(impl_->db, "delete history row");
    return Status::success();
}

Status PlayStatsStore::history_count(std::int64_t& out) const
{
    out = 0;
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "play stats database is not open");
    }
    detail::Stmt st(impl_->db, "SELECT COUNT(*) FROM play_history");
    if (!st.ok()) return detail::db_error(impl_->db, "prepare history count");
    if (st.step() != SQLITE_ROW) return detail::db_error(impl_->db, "read history count");
    out = st.int64(0);
    return Status::success();
}

}  // namespace mp3

#else  // !MP3_HAVE_SQLITE3

namespace mp3 {

std::string_view to_string(PlayEndReason reason) noexcept
{
    switch (reason) {
        case PlayEndReason::Completed: return "completed";
        case PlayEndReason::Skipped: return "skipped";
        case PlayEndReason::Stopped: return "stopped";
        case PlayEndReason::Error: return "error";
    }
    return "stopped";
}

std::int64_t local_day_of(std::int64_t epoch_ms) noexcept
{
    constexpr std::int64_t kDayMs = 86400000;
    return epoch_ms >= 0 ? epoch_ms / kDayMs : (epoch_ms - (kDayMs - 1)) / kDayMs;
}

struct PlayStatsStore::Impl {
    std::string path;
};

PlayStatsStore::PlayStatsStore() : impl_(std::make_unique<Impl>()) {}

PlayStatsStore::~PlayStatsStore() = default;

Status PlayStatsStore::open(const std::string&)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

void PlayStatsStore::close() { impl_->path.clear(); }

bool PlayStatsStore::is_open() const noexcept { return false; }

std::string PlayStatsStore::db_path() const { return impl_->path; }

std::string PlayStatsStore::device_id() const { return {}; }

Status PlayStatsStore::record_play(const PlayRecord&, int, RecordResult& out)
{
    out = RecordResult{};
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status PlayStatsStore::load_history(int, int, std::vector<PlayHistoryRow>& out, int& total) const
{
    out.clear();
    total = 0;
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status PlayStatsStore::load_calendar(std::int64_t, std::int64_t,
                                     std::vector<PlayCalendarDay>& out) const
{
    out.clear();
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status PlayStatsStore::totals(PlayTotals& out) const
{
    out = PlayTotals{};
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status PlayStatsStore::top_played(int, std::vector<PlayTopEntry>& out) const
{
    out.clear();
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status PlayStatsStore::hide_from_stats(const std::string&)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status PlayStatsStore::delete_history_entry(const std::string&)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status PlayStatsStore::history_count(std::int64_t& out) const
{
    out = 0;
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

}  // namespace mp3

#endif  // MP3_HAVE_SQLITE3
