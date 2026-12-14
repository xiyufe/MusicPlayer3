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

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <string_view>
#include <utility>
#include <vector>

#include "fs_util.h"
#include "library_schema.h"
#include "mp3/fingerprint.h"
#include "mp3/library_folders.h"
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

/// True when `table` already has a column named `column`.
///
/// `CREATE TABLE IF NOT EXISTS` does nothing to a table that already exists,
/// so a column added to the schema after a database was created has to be
/// added by hand (see migrate_schema()).
bool table_has_column(sqlite3* db, const char* table, const char* column)
{
    const std::string sql = std::string("PRAGMA table_info(") + table + ")";
    detail::Stmt st(db, sql.c_str());
    if (!st.ok()) return false;
    while (st.step() == SQLITE_ROW) {
        if (st.text(1) == column) return true;
    }
    return false;
}

/// Escape the two LIKE metacharacters so a song called "50% off" is searched
/// for literally.  The escape character is '\', matching the ESCAPE clause the
/// search query spells out.
std::string escape_like(std::string_view text)
{
    std::string out;
    out.reserve(text.size() + 8);
    for (const char c : text) {
        if (c == '%' || c == '_' || c == '\\') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

/// Build the WHERE fragment for one TrackQuery and append its bindings.
///
/// The bindings are appended in the order their placeholders appear, so the
/// caller can bind them back by walking the vector from 1 upwards; that is why
/// this returns values instead of touching a statement itself.
enum class BindKind { Text, Int };

struct Bind {
    BindKind kind = BindKind::Int;
    std::string text;
    std::int64_t number = 0;
};

void append_filter(const TrackQuery& query, std::string& sql, std::vector<Bind>& binds)
{
    // Allocate a placeholder without writing it into the statement yet.  The
    // callers that need the same value in several places bind it once and reuse
    // the returned "?N"; appending first would leave the placeholders bunched
    // up before the text that gives them their position.
    auto hold_text = [&](const std::string& value) {
        Bind bind;
        bind.kind = BindKind::Text;
        bind.text = value;
        binds.push_back(std::move(bind));
        return "?" + std::to_string(binds.size());
    };
    auto hold_int = [&](std::int64_t value) {
        Bind bind;
        bind.kind = BindKind::Int;
        bind.number = value;
        binds.push_back(bind);
        return "?" + std::to_string(binds.size());
    };
    auto bind_text = [&](const std::string& value) { sql += hold_text(value); };
    auto bind_int = [&](std::int64_t value) { sql += hold_int(value); };

    if (query.only_present) sql += " AND t.has_local_file = 1";

    switch (query.filter) {
        case TrackFilter::All:
            break;
        case TrackFilter::Artist:
            sql += " AND t.primary_artist_id = ";
            bind_int(query.artist_id);
            break;
        case TrackFilter::Album:
            sql += " AND t.album_id = ";
            bind_int(query.album_id);
            break;
        case TrackFilter::AlbumArtist:
            // One album as performed by one artist.  An album id alone would
            // merge every collaborator on a compilation into one row.
            sql += " AND t.album_id = ";
            bind_int(query.album_id);
            sql += " AND COALESCE(t.primary_artist_id, 0) = ";
            bind_int(query.artist_id);
            break;
        case TrackFilter::Genre:
            sql += " AND COALESCE(t.genre, '') = ";
            bind_text(query.genre);
            break;
        case TrackFilter::Year:
            sql += " AND COALESCE(t.year, 0) = ";
            bind_int(query.year);
            break;
        case TrackFilter::Folder: {
            // The folder and everything below it.  `substr(...) = ?` rather
            // than `LIKE ? || '%'`: a music folder called "100% Hits" must not
            // need escaping, and this form uses length() so an index on
            // folder_path can still be considered.  The folder itself matches
            // by equality, and the trailing separator is what keeps "Open"
            // from claiming the sibling "OpenOther".
            const std::string folder = normalize_folder_path(query.folder);
            const std::string self = hold_text(folder);
            const std::string prefix = hold_text(folder);
            sql += " AND EXISTS (SELECT 1 FROM track_files f WHERE f.track_id = t.id"
                   " AND f.present = 1 AND (f.folder_path = " + self +
                   " OR substr(f.folder_path, 1, length(" + self + ") + 1) = " + prefix +
                   " || '/'))";
            break;
        }
        case TrackFilter::FolderOnly:
            // Equality, not prefix: the hierarchy lists a folder's subfolders
            // as rows of their own, so a song sitting one level down belongs to
            // that row and not to this one.  A trailing separator is stripped
            // first, because "Music/" and "Music" name the same folder and the
            // stored folder_path never carries one.
            sql += " AND EXISTS (SELECT 1 FROM track_files f WHERE f.track_id = t.id"
                   " AND f.present = 1 AND f.folder_path = ";
            bind_text(normalize_folder_path(query.folder));
            sql += ")";
            break;
        case TrackFilter::Search:
            // Handled by the additive block after the switch: a search narrows
            // whatever category is open instead of replacing it.
            break;
    }

    // A search narrows what is already selected rather than replacing it, so
    // typing in the box while an artist is open searches that artist.  Doing it
    // outside the switch is what lets filter and search combine without a
    // second enum value for every pairing.
    if (!query.search.empty()) {
        const std::string pattern = "%" + escape_like(normalize_name(query.search)) + "%";
        sql += " AND EXISTS (SELECT 1 FROM tracks_search s WHERE s.track_id = t.id"
               " AND (s.title_norm LIKE ";
        bind_text(pattern);
        sql += " ESCAPE '\\' OR s.artist_norm LIKE ";
        bind_text(pattern);
        sql += " ESCAPE '\\' OR s.album_norm LIKE ";
        bind_text(pattern);
        sql += " ESCAPE '\\'))";
    }
}

/// The ORDER BY expression for one sort column.
///
/// Text columns sort by pinyin where the row has a reading and by the
/// normalised text otherwise, which is the rule in docs/DataModel.md 3.2 and
/// the one requirement docs/WindowsUI.md states outright.  Every caller appends
/// `, t.id` afterwards so a page boundary can never fall inside a tie.
const char* sort_expression(TrackSort sort)
{
    switch (sort) {
        case TrackSort::Title:      return "COALESCE(t.pinyin_key, t.title_norm)";
        case TrackSort::Artist:     return "COALESCE(ar.pinyin_key, ar.name_norm, '')";
        case TrackSort::Album:      return "COALESCE(al.pinyin_key, al.title_norm, '')";
        case TrackSort::Year:       return "COALESCE(t.year, 0)";
        case TrackSort::AddedAt:    return "t.added_at";
        case TrackSort::ModifiedAt:
            // tracks has no mtime of its own: the file's is the only one there
            // is, and the earliest present file is the stable choice.
            return "(SELECT MIN(f.file_mtime) FROM track_files f"
                   " WHERE f.track_id = t.id AND f.present = 1)";
        case TrackSort::Rating:     return "COALESCE(r.rating, 0)";
    }
    return "t.id";
}

/// Bring a database written by an older build up to the current shape, then
/// fill any derived column that the older build could not fill.
///
/// Only additions are handled here -- a column that has to be renamed or have
/// its type changed needs the table rebuild play_queue_store.cpp does, and
/// nothing in the library needs that yet.
Status migrate_schema(sqlite3* db)
{
    if (!table_has_column(db, "tracks", "pinyin_key")) {
        const Status st = exec_sql(db, "ALTER TABLE tracks ADD COLUMN pinyin_key TEXT");
        if (!st) return st;
    }

    // Backfill the pinyin key for titles that predate the column.  Guarded by a
    // meta row because "no Han characters in the title" is a legitimate reason
    // to leave the column NULL, so a row count cannot tell whether the work is
    // still outstanding.
    {
        detail::Stmt done(db, "SELECT value FROM meta WHERE key = 'tracks_pinyin'");
        if (!done.ok()) return detail::db_error(db, "prepare pinyin backfill check");
        if (done.step() == SQLITE_ROW) return Status::success();
    }

    struct Pending {
        std::int64_t id;
        std::string title;
    };
    std::vector<Pending> pending;
    {
        detail::Stmt st(db, "SELECT id, title FROM tracks WHERE pinyin_key IS NULL");
        if (!st.ok()) return detail::db_error(db, "prepare pinyin backfill scan");
        while (st.step() == SQLITE_ROW) {
            pending.push_back(Pending{st.int64(0), st.text(1)});
        }
    }

    if (!pending.empty()) {
        Status st = exec_sql(db, "BEGIN IMMEDIATE");
        if (!st) return st;
        detail::Stmt upd(db, "UPDATE tracks SET pinyin_key = ?1 WHERE id = ?2");
        if (!upd.ok()) {
            exec_sql(db, "ROLLBACK");
            return detail::db_error(db, "prepare pinyin backfill update");
        }
        for (const Pending& row : pending) {
            if (!has_han_characters(row.title)) continue;
            upd.reset();
            upd.bind_text(1, make_pinyin_key(row.title));
            upd.bind_int64(2, row.id);
            if (upd.step() != SQLITE_DONE) {
                exec_sql(db, "ROLLBACK");
                return detail::db_error(db, "backfill pinyin key");
            }
        }
        st = exec_sql(db, "COMMIT");
        if (!st) return st;
    }

    return exec_sql(db, "INSERT OR REPLACE INTO meta(key, value) VALUES('tracks_pinyin', '1')");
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
        out.work_key = st.text(16);
    }
};

namespace {

/// One SELECT, used by both load_track() and load_tracks() so the two can never
/// disagree about column order or about which file path wins.
constexpr const char* kTrackColumns = R"SQL(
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
                  ORDER BY f.id LIMIT 1), ''),
       COALESCE(t.work_key, '')
)SQL";

