// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// LibraryStore implementation.  See library.h for the design notes.
//
// Same shape as playlist.cpp: plain SQLite C API, schema as one R"SQL()SQL"
// literal, every method a handful of statements.  The only difference worth
// calling out is that registering a file has to *derive* data (fingerprint,
// normalised keys, work key) before it can write anything, so register_file()
// is the one method here that does real work between BEGIN and COMMIT.

#include "mp3/library.h"

#if defined(MP3_HAVE_SQLITE3) && MP3_HAVE_SQLITE3

#include <sqlite3.h>

#include <chrono>
#include <cstddef>
#include <string_view>
#include <utility>

#include "fs_util.h"
#include "library_schema.h"
#include "mp3/fingerprint.h"
#include "mp3/metadata.h"
#include "mp3/text_normalize.h"
#include "sqlite_util.h"

namespace mp3 {
namespace {

/// See library_schema.h: the text lives in a header because the playlist and
/// queue stores run it too.
constexpr const char* kSchema = detail::kLibrarySchema;

std::int64_t now_ms() noexcept
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

/// Run a schema/DDL style statement that returns no rows.
Status exec_sql(sqlite3* db, const char* sql)
{
    char* err = nullptr;
    if (sqlite3_exec(db, sql, nullptr, nullptr, &err) != SQLITE_OK) {
        std::string message = (err != nullptr) ? err : "unknown error";
        sqlite3_free(err);
        return make_error(ErrorCode::IoError, std::move(message));
    }
    return Status::success();
}

/// Split "D:\\Music\\Album\\01 - Song.flac" into folder and file name.
///
/// Handles both separators because the same database can hold paths written on
/// Windows and (later) on Android, and a path that came back from a playlist
/// export may use either.
void split_path(const std::string& path, std::string& folder, std::string& name)
{
    const std::size_t cut = path.find_last_of("/\\");
    if (cut == std::string::npos) {
        folder.clear();
        name = path;
        return;
    }
    folder = path.substr(0, cut);
    name = path.substr(cut + 1);
}

/// Lowercase extension without the dot, or empty when there is none.
///
/// Used as `tracks.codec`.  It is the container, not the codec the decoder
/// reports, but it is what the library knows without decoding the file, and it
/// is what a user would search for ("show me my flac files").  The decoder's
/// own name is available at play time and is not worth a second read here.
std::string extension_lower(const std::string& name)
{
    const std::size_t dot = name.find_last_of('.');
    if (dot == std::string::npos || dot + 1 >= name.size()) return {};
    std::string ext = name.substr(dot + 1);
    for (char& c : ext) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return ext;
}

/// File name without its extension, used as the title when the file has no
/// title tag.  `tracks.title` is NOT NULL, so there has to be *something*, and
/// the name the user gave the file is the least surprising choice.
std::string stem_of(const std::string& name)
{
    const std::size_t dot = name.find_last_of('.');
    if (dot == std::string::npos || dot == 0) return name;
    return name.substr(0, dot);
}

/// Find an artist by normalised name, creating the row when absent.
Status find_or_create_artist(sqlite3* db, const std::string& name, std::int64_t& id)
{
    id = 0;
    if (name.empty()) return Status::success();

    const std::string norm = normalize_name(name);
    if (norm.empty()) return Status::success();

    {
        detail::Stmt st(db, "SELECT id FROM artists WHERE name_norm = ?1");
        if (!st.ok()) return detail::db_error(db, "prepare artist lookup");
        st.bind_text(1, norm);
        if (st.step() == SQLITE_ROW) {
            id = st.int64(0);
            return Status::success();
        }
    }

    detail::Stmt ins(db, "INSERT INTO artists(name, name_norm, pinyin_key) VALUES(?1, ?2, ?3)");
    if (!ins.ok()) return detail::db_error(db, "prepare artist insert");
    ins.bind_text(1, name);
    ins.bind_text(2, norm);
    if (has_han_characters(name)) {
        ins.bind_text(3, make_pinyin_key(name));
    } else {
        ins.bind_null(3);
    }
    if (ins.step() != SQLITE_DONE) return detail::db_error(db, "insert artist");
    id = sqlite3_last_insert_rowid(db);
    return Status::success();
}

/// Find an album by (normalised title, album artist), creating it when absent.
///
/// The unique index is on `(title_norm, IFNULL(album_artist_id, -1))`, so the
/// lookup has to use the same expression -- two albums called "Greatest Hits"
/// by different artists are two albums, and two by the same artist are one.
Status find_or_create_album(sqlite3* db, const std::string& title,
                            std::int64_t album_artist_id, int year, std::int64_t& id)
{
    id = 0;
    if (title.empty()) return Status::success();

    const std::string norm = normalize_name(title);
    if (norm.empty()) return Status::success();

    {
        detail::Stmt st(db,
                        "SELECT id FROM albums "
                        "WHERE title_norm = ?1 AND IFNULL(album_artist_id, -1) = ?2");
        if (!st.ok()) return detail::db_error(db, "prepare album lookup");
        st.bind_text(1, norm);
        st.bind_int64(2, album_artist_id);
        if (st.step() == SQLITE_ROW) {
            id = st.int64(0);
            return Status::success();
        }
    }

    detail::Stmt ins(db,
                     "INSERT INTO albums(title, title_norm, album_artist_id, year, pinyin_key) "
                     "VALUES(?1, ?2, ?3, ?4, ?5)");
    if (!ins.ok()) return detail::db_error(db, "prepare album insert");
    ins.bind_text(1, title);
    ins.bind_text(2, norm);
    if (album_artist_id != 0) {
        ins.bind_int64(3, album_artist_id);
    } else {
        ins.bind_null(3);
    }
    if (year > 0) {
        ins.bind_int64(4, year);
    } else {
        ins.bind_null(4);
    }
    if (has_han_characters(title)) {
        ins.bind_text(5, make_pinyin_key(title));
    } else {
        ins.bind_null(5);
    }
    if (ins.step() != SQLITE_DONE) return detail::db_error(db, "insert album");
    id = sqlite3_last_insert_rowid(db);
    return Status::success();
}

}  // namespace

// ---------------------------------------------------------------------------
// Impl
// ---------------------------------------------------------------------------

struct LibraryStore::Impl {
    sqlite3* db = nullptr;
    std::string path;

