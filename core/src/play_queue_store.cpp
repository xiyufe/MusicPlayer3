// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// PlayQueueStore implementation.  See play_queue_store.h for the design notes.
//
// Plain SQLite C API, same as the playlist store: a handful of statements over
// two tables does not justify a wrapper, an ORM, or a dependency.

#include "mp3/play_queue_store.h"

#if defined(MP3_HAVE_SQLITE3) && MP3_HAVE_SQLITE3

#include <sqlite3.h>

#include <chrono>
#include <cstddef>
#include <memory>
#include <string_view>
#include <utility>

#include "library_schema.h"
#include "mp3/library.h"
#include "sqlite_util.h"

namespace mp3 {
namespace {

using detail::Stmt;

/// The queue half of docs/DATA_MODEL.md 2.9.
///
/// One deliberate column that the data model does not have: `play_queue.uid`.
/// The model gives the table a rowid, which is enough when rows are inserted and
/// updated in place; this store rewrites the whole queue on every save, so row
/// ids are not stable across a save and cannot be what the side table joins to.
/// The uid is the entry's identity, and it survives the rewrite.
///
/// `track_id` is nullable, like `playlist_items.track_id`.  It points at the
/// library row the entry stands for; NULL means the library does not have that
/// song any more, and the entry stays so the user can see it and decide.
constexpr const char* kSchema = R"SQL(
CREATE TABLE IF NOT EXISTS play_queue (
    id       INTEGER PRIMARY KEY,
    uid      TEXT    NOT NULL UNIQUE,
    position INTEGER NOT NULL,
    track_id INTEGER REFERENCES tracks(id) ON DELETE SET NULL,
    origin   TEXT    NOT NULL,
    added_at INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS play_queue_sources (
    entry_uid TEXT PRIMARY KEY REFERENCES play_queue(uid) ON DELETE CASCADE,
    path      TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS play_queue_meta (
    key   TEXT PRIMARY KEY,
    value TEXT NOT NULL
);

-- load() reads the whole queue ORDER BY position.  Without this index SQLite
-- sorts in a temporary file, and a temporary file is a resource the queue has no
-- business needing: a 20000 entry queue failed to load at all when the temp
-- directory was unusable, which is a failure mode with no relationship to what
-- the user asked for.  With the index the rows arrive in order and no sorter runs.
CREATE INDEX IF NOT EXISTS idx_play_queue_position ON play_queue(position);
)SQL";

/// True when `table` already has a column called `column`.
bool has_column(sqlite3* db, const char* table, const char* column)
{
    const std::string sql = std::string("PRAGMA table_info(") + table + ")";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return false;

    bool found = false;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const auto* name = sqlite3_column_text(stmt, 1);
        if (name != nullptr && std::string_view(reinterpret_cast<const char*>(name)) == column) {
            found = true;
            break;
        }
    }
    sqlite3_finalize(stmt);
    return found;
}

/// True when `table` declares at least one foreign key.
bool has_foreign_keys(sqlite3* db, const char* table)
{
    const std::string sql = std::string("PRAGMA foreign_key_list(") + table + ")";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return false;

    const bool found = sqlite3_step(stmt) == SQLITE_ROW;
    sqlite3_finalize(stmt);
    return found;
}

/// Milliseconds since the Unix epoch.  Duplicated from playlist.cpp on purpose:
/// it is three lines, and a shared header for it would put a clock in the public
/// API of a queue store for no benefit.
std::int64_t now_ms() noexcept
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

}  // namespace

struct PlayQueueStore::Impl {
    sqlite3* db = nullptr;
    std::string path;

    /// A second connection to the same database file.  The queue resolves its
    /// entries through the library (tags) and registers them by path, and the
    /// library store owns that code; opening it here rather than asking the
    /// caller for one keeps the dependency one-directional.
    std::unique_ptr<LibraryStore> library;

