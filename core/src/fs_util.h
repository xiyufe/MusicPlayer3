// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- portable UTF-8 file opening (private header).
//
// Windows takes narrow paths in the ANSI code page, so passing a UTF-8 std::string
// to fopen() silently fails for any path with a Chinese, Japanese or Cyrillic
// character in it.  Every file the library opens comes from a tag or a user
// folder choice, so this is not a corner case: it is the normal case on the
// machines this player targets.

#ifndef MP3_SRC_FS_UTIL_H_
#define MP3_SRC_FS_UTIL_H_

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace mp3::detail {

/// fopen() that honours UTF-8 paths on every platform.
///
/// Returns nullptr on failure, exactly like fopen(); the caller reports the
/// error.  Use close_file() to release it so the Windows wide-character handle
/// path stays symmetric.
std::FILE* open_utf8_file(const std::string& utf8_path, const char* mode);

/// fclose() wrapper matching open_utf8_file().
void close_file(std::FILE* file) noexcept;

/// Size of an already-open file in bytes, or -1 on failure.
std::int64_t file_size_of(std::FILE* file);

/// Size and modification time of a path, in one stat() call.
///
/// The library needs both together and needs them *without* opening the file:
/// `(size, mtime)` is the scanner's "has this file changed" test, and the
/// fingerprint cache is keyed on the same pair.  Opening a file just to read
/// its size would double the cost of a scan on a 100k-file tree.
///
/// `mtime_ms` is milliseconds since the Unix epoch, not seconds.  The racy
/// protection in docs/DATA_MODEL.md 2.5 compares it against a verification
/// timestamp with a 2000 ms window, which only means something in the same
/// unit as `fp_verified_at`.
struct FileStat {
    std::int64_t size = 0;
    std::int64_t mtime_ms = 0;
    bool valid = false;  ///< false when the path does not exist or is unreadable
};

/// stat() honouring UTF-8 paths.  Never throws; check `valid`.
FileStat file_stat(const std::string& utf8_path);

/// Read exactly `size` bytes at `offset` into `buffer`.
///
/// Returns false when the file is shorter than requested.  Used for the two
/// 256 KiB windows of the fingerprint, so a short read is a real error and not
/// something to paper over.
bool read_at(std::FILE* file, std::int64_t offset, void* buffer, std::size_t size);

/// One entry of a directory listing.  `name` is the file name only, not a path.
struct DirEntry {
    std::string name;
    bool is_directory = false;
};

/// List the immediate children of `utf8_dir` into `out` (cleared first).
///
/// Returns false when the directory cannot be read at all; an empty directory
/// is true with an empty `out`.  The distinction matters to the scanner: a
/// folder it cannot open is skipped with a warning, not treated as deleted
/// content.  "." and ".." are omitted.  Order is whatever the OS returns.
///
/// Hidden entries are included on purpose -- docs/DATA_MODEL.md 2.8.1.3 says
/// the folder tree shows hidden directories, and a music folder starting with
/// '.' is unusual but not something to silently drop.
bool list_directory(const std::string& utf8_dir, std::vector<DirEntry>& out);

}  // namespace mp3::detail

#endif  // MP3_SRC_FS_UTIL_H_