    ~Impl()
    {
        if (db != nullptr) sqlite3_close_v2(db);
    }

    /// Fill `out` from the row currently under the cursor of `st`.
    ///
    /// Column order is fixed by the SELECT in load_track(); keeping the two
    /// together is why this is a free function next to the statement rather
    /// than a method on TrackInfo.
    static void read_track_row(detail::Stmt& st, TrackInfo& out)
    {
        out.id = st.int64(0);
        out.fingerprint = st.text(1);
        out.title = st.text(2);
        out.artist = st.text(3);
        out.album = st.text(4);
        out.duration_ms = st.int64(5);
        out.track_no = static_cast<int>(st.int64(6));
        out.disc_no = static_cast<int>(st.int64(7));
        out.year = static_cast<int>(st.int64(8));
        out.genre = st.text(9);
        out.codec = st.text(10);
        out.sample_rate = static_cast<int>(st.int64(11));
        out.channels = static_cast<int>(st.int64(12));
        out.bitrate = static_cast<int>(st.int64(13));
        out.has_local_file = st.int64(14) != 0;
        out.path = st.text(15);
    }
};

namespace {

/// One SELECT, used by both load_track() and load_tracks() so the two can never
/// disagree about column order or about which file path wins.
constexpr const char* kTrackSelect = R"SQL(
SELECT t.id,
       t.fingerprint,
       t.title,
       COALESCE(ar.name, ''),
       COALESCE(al.title, ''),
       t.duration_ms,
       COALESCE(t.track_no, 0),
       COALESCE(t.disc_no, 0),
       COALESCE(t.year, 0),
       COALESCE(t.genre, ''),
       COALESCE(t.codec, ''),
       COALESCE(t.sample_rate, 0),
       COALESCE(t.channels, 0),
       COALESCE(t.bitrate, 0),
       t.has_local_file,
       COALESCE((SELECT f.file_path FROM track_files f
                  WHERE f.track_id = t.id AND f.present = 1
                  ORDER BY f.id LIMIT 1), '')
  FROM tracks t
  LEFT JOIN artists ar ON ar.id = t.primary_artist_id
  LEFT JOIN albums  al ON al.id = t.album_id
)SQL";

}  // namespace

