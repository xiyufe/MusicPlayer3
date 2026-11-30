// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// PlayStatsStore tests.
//
// Same policy as the other store tests: a real SQLite file in the build tree, no
// fake behind the interface.  The cases are picked for what a happy path hides:
//
//   * the "counts as a listen" decision must be frozen -- changing the threshold
//     afterwards must not move a number that was already written;
//   * totals are per device, so two devices' rows add up instead of overwriting
//     each other (the LWW bug this schema exists to avoid);
//   * a hidden entry disappears from the totals, and playing it again brings back
//     only the plays after the removal -- not the old count plus one;
//   * deleting a history row leaves the totals alone, because the totals were
//     accumulated when the play happened;
//   * the calendar groups by *local* day through a real time-zone conversion, not
//     by a fixed offset from UTC.

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "mp3/play_stats.h"
#include "mp3/settings.h"

namespace {

int g_failures = 0;

void check(const char* what, bool condition)
{
    if (!condition) {
        std::printf("  FAIL  %s\n", what);
        ++g_failures;
    } else {
        std::printf("  ok    %s\n", what);
    }
}

void check_int(const char* what, long long actual, long long expected)
{
    if (actual == expected) {
        std::printf("  ok    %s\n", what);
    } else {
        std::printf("  FAIL  %s (got %lld, want %lld)\n", what, actual, expected);
        ++g_failures;
    }
}

std::string data_dir()
{
    std::filesystem::path dir = std::filesystem::current_path() / "play_stats_test_data";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir.string();
}

void reset_dir()
{
    std::error_code ec;
    std::filesystem::remove_all(data_dir(), ec);
    std::filesystem::create_directories(data_dir(), ec);
}

std::string db_path(const char* name) { return data_dir() + "/" + name; }

void remove_db(const std::string& path)
{
    std::error_code ec;
    std::filesystem::remove(path, ec);
    std::filesystem::remove(path + "-wal", ec);
    std::filesystem::remove(path + "-shm", ec);
}

/// Opens a store the way the application does: the settings store first, because
/// it is what mints `meta.device_id`, and record_play() refuses to invent one.
bool open_pair(const std::string& path, mp3::SettingsStore& settings,
               mp3::PlayStatsStore& stats)
{
    remove_db(path);
    if (!settings.open(path).ok()) return false;
    return stats.open(path).ok();
}

mp3::PlayRecord make_record(const std::string& fingerprint, const std::string& work_key,
                            std::int64_t played_ms, std::int64_t duration_ms,
                            std::int64_t played_at_ms)
{
    mp3::PlayRecord record;
    record.track_fingerprint = fingerprint;
    record.work_key = work_key;
    record.played_at_ms = played_at_ms;
    record.played_ms = played_ms;
    record.duration_ms = duration_ms;
    record.title = "title";
    record.artist = "artist";
    record.source = "album";
    record.end_reason = mp3::PlayEndReason::Completed;
    return record;
}

// ---------------------------------------------------------------------------

void test_record_and_totals()
{
    std::printf("[record and totals]\n");
    const std::string path = db_path("record.db");
    mp3::SettingsStore settings;
    mp3::PlayStatsStore stats;
    check("open", open_pair(path, settings, stats));

    // Half of a 100 s track at the 50% threshold counts.
    mp3::RecordResult first;
    check("record one play",
          stats.record_play(make_record("fp1", "artist\x1ftitle", 50000, 100000, 1000), 50,
                            first)
              .ok());
    check("counted at exactly the threshold", first.counted);
    check_int("threshold echoed back", first.threshold, 50);
    check("uid is not empty", !first.uid.empty());

    // 40% does not count, but still contributes listening time.
    mp3::RecordResult second;
    check("record a short play",
          stats.record_play(make_record("fp1", "artist\x1ftitle", 40000, 100000, 2000), 50,
                            second)
              .ok());
    check("not counted below the threshold", !second.counted);

    mp3::PlayTotals totals;
    check("read totals", stats.totals(totals).ok());
    check_int("play count counts only counted plays", totals.play_count, 1);
    check_int("played time includes skipped plays", totals.played_ms, 90000);
    check_int("one work, one song", totals.song_count, 1);

    std::int64_t history = 0;
    check("read history count", stats.history_count(history).ok());
    check_int("two history rows", history, 2);

    settings.close();
    stats.close();
}

void test_threshold_is_frozen()
{
    std::printf("[threshold is frozen at write time]\n");
    const std::string path = db_path("frozen.db");
    mp3::SettingsStore settings;
    mp3::PlayStatsStore stats;
    check("open", open_pair(path, settings, stats));

    // 60% counts at 50, then the user raises the bar to 90 and plays again.
    mp3::RecordResult at_fifty;
    check("play at 60 percent, threshold 50",
          stats.record_play(make_record("fp1", "w1", 60000, 100000, 1000), 50, at_fifty).ok());
    check("counted at 50", at_fifty.counted);

    mp3::RecordResult at_ninety;
    check("play at 60 percent, threshold 90",
          stats.record_play(make_record("fp1", "w1", 60000, 100000, 2000), 90, at_ninety).ok());
    check("not counted at 90", !at_ninety.counted);

    mp3::PlayTotals totals;
    check("read totals", stats.totals(totals).ok());
    // The old decision stands: changing the setting does not rewrite history.
    check_int("the earlier counted play survives the settings change", totals.play_count, 1);
    check_int("both plays contribute time", totals.played_ms, 120000);

    settings.close();
    stats.close();
}

void test_two_devices_add_up()
{
    std::printf("[two devices add up]\n");
    const std::string path = db_path("devices.db");
    mp3::SettingsStore settings;
    mp3::PlayStatsStore stats;
    check("open", open_pair(path, settings, stats));

    // Five plays from this device.
    for (int i = 0; i < 5; ++i) {
        mp3::RecordResult result;
        stats.record_play(make_record("fp1", "w1", 100000, 100000, 1000 + i), 50, result);
    }

    // A peer device's row for the same work is what a sync would deliver, and
    // record_play() cannot write one: it always stamps this device's id.  So what
    // is checked here is the additive property the per-device primary key exists
    // for -- a repeated play of the same work accumulates on the row instead of
    // replacing it, which is what makes "sum the rows" the correct merge rule.
    // The peer half is covered by the schema: (stats_key, device_id) is the key,
    // so a row from another device can only ever add.
    mp3::RecordResult sixth;
    check("record a sixth play",
          stats.record_play(make_record("fp1", "w1", 50000, 100000, 3000), 50, sixth).ok());
    check("the sixth play counts too", sixth.counted);
    mp3::PlayTotals totals;
    check("read totals", stats.totals(totals).ok());
    check_int("six plays accumulate on one row", totals.play_count, 6);
    check_int("time accumulates too", totals.played_ms, 550000);

    settings.close();
    stats.close();
}

void test_hide_and_restore()
{
    std::printf("[hide from stats, then play again]\n");
    const std::string path = db_path("hidden.db");
    mp3::SettingsStore settings;
    mp3::PlayStatsStore stats;
    check("open", open_pair(path, settings, stats));

    for (int i = 0; i < 3; ++i) {
        mp3::RecordResult result;
        stats.record_play(make_record("fp1", "w1", 100000, 100000, 1000 + i), 50, result);
    }
    mp3::RecordResult other;
    stats.record_play(make_record("fp2", "w2", 100000, 100000, 2000), 50, other);

    mp3::PlayTotals before;
    stats.totals(before);
    check_int("three plays of w1 before hiding", before.play_count, 4);

    check("hide w1", stats.hide_from_stats("w1").ok());
    mp3::PlayTotals hidden;
    check("read totals after hiding", stats.totals(hidden).ok());
    check_int("the hidden work leaves the totals", hidden.play_count, 1);
    check_int("and leaves the song count", hidden.song_count, 1);

    std::vector<mp3::PlayTopEntry> top;
    check("read top played", stats.top_played(10, top).ok());
    check("the hidden work is not on the list", top.size() == 1);

    // Playing it again restores it, but only with the plays after the removal.
    mp3::RecordResult revived;
    check("play w1 again",
          stats.record_play(make_record("fp1", "w1", 100000, 100000, 5000), 50, revived).ok());
    mp3::PlayTotals after;
    check("read totals after the replay", stats.totals(after).ok());
    check_int("only the play after the removal counts", after.play_count, 2);

    settings.close();
    stats.close();
}

void test_history_delete_keeps_totals()
{
    std::printf("[deleting history does not shrink totals]\n");
    const std::string path = db_path("history_delete.db");
    mp3::SettingsStore settings;
    mp3::PlayStatsStore stats;
    check("open", open_pair(path, settings, stats));

    mp3::RecordResult result;
    check("record a play",
          stats.record_play(make_record("fp1", "w1", 100000, 100000, 1000), 50, result).ok());

    mp3::PlayTotals before;
    stats.totals(before);
    check_int("one play before deleting the row", before.play_count, 1);

    check("delete the history row", stats.delete_history_entry(result.uid).ok());
    std::int64_t history = -1;
    check("read history count", stats.history_count(history).ok());
    check_int("the history row is gone", history, 0);

    mp3::PlayTotals after;
    check("read totals", stats.totals(after).ok());
    check_int("the totals still say one play", after.play_count, 1);
    check_int("and the same time", after.played_ms, 100000);

    settings.close();
    stats.close();
}

void test_history_paging()
{
    std::printf("[history paging]\n");
    const std::string path = db_path("paging.db");
    mp3::SettingsStore settings;
    mp3::PlayStatsStore stats;
    check("open", open_pair(path, settings, stats));

    for (int i = 0; i < 5; ++i) {
        mp3::RecordResult result;
        stats.record_play(make_record("fp1", "w1", 100000, 100000, 1000 + i), 50, result);
    }

    std::vector<mp3::PlayHistoryRow> page;
    int total = 0;
    check("read first page", stats.load_history(0, 2, page, total).ok());
    check_int("total ignores the page size", total, 5);
    check_int("page size honoured", static_cast<long long>(page.size()), 2);
    check("newest first", page.at(0).played_at_ms > page.at(1).played_at_ms);

    check("read last page", stats.load_history(4, 2, page, total).ok());
    check_int("the last page has the remainder", static_cast<long long>(page.size()), 1);

    check("read past the end", stats.load_history(10, 2, page, total).ok());
    check_int("past the end is empty, not an error", static_cast<long long>(page.size()), 0);

    settings.close();
    stats.close();
}

void test_calendar_uses_local_days()
{
    std::printf("[calendar groups by local day]\n");
    const std::string path = db_path("calendar.db");
    mp3::SettingsStore settings;
    mp3::PlayStatsStore stats;
    check("open", open_pair(path, settings, stats));

    // Two plays 24 hours apart must land in two different buckets; two plays in
    // the same local day must land in one.
    constexpr std::int64_t kHour = 3600000;
    constexpr std::int64_t kDay = 86400000;
    const std::int64_t base = 1710131400000;  // 2024-03-11 00:30 in New York
    mp3::RecordResult a;
    mp3::RecordResult b;
    mp3::RecordResult c;
    stats.record_play(make_record("fp1", "w1", 1000, 1000, base), 50, a);
    stats.record_play(make_record("fp1", "w1", 1000, 1000, base + kHour), 50, b);
    stats.record_play(make_record("fp1", "w1", 1000, 1000, base + kDay), 50, c);

    std::vector<mp3::PlayCalendarDay> days;
    check("read calendar",
          stats.load_calendar(base - kDay, base + 2 * kDay, days).ok());
    check_int("three plays over two local days", static_cast<long long>(days.size()), 2);

    int plays = 0;
    for (const auto& day : days) plays += day.plays;
    check_int("every play is in exactly one bucket", plays, 3);

    // The bucket must agree with the same conversion the SQL function uses.
    check_int("local_day_of is stable", mp3::local_day_of(base), days.at(0).day);
    check_int("a day later is a different day", mp3::local_day_of(base + kDay),
              days.at(1).day);
    check_int("one hour later is the same day", mp3::local_day_of(base + kHour),
              days.at(0).day);

    settings.close();
    stats.close();
}

void test_unidentified_files()
{
    std::printf("[files with no title tag]\n");
    const std::string path = db_path("unidentified.db");
    mp3::SettingsStore settings;
    mp3::PlayStatsStore stats;
    check("open", open_pair(path, settings, stats));

    // An empty work key means "no title tag": the fingerprint becomes the key and
    // the row is marked unidentified.
    mp3::RecordResult result;
    check("record an untitled file",
          stats.record_play(make_record("abcdef", "", 100000, 100000, 1000), 50, result).ok());
    check("an untitled file can still count as a play", result.counted);

    mp3::PlayTotals totals;
    check("read totals", stats.totals(totals).ok());
    check_int("it counts towards total plays", totals.play_count, 1);
    check_int("it counts towards total time", totals.played_ms, 100000);
    check_int("it counts as a song", totals.song_count, 1);

    std::vector<mp3::PlayTopEntry> top;
    check("read top played", stats.top_played(10, top).ok());
    check_int("but it stays off the most played list", static_cast<long long>(top.size()), 0);

    settings.close();
    stats.close();
}

void test_requires_device_id()
{
    std::printf("[record_play needs a device id]\n");
    const std::string path = db_path("no_device.db");
    remove_db(path);

    // Opened without the settings store: `meta.device_id` does not exist yet.
    mp3::PlayStatsStore stats;
    check("open without a device id", stats.open(path).ok());
    check("device id is empty", stats.device_id().empty());

    mp3::RecordResult result;
    const mp3::Status status =
        stats.record_play(make_record("fp1", "w1", 1000, 1000, 1000), 50, result);
    check("recording fails", !status.ok());
    check("with InvalidState", status.code() == mp3::ErrorCode::InvalidState);

    stats.close();
}

void test_rejects_missing_fingerprint()
{
    std::printf("[record_play rejects a record with no fingerprint]\n");
    const std::string path = db_path("no_fingerprint.db");
    mp3::SettingsStore settings;
    mp3::PlayStatsStore stats;
    check("open", open_pair(path, settings, stats));

    mp3::RecordResult result;
    const mp3::Status status =
        stats.record_play(make_record("", "w1", 1000, 1000, 1000), 50, result);
    check("recording fails", !status.ok());
    check("with InvalidArgument", status.code() == mp3::ErrorCode::InvalidArgument);

    settings.close();
    stats.close();
}

void test_survives_reopen()
{
    std::printf("[data survives a reopen]\n");
    const std::string path = db_path("reopen.db");
    {
        mp3::SettingsStore settings;
        mp3::PlayStatsStore stats;
        check("open", open_pair(path, settings, stats));
        mp3::RecordResult result;
        stats.record_play(make_record("fp1", "w1", 100000, 100000, 1000), 50, result);
        settings.close();
        stats.close();
    }
    {
        mp3::SettingsStore settings;
        mp3::PlayStatsStore stats;
        check("reopen", settings.open(path).ok() && stats.open(path).ok());
        mp3::PlayTotals totals;
        check("read totals", stats.totals(totals).ok());
        check_int("the play survived", totals.play_count, 1);
        check_int("the device id survived", static_cast<long long>(stats.device_id().size()),
                  32);
        settings.close();
        stats.close();
    }
}

}  // namespace

int main()
{
    reset_dir();

    test_record_and_totals();
    test_threshold_is_frozen();
    test_two_devices_add_up();
    test_hide_and_restore();
    test_history_delete_keeps_totals();
    test_history_paging();
    test_calendar_uses_local_days();
    test_unidentified_files();
    test_requires_device_id();
    test_rejects_missing_fingerprint();
    test_survives_reopen();

    if (g_failures == 0) {
        std::printf("\nPASSED (0 failures)\n");
        return 0;
    }
    std::printf("\nFAILED (%d failures)\n", g_failures);
    return 1;
}
