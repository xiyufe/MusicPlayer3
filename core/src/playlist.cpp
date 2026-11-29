// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// PlaylistStore implementation.  See playlist.h for the design notes.
//
// Everything goes through the plain SQLite C API: no ORM, no query builder, no
// wrapper library.  The whole class is a handful of statements over two tables,
// and an extra dependency would cost more in build complexity than it saves in
// typing.

#include "mp3/playlist.h"

#if defined(MP3_HAVE_SQLITE3) && MP3_HAVE_SQLITE3

#include <sqlite3.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <random>
#include <string_view>
#include <unordered_set>
#include <utility>

#include "library_schema.h"
#include "mp3/library.h"

namespace mp3 {
namespace {

/// The subset of docs/DATA_MODEL.md that this feature actually uses.
///
/// `playlists` and `playlist_items` are copied column for column so the schema
/// does not have to change when the sync work lands; the sync columns are
/// filled in but nothing reads them yet.
///
/// `playlist_items.track_id` points into the library and carries the entry's
/// tags: `list_items()` joins `tracks` rather than reading a local copy, so a
/// tag edited once shows up everywhere (docs/DATA_MODEL.md 2.7.1).  The
/// `ref_*` columns beside it are the sync fallback -- what a peer uses to find
/// the same song again -- and are never the display source.
///
/// `playlist_item_sources` is a device-local side table for the file path.  It
/// is not part of the synchronised entity, because a path means nothing on
/// another machine and merging it would let the other device's path overwrite
/// ours.  The library also knows the path (`track_files`); the side table stays
/// because it records which file this entry was added from, which is not always
/// the first file the library picked for that track.
constexpr const char* kSchema = R"SQL(
PRAGMA journal_mode = WAL;
PRAGMA foreign_keys = ON;

CREATE TABLE IF NOT EXISTS local_meta (
    key   TEXT PRIMARY KEY,
    value TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS playlists (
    id          INTEGER PRIMARY KEY,
    uid         TEXT    NOT NULL UNIQUE,
    name        TEXT    NOT NULL,
    description TEXT,
    kind        TEXT    NOT NULL DEFAULT 'manual',
    smart_query TEXT,
    created_at  INTEGER NOT NULL,
    updated_at  INTEGER NOT NULL,
    updated_by  TEXT    NOT NULL,
    deleted_at  INTEGER
);

CREATE TABLE IF NOT EXISTS playlist_items (
    id              INTEGER PRIMARY KEY,
    uid             TEXT    NOT NULL UNIQUE,
    playlist_id     INTEGER NOT NULL REFERENCES playlists(id) ON DELETE CASCADE,
    order_key       INTEGER NOT NULL,
    track_id        INTEGER REFERENCES tracks(id) ON DELETE SET NULL,
    ref_fingerprint TEXT,
    ref_title       TEXT,
    ref_artist      TEXT,
    ref_album       TEXT,
    ref_duration_ms INTEGER,
    added_at        INTEGER NOT NULL,
    updated_at      INTEGER NOT NULL,
    updated_by      TEXT    NOT NULL,
    deleted_at      INTEGER
);

CREATE INDEX IF NOT EXISTS idx_items_playlist
    ON playlist_items(playlist_id, order_key) WHERE deleted_at IS NULL;
CREATE INDEX IF NOT EXISTS idx_items_sync ON playlist_items(updated_at);

CREATE TABLE IF NOT EXISTS playlist_item_sources (
    item_uid TEXT PRIMARY KEY REFERENCES playlist_items(uid) ON DELETE CASCADE,
    path     TEXT NOT NULL
);
)SQL";

/// Gap between adjacent order keys.  Same value as the data model: large enough
/// that a user would have to insert in the same spot ~10 times before the gap
/// between two neighbours closes, and small enough to stay far from overflow.
constexpr std::int64_t kOrderGap = 1024;

/// RAII wrapper around sqlite3_stmt.  Preparing per call rather than caching:
/// the statements here run on user actions (a click, a drop), not in a loop, and
/// a prepare costs a few microseconds -- far less than the bookkeeping a cache
/// would need to stay correct across renames and schema upgrades.
class Stmt {
public:
    Stmt(sqlite3* db, const char* sql) : db_(db)
    {
        if (sqlite3_prepare_v2(db, sql, -1, &stmt_, nullptr) != SQLITE_OK) {
            stmt_ = nullptr;
        }
    }

    ~Stmt()
    {
        if (stmt_ != nullptr) sqlite3_finalize(stmt_);
    }

    Stmt(const Stmt&) = delete;
    Stmt& operator=(const Stmt&) = delete;

    [[nodiscard]] bool ok() const noexcept { return stmt_ != nullptr; }

    void bind_text(int index, const std::string& value)
    {
        sqlite3_bind_text(stmt_, index, value.c_str(),
                          static_cast<int>(value.size()), SQLITE_TRANSIENT);
    }

    void bind_int64(int index, std::int64_t value)
    {
        sqlite3_bind_int64(stmt_, index, value);
    }

