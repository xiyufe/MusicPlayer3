// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// LibraryScanner implementation.  See the header for the pass structure.

#include "mp3/library_scanner.h"

#include <algorithm>
#include <chrono>
#include <utility>

#include "mp3/decoder.h"
#include "mp3/library.h"
#include "mp3/library_folders.h"

#if defined(MP3_HAVE_SQLITE3) && MP3_HAVE_SQLITE3

#include <sqlite3.h>

#include "fs_util.h"
#include "library_schema.h"
#include "sqlite_util.h"

namespace mp3 {
namespace {

/// One file found on disk during enumeration.  Only what the reconcile pass
/// needs: a path and the (size, mtime) pair that identifies it across renames.
/// The public ScannedFile is the same shape; this alias keeps the pass code
/// readable.
using FoundFile = ScannedFile;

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

/// Progress is throttled by both count and time: a 100k-file scan must not
/// emit 100k callbacks, but a scan that stalls on one huge file should still
/// update the bar.
class ProgressThrottle {
public:
    explicit ProgressThrottle(const ScanProgressFn& fn) : fn_(fn) {}

    void force(const ScanProgress& progress)
    {
        last_emit_ = std::chrono::steady_clock::now();
        if (fn_) fn_(progress);
    }

    void maybe(const ScanProgress& progress)
    {
        if (!fn_) return;
        ++since_emit_;
        const auto now = std::chrono::steady_clock::now();
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(now - last_emit_).count();
        if (since_emit_ < 64 && elapsed < 100) return;
        last_emit_ = now;
        since_emit_ = 0;
        fn_(progress);
    }

private:
    const ScanProgressFn& fn_;
    std::chrono::steady_clock::time_point last_emit_ = std::chrono::steady_clock::now();
    int since_emit_ = 0;
};

}  // namespace

struct LibraryScanner::Impl {
    sqlite3* db = nullptr;
    std::string path;

    ~Impl()
    {
        if (db != nullptr) sqlite3_close_v2(db);
    }
};

LibraryScanner::LibraryScanner() : impl_(std::make_unique<Impl>()) {}

LibraryScanner::~LibraryScanner() = default;

Status LibraryScanner::open(const std::string& db_path)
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

    const Status schema = exec_sql(db, detail::kLibrarySchema);
    if (!schema) {
        close();
        return schema;
    }
    return Status::success();
}

void LibraryScanner::close()
{
    if (impl_->db != nullptr) {
        sqlite3_close_v2(impl_->db);
        impl_->db = nullptr;
    }
    impl_->path.clear();
}

bool LibraryScanner::is_open() const noexcept { return impl_->db != nullptr; }

std::string LibraryScanner::db_path() const { return impl_->path; }