/// The FROM half that kTrackColumns expects.  Kept separate so query_tracks()
/// can slip the rating join in before the WHERE clause.
constexpr const char* kTrackFrom = R"SQL(
  FROM tracks t
  LEFT JOIN artists ar ON ar.id = t.primary_artist_id
  LEFT JOIN albums  al ON al.id = t.album_id
)SQL";

const std::string kTrackSelect = std::string(kTrackColumns) + kTrackFrom;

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

    // Older databases are missing columns and derived values added since they
    // were created; this walks them forward.  It is a no-op once done.
    const Status migrated = migrate_schema(db);
    if (!migrated) {
        close();
        return migrated;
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
    if (!tags) {
        // "No metadata backend compiled in" is not a reason to refuse the file:
        // docs/Architecture.md 6 promises the library still works without
        // TagLib, and a file whose tags cannot be read is exactly the untagged
        // case the rest of this function already handles (title falls back to
        // the file name).  Every other failure -- cannot open, unreadable,
        // truncated -- is real and must not be papered over.
        if (tags.code() != ErrorCode::NotSupported) return tags;
        meta = TrackMetadata{};
    }

    std::string folder;
    std::string file_name;
    split_path(path, folder, file_name);
    // The scanner stores normalised folders, and track_files.folder_path is
    // compared with '/' prefixed matching, so a path that arrived with
    // backslashes (a playlist import, a hand-built URI) is normalised here
    // too rather than stored in a second spelling of the same directory.
    if (!folder.empty()) folder = normalize_folder_path(folder);

    // A file with no title tag still needs a title: the library shows file
    // names for untagged files rather than blanks.
    const std::string title = meta.title.empty() ? stem_of(file_name) : meta.title;

    // work_key is the statistics aggregation key.  It needs both halves to mean
    // anything, so an untagged file gets NULL and is counted as "unidentified"
    // (docs/DataModel.md 4.6).  Deriving it from the file name instead would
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
                   bitrate, has_local_file, added_at, pinyin_key)