    void bind_null(int index) { sqlite3_bind_null(stmt_, index); }

    /// SQLITE_ROW when a row is available, SQLITE_DONE when finished.
    int step() { return sqlite3_step(stmt_); }

    [[nodiscard]] std::string text(int column) const
    {
        const auto* p = sqlite3_column_text(stmt_, column);
        if (p == nullptr) return {};
        const int n = sqlite3_column_bytes(stmt_, column);
        return std::string(reinterpret_cast<const char*>(p),
                           static_cast<std::size_t>(n));
    }

    [[nodiscard]] std::int64_t int64(int column) const
    {
        return sqlite3_column_int64(stmt_, column);
    }

    [[nodiscard]] bool is_null(int column) const
    {
        return sqlite3_column_type(stmt_, column) == SQLITE_NULL;
    }

    [[nodiscard]] sqlite3_stmt* get() const noexcept { return stmt_; }

    /// Rewind for the next row of a batch.  Clears the bindings too, so a
    /// caller must bind every parameter again -- forgetting one fails loudly
    /// instead of silently reusing the previous row's value.
    void reset()
    {
        sqlite3_reset(stmt_);
        sqlite3_clear_bindings(stmt_);
    }

private:
    sqlite3* db_ = nullptr;
    sqlite3_stmt* stmt_ = nullptr;
};

Status db_error(sqlite3* db, std::string_view what)
{
    std::string message(what);
    message += ": ";
    message += (db != nullptr) ? sqlite3_errmsg(db) : "no database handle";
    return make_error(ErrorCode::IoError, std::move(message));
}

// ---------------------------------------------------------------------------
// Identifiers and clocks
// ---------------------------------------------------------------------------

std::string hex32(std::uint32_t v)
{
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out(8, '0');
    for (int i = 7; i >= 0; --i) {
        out[static_cast<std::size_t>(i)] = kDigits[v & 0xFu];
        v >>= 4;
    }
    return out;
}

std::string hex16(std::uint16_t v)
{
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out(4, '0');
    for (int i = 3; i >= 0; --i) {
        out[static_cast<std::size_t>(i)] = kDigits[v & 0xFu];
        v >>= 4;
    }
    return out;
}

}  // namespace

std::string make_uid()
{
    // The counter is what actually guarantees uniqueness on one device; the
    // clock and the entropy only have to make cross-device collisions unlikely.
    static std::atomic<std::uint32_t> counter{0};
    const auto seq = counter.fetch_add(1, std::memory_order_relaxed);

    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    const auto ticks =
        static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());

    static std::mt19937_64 rng{std::random_device{}()};
    const std::uint64_t noise = rng();

    std::uint32_t a = static_cast<std::uint32_t>(ticks ^ (noise >> 32));
    std::uint32_t b = static_cast<std::uint32_t>((ticks >> 32) ^ noise ^ (static_cast<std::uint64_t>(seq) << 16));
    std::uint32_t c = static_cast<std::uint32_t>(seq * 0x9E3779B9u ^ (noise >> 16));
    std::uint32_t d = static_cast<std::uint32_t>((ticks + noise) & 0xFFFFFFFFu);

    // Shape it like a v4 UUID so it reads as an opaque id in logs and in the
    // database; the version/variant nibbles are cosmetic.
    a = (a & 0xFFFF0FFFu) | 0x00004000u;
    c = (c & 0x3FFFFFFFu) | 0x80000000u;
    d ^= d >> 13;  // mix once more so trailing fields are not a linear function
    d *= 0x85EBCA6Bu;
    d ^= d >> 16;

    std::string out;
    out.reserve(36);
    out += hex32(a).substr(0, 8);
    out += '-';
    out += hex16(static_cast<std::uint16_t>(a >> 16));
    out += '-';
    out += hex16(static_cast<std::uint16_t>(b >> 16));
    out += '-';
    out += hex16(static_cast<std::uint16_t>(c >> 16));
    out += '-';
    out += hex32(c);
    out += hex16(static_cast<std::uint16_t>(d >> 16));
    return out;
}

std::int64_t now_ms() noexcept
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

// ---------------------------------------------------------------------------
// Impl
// ---------------------------------------------------------------------------

/// One entry's library row, plus the values copied beside it as the sync
/// fallback.  `ref_*` is filled at the moment the entry is created and never
/// maintained afterwards -- it exists so a peer can find the same song again,
/// not so we can display from it.
struct Registered {
    std::int64_t track_id = 0;
    std::string fingerprint;
    std::string title;
    std::string artist;
    std::string album;
    std::int64_t duration_ms = 0;
};