Status LibraryScanner::enumerate(const std::atomic<bool>* cancel, const ScanProgressFn& progress,
                                 std::vector<ScannedFile>& out_files, ScanResult& result)
{
    out_files.clear();
    result = ScanResult{};
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "library is not open");
    }

    ProgressThrottle throttle(progress);
    ScanProgress snapshot;

    auto cancelled = [cancel]() {
        return cancel != nullptr && cancel->load(std::memory_order_relaxed);
    };

    // -----------------------------------------------------------------------
    // Pass 0: which folders are checked?
    // -----------------------------------------------------------------------
    std::vector<LibraryFolder> explicit_nodes;
    {
        detail::Stmt st(impl_->db, "SELECT path, checked FROM library_folders ORDER BY path");
        if (!st.ok()) return detail::db_error(impl_->db, "prepare folder load");
        for (;;) {
            const int rc = st.step();
            if (rc == SQLITE_DONE) break;
            if (rc != SQLITE_ROW) return detail::db_error(impl_->db, "read folder row");
            LibraryFolder node;
            node.path = st.text(0);
            node.checked = st.int64(1) != 0;
            explicit_nodes.push_back(std::move(node));
        }
    }

    const bool any_checked =
        std::any_of(explicit_nodes.begin(), explicit_nodes.end(),
                    [](const LibraryFolder& node) { return node.checked; });
    if (!any_checked) {
        return make_error(ErrorCode::InvalidState, "no music folders are checked");
    }

    LibraryFolderRules rules;
    rules.reset(explicit_nodes);

    // Roots are the explicit nodes with no explicit ancestor.  Everything else
    // is reachable by walking down from one of those, and starting at a deep
    // node would double-visit it.
    std::vector<std::string> roots;
    for (const LibraryFolder& node : explicit_nodes) {
        bool has_ancestor = false;
        for (const LibraryFolder& other : explicit_nodes) {
            if (&other == &node) continue;
            if (folder_is_descendant(node.path, other.path)) {
                has_ancestor = true;
                break;
            }
        }
        if (!has_ancestor) roots.push_back(node.path);
    }

    // A checked descendant under an unchecked ancestor still has to be
    // reachable, and it is only reachable through that ancestor -- which is why
    // roots are "top-most explicit nodes" and not "checked nodes".
    //
    // Pruning rule below: descend into a directory only when it is effectively
    // checked, or when some explicit node sits strictly inside it.

    auto has_explicit_descendant = [&explicit_nodes](const std::string& dir) {
        return std::any_of(explicit_nodes.begin(), explicit_nodes.end(),
                           [&dir](const LibraryFolder& node) {
                               return folder_is_descendant(node.path, dir);
                           });
    };

    // -----------------------------------------------------------------------
    // Pass 1: enumerate.  No writes; this is the pass the progress bar tracks.
    // -----------------------------------------------------------------------
    snapshot.phase = ScanPhase::Enumerating;
    throttle.force(snapshot);

    std::vector<std::string> pending_dirs(roots.begin(), roots.end());
    std::vector<detail::DirEntry> entries;

    while (!pending_dirs.empty()) {
        if (cancelled()) {
            result.cancelled = true;
            out_files.clear();
            return Status::success();
        }

        const std::string dir = normalize_folder_path(pending_dirs.back());
        pending_dirs.pop_back();

        if (!detail::list_directory(dir, entries)) {
            // An unreadable directory is skipped rather than treated as
            // "everything under here is gone": a permissions problem must not
            // delete half the library.
            ++result.failed_files;
            continue;
        }

        for (const detail::DirEntry& entry : entries) {
            const std::string child = dir + "/" + entry.name;
            if (entry.is_directory) {
                const bool checked = rules.is_checked(child);
                if (checked || has_explicit_descendant(child)) {
                    pending_dirs.push_back(child);
                }
                continue;
            }

            // The subtree test is pure bookkeeping, so it goes first: an
            // unchecked folder must not pay for an open() on every file.
            if (!rules.is_checked(dir)) continue;

            // A real file is in hand, so decide on its content: the extension
            // alone accepts a JPEG renamed to .mp3.  A name with no dot is not
            // rejected here -- is_file_supported() still recognises FLAC, Ogg
            // and MP4 by signature, and those are worth keeping.
            if (!is_file_supported(child)) continue;

            const detail::FileStat info = detail::file_stat(child);
            if (!info.valid) {
                ++result.failed_files;
                continue;
            }

            FoundFile file;
            file.path = child;
            file.folder = dir;
            file.name = entry.name;
            file.size = info.size;
            file.mtime_ms = info.mtime_ms;
            out_files.push_back(std::move(file));

            ++snapshot.files_seen;
            snapshot.current_path = child;
            throttle.maybe(snapshot);
        }
    }

    result.files_seen = out_files.size();
    snapshot.files_seen = out_files.size();
    return Status::success();
}