VALUES(?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?11, ?12, ?13, ?14, ?15, 1, ?16, ?17)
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
        if (has_han_characters(title)) {
            ins.bind_text(17, make_pinyin_key(title));
        } else {
            ins.bind_null(17);
        }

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
        // search box (docs/DataModel.md 2.11).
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

Status LibraryStore::clear_library(int& removed)
{
    removed = 0;
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "library is not open");
    }

    // Counted before the delete so the caller can report what happened; the
    // tracks table is the one the user thinks of as "the library".
    {
        detail::Stmt count(impl_->db, "SELECT COUNT(*) FROM tracks");
        if (!count.ok()) return detail::db_error(impl_->db, "count tracks");
        if (count.step() == SQLITE_ROW) removed = static_cast<int>(count.int64(0));
    }

    const Status begin = exec_sql(impl_->db, "BEGIN IMMEDIATE");
    if (!begin) return begin;
    auto rollback = [this](Status status) {
        exec_sql(impl_->db, "ROLLBACK");
        return status;
    };

    // Order matters only for the tables without a cascade: `tracks` has to go
    // first so `track_files` / `track_artists` / `tracks_search` go with it, and
    // `artists` / `albums` are referenced by `tracks` with SET NULL, so they
    // have to be deleted explicitly afterwards.  `library_folders`, the
    // playlists, the queue, `track_ratings` and the play history are left alone:
    // they are configured or authored by the user, and the ratings and history
    // are keyed by fingerprint so they survive a rescan.
    for (const char* sql : {"DELETE FROM tracks",
                            "DELETE FROM albums",
                            "DELETE FROM artists"}) {
        const Status status = exec_sql(impl_->db, sql);
        if (!status) return rollback(status);
    }

    const Status commit = exec_sql(impl_->db, "COMMIT");
    if (!commit) return rollback(commit);

    // Outside the transaction: VACUUM cannot run inside one.  A failure here is
    // not worth reporting -- the library is empty either way, the file is just
    // still fat.
    exec_sql(impl_->db, "VACUUM");
    return Status::success();
}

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