/// Ask the library to register `path` and read back what the entry needs.
///
/// This runs *before* the caller opens its write transaction, on purpose: the
/// library has its own connection to the same database file, so registering
/// from inside a BEGIN IMMEDIATE here would block on our own lock until the busy
/// timeout expired.  Registering first also means a failed add leaves nothing
/// behind -- the library is a record of files that exist, and a registered file
/// that never made it into a playlist is harmless.
Status register_path(LibraryStore& library, const std::string& path, Registered& out)
{
    RegisterResult result;
    Status st = library.register_file(path, result);
    if (!st) return st;

    TrackInfo info;
    st = library.load_track(result.track_id, info);
    if (!st) return st;

    out.track_id = info.id;
    out.fingerprint = std::move(info.fingerprint);
    out.title = std::move(info.title);
    out.artist = std::move(info.artist);
    out.album = std::move(info.album);
    out.duration_ms = info.duration_ms;
    return Status::success();
}

struct PlaylistStore::Impl {
    sqlite3* db = nullptr;
    std::string path;
    std::string device_id;

    /// The library, on the same database file but its own connection.  Entries
    /// store `track_id` and the tags shown for them come from `tracks`, so the
    /// playlist needs to register files and read rows back.  A second connection
    /// to one file is already the arrangement between the playlist and queue
    /// stores; SQLite in WAL mode is built for it.
    std::unique_ptr<LibraryStore> library;

    ~Impl()
    {
        if (db != nullptr) sqlite3_close_v2(db);
    }

    Status exec(const char* sql)
    {
        char* err = nullptr;
        if (sqlite3_exec(db, sql, nullptr, nullptr, &err) != SQLITE_OK) {
            std::string message = (err != nullptr) ? err : "unknown error";
            sqlite3_free(err);
            return make_error(ErrorCode::IoError, std::move(message));
        }
        return Status::success();
    }

    /// The row id of a playlist, or 0 when there is no such live playlist.
    [[nodiscard]] std::int64_t playlist_row(const std::string& uid) const
    {
        Stmt st(db,
                "SELECT id FROM playlists WHERE uid = ?1 AND deleted_at IS NULL");
        if (!st.ok()) return 0;
        st.bind_text(1, uid);
        if (st.step() != SQLITE_ROW) return 0;
        return st.int64(0);
    }

    Status touch_playlist(std::int64_t playlist_id)
    {
        Stmt st(db,
                "UPDATE playlists SET updated_at = ?1, updated_by = ?2"
                " WHERE id = ?3");
        if (!st.ok()) return db_error(db, "prepare touch playlist");
        st.bind_int64(1, now_ms());
        st.bind_text(2, device_id);
        st.bind_int64(3, playlist_id);
        if (st.step() != SQLITE_DONE) return db_error(db, "touch playlist");
        return Status::success();
    }

    /// Rewrite every order key of one playlist to a dense 1024, 2048, ... series
    /// following `uids`.  Only called when a midpoint insert finds a gap of less
    /// than 2, so the cost is amortised: normal inserts and moves are one UPDATE.
    Status renumber(std::int64_t playlist_id, const std::vector<std::string>& uids)
    {
        Status st = exec("BEGIN IMMEDIATE");
        if (!st.ok()) return st;

        Stmt upd(db, "UPDATE playlist_items SET order_key = ?1 WHERE uid = ?2");
        if (!upd.ok()) {
            exec("ROLLBACK");
            return db_error(db, "prepare renumber");
        }
        for (std::size_t i = 0; i < uids.size(); ++i) {
            sqlite3_reset(upd.get());
            sqlite3_clear_bindings(upd.get());
            upd.bind_int64(1, static_cast<std::int64_t>(i + 1) * kOrderGap);
            upd.bind_text(2, uids[i]);
            if (upd.step() != SQLITE_DONE) {
                exec("ROLLBACK");
                return db_error(db, "renumber");
            }
        }

        // Keep the row id list in step with what the keys now say.
        st = touch_playlist(playlist_id);
        if (!st.ok()) {
            exec("ROLLBACK");
            return st;
        }
        return exec("COMMIT");
    }

    /// Live entries of one playlist as (uid, order_key), in play order.
    Status ordered_entries(std::int64_t playlist_id,
                           std::vector<std::pair<std::string, std::int64_t>>& out) const
    {
        Stmt st(db,
                "SELECT uid, order_key FROM playlist_items"
                " WHERE playlist_id = ?1 AND deleted_at IS NULL"
                " ORDER BY order_key, id");
        if (!st.ok()) return db_error(db, "prepare ordered entries");
        st.bind_int64(1, playlist_id);
        for (;;) {
            const int rc = st.step();
            if (rc == SQLITE_DONE) break;
            if (rc != SQLITE_ROW) return db_error(db, "read ordered entries");
            out.emplace_back(st.text(0), st.int64(1));
        }
        return Status::success();
    }

    Status ensure_device_id()
    {
        Stmt sel(db, "SELECT value FROM local_meta WHERE key = 'device_id'");
        if (!sel.ok()) return db_error(db, "prepare device id");
        if (sel.step() == SQLITE_ROW) {
            device_id = sel.text(0);
            return Status::success();
        }
        device_id = make_uid();
        Stmt ins(db, "INSERT INTO local_meta(key, value) VALUES('device_id', ?1)");
        if (!ins.ok()) return db_error(db, "prepare device id insert");
        ins.bind_text(1, device_id);
        if (ins.step() != SQLITE_DONE) return db_error(db, "insert device id");
        return Status::success();
    }
};