// ---------------------------------------------------------------------------
// Open / close
// ---------------------------------------------------------------------------

LibraryStore::LibraryStore() : impl_(std::make_unique<Impl>()) {}

LibraryStore::~LibraryStore() = default;

Status LibraryStore::open(const std::string& db_path)
{
    close();
    if (db_path.empty()) {
        return make_error(ErrorCode::InvalidArgument, "database path is empty");
    }

    sqlite3* db = nullptr;
    const int rc = sqlite3_open_v2(db_path.c_str(), &db,
                                   SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    if (rc != SQLITE_OK) {
        Status status = detail::db_error(db, "open library database");
        if (db != nullptr) sqlite3_close_v2(db);
        return status;
    }

    impl_->db = db;
    impl_->path = db_path;
    sqlite3_busy_timeout(db, 2000);

    const Status schema = exec_sql(db, kSchema);
    if (!schema) {
        close();
        return schema;
    }
    return Status::success();
}

void LibraryStore::close()
{
    if (impl_->db != nullptr) {
        sqlite3_close_v2(impl_->db);
        impl_->db = nullptr;
    }
    impl_->path.clear();
}

bool LibraryStore::is_open() const noexcept { return impl_->db != nullptr; }

std::string LibraryStore::db_path() const { return impl_->path; }

// ---------------------------------------------------------------------------
// Registration
// ---------------------------------------------------------------------------

Status LibraryStore::register_file(const std::string& path, RegisterResult& out)
{
    out = RegisterResult{};
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "library is not open");
    }
    if (path.empty()) {
        return make_error(ErrorCode::InvalidArgument, "path is empty");
    }

    // Step 1: already registered?  One index lookup, no disk access.  This is
    // the normal path once a library has been scanned: a user dragging a file
    // into a playlist pays microseconds, not a fingerprint.
    {
        detail::Stmt st(impl_->db, "SELECT track_id FROM track_files WHERE file_path = ?1");
        if (!st.ok()) return detail::db_error(impl_->db, "prepare file lookup");
        st.bind_text(1, path);
        if (st.step() == SQLITE_ROW) {
            out.track_id = st.int64(0);
            out.new_track = false;
            out.new_file = false;
            return Status::success();
        }
    }

    // Step 2: unknown file.  Everything from here on can fail, and none of it
    // may leave a half-written row behind, so all of it happens inside one
    // transaction.
    const detail::FileStat info = detail::file_stat(path);
    if (!info.valid) {
        return make_error(ErrorCode::NotFound, "cannot stat " + path);
    }

    std::string fingerprint;
    const Status fp = compute_fingerprint(path, fingerprint);
    if (!fp) return fp;

    TrackMetadata meta;
    const Status tags = read_metadata(path, meta);
    if (!tags) return tags;

    std::string folder;
    std::string file_name;
    split_path(path, folder, file_name);

    // A file with no title tag still needs a title: the library shows file
    // names for untagged files rather than blanks.
    const std::string title = meta.title.empty() ? stem_of(file_name) : meta.title;

    // work_key is the statistics aggregation key.  It needs both halves to mean
    // anything, so an untagged file gets NULL and is counted as "unidentified"
    // (docs/DATA_MODEL.md 4.6).  Deriving it from the file name instead would
    // merge every track of an album named "01" into one work.
    std::string work_key;
    if (!meta.title.empty() && !meta.artist.empty()) {
        work_key = make_work_key(meta.artist, title);
    }

    const Status begin = exec_sql(impl_->db, "BEGIN IMMEDIATE");
    if (!begin) return begin;

    auto rollback = [this](Status status) {
        exec_sql(impl_->db, "ROLLBACK");
        return status;
    };

    std::int64_t artist_id = 0;
    {
        const Status status = find_or_create_artist(impl_->db, meta.artist, artist_id);
        if (!status) return rollback(status);
    }

    std::int64_t album_artist_id = 0;
    if (!meta.album_artist.empty()) {
        const Status status = find_or_create_artist(impl_->db, meta.album_artist, album_artist_id);
        if (!status) return rollback(status);
    }
    if (album_artist_id == 0) album_artist_id = artist_id;

    std::int64_t album_id = 0;
    {
        const Status status =
            find_or_create_album(impl_->db, meta.album, album_artist_id, meta.year, album_id);
        if (!status) return rollback(status);
    }

    // Same content under a second path is the same track: a copy, or the file
    // after a rename the scanner has not seen yet.  Attach the new path to the
    // existing row instead of creating a duplicate library entry.
    std::int64_t track_id = 0;
    {
        detail::Stmt st(impl_->db, "SELECT id FROM tracks WHERE fingerprint = ?1");
        if (!st.ok()) return rollback(detail::db_error(impl_->db, "prepare fingerprint lookup"));
        st.bind_text(1, fingerprint);
        if (st.step() == SQLITE_ROW) track_id = st.int64(0);
    }

    const std::string title_norm = normalize_name(title);

    if (track_id == 0) {
        detail::Stmt ins(impl_->db, R"SQL(
INSERT INTO tracks(fingerprint, work_key, album_id, primary_artist_id, title, title_norm,
                   track_no, disc_no, duration_ms, year, genre, codec, sample_rate, channels,
                   bitrate, has_local_file, added_at)
VALUES(?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13, ?14, ?15, 1, ?16)
)SQL");
        if (!ins.ok()) return rollback(detail::db_error(impl_->db, "prepare track insert"));
        ins.bind_text(1, fingerprint);
        if (work_key.empty()) {
            ins.bind_null(2);
        } else {
            ins.bind_text(2, work_key);
        }
        if (album_id != 0) {
            ins.bind_int64(3, album_id);
        } else {
            ins.bind_null(3);
        }
        if (artist_id != 0) {
            ins.bind_int64(4, artist_id);
        } else {
            ins.bind_null(4);
        }
        ins.bind_text(5, title);
        ins.bind_text(6, title_norm);
        if (meta.track > 0) {
            ins.bind_int64(7, meta.track);
        } else {
            ins.bind_null(7);
        }
        if (meta.disc > 0) {
            ins.bind_int64(8, meta.disc);
        } else {
            ins.bind_null(8);
        }
        ins.bind_int64(9, meta.audio.duration_ms);
        if (meta.year > 0) {
            ins.bind_int64(10, meta.year);
        } else {
            ins.bind_null(10);
        }
        if (meta.genre.empty()) {
            ins.bind_null(11);
        } else {
            ins.bind_text(11, meta.genre);
        }
        const std::string codec = extension_lower(file_name);
        if (codec.empty()) {
            ins.bind_null(12);
        } else {
            ins.bind_text(12, codec);
        }
        if (meta.audio.sample_rate > 0) {
            ins.bind_int64(13, meta.audio.sample_rate);
        } else {
            ins.bind_null(13);
        }
        if (meta.audio.channels > 0) {
            ins.bind_int64(14, meta.audio.channels);
        } else {
            ins.bind_null(14);
        }
        if (meta.audio.bitrate > 0) {
            ins.bind_int64(15, meta.audio.bitrate);
        } else {
            ins.bind_null(15);
        }
        ins.bind_int64(16, now_ms());

        if (ins.step() != SQLITE_DONE) {
            return rollback(detail::db_error(impl_->db, "insert track"));
        }
        track_id = sqlite3_last_insert_rowid(impl_->db);
        out.new_track = true;

        // The main artist also goes into the many-to-many table.  Today nothing
        // reads it (there is one artist per track), but the row is what makes
        // "A feat. B" representable without a schema change later.
        if (artist_id != 0) {
            detail::Stmt link(impl_->db,
                              "INSERT OR IGNORE INTO track_artists(track_id, artist_id, role, "
                              "position) VALUES(?1, ?2, 'main', 0)");
            if (!link.ok()) return rollback(detail::db_error(impl_->db, "prepare artist link"));
            link.bind_int64(1, track_id);
            link.bind_int64(2, artist_id);
            if (link.step() != SQLITE_DONE) {
                return rollback(detail::db_error(impl_->db, "link track artist"));
            }
        }

        // Search is a plain derived table rather than FTS5: measured at 1.2 ms
        // for a 20000-row LIKE scan, which is fast enough for a debounced
        // search box (docs/DATA_MODEL.md 2.11).
        detail::Stmt search(impl_->db,
                            "INSERT OR REPLACE INTO tracks_search(track_id, title_norm, "
                            "artist_norm, album_norm) VALUES(?1, ?2, ?3, ?4)");
        if (!search.ok()) return rollback(detail::db_error(impl_->db, "prepare search insert"));
        search.bind_int64(1, track_id);
        search.bind_text(2, title_norm);
        search.bind_text(3, artist_id != 0 ? normalize_name(meta.artist) : std::string());
        search.bind_text(4, album_id != 0 ? normalize_name(meta.album) : std::string());
        if (search.step() != SQLITE_DONE) {
            return rollback(detail::db_error(impl_->db, "insert search row"));
        }
    } else {
        // The track exists but had no file on this machine (a playlist from
        // another device, or a drive that was unplugged).  This file makes it
        // playable again.
        detail::Stmt st(impl_->db, "UPDATE tracks SET has_local_file = 1 WHERE id = ?1");
        if (!st.ok()) return rollback(detail::db_error(impl_->db, "prepare track revive"));
        st.bind_int64(1, track_id);
        if (st.step() != SQLITE_DONE) return rollback(detail::db_error(impl_->db, "revive track"));
    }

    // A row for this exact path may exist with present = 0 (the file was
    // missing at the last scan and is back).  file_path is UNIQUE, so it has to
    // be an UPDATE rather than an INSERT.
    bool file_row_exists = false;
    {
        detail::Stmt st(impl_->db, "SELECT id FROM track_files WHERE file_path = ?1");
        if (!st.ok()) return rollback(detail::db_error(impl_->db, "prepare file row lookup"));
        st.bind_text(1, path);
        file_row_exists = st.step() == SQLITE_ROW;
    }

    if (file_row_exists) {
        detail::Stmt upd(impl_->db, R"SQL(
UPDATE track_files
   SET track_id = ?1, folder_path = ?2, file_name = ?3, file_size = ?4, file_mtime = ?5,
       present = 1, fp_size = ?4, fp_mtime = ?5, fp_verified_at = ?6
 WHERE file_path = ?7
)SQL");
        if (!upd.ok()) return rollback(detail::db_error(impl_->db, "prepare file row update"));
        upd.bind_int64(1, track_id);
        upd.bind_text(2, folder);
        upd.bind_text(3, file_name);
        upd.bind_int64(4, info.size);
        upd.bind_int64(5, info.mtime_ms);
        upd.bind_int64(6, now_ms());
        upd.bind_text(7, path);
        if (upd.step() != SQLITE_DONE) {
            return rollback(detail::db_error(impl_->db, "update file row"));
        }
    } else {
        detail::Stmt ins(impl_->db, R"SQL(
INSERT INTO track_files(track_id, file_path, folder_path, file_name, file_size, file_mtime,
                        present, added_at, fp_size, fp_mtime, fp_verified_at)
VALUES(?1, ?2, ?3, ?4, ?5, ?6, 1, ?7, ?5, ?6, ?8)
)SQL");
        if (!ins.ok()) return rollback(detail::db_error(impl_->db, "prepare file insert"));
        ins.bind_int64(1, track_id);
        ins.bind_text(2, path);
        ins.bind_text(3, folder);
        ins.bind_text(4, file_name);
        ins.bind_int64(5, info.size);
        ins.bind_int64(6, info.mtime_ms);
        ins.bind_int64(7, now_ms());
        ins.bind_int64(8, now_ms());
        if (ins.step() != SQLITE_DONE) {
            return rollback(detail::db_error(impl_->db, "insert file row"));
        }
        out.new_file = true;
    }

    const Status commit = exec_sql(impl_->db, "COMMIT");
    if (!commit) return rollback(commit);

    out.track_id = track_id;
    return Status::success();
}