    ~Impl()
    {
        if (library != nullptr) library->close();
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

    /// Bring a database written by an older build up to the current shape.
    ///
    /// Two things changed when the queue started going through the library:
    /// `play_queue_sources` lost the four tag columns, and `play_queue.track_id`
    /// gained its foreign key.  `CREATE TABLE IF NOT EXISTS` does neither, so the
    /// tables are rebuilt when either is missing.  Old rows keep their path; the
    /// tag copies are dropped, and the tags come back from the library when the
    /// queue is next loaded.
    Status migrate()
    {
        const bool sources_have_tags = has_column(db, "play_queue_sources", "title");
        const bool queue_has_fk = has_foreign_keys(db, "play_queue");
        if (!sources_have_tags && queue_has_fk) return Status::success();

        // Foreign keys are off for the rebuild: the side table references
        // play_queue(uid), and dropping a parent table under enforcement would
        // either fail or cascade the rows away.  The pragma cannot be changed
        // inside a transaction, so it is set around it.
        Status st = exec("PRAGMA foreign_keys = OFF");
        if (!st.ok()) return st;
        st = exec("BEGIN IMMEDIATE");
        if (!st.ok()) {
            exec("PRAGMA foreign_keys = ON");
            return st;
        }

        auto rollback = [this, &st](Status failure) {
            exec("ROLLBACK");
            exec("PRAGMA foreign_keys = ON");
            return failure;
        };

        if (!queue_has_fk) {
            st = exec("CREATE TABLE play_queue_new ("
                      " id INTEGER PRIMARY KEY,"
                      " uid TEXT NOT NULL UNIQUE,"
                      " position INTEGER NOT NULL,"
                      " track_id INTEGER REFERENCES tracks(id) ON DELETE SET NULL,"
                      " origin TEXT NOT NULL,"
                      " added_at INTEGER NOT NULL)");
            if (!st.ok()) return rollback(st);
            st = exec("INSERT INTO play_queue_new (id, uid, position, track_id, origin, added_at)"
                      " SELECT id, uid, position, track_id, origin, added_at FROM play_queue");
            if (!st.ok()) return rollback(st);
            st = exec("DROP TABLE play_queue");
            if (!st.ok()) return rollback(st);
            st = exec("ALTER TABLE play_queue_new RENAME TO play_queue");
            if (!st.ok()) return rollback(st);
        }

        if (sources_have_tags) {
            st = exec("CREATE TABLE play_queue_sources_new ("
                      " entry_uid TEXT PRIMARY KEY REFERENCES play_queue(uid) ON DELETE CASCADE,"
                      " path TEXT NOT NULL)");
            if (!st.ok()) return rollback(st);
            st = exec("INSERT INTO play_queue_sources_new (entry_uid, path)"
                      " SELECT entry_uid, path FROM play_queue_sources");
            if (!st.ok()) return rollback(st);
            st = exec("DROP TABLE play_queue_sources");
            if (!st.ok()) return rollback(st);
            st = exec("ALTER TABLE play_queue_sources_new RENAME TO play_queue_sources");
            if (!st.ok()) return rollback(st);
        }

        st = exec("COMMIT");
        exec("PRAGMA foreign_keys = ON");
        return st;
    }
};

PlayQueueStore::PlayQueueStore() : impl_(std::make_unique<Impl>()) {}
PlayQueueStore::~PlayQueueStore() = default;

Status PlayQueueStore::open(const std::string& db_path)
{
    close();

    if (db_path.empty()) {
        return make_error(ErrorCode::InvalidArgument, "queue database path is empty");
    }

    sqlite3* db = nullptr;
    const int rc = sqlite3_open_v2(db_path.c_str(), &db,
                                   SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    if (rc != SQLITE_OK) {
        const std::string message =
            std::string("open queue database: ") + (db != nullptr ? sqlite3_errmsg(db) : "out of memory");
        if (db != nullptr) sqlite3_close_v2(db);
        return make_error(ErrorCode::IoError, message);
    }

    // Same as the playlist store: a second writer should wait for the first
    // rather than fail in the user's face.  Two seconds is the patience of a
    // click.
    sqlite3_busy_timeout(db, 2000);
    impl_->db = db;
    impl_->path = db_path;

    // The library tables have to exist before the queue's foreign key can refer
    // to them.  Both schemas are idempotent, so whichever store opens first
    // leaves a complete database behind.
    Status st = impl_->exec(detail::kLibrarySchema);
    if (st.ok()) st = impl_->exec(kSchema);
    if (st.ok()) st = impl_->migrate();
    if (!st.ok()) {
        close();
        return st;
    }

    impl_->library = std::make_unique<LibraryStore>();
    st = impl_->library->open(db_path);
    if (!st.ok()) {
        close();
        return st;
    }
    return Status::success();
}

void PlayQueueStore::close()
{
    if (impl_ == nullptr) return;
    if (impl_->library != nullptr) {
        impl_->library->close();
        impl_->library.reset();
    }
    if (impl_->db != nullptr) {
        sqlite3_close_v2(impl_->db);
        impl_->db = nullptr;
    }
    impl_->path.clear();
}

bool PlayQueueStore::is_open() const noexcept
{
    return impl_ != nullptr && impl_->db != nullptr;
}

std::string PlayQueueStore::db_path() const { return impl_->path; }

Status PlayQueueStore::load(std::vector<QueueEntry>& out,
                            std::string* current_uid_out)
{
    out.clear();
    if (current_uid_out != nullptr) current_uid_out->clear();
    if (!is_open()) {
        return make_error(ErrorCode::InvalidState, "queue database is not open");
    }

    // Inner join: an entry without a path has no file to play, and inventing an
    // empty path for it would put an unplayable row in the queue that looks like
    // a real one.
    Stmt st(impl_->db,
            "SELECT q.uid, q.origin, q.track_id, s.path"
            " FROM play_queue q"
            " JOIN play_queue_sources s ON s.entry_uid = q.uid"
            " ORDER BY q.position");
    if (!st.ok()) return detail::db_error(impl_->db, "prepare load queue");

    int rc = SQLITE_ROW;
    while ((rc = st.step()) == SQLITE_ROW) {
        QueueEntry entry;
        entry.uid = st.text(0);
        // An origin we do not understand is a row written by a newer version;
        // treat it as a normal user entry rather than refusing to load the queue.
        QueueOrigin origin = QueueOrigin::User;
        (void)parse_origin(st.text(1), origin);
        entry.origin = origin;
        entry.track_id = st.is_null(2) ? 0 : st.int64(2);
        entry.path = st.text(3);
        out.push_back(std::move(entry));
    }
    if (rc != SQLITE_DONE) return detail::db_error(impl_->db, "load queue");

    // Tags come from the library, never from the queue (docs/DATA_MODEL.md
    // 2.7.1).  An entry saved before the library existed has no track_id: that is
    // what the registration below is for.
    for (QueueEntry& entry : out) {
        if (entry.track_id == 0) {
            // Registering writes to the library, which is a second connection to
            // this same file -- doing it while a statement of ours is still
            // stepping is what WAL is for, and it is why this loop runs after the
            // result set is exhausted rather than inside it.
            RegisterResult registered;
            if (impl_->library->register_file(entry.path, registered).ok() &&
                registered.track_id != 0) {
                entry.track_id = registered.track_id;
                // Write the id back so the next load takes the fast path.  A
                // failure here is not worth failing the load for: the entry is
                // still correct in memory, it just costs another registration
                // next time.
                Stmt update(impl_->db, "UPDATE play_queue SET track_id = ?1 WHERE uid = ?2");
                if (update.ok()) {
                    update.bind_int64(1, entry.track_id);
                    update.bind_text(2, entry.uid);
                    (void)update.step();
                }
            }
        }
        if (entry.track_id != 0) {
            TrackInfo info;
            if (impl_->library->load_track(entry.track_id, info).ok()) {
                entry.title = std::move(info.title);
                entry.artist = std::move(info.artist);
                entry.album = std::move(info.album);
                entry.duration_ms = info.duration_ms;
                entry.fingerprint = std::move(info.fingerprint);
                entry.work_key = std::move(info.work_key);
            }
        }
    }

    if (current_uid_out != nullptr) {
        Stmt meta(impl_->db, "SELECT value FROM play_queue_meta WHERE key = 'current_uid'");
        if (!meta.ok()) return detail::db_error(impl_->db, "prepare load queue cursor");
        if (meta.step() == SQLITE_ROW) *current_uid_out = meta.text(0);
    }

    return Status::success();
}

Status PlayQueueStore::describe(QueueEntry& entry)
{
    if (!is_open()) {
        return make_error(ErrorCode::InvalidState, "queue database is not open");
    }
    if (entry.path.empty()) {
        return make_error(ErrorCode::InvalidArgument, "entry has no path to describe");
    }

    RegisterResult registered;
    const Status status = impl_->library->register_file(entry.path, registered);
    if (!status.ok() || registered.track_id == 0) {
        // Not an error: a queue entry for a file that has gone missing is still a
        // real queue entry, and the interface greys it out.  Clear the fields so
        // nothing stale survives from whatever the caller had filled in.
        entry.track_id = 0;
        entry.title.clear();
        entry.artist.clear();
        entry.album.clear();
        entry.duration_ms = 0;
        entry.fingerprint.clear();
        entry.work_key.clear();
        return Status::success();
    }

    entry.track_id = registered.track_id;
    TrackInfo info;
    if (!impl_->library->load_track(entry.track_id, info).ok()) {
        return make_error(ErrorCode::Internal, "registered a track the library cannot load");
    }
    entry.title = std::move(info.title);
    entry.artist = std::move(info.artist);
    entry.album = std::move(info.album);
    entry.duration_ms = info.duration_ms;
    entry.fingerprint = std::move(info.fingerprint);
    entry.work_key = std::move(info.work_key);
    return Status::success();
}

Status PlayQueueStore::save(const std::vector<QueueEntry>& entries,
                            const std::string& current_uid)
{
    if (!is_open()) {
        return make_error(ErrorCode::InvalidState, "queue database is not open");
    }

    Status st = impl_->exec("BEGIN IMMEDIATE");
    if (!st.ok()) return st;

    // Wholesale replacement.  Nothing else references these rows, and the queue
    // is device local, so there is no merge that incremental edits would serve.
    st = impl_->exec("DELETE FROM play_queue_sources");
    if (st.ok()) st = impl_->exec("DELETE FROM play_queue");
    if (!st.ok()) {
        impl_->exec("ROLLBACK");
        return st;
    }

    Stmt row(impl_->db,
             "INSERT INTO play_queue (uid, position, track_id, origin, added_at)"
             " VALUES (?1, ?2, ?3, ?4, ?5)");
    Stmt source(impl_->db,
                "INSERT INTO play_queue_sources (entry_uid, path) VALUES (?1, ?2)");
    if (!row.ok() || !source.ok()) {
        impl_->exec("ROLLBACK");
        return detail::db_error(impl_->db, "prepare save queue");
    }

    const std::int64_t added_at = now_ms();
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const QueueEntry& entry = entries[i];

        row.reset();
        row.bind_text(1, entry.uid);
        row.bind_int64(2, static_cast<std::int64_t>(i));
        // track_id 0 means "the library does not have this song"; it is stored as
        // NULL, which is the same thing the column means.
        if (entry.track_id != 0) {
            row.bind_int64(3, entry.track_id);
        } else {
            row.bind_null(3);
        }
        row.bind_text(4, origin_name(entry.origin));
        row.bind_int64(5, added_at);
        if (row.step() != SQLITE_DONE) {
            impl_->exec("ROLLBACK");
            return detail::db_error(impl_->db, "save queue entry");
        }

        source.reset();
        source.bind_text(1, entry.uid);
        source.bind_text(2, entry.path);
        if (source.step() != SQLITE_DONE) {
            impl_->exec("ROLLBACK");
            return detail::db_error(impl_->db, "save queue source");
        }
    }

    Stmt meta(impl_->db,
              "INSERT INTO play_queue_meta (key, value) VALUES ('current_uid', ?1)"
              " ON CONFLICT(key) DO UPDATE SET value = excluded.value");
    if (!meta.ok()) {
        impl_->exec("ROLLBACK");
        return detail::db_error(impl_->db, "prepare save queue cursor");
    }
    meta.bind_text(1, current_uid);
    if (meta.step() != SQLITE_DONE) {
        impl_->exec("ROLLBACK");
        return detail::db_error(impl_->db, "save queue cursor");
    }

    return impl_->exec("COMMIT");
}

}  // namespace mp3

#else  // !MP3_HAVE_SQLITE3

// Without SQLite the queue simply does not persist.  The alternative -- failing
// to build -- would make the whole player depend on a storage backend it only
// needs for one feature.
namespace mp3 {

struct PlayQueueStore::Impl {};

PlayQueueStore::PlayQueueStore() : impl_(std::make_unique<Impl>()) {}
PlayQueueStore::~PlayQueueStore() = default;

Status PlayQueueStore::open(const std::string&)
{
    return make_error(ErrorCode::NotSupported, "this build has no SQLite support");
}

void PlayQueueStore::close() {}
bool PlayQueueStore::is_open() const noexcept { return false; }
std::string PlayQueueStore::db_path() const { return {}; }

Status PlayQueueStore::load(std::vector<QueueEntry>& out, std::string* current_uid_out)
{
    out.clear();
    if (current_uid_out != nullptr) current_uid_out->clear();
    return make_error(ErrorCode::NotSupported, "this build has no SQLite support");
}

Status PlayQueueStore::save(const std::vector<QueueEntry>&, const std::string&)
{
    return make_error(ErrorCode::NotSupported, "this build has no SQLite support");
}

Status PlayQueueStore::describe(QueueEntry& entry)
{
    entry.track_id = 0;
    entry.title.clear();
    entry.artist.clear();
    entry.album.clear();
    entry.duration_ms = 0;
    return make_error(ErrorCode::NotSupported, "this build has no SQLite support");
}

}  // namespace mp3

#endif  // MP3_HAVE_SQLITE3