PlaylistStore::PlaylistStore() : impl_(std::make_unique<Impl>()) {}

PlaylistStore::~PlaylistStore() = default;

Status PlaylistStore::open(const std::string& db_path)
{
    close();
    if (db_path.empty()) {
        return make_error(ErrorCode::InvalidArgument, "empty database path");
    }

    const int rc = sqlite3_open_v2(db_path.c_str(), &impl_->db,
                                   SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    if (rc != SQLITE_OK) {
        Status st = db_error(impl_->db, "open database " + db_path);
        if (impl_->db != nullptr) {
            sqlite3_close_v2(impl_->db);
            impl_->db = nullptr;
        }
        return st;
    }
    impl_->path = db_path;

    // A busy timeout rather than retry loops: two windows of this app could in
    // principle share the database, and SQLite already knows how to wait.
    sqlite3_busy_timeout(impl_->db, 2000);

    Status st = impl_->exec(kSchema);
    if (!st.ok()) {
        close();
        return st;
    }
    st = impl_->ensure_device_id();
    if (!st.ok()) {
        close();
        return st;
    }

    // Same file, second connection: the library owns the `tracks` table that
    // this store's entries point into, and registering a file needs the
    // fingerprint and metadata machinery that lives there.
    impl_->library = std::make_unique<LibraryStore>();
    st = impl_->library->open(db_path);
    if (!st.ok()) {
        close();
        return st;
    }
    return Status::success();
}

void PlaylistStore::close()
{
    if (impl_->library) {
        impl_->library->close();
        impl_->library.reset();
    }
    if (impl_->db != nullptr) {
        sqlite3_close_v2(impl_->db);
        impl_->db = nullptr;
    }
    impl_->path.clear();
    impl_->device_id.clear();
}

bool PlaylistStore::is_open() const noexcept
{
    return impl_->db != nullptr;
}

std::string PlaylistStore::db_path() const
{
    return impl_->path;
}

// ---------------------------------------------------------------------------
// Playlists
// ---------------------------------------------------------------------------

Status PlaylistStore::list_playlists(std::vector<PlaylistInfo>& out) const
{
    out.clear();
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "list_playlists() before open()");
    }

    Stmt st(impl_->db,
            "SELECT p.uid, p.name, p.created_at, p.updated_at,"
            " (SELECT COUNT(*) FROM playlist_items i"
            "   WHERE i.playlist_id = p.id AND i.deleted_at IS NULL)"
            " FROM playlists p WHERE p.deleted_at IS NULL"
            " ORDER BY p.created_at, p.id");
    if (!st.ok()) return db_error(impl_->db, "prepare list playlists");

    for (;;) {
        const int rc = st.step();
        if (rc == SQLITE_DONE) break;
        if (rc != SQLITE_ROW) return db_error(impl_->db, "read playlists");
        PlaylistInfo info;
        info.uid = st.text(0);
        info.name = st.text(1);
        info.created_at = st.int64(2);
        info.updated_at = st.int64(3);
        info.item_count = static_cast<int>(st.int64(4));
        out.push_back(std::move(info));
    }
    return Status::success();
}

Status PlaylistStore::create_playlist(const std::string& name, std::string* uid_out)
{
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "create_playlist() before open()");
    }
    if (name.empty()) {
        return make_error(ErrorCode::InvalidArgument, "playlist name is empty");
    }

    const std::string uid = make_uid();
    const std::int64_t stamp = now_ms();
    Stmt st(impl_->db,
            "INSERT INTO playlists(uid, name, kind, created_at, updated_at,"
            " updated_by) VALUES(?1, ?2, 'manual', ?3, ?3, ?4)");
    if (!st.ok()) return db_error(impl_->db, "prepare create playlist");
    st.bind_text(1, uid);
    st.bind_text(2, name);
    st.bind_int64(3, stamp);
    st.bind_text(4, impl_->device_id);
    if (st.step() != SQLITE_DONE) return db_error(impl_->db, "create playlist");

    if (uid_out != nullptr) *uid_out = uid;
    return Status::success();
}

Status PlaylistStore::rename_playlist(const std::string& uid, const std::string& name)
{
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "rename_playlist() before open()");
    }
    if (name.empty()) {
        return make_error(ErrorCode::InvalidArgument, "playlist name is empty");
    }
    const std::int64_t row = impl_->playlist_row(uid);
    if (row == 0) {
        return make_error(ErrorCode::NotFound, "no such playlist: " + uid);
    }

    Stmt st(impl_->db,
            "UPDATE playlists SET name = ?1, updated_at = ?2, updated_by = ?3"
            " WHERE id = ?4");
    if (!st.ok()) return db_error(impl_->db, "prepare rename playlist");
    st.bind_text(1, name);
    st.bind_int64(2, now_ms());
    st.bind_text(3, impl_->device_id);
    st.bind_int64(4, row);
    if (st.step() != SQLITE_DONE) return db_error(impl_->db, "rename playlist");
    return Status::success();
}