Status LibraryStore::load_groups(GroupKind kind, std::vector<LibraryGroup>& out) const
{
    out.clear();
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "library is not open");
    }

    // Each branch returns (id, name, detail, count, detail_id) in that column
    // order so the row loop below stays identical.  Counting only tracks that
    // still have a file keeps a bucket from opening onto an empty list when its
    // songs live on a drive that is not plugged in.
    //
    // detail_id is the row id behind `detail` and is only meaningful for
    // ArtistAlbum, where the pair is (album, performing artist) and expanding it
    // must filter by both.  The other branches select 0.
    std::string sql;
    switch (kind) {
        case GroupKind::Artist:
            sql = R"SQL(
SELECT ar.id, ar.name, '', COUNT(t.id), 0
  FROM artists ar
  JOIN tracks t ON t.primary_artist_id = ar.id
 WHERE t.has_local_file = 1
 GROUP BY ar.id
 ORDER BY COALESCE(ar.pinyin_key, ar.name_norm), ar.id
)SQL";
            break;
        case GroupKind::Album:
            sql = R"SQL(
SELECT al.id, al.title, COALESCE(ar.name, ''), COUNT(t.id), 0
  FROM albums al
  JOIN tracks t ON t.album_id = al.id
  LEFT JOIN artists ar ON ar.id = al.album_artist_id
 WHERE t.has_local_file = 1
 GROUP BY al.id
 ORDER BY COALESCE(al.pinyin_key, al.title_norm), al.id
)SQL";
            break;
        case GroupKind::ArtistAlbum:
            // One row per (album, performing artist) pair, so the list can be
            // read artist first and album second.
            sql = R"SQL(
SELECT al.id, al.title, COALESCE(ar.name, ''), COUNT(t.id),
       COALESCE(t.primary_artist_id, 0)
  FROM albums al
  JOIN tracks t ON t.album_id = al.id
  LEFT JOIN artists ar ON ar.id = t.primary_artist_id
 WHERE t.has_local_file = 1
 GROUP BY al.id, t.primary_artist_id
 ORDER BY COALESCE(ar.pinyin_key, ar.name_norm, ''),
          COALESCE(al.pinyin_key, al.title_norm), al.id
)SQL";
            break;
        case GroupKind::Genre:
            sql = R"SQL(