Status LibraryScanner::ingest(const std::vector<ScannedFile>& files, const std::atomic<bool>* cancel,
                              const ScanProgressFn& progress, ScanResult& out)
{
    out = ScanResult{};
    if (impl_->db == nullptr) {
        return make_error(ErrorCode::InvalidState, "library is not open");
    }

    ProgressThrottle throttle(progress);
    ScanProgress snapshot;

    auto cancelled = [cancel]() {
        return cancel != nullptr && cancel->load(std::memory_order_relaxed);
    };

    const std::vector<FoundFile>& found = files;
    out.files_seen = found.size();
    snapshot.files_seen = found.size();

    // -----------------------------------------------------------------------
    // Pass 2: reconcile present flags and renames, in one transaction.
    // -----------------------------------------------------------------------
    snapshot.phase = ScanPhase::Reconciling;
    snapshot.files_done = 0;
    throttle.force(snapshot);

    std::int64_t present_before = 0;
    {
        detail::Stmt st(impl_->db, "SELECT COUNT(*) FROM track_files WHERE present = 1");
        if (!st.ok()) return detail::db_error(impl_->db, "prepare present count");
        if (st.step() == SQLITE_ROW) present_before = st.int64(0);
    }

    std::vector<FoundFile> to_register;

    {
        const Status begin = exec_sql(impl_->db, "BEGIN IMMEDIATE");
        if (!begin) return begin;
        auto rollback = [this](Status status) {
            exec_sql(impl_->db, "ROLLBACK");
            return status;
        };

        // Everything is presumed gone until a matching file is found.  This has
        // to happen before any insert, and before rename matching, so that a
        // file moved between two known paths is seen as one move.
        const Status absent = exec_sql(impl_->db, "UPDATE track_files SET present = 0");
        if (!absent) return rollback(absent);

        for (const FoundFile& file : found) {
            if (cancelled()) {
                // The transaction has not committed, so the library is exactly
                // as it was.  That is the honest outcome for "stopped halfway
                // through deciding what is present".
                exec_sql(impl_->db, "ROLLBACK");
                out.cancelled = true;
                return Status::success();
            }

            // (a) Same path: the common case.
            std::int64_t row_id = 0;
            std::int64_t row_track = 0;
            std::int64_t row_size = 0;
            std::int64_t row_mtime = 0;
            {
                detail::Stmt st(impl_->db,
                                "SELECT id, track_id, file_size, file_mtime FROM track_files "
                                "WHERE file_path = ?1");
                if (!st.ok()) return rollback(detail::db_error(impl_->db, "prepare file lookup"));
                st.bind_text(1, file.path);
                if (st.step() == SQLITE_ROW) {
                    row_id = st.int64(0);
                    row_track = st.int64(1);
                    row_size = st.int64(2);
                    row_mtime = st.int64(3);
                }
            }

            if (row_id != 0) {
                const bool changed = row_size != file.size || row_mtime != file.mtime_ms;
                detail::Stmt upd(impl_->db,
                                 "UPDATE track_files SET present = 1, file_size = ?1, "
                                 "file_mtime = ?2 WHERE id = ?3");
                if (!upd.ok()) return rollback(detail::db_error(impl_->db, "prepare present set"));
                upd.bind_int64(1, file.size);
                upd.bind_int64(2, file.mtime_ms);
                upd.bind_int64(3, row_id);
                if (upd.step() != SQLITE_DONE) {
                    return rollback(detail::db_error(impl_->db, "set present"));
                }
                if (changed) {
                    ++out.updated_files;
                    // The bytes changed under the same name: the fingerprint is
                    // no longer trustworthy, so forget it.  register_file()
                    // recomputes it below.
                    detail::Stmt clear(impl_->db,
                                       "UPDATE track_files SET fp_size = NULL, fp_mtime = NULL, "
                                       "fp_verified_at = NULL WHERE id = ?1");
                    if (!clear.ok()) {
                        return rollback(detail::db_error(impl_->db, "prepare fingerprint clear"));
                    }
                    clear.bind_int64(1, row_id);
                    if (clear.step() != SQLITE_DONE) {
                        return rollback(detail::db_error(impl_->db, "clear fingerprint"));
                    }
                    to_register.push_back(file);
                }
                (void)row_track;
            } else {
                // (b) Same (size, mtime) as a row that is now absent: a rename
                // or a move.  This MUST run before deciding the file is new.
                std::int64_t move_id = 0;
                {
                    detail::Stmt st(impl_->db,
                                    "SELECT id FROM track_files WHERE present = 0 "
                                    "AND file_size = ?1 AND file_mtime = ?2 LIMIT 1");
                    if (!st.ok()) {
                        return rollback(detail::db_error(impl_->db, "prepare rename lookup"));
                    }
                    st.bind_int64(1, file.size);
                    st.bind_int64(2, file.mtime_ms);
                    if (st.step() == SQLITE_ROW) move_id = st.int64(0);
                }

                if (move_id != 0) {
                    detail::Stmt upd(impl_->db,
                                     "UPDATE track_files SET file_path = ?1, folder_path = ?2, "
                                     "file_name = ?3, present = 1 WHERE id = ?4");
                    if (!upd.ok()) {
                        return rollback(detail::db_error(impl_->db, "prepare rename update"));
                    }
                    upd.bind_text(1, file.path);
                    upd.bind_text(2, file.folder);
                    upd.bind_text(3, file.name);
                    upd.bind_int64(4, move_id);
                    if (upd.step() != SQLITE_DONE) {
                        return rollback(detail::db_error(impl_->db, "rename file row"));
                    }
                    ++out.renamed_files;
                } else {
                    to_register.push_back(file);
                }
            }

            ++snapshot.files_done;
            snapshot.current_path = file.path;
            throttle.maybe(snapshot);
        }

        const Status commit = exec_sql(impl_->db, "COMMIT");
        if (!commit) return rollback(commit);
    }

    // missing_files is the drop in present rows: rows only ever go from 1 to 0
    // in this pass, never the other way except by matching, so the difference
    // is exactly the number of files that disappeared.
    {
        std::int64_t present_after = 0;
        detail::Stmt st(impl_->db, "SELECT COUNT(*) FROM track_files WHERE present = 1");
        if (!st.ok()) return detail::db_error(impl_->db, "prepare present count");
        if (st.step() == SQLITE_ROW) present_after = st.int64(0);
        out.missing_files = static_cast<std::size_t>(std::max<std::int64_t>(0, present_before -
                                                                                  present_after));
    }

    // -----------------------------------------------------------------------
    // Pass 3: register genuinely new files (and files whose bytes changed).
    // -----------------------------------------------------------------------
    // register_file() opens its own transaction on its own connection, so it
    // must not run while this one holds the write lock -- which is why pass 2
    // committed above.
    snapshot.phase = ScanPhase::Registering;
    snapshot.files_done = 0;
    snapshot.current_path.clear();
    throttle.force(snapshot);

    if (!to_register.empty()) {
        LibraryStore library;
        const Status opened = library.open(impl_->path);
        if (!opened) return opened;

        for (const FoundFile& file : to_register) {
            if (cancelled()) {
                // Rows already registered stay: the header's "已写行保留" rule.
                out.cancelled = true;
                break;
            }
            RegisterResult registered;
            const Status status = library.register_file(file.path, registered);
            if (!status) {
                // One unreadable file is not a reason to abandon the scan.
                ++out.failed_files;
            } else if (registered.new_file) {
                ++out.new_files;
            }
            ++snapshot.files_done;
            snapshot.current_path = file.path;
            throttle.maybe(snapshot);
        }
    }

    // -----------------------------------------------------------------------
    // Pass 4: has_local_file.  One statement, so it cannot drift.
    // -----------------------------------------------------------------------
    snapshot.phase = ScanPhase::Refreshing;
    throttle.force(snapshot);
    {
        const Status refreshed = exec_sql(impl_->db,
                                          "UPDATE tracks SET has_local_file = "
                                          "EXISTS(SELECT 1 FROM track_files f "
                                          "WHERE f.track_id = tracks.id AND f.present = 1)");
        if (!refreshed) return refreshed;
    }

    snapshot.phase = ScanPhase::Finished;
    snapshot.current_path.clear();
    throttle.force(snapshot);
    return Status::success();
}