Status PlaylistStore::delete_playlist(const std::string& uid)
{
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "delete_playlist() before open()");
    }
    const std::int64_t row = impl_->playlist_row(uid);
    if (row == 0) {
        return make_error(ErrorCode::NotFound, "no such playlist: " + uid);
    }

    // Hard delete.  A tombstone only earns its keep once sync exists: it is what
    // stops a deletion from being undone by the next merge.  Without a peer it
    // is just a row nobody reads.  The ON DELETE CASCADE takes the entries, and
    // playlist_item_sources follows the entry uid.
    Stmt st(impl_->db, "DELETE FROM playlists WHERE id = ?1");
    if (!st.ok()) return db_error(impl_->db, "prepare delete playlist");
    st.bind_int64(1, row);
    if (st.step() != SQLITE_DONE) return db_error(impl_->db, "delete playlist");
    return Status::success();
}

// ---------------------------------------------------------------------------
// Entries
// ---------------------------------------------------------------------------

Status PlaylistStore::list_items(const std::string& playlist_uid,
                                 std::vector<PlaylistItem>& out) const
{
    out.clear();
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "list_items() before open()");
    }
    const std::int64_t row = impl_->playlist_row(playlist_uid);
    if (row == 0) {
        return make_error(ErrorCode::NotFound, "no such playlist: " + playlist_uid);
    }

    // Tags come from `tracks`, never from the entry: one copy of the tags means
    // editing a tag once shows up in every list that holds the song
    // (docs/DATA_MODEL.md 2.7.1).  The entry only contributes identity, order,
    // and the file this device added it from.
    //
    // LEFT JOIN, not INNER: an entry whose track is gone from the library on
    // this device must still be listed, with `track_id` 0 and empty tags, so the
    // UI can grey it out instead of silently dropping the user's list.
    //
    // `ref_*` is the fallback for those entries, and only for them.  It is not a
    // second copy of the tags: it is the snapshot written when the entry was
    // added, kept so that a list carried over from an older build (or synced
    // from a device with a different library) still shows something readable.
    // A live track always wins, which is why the COALESCE order matters.
    Stmt st(impl_->db,
            "SELECT i.uid, i.track_id, i.order_key, COALESCE(s.path, ''),"
            " COALESCE(t.title, i.ref_title, ''),"
            " COALESCE(ar.name, i.ref_artist, ''),"
            " COALESCE(al.title, i.ref_album, ''),"
            " COALESCE(t.duration_ms, i.ref_duration_ms, 0)"
            " FROM playlist_items i"
            " LEFT JOIN playlist_item_sources s ON s.item_uid = i.uid"
            " LEFT JOIN tracks t ON t.id = i.track_id"
            " LEFT JOIN artists ar ON ar.id = t.primary_artist_id"
            " LEFT JOIN albums al ON al.id = t.album_id"
            " WHERE i.playlist_id = ?1 AND i.deleted_at IS NULL"
            " ORDER BY i.order_key, i.id");
    if (!st.ok()) return db_error(impl_->db, "prepare list items");
    st.bind_int64(1, row);

    for (;;) {
        const int rc = st.step();
        if (rc == SQLITE_DONE) break;
        if (rc != SQLITE_ROW) return db_error(impl_->db, "read items");
        PlaylistItem item;
        item.uid = st.text(0);
        item.track_id = st.is_null(1) ? 0 : st.int64(1);
        item.order_key = st.int64(2);
        item.path = st.text(3);
        item.title = st.text(4);
        item.artist = st.text(5);
        item.album = st.text(6);
        item.duration_ms = st.int64(7);
        out.push_back(std::move(item));
    }
    return Status::success();
}