SELECT 0, COALESCE(t.genre, ''), '', COUNT(t.id), 0
  FROM tracks t
 WHERE t.has_local_file = 1 AND COALESCE(t.genre, '') <> ''
 GROUP BY COALESCE(t.genre, '')
 ORDER BY COALESCE(t.genre, '')
)SQL";
            break;
        case GroupKind::Year:
            sql = R"SQL(
SELECT 0, CAST(COALESCE(t.year, 0) AS TEXT), '', COUNT(t.id), 0
  FROM tracks t
 WHERE t.has_local_file = 1
 GROUP BY COALESCE(t.year, 0)
 ORDER BY COALESCE(t.year, 0) DESC
)SQL";
            break;
    }

    detail::Stmt st(impl_->db, sql.c_str());
    if (!st.ok()) return detail::db_error(impl_->db, "prepare group list");
    while (st.step() == SQLITE_ROW) {
        LibraryGroup group;
        group.id = st.int64(0);
        group.name = st.text(1);
        group.detail = st.text(2);
        group.track_count = static_cast<int>(st.int64(3));
        group.detail_id = st.int64(4);
        out.push_back(std::move(group));
    }
    return Status::success();
}

namespace {

/// The subtree of one folder, as an SQL fragment over `track_files f`.
///
/// Two clauses, because the folder itself matches once by equality and its
/// descendants match by the prefix with a trailing separator.  The separator is
/// what keeps "Open" from claiming "OpenOther": a bare prefix match would put
/// a sibling's tracks under the wrong row.
constexpr const char* kSubtreeOf =
    "(f.folder_path = ?1"
    " OR substr(f.folder_path, 1, length(?1) + 1) = ?1 || '/')";

/// The name a root row shows: the last segment of its path.
///
/// "D:/Music/Open" is "Open" and "/storage/emulated/0/Music" is "Music".  The
/// hierarchy has no breadcrumb, so the row is the only place the name appears;
/// the full path is still what opening the row uses.
std::string folder_display_name(const std::string& path)
{
    const std::size_t cut = path.find_last_of('/');
    if (cut == std::string::npos) return path;      // "D:" or a bare name
    const std::string tail = path.substr(cut + 1);
    // A path that ends in a separator, or the filesystem root itself: nothing
    // after the last slash means the whole path is the name.
    return tail.empty() ? path : tail;
}

/// Sort key for a folder name: pinyin where the name has Han characters, the
/// normalised text otherwise.
///
/// Folder names are not rows anywhere, so they have no stored pinyin key to
/// COALESCE over; this is the same rule as make_pinyin_key() callers apply when
/// a name is first stored (see library.cpp's insert_artist), applied at read
/// time to a handful of names per level.
std::string folder_sort_key(const std::string& name)
{
    if (has_han_characters(name)) return make_pinyin_key(name);
    return normalize_name(name);
}

/// Sort a level of the hierarchy in place: pinyin order, ties by name.
void sort_folder_entries(std::vector<LibraryFolderEntry>& entries)
{
    std::vector<std::string> keys;
    keys.reserve(entries.size());
    for (const LibraryFolderEntry& entry : entries) keys.push_back(folder_sort_key(entry.name));

    std::vector<std::size_t> order(entries.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        if (keys[a] != keys[b]) return keys[a] < keys[b];
        return entries[a].name < entries[b].name;
    });

    std::vector<LibraryFolderEntry> sorted;
    sorted.reserve(entries.size());
    for (const std::size_t index : order) sorted.push_back(std::move(entries[index]));
    entries = std::move(sorted);
}

/// The track count and total duration of one folder's subtree.
///
/// DISTINCT over the track id because one track can have several files (the
/// same recording filed twice), and a folder list that counts it twice would
/// disagree with the track table below it.
Status read_subtree_totals(sqlite3* db, const std::string& folder, int& track_count,
                           std::int64_t& duration_ms)
{
    track_count = 0;
    duration_ms = 0;

    const std::string sql = std::string("SELECT COUNT(*), COALESCE(SUM(t.duration_ms), 0)"
                                        "  FROM (SELECT DISTINCT t.id, t.duration_ms"
                                        "          FROM track_files f"
                                        "          JOIN tracks t ON t.id = f.track_id"
                                        "         WHERE f.present = 1 AND t.has_local_file = 1"
                                        "           AND ") +
                           kSubtreeOf + ") t";
    detail::Stmt st(db, sql.c_str());
    if (!st.ok()) return detail::db_error(db, "prepare folder summary");
    st.bind_text(1, folder);
    if (st.step() != SQLITE_ROW) return detail::db_error(db, "count folder tracks");
    track_count = static_cast<int>(st.int64(0));
    duration_ms = st.int64(1);
    return Status::success();
}

}  // namespace