// ---------------------------------------------------------------------------
// Lookups
// ---------------------------------------------------------------------------

Status LibraryStore::find_track_by_path(const std::string& path, std::int64_t& track_id) const
{
    track_id = 0;
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "library is not open");
    }

    detail::Stmt st(impl_->db, "SELECT track_id FROM track_files WHERE file_path = ?1");
    if (!st.ok()) return detail::db_error(impl_->db, "prepare file lookup");
    st.bind_text(1, path);
    if (st.step() != SQLITE_ROW) {
        return make_error(ErrorCode::NotFound, "path is not registered: " + path);
    }
    track_id = st.int64(0);
    return Status::success();
}

Status LibraryStore::find_track_by_fingerprint(const std::string& fingerprint,
                                               std::int64_t& track_id) const
{
    track_id = 0;
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "library is not open");
    }

    detail::Stmt st(impl_->db, "SELECT id FROM tracks WHERE fingerprint = ?1");
    if (!st.ok()) return detail::db_error(impl_->db, "prepare fingerprint lookup");
    st.bind_text(1, fingerprint);
    if (st.step() != SQLITE_ROW) {
        return make_error(ErrorCode::NotFound, "no track with that fingerprint");
    }
    track_id = st.int64(0);
    return Status::success();
}

Status LibraryStore::load_track(std::int64_t track_id, TrackInfo& out) const
{
    out = TrackInfo{};
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "library is not open");
    }

    const std::string sql = std::string(kTrackSelect) + " WHERE t.id = ?1";
    detail::Stmt st(impl_->db, sql.c_str());
    if (!st.ok()) return detail::db_error(impl_->db, "prepare track select");
    st.bind_int64(1, track_id);
    if (st.step() != SQLITE_ROW) {
        return make_error(ErrorCode::NotFound, "no such track: " + std::to_string(track_id));
    }
    Impl::read_track_row(st, out);
    return Status::success();
}