Status PlaylistStore::add_item(const std::string& playlist_uid,
                               const PlaylistItem& item, std::string* uid_out)
{
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "add_item() before open()");
    }
    const std::int64_t row = impl_->playlist_row(playlist_uid);
    if (row == 0) {
        return make_error(ErrorCode::NotFound, "no such playlist: " + playlist_uid);
    }

    if (item.path.empty()) {
        return make_error(ErrorCode::InvalidArgument,
                          "entry has no path: there is nothing to add");
    }

    // Register before the transaction -- see register_path() for why.  A file
    // the library cannot read fails the call instead of creating an entry that
    // can never play.
    Registered reg;
    {
        Status reg_status = register_path(*impl_->library, item.path, reg);
        if (!reg_status) return reg_status;
    }

    // Append: one past the current maximum.  Using MAX rather than COUNT keeps
    // it correct after entries were removed from the middle.
    std::int64_t next_key = kOrderGap;
    {
        Stmt mx(impl_->db,
                "SELECT COALESCE(MAX(order_key), 0) FROM playlist_items"
                " WHERE playlist_id = ?1 AND deleted_at IS NULL");
        if (!mx.ok()) return db_error(impl_->db, "prepare max order key");
        mx.bind_int64(1, row);
        if (mx.step() == SQLITE_ROW) next_key = mx.int64(0) + kOrderGap;
    }

    const std::string uid = make_uid();
    const std::int64_t stamp = now_ms();

    Status st = impl_->exec("BEGIN IMMEDIATE");
    if (!st.ok()) return st;

    Stmt ins(impl_->db,
             "INSERT INTO playlist_items(uid, playlist_id, order_key, track_id,"
             " ref_fingerprint, ref_title, ref_artist, ref_album, ref_duration_ms,"
             " added_at, updated_at, updated_by)"
             " VALUES(?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?10, ?11)");
    if (!ins.ok()) {
        impl_->exec("ROLLBACK");
        return db_error(impl_->db, "prepare add item");
    }
    ins.bind_text(1, uid);
    ins.bind_int64(2, row);
    ins.bind_int64(3, next_key);
    ins.bind_int64(4, reg.track_id);
    ins.bind_text(5, reg.fingerprint);
    if (reg.title.empty()) ins.bind_null(6); else ins.bind_text(6, reg.title);
    if (reg.artist.empty()) ins.bind_null(7); else ins.bind_text(7, reg.artist);
    if (reg.album.empty()) ins.bind_null(8); else ins.bind_text(8, reg.album);
    if (reg.duration_ms > 0) ins.bind_int64(9, reg.duration_ms); else ins.bind_null(9);
    ins.bind_int64(10, stamp);
    ins.bind_text(11, impl_->device_id);
    if (ins.step() != SQLITE_DONE) {
        impl_->exec("ROLLBACK");
        return db_error(impl_->db, "add item");
    }

    {
        Stmt src(impl_->db,
                 "INSERT INTO playlist_item_sources(item_uid, path)"
                 " VALUES(?1, ?2)");
        if (!src.ok()) {
            impl_->exec("ROLLBACK");
            return db_error(impl_->db, "prepare add item path");
        }
        src.bind_text(1, uid);
        src.bind_text(2, item.path);
        if (src.step() != SQLITE_DONE) {
            impl_->exec("ROLLBACK");
            return db_error(impl_->db, "add item path");
        }
    }

    st = impl_->touch_playlist(row);
    if (!st.ok()) {
        impl_->exec("ROLLBACK");
        return st;
    }
    st = impl_->exec("COMMIT");
    if (!st.ok()) return st;

    if (uid_out != nullptr) *uid_out = uid;
    return Status::success();
}