Status LibraryStore::load_subfolders(const std::string& folder,
                                     std::vector<LibraryFolderEntry>& out) const
{
    out.clear();
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "library is not open");
    }

    const std::string base = normalize_folder_path(folder);
    if (base.empty()) return Status::success();

    // One row per folder that directly contains a scanned track.  The name is
    // the segment between the base and the next separator, so a track three
    // levels down still only names its first-level folder.  DISTINCT on the id
    // keeps a track with two files from being counted twice.
    const std::string sql = std::string(
                                "SELECT CASE WHEN instr(rest, '/') = 0 THEN rest"
                                "            ELSE substr(rest, 1, instr(rest, '/') - 1) END AS name,"
                                "       COUNT(*), COALESCE(SUM(duration_ms), 0)"
                                "  FROM (SELECT DISTINCT t.id, t.duration_ms,"
                                "               substr(f.folder_path, length(?1) + 2) AS rest"
                                "          FROM track_files f"
                                "          JOIN tracks t ON t.id = f.track_id"
                                "         WHERE f.present = 1 AND t.has_local_file = 1"
                                "           AND substr(f.folder_path, 1, length(?1) + 1) = ?1 || '/'"
                                "       )"
                                " GROUP BY name") ;

    detail::Stmt st(impl_->db, sql.c_str());
    if (!st.ok()) return detail::db_error(impl_->db, "prepare subfolder list");
    st.bind_text(1, base);
    while (st.step() == SQLITE_ROW) {
        LibraryFolderEntry entry;
        entry.name = st.text(0);
        entry.path = base + "/" + entry.name;
        entry.track_count = static_cast<int>(st.int64(1));
        entry.duration_ms = st.int64(2);
        out.push_back(std::move(entry));
    }
    sort_folder_entries(out);
    return Status::success();
}

Status LibraryStore::load_folder_roots(std::vector<LibraryFolderEntry>& out) const
{
    out.clear();
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "library is not open");
    }

    // The roots are the checked folders that no other checked folder contains.
    // library_folders only holds nodes the user touched, and set_checked()
    // already drops the explicit nodes below a newly checked one, so the
    // descendant test here is what covers a root ticked before its child.
    std::vector<LibraryFolder> nodes;
    {
        const std::string sql = "SELECT path, checked FROM library_folders ORDER BY path";
        detail::Stmt st(impl_->db, sql.c_str());
        if (!st.ok()) return detail::db_error(impl_->db, "prepare library folders");
        while (st.step() == SQLITE_ROW) {
            LibraryFolder node;
            node.path = st.text(0);
            node.checked = st.int64(1) != 0;
            nodes.push_back(std::move(node));
        }
    }

    std::vector<std::string> roots;
    for (const LibraryFolder& node : nodes) {
        if (!node.checked) continue;
        bool covered = false;
        for (const LibraryFolder& other : nodes) {
            if (other.checked && other.path != node.path &&
                folder_is_descendant(node.path, other.path)) {
                covered = true;
                break;
            }
        }
        if (!covered) roots.push_back(normalize_folder_path(node.path));
    }

    // A root the user just ticked has no scanned track yet, and the row has to
    // exist anyway (0 首) -- an invisible checkbox reads as a broken one.
    for (const std::string& root : roots) {
        LibraryFolderEntry entry;
        entry.path = root;
        entry.name = folder_display_name(root);
        const Status st = read_subtree_totals(impl_->db, root, entry.track_count,
                                              entry.duration_ms);
        if (!st.ok()) return st;
        out.push_back(std::move(entry));
    }
    sort_folder_entries(out);
    return Status::success();
}

