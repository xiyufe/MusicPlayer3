// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- folder scanner (docs/DATA_MODEL.md 2.8.2, T-C14).
//
// The scanner walks the folders recorded in `library_folders`, reconciles what
// it finds against `track_files`, and registers genuinely new files.  It is
// deliberately *not* part of LibraryStore: a scan is a long-running operation
// with progress and cancellation, while LibraryStore answers point questions.
//
// Why the work is split into passes:
//
//   1. Enumerate.  stat() every candidate file, no database writes.  This is
//      the only pass that touches the tree, and it is what the progress bar
//      reflects.  100k files cost ~3 s (docs/DATA_MODEL.md 2.8.2).
//   2. Reconcile.  One transaction: mark every known file absent, then walk the
//      enumerated list restoring `present` for files that still exist, by path
//      first and by (size, mtime) second -- the second test is what recognises
//      a rename.  Rename detection MUST run before any insert, or a renamed
//      file collides with the UNIQUE constraint on track_files.file_path.
//   3. Register.  New files go through LibraryStore::register_file(), which
//      computes a fingerprint and reads tags.  This is the expensive pass and
//      it only touches files the library has never seen.
//   4. Refresh `tracks.has_local_file` in one statement.
//
// Passes 2 and 3 are separate because pass 2 must not hold the write lock
// while a fingerprint is computed.  A cancel during pass 2 rolls the whole
// transaction back, so a cancelled scan leaves the library exactly as it was;
// a cancel during pass 3 keeps the files already registered, which is the
// "已写行保留" rule.

#ifndef MP3_LIBRARY_SCANNER_H_
#define MP3_LIBRARY_SCANNER_H_

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "mp3/core.h"

namespace mp3 {

/// Which pass a progress callback is reporting from.
enum class ScanPhase {
    Idle = 0,
    Enumerating = 1,  ///< walking the tree, no writes yet
    Reconciling = 2,  ///< one transaction: present flags and renames
    Registering = 3,  ///< fingerprinting and tagging new files
    Refreshing = 4,   ///< has_local_file
    Finished = 5,
};

/// A snapshot handed to the progress callback.  Copied by value: the scanner
/// reuses its own instance, so a callback that keeps a reference would see it
/// change underneath.
struct ScanProgress {
    ScanPhase phase = ScanPhase::Idle;

    /// Files found on disk so far.  Grows during Enumerating.
    std::size_t files_seen = 0;

    /// Files handled so far, out of `files_seen` (Registering only counts the
    /// new ones, which is why `total` is not used for that pass).
    std::size_t files_done = 0;

    std::size_t new_files = 0;
    std::size_t renamed_files = 0;
    std::size_t updated_files = 0;
    std::size_t missing_files = 0;

    /// The file currently being handled.  Shown in the UI next to the bar; it
    /// is the only way a user can tell a slow scan from a stuck one.
    std::string current_path;
};

/// What a completed (or cancelled) scan did.
struct ScanResult {
    std::size_t files_seen = 0;
    std::size_t new_files = 0;
    std::size_t renamed_files = 0;
    std::size_t updated_files = 0;
    std::size_t missing_files = 0;
    std::size_t failed_files = 0;  ///< unreadable or undecodable; skipped, not fatal
    bool cancelled = false;
};

/// One file found on disk.  Only what the reconcile pass needs: a path and the
/// (size, mtime) pair that identifies it across renames.
///
/// This is the interchange format between the two halves of a scan.  A platform
/// that cannot enumerate from C++ (a SAF tree on Android, where the only way in
/// is `ContentResolver.query()` from Kotlin) enumerates in its own language and
/// hands the result to ingest(); the default path on both platforms is
/// enumerate() + ingest() driven by scan().
struct ScannedFile {
    std::string path;
    std::string folder;
    std::string name;
    std::int64_t size = 0;
    std::int64_t mtime_ms = 0;
};

/// Called often enough for a smooth bar, throttled inside the scanner so a
/// 100k-file scan does not queue 100k cross-thread invocations.
using ScanProgressFn = std::function<void(const ScanProgress&)>;

class MP3_API LibraryScanner {
public:
    LibraryScanner();
    ~LibraryScanner();

    LibraryScanner(const LibraryScanner&) = delete;
    LibraryScanner& operator=(const LibraryScanner&) = delete;

    Status open(const std::string& db_path);
    void close();
    [[nodiscard]] bool is_open() const noexcept;
    [[nodiscard]] std::string db_path() const;

    /// Scan every folder the user has checked.
    ///
    /// `cancel` may be null; when it flips to true the scan stops at the next
    /// file boundary and `out.cancelled` is set.  A cancelled scan still
    /// returns a success status -- stopping on request is not an error.
    ///
    /// `progress` may be empty.  It is invoked from the calling thread, never
    /// from a worker, so it may touch the UI directly.
    ///
    /// Returns InvalidState when nothing is checked, so the caller can say
    /// "add a folder first" instead of showing a 0-file result.
    Status scan(const std::atomic<bool>* cancel, const ScanProgressFn& progress,
                ScanResult& out);

    /// Enumerate the checked folders into a flat list.  No database writes.
    ///
    /// This is pass 1 of scan(), exposed for callers that already have their
    /// own list.  Empty `out` with an InvalidState status means nothing is
    /// checked; an unreadable directory is skipped and counted in
    /// `failed_files` (not in the status) for the same reason as in scan().
    Status enumerate(const std::atomic<bool>* cancel, const ScanProgressFn& progress,
                     std::vector<ScannedFile>& out, ScanResult& result);

    /// Reconcile and register an already-enumerated list -- passes 2 to 4 of
    /// scan().  `files` must be in the order the caller enumerated it; the
    /// reconcile pass does not depend on order, but rename detection picks the
    /// first absent row with a matching (size, mtime), so a stable order keeps
    /// repeated scans on the same move.
    ///
    /// Returns InvalidState when the library is not open.  A cancel is not an
    /// error and sets `out.cancelled`, exactly as in scan().
    Status ingest(const std::vector<ScannedFile>& files, const std::atomic<bool>* cancel,
                  const ScanProgressFn& progress, ScanResult& out);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mp3

#endif  // MP3_LIBRARY_SCANNER_H_