Status PlaylistStore::add_items(const std::string& playlist_uid,
                               const std::vector<PlaylistItem>& items,
                               AddItemsResult& out)
{
    out = AddItemsResult{};
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "add_items() before open()");
    }
    const std::int64_t row = impl_->playlist_row(playlist_uid);
    if (row == 0) {
        return make_error(ErrorCode::NotFound, "no such playlist: " + playlist_uid);
    }
    if (items.empty()) return Status::success();

    // Everything already in this playlist, so a batch of a hundred files costs
    // one SELECT instead of one per candidate.
    std::unordered_set<std::string> seen;
    {
        Stmt st(impl_->db,
                "SELECT COALESCE(s.path, '') FROM playlist_items i"
                " LEFT JOIN playlist_item_sources s ON s.item_uid = i.uid"
                " WHERE i.playlist_id = ?1 AND i.deleted_at IS NULL");
        if (!st.ok()) return db_error(impl_->db, "prepare list paths");
        st.bind_int64(1, row);
        for (;;) {
            const int rc = st.step();
            if (rc == SQLITE_DONE) break;
            if (rc != SQLITE_ROW) return db_error(impl_->db, "read paths");
            const std::string path = st.text(0);
            if (!path.empty()) seen.insert(path);
        }
    }

    // Append from the current maximum, same reasoning as add_item().
    std::int64_t next_key = kOrderGap;
    {
        Stmt mx(impl_->db,
                "SELECT COALESCE(MAX(order_key), 0) FROM playlist_items"
                " WHERE playlist_id = ?1 AND deleted_at IS NULL");
        if (!mx.ok()) return db_error(impl_->db, "prepare max order key");
        mx.bind_int64(1, row);
        if (mx.step() == SQLITE_ROW) next_key = mx.int64(0) + kOrderGap;
    }

    // Register everything that survived the cheap filters first, before opening
    // the write transaction -- register_path() explains why it cannot run inside
    // it.  A file the library rejects is counted and skipped rather than
    // failing the batch: one unreadable file in a folder should not lose the
    // other ninety-nine.
    std::vector<std::pair<std::string, Registered>> ready;
    ready.reserve(items.size());
    for (const PlaylistItem& item : items) {
        if (item.path.empty()) {
            ++out.no_path;
            continue;
        }
        if (!seen.insert(item.path).second) {
            ++out.duplicate;
            continue;
        }

        Registered reg;
        Status reg_status = register_path(*impl_->library, item.path, reg);
        if (!reg_status) {
            ++out.unregistered;
            continue;
        }
        ready.emplace_back(item.path, std::move(reg));
    }

    if (ready.empty()) return Status::success();

    Status st = impl_->exec("BEGIN IMMEDIATE");
    if (!st.ok()) return st;

    Stmt ins(impl_->db,
             "INSERT INTO playlist_items(uid, playlist_id, order_key, track_id,"
             " ref_fingerprint, ref_title, ref_artist, ref_album, ref_duration_ms,"
             " added_at, updated_at, updated_by)"
             " VALUES(?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10, ?10, ?11)");
    if (!ins.ok()) {
        impl_->exec("ROLLBACK");
        return db_error(impl_->db, "prepare add items");
    }

    Stmt src(impl_->db,
             "INSERT INTO playlist_item_sources(item_uid, path) VALUES(?1, ?2)");
    if (!src.ok()) {
        impl_->exec("ROLLBACK");
        return db_error(impl_->db, "prepare add items path");
    }

    const std::int64_t stamp = now_ms();
    for (const auto& entry : ready) {
        const Registered& reg = entry.second;
        const std::string uid = make_uid();
        ins.reset();
        ins.bind_text(1, uid);
        ins.bind_int64(2, row);
        ins.bind_int64(3, next_key);
        ins.bind_int64(4, reg.track_id);
        ins.bind_text(5, reg.fingerprint);
        if (reg.title.empty()) ins.bind_null(6); else ins.bind_text(6, reg.title);
        if (reg.artist.empty()) ins.bind_null(7); else ins.bind_text(7, reg.artist);
        if (reg.album.empty()) ins.bind_null(8); else ins.bind_text(8, reg.album);
        if (reg.duration_ms > 0) ins.bind_int64(9, reg.duration_ms);
        else ins.bind_null(9);
        ins.bind_int64(10, stamp);
        ins.bind_text(11, impl_->device_id);
        if (ins.step() != SQLITE_DONE) {
            impl_->exec("ROLLBACK");
            return db_error(impl_->db, "add items");
        }

        src.reset();
        src.bind_text(1, uid);
        src.bind_text(2, entry.first);
        if (src.step() != SQLITE_DONE) {
            impl_->exec("ROLLBACK");
            return db_error(impl_->db, "add items path");
        }

        next_key += kOrderGap;
        ++out.added;
    }

    if (out.added > 0) {
        st = impl_->touch_playlist(row);
        if (!st.ok()) {
            impl_->exec("ROLLBACK");
            return st;
        }
    }

    return impl_->exec("COMMIT");
}

Status PlaylistStore::remove_item(const std::string& item_uid)
{
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "remove_item() before open()");
    }

    std::int64_t playlist_id = 0;
    {
        Stmt sel(impl_->db,
                 "SELECT playlist_id FROM playlist_items WHERE uid = ?1");
        if (!sel.ok()) return db_error(impl_->db, "prepare find item");
        sel.bind_text(1, item_uid);
        if (sel.step() != SQLITE_ROW) {
            return make_error(ErrorCode::NotFound, "no such item: " + item_uid);
        }
        playlist_id = sel.int64(0);
    }

    // Same reasoning as delete_playlist(): a tombstone is for sync.  Deleting the
    // row also drops the local path through the side table's cascade.
    Stmt st(impl_->db, "DELETE FROM playlist_items WHERE uid = ?1");
    if (!st.ok()) return db_error(impl_->db, "prepare remove item");
    st.bind_text(1, item_uid);
    if (st.step() != SQLITE_DONE) return db_error(impl_->db, "remove item");

    return impl_->touch_playlist(playlist_id);
}