Status LibraryStore::folder_summary(const std::string& folder, int& track_count,
                                    std::int64_t& duration_ms) const
{
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "library is not open");
    }
    return read_subtree_totals(impl_->db, normalize_folder_path(folder), track_count,
                               duration_ms);
}

Status LibraryStore::query_tracks(const TrackQuery& query, std::vector<TrackInfo>& out,
                                  int& total) const
{
    out.clear();
    total = 0;
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "library is not open");
    }
    if (query.limit <= 0) return Status::success();

    // The page and the count share one WHERE fragment so the rows returned can
    // never disagree with the total they were sliced out of.  append_filter()
    // only ever appends " AND ..." clauses, so the WHERE itself is started here.
    std::string where = " WHERE 1";
    std::vector<Bind> binds;
    append_filter(query, where, binds);

    const std::string count_sql = std::string("SELECT COUNT(*) FROM tracks t") + where;
    {
        detail::Stmt st(impl_->db, count_sql.c_str());
        if (!st.ok()) return detail::db_error(impl_->db, "prepare track count");
        for (std::size_t i = 0; i < binds.size(); ++i) {
            const int index = static_cast<int>(i) + 1;
            if (binds[i].kind == BindKind::Text) {
                st.bind_text(index, binds[i].text);
            } else {
                st.bind_int64(index, binds[i].number);
            }
        }
        if (st.step() != SQLITE_ROW) return detail::db_error(impl_->db, "count tracks");
        total = static_cast<int>(st.int64(0));
    }
    if (total == 0) return Status::success();

    // Aliases ar/al/r all have to exist for sort_expression() to resolve, so
    // the joins are repeated here even though the count above did not need them.
    std::string sql = std::string(kTrackColumns) + R"SQL(
       , COALESCE(r.rating, 0)
  FROM tracks t
  LEFT JOIN artists ar ON ar.id = t.primary_artist_id
  LEFT JOIN albums  al ON al.id = t.album_id
  LEFT JOIN track_ratings r ON r.fingerprint = t.fingerprint
)SQL";
    sql += where;
    sql += " ORDER BY ";
    sql += sort_expression(query.sort);
    sql += query.ascending ? " ASC" : " DESC";
    // A tie has to break deterministically or a page boundary can repeat or
    // drop a row (docs/DataModel.md 6.7).
    sql += ", t.id ASC LIMIT ?";
    sql += std::to_string(binds.size() + 1);
    sql += " OFFSET ?";
    sql += std::to_string(binds.size() + 2);

    detail::Stmt st(impl_->db, sql.c_str());
    if (!st.ok()) return detail::db_error(impl_->db, "prepare track query");
    for (std::size_t i = 0; i < binds.size(); ++i) {
        const int index = static_cast<int>(i) + 1;
        if (binds[i].kind == BindKind::Text) {
            st.bind_text(index, binds[i].text);
        } else {
            st.bind_int64(index, binds[i].number);
        }
    }
    st.bind_int64(static_cast<int>(binds.size()) + 1, query.limit);
    st.bind_int64(static_cast<int>(binds.size()) + 2, query.offset);

    while (st.step() == SQLITE_ROW) {
        TrackInfo info;
        Impl::read_track_row(st, info);
        info.rating = static_cast<int>(st.int64(17));
        out.push_back(std::move(info));
    }
    return Status::success();
}