Status LibraryScanner::scan(const std::atomic<bool>* cancel, const ScanProgressFn& progress,
                            ScanResult& out)
{
    out = ScanResult{};

    std::vector<ScannedFile> files;
    ScanResult enumerated;
    const Status walked = enumerate(cancel, progress, files, enumerated);
    if (!walked) return walked;

    // A cancelled enumeration leaves the library exactly as it was.  Ingesting
    // the partial list would reconcile it against a full absent-marking pass
    // and report every file it never reached as missing, which is the opposite
    // of "stopping on request is not an error".
    if (enumerated.cancelled) {
        out = enumerated;
        out.cancelled = true;
        return Status::success();
    }

    ScanResult ingested;
    const Status merged = ingest(files, cancel, progress, ingested);
    if (!merged) return merged;

    out = ingested;
    // Unreadable directories and unstat-able files were counted by the walk and
    // are not revisited by ingest(), which only sees what the walk handed over.
    out.failed_files += enumerated.failed_files;
    out.files_seen = enumerated.files_seen;
    return Status::success();
}

}  // namespace mp3

#else  // !MP3_HAVE_SQLITE3

namespace mp3 {

struct LibraryScanner::Impl {
    std::string path;
};

LibraryScanner::LibraryScanner() : impl_(std::make_unique<Impl>()) {}

LibraryScanner::~LibraryScanner() = default;

Status LibraryScanner::open(const std::string&)
{
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

void LibraryScanner::close() {}

bool LibraryScanner::is_open() const noexcept { return false; }

std::string LibraryScanner::db_path() const { return {}; }

Status LibraryScanner::scan(const std::atomic<bool>*, const ScanProgressFn&, ScanResult& out)
{
    out = ScanResult{};
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status LibraryScanner::enumerate(const std::atomic<bool>*, const ScanProgressFn&,
                                 std::vector<ScannedFile>& out_files, ScanResult& result)
{
    out_files.clear();
    result = ScanResult{};
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

Status LibraryScanner::ingest(const std::vector<ScannedFile>&, const std::atomic<bool>*,
                              const ScanProgressFn&, ScanResult& out)
{
    out = ScanResult{};
    return make_error(ErrorCode::NotSupported, "built without SQLite");
}

}  // namespace mp3

#endif  // MP3_HAVE_SQLITE3