Status PlaylistStore::move_item(const std::string& playlist_uid,
                                const std::string& item_uid, int new_index)
{
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "move_item() before open()");
    }
    const std::int64_t row = impl_->playlist_row(playlist_uid);
    if (row == 0) {
        return make_error(ErrorCode::NotFound, "no such playlist: " + playlist_uid);
    }

    std::vector<std::pair<std::string, std::int64_t>> entries;
    Status st = impl_->ordered_entries(row, entries);
    if (!st.ok()) return st;

    std::size_t from = entries.size();
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].first == item_uid) {
            from = i;
            break;
        }
    }
    if (from == entries.size()) {
        return make_error(ErrorCode::NotFound, "no such item: " + item_uid);
    }

    // Remaining keys with the moved entry taken out -- these are the neighbours
    // the new key has to sit between.
    std::vector<std::int64_t> rest_keys;
    rest_keys.reserve(entries.size() - 1);
    std::vector<std::string> rest_uids;
    rest_uids.reserve(entries.size() - 1);
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (i == from) continue;
        rest_keys.push_back(entries[i].second);
        rest_uids.push_back(entries[i].first);
    }

    const int last = static_cast<int>(rest_keys.size());  // insertion index upper bound
    int target = new_index;
    if (target < 0) target = 0;
    if (target > last) target = last;
    if (target == last && static_cast<int>(from) == last) {
        // Already the last entry and asked to stay there.
        return Status::success();
    }
    if (target == static_cast<int>(from)) {
        return Status::success();
    }

    bool need_renumber = false;
    std::int64_t new_key = 0;
    if (rest_keys.empty()) {
        new_key = kOrderGap;
    } else if (target == 0) {
        new_key = rest_keys.front() - kOrderGap;
        if (new_key < 1) need_renumber = true;
    } else if (target == last) {
        new_key = rest_keys.back() + kOrderGap;
    } else {
        const std::int64_t lo = rest_keys[static_cast<std::size_t>(target) - 1];
        const std::int64_t hi = rest_keys[static_cast<std::size_t>(target)];
        if (hi - lo < 2) {
            need_renumber = true;
        } else {
            new_key = lo + (hi - lo) / 2;
        }
    }

    if (need_renumber) {
        std::vector<std::string> final_order;
        final_order.reserve(entries.size());
        for (int i = 0; i < last; ++i) {
            if (i == target) final_order.push_back(item_uid);
            final_order.push_back(rest_uids[static_cast<std::size_t>(i)]);
        }
        if (target == last) final_order.push_back(item_uid);
        return impl_->renumber(row, final_order);
    }

    // The normal path: one UPDATE.  This is the whole point of sparse keys.
    Stmt upd(impl_->db,
             "UPDATE playlist_items SET order_key = ?1, updated_at = ?2,"
             " updated_by = ?3 WHERE uid = ?4");
    if (!upd.ok()) return db_error(impl_->db, "prepare move item");
    upd.bind_int64(1, new_key);
    upd.bind_int64(2, now_ms());
    upd.bind_text(3, impl_->device_id);
    upd.bind_text(4, item_uid);
    if (upd.step() != SQLITE_DONE) return db_error(impl_->db, "move item");

    return impl_->touch_playlist(row);
}

Status PlaylistStore::set_item_path(const std::string& item_uid, const std::string& path)
{
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "set_item_path() before open()");
    }
    {
        Stmt sel(impl_->db, "SELECT 1 FROM playlist_items WHERE uid = ?1");
        if (!sel.ok()) return db_error(impl_->db, "prepare find item");
        sel.bind_text(1, item_uid);
        if (sel.step() != SQLITE_ROW) {
            return make_error(ErrorCode::NotFound, "no such item: " + item_uid);
        }
    }

    if (path.empty()) {
        Stmt del(impl_->db, "DELETE FROM playlist_item_sources WHERE item_uid = ?1");
        if (!del.ok()) return db_error(impl_->db, "prepare clear item path");
        del.bind_text(1, item_uid);
        if (del.step() != SQLITE_DONE) return db_error(impl_->db, "clear item path");
        return Status::success();
    }

    Stmt st(impl_->db,
            "INSERT INTO playlist_item_sources(item_uid, path) VALUES(?1, ?2)"
            " ON CONFLICT(item_uid) DO UPDATE SET path = excluded.path");
    if (!st.ok()) return db_error(impl_->db, "prepare set item path");
    st.bind_text(1, item_uid);
    st.bind_text(2, path);
    if (st.step() != SQLITE_DONE) return db_error(impl_->db, "set item path");
    return Status::success();
}

}  // namespace mp3

#else  // !MP3_HAVE_SQLITE3

// Without SQLite the library still builds; every call reports NotSupported so
// the UI can hide the playlist panel instead of pretending it works.
#include <string>
#include <vector>

namespace mp3 {

std::string make_uid() { return {}; }
std::int64_t now_ms() noexcept { return 0; }

struct PlaylistStore::Impl {};

PlaylistStore::PlaylistStore() = default;
PlaylistStore::~PlaylistStore() = default;

Status PlaylistStore::open(const std::string&)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}
void PlaylistStore::close() {}
bool PlaylistStore::is_open() const noexcept { return false; }
std::string PlaylistStore::db_path() const { return {}; }

Status PlaylistStore::list_playlists(std::vector<PlaylistInfo>& out) const
{
    out.clear();
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}
Status PlaylistStore::create_playlist(const std::string&, std::string*)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}
Status PlaylistStore::rename_playlist(const std::string&, const std::string&)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}
Status PlaylistStore::delete_playlist(const std::string&)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}
Status PlaylistStore::list_items(const std::string&, std::vector<PlaylistItem>& out) const
{
    out.clear();
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}
Status PlaylistStore::add_item(const std::string&, const PlaylistItem&, std::string*)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}
Status PlaylistStore::add_items(const std::string&, const std::vector<PlaylistItem>&,
                                AddItemsResult& out)
{
    out = AddItemsResult{};
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}
Status PlaylistStore::remove_item(const std::string&)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}
Status PlaylistStore::move_item(const std::string&, const std::string&, int)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}
Status PlaylistStore::set_item_path(const std::string&, const std::string&)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

}  // namespace mp3

#endif  // MP3_HAVE_SQLITE3