Status LibraryStore::set_track_rating(std::int64_t track_id, int rating)
{
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "library is not open");
    }
    if (rating < 0 || rating > 5) {
        return make_error(ErrorCode::InvalidArgument, "rating must be 0-5");
    }

    // Ratings are keyed by fingerprint rather than by track id
    // (docs/DataModel.md 2.14), so the id is resolved first.  A rating of 0 is
    // a real value meaning "cleared" and is stored, not deleted.
    std::string fingerprint;
    {
        detail::Stmt st(impl_->db, "SELECT fingerprint FROM tracks WHERE id = ?1");
        if (!st.ok()) return detail::db_error(impl_->db, "prepare rating lookup");
        st.bind_int64(1, track_id);
        if (st.step() != SQLITE_ROW) {
            return make_error(ErrorCode::NotFound, "no such track");
        }
        fingerprint = st.text(0);
    }

    detail::Stmt st(impl_->db, R"SQL(
INSERT INTO track_ratings(fingerprint, rating, updated_at, updated_by)
VALUES(?1, ?2, ?3, 'local')
ON CONFLICT(fingerprint) DO UPDATE SET
    rating = excluded.rating,
    updated_at = excluded.updated_at,
    updated_by = excluded.updated_by
)SQL");
    if (!st.ok()) return detail::db_error(impl_->db, "prepare rating upsert");
    st.bind_text(1, fingerprint);
    st.bind_int64(2, rating);
    st.bind_int64(3, now_ms());
    if (st.step() != SQLITE_DONE) return detail::db_error(impl_->db, "store rating");
    return Status::success();
}


// ---------------------------------------------------------------------------
// Deletion
// ---------------------------------------------------------------------------

Status LibraryStore::delete_tracks(const std::vector<std::int64_t>& track_ids, int& removed)
{
    removed = 0;
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "library is not open");
    }
    if (track_ids.empty()) return Status::success();

    const Status begin = exec_sql(impl_->db, "BEGIN IMMEDIATE");
    if (!begin) return begin;
    auto rollback = [this](Status status) {
        exec_sql(impl_->db, "ROLLBACK");
        return status;
    };

    // A plain DELETE, deliberately.  docs/DataModel.md 2.4: the library does
    // not sync, so a deletion is not something that has to travel anywhere --
    // no tombstone, no `deleted_at`.  The cascade takes `track_files`,
    // `track_artists` and `tracks_search`; playlist entries survive because
    // their `track_id` is `ON DELETE SET NULL` and they fall back to `ref_*`.
    //
    // The consequence is honest and is documented: the audio file is untouched,
    // so a later scan will register it again.  Removing the song from the
    // library is a view-level action unless something also removes the file.
    detail::Stmt del(impl_->db, "DELETE FROM tracks WHERE id = ?1");
    if (!del.ok()) return rollback(detail::db_error(impl_->db, "prepare delete"));

    for (const std::int64_t track_id : track_ids) {
        del.reset();
        del.bind_int64(1, track_id);
        // An id that is already gone is skipped rather than an error: a table
        // row and the library can disagree for a frame, and failing the whole
        // batch over one stale id would leave a half-applied delete.
        if (del.step() == SQLITE_DONE) ++removed;
    }

    const Status commit = exec_sql(impl_->db, "COMMIT");
    if (!commit) return rollback(commit);
    return Status::success();
}

}  // namespace mp3

#else  // !MP3_HAVE_SQLITE3

namespace mp3 {

// The header holds the pimpl through a unique_ptr, so the type has to be
// complete wherever the destructor is instantiated.  The other stores already
// carry an empty Impl in their stub branch; this one was missing it, which only
// shows up in a build that has no SQLite -- the Android cross build.
struct LibraryStore::Impl {};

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

Status LibraryStore::load_groups(GroupKind, std::vector<LibraryGroup>& out) const
{
    out.clear();
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status LibraryStore::load_subfolders(const std::string&, std::vector<LibraryFolderEntry>& out) const
{
    out.clear();
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status LibraryStore::load_folder_roots(std::vector<LibraryFolderEntry>& out) const
{
    out.clear();
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status LibraryStore::folder_summary(const std::string&, int& track_count,
                                    std::int64_t& duration_ms) const
{
    track_count = 0;
    duration_ms = 0;
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status LibraryStore::query_tracks(const TrackQuery&, std::vector<TrackInfo>& out, int& total) const
{
    out.clear();
    total = 0;
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status LibraryStore::set_track_rating(std::int64_t, int)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status LibraryStore::delete_tracks(const std::vector<std::int64_t>&, int& removed)
{
    removed = 0;
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status LibraryStore::clear_library(int& removed)
{
    removed = 0;
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

}  // namespace mp3

#endif  // MP3_HAVE_SQLITE3