Status LibraryStore::load_tracks(const std::vector<std::int64_t>& track_ids,
                                 std::vector<TrackInfo>& out) const
{
    out.clear();
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "library is not open");
    }
    if (track_ids.empty()) return Status::success();

    const std::string sql = std::string(kTrackSelect) + " WHERE t.id = ?1";
    detail::Stmt st(impl_->db, sql.c_str());
    if (!st.ok()) return detail::db_error(impl_->db, "prepare track select");

    out.reserve(track_ids.size());
    for (const std::int64_t id : track_ids) {
        st.reset();
        st.bind_int64(1, id);
        if (st.step() != SQLITE_ROW) continue;  // deleted since the caller asked
        TrackInfo info;
        Impl::read_track_row(st, info);
        out.push_back(std::move(info));
    }
    return Status::success();
}

Status LibraryStore::track_count(int& out) const
{
    out = 0;
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "library is not open");
    }

    detail::Stmt st(impl_->db, "SELECT COUNT(*) FROM tracks");
    if (!st.ok()) return detail::db_error(impl_->db, "prepare count");
    if (st.step() != SQLITE_ROW) return detail::db_error(impl_->db, "count tracks");
    out = static_cast<int>(st.int64(0));
    return Status::success();
}

}  // namespace mp3

#else  // !MP3_HAVE_SQLITE3

namespace mp3 {

LibraryStore::LibraryStore() = default;
LibraryStore::~LibraryStore() = default;

Status LibraryStore::open(const std::string&)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}
void LibraryStore::close() {}
bool LibraryStore::is_open() const noexcept { return false; }
std::string LibraryStore::db_path() const { return {}; }

Status LibraryStore::register_file(const std::string&, RegisterResult& out)
{
    out = RegisterResult{};
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status LibraryStore::find_track_by_path(const std::string&, std::int64_t& track_id) const
{
    track_id = 0;
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status LibraryStore::find_track_by_fingerprint(const std::string&, std::int64_t& track_id) const
{
    track_id = 0;
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status LibraryStore::load_track(std::int64_t, TrackInfo& out) const
{
    out = TrackInfo{};
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status LibraryStore::load_tracks(const std::vector<std::int64_t>&, std::vector<TrackInfo>& out) const
{
    out.clear();
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status LibraryStore::track_count(int& out) const
{
    out = 0;
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

}  // namespace mp3

#endif  // MP3_HAVE_SQLITE3
