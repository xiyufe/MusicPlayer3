// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- the media library: artists, albums, tracks, files.
//
// This is the one place that owns tag data.  A playlist entry or a queue entry
// stores nothing but a `track_id`; everything shown about it comes from here
// (docs/DATA_MODEL.md section 2.7.1).  Two consequences worth stating up front:
//
//   * Deleting a track row is the only way a name changes everywhere at once.
//     There is no second copy to keep in step, which is exactly the point.
//   * The library does not sync.  Only `track_id` is meaningless on another
//     device; a playlist row that arrives from elsewhere carries a fingerprint
//     in its `ref_*` columns and gets re-registered here.
//
// What is here is deliberately small: open the database, register one file, and
// read tracks back.  Folder scanning (walk a tree, diff it against
// `track_files`, detect renames, verify fingerprints lazily) is the next piece
// of work and is *not* in this class yet -- register_file() only ever handles
// the single file it is given.
//
// The schema lives in the same database file as playlists and the queue.  One
// file to open, one file to back up, and cross-table joins (a playlist entry
// reading its track's title) stay inside one connection.

#ifndef MP3_LIBRARY_H_
#define MP3_LIBRARY_H_

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "mp3/core.h"

namespace mp3 {

/// One track as the UI needs it: the library row plus the names behind its two
/// foreign keys and one local file path.
///
/// Names are resolved here rather than exposed as ids because every caller
/// would otherwise re-implement the same two joins, and a caller that forgot
/// them would show a number.
struct TrackInfo {
    std::int64_t id = 0;
    std::string fingerprint;
    std::string title;
    std::string artist;  ///< primary artist display name, empty when unknown
    std::string album;   ///< album title, empty when unknown
    std::int64_t duration_ms = 0;

    int track_no = 0;
    int disc_no = 0;
    int year = 0;
    std::string genre;

    std::string codec;  ///< 'flac' | 'mp3' | 'aac' ...
    int sample_rate = 0;
    int channels = 0;
    int bitrate = 0;

    /// False when no file for this track is present on this machine: the row
    /// survives (a playlist from another device may still point at it) but
    /// there is nothing to play.
    bool has_local_file = false;

    /// One present file, for playing.  Empty when `has_local_file` is false.
    std::string path;
};

/// What register_file() did.
struct RegisterResult {
    std::int64_t track_id = 0;
    bool new_track = false;  ///< a new `tracks` row was created
    bool new_file = false;   ///< the path was not in `track_files` before
};

class MP3_API LibraryStore {
public:
    LibraryStore();
    ~LibraryStore();

    LibraryStore(const LibraryStore&) = delete;
    LibraryStore& operator=(const LibraryStore&) = delete;

    /// Open (creating if needed) the database and make sure the library tables
    /// exist.  Safe to point at the same file PlaylistStore uses: every table is
    /// `CREATE TABLE IF NOT EXISTS`, so whichever store opens first creates its
    /// own half and the other one finds it already there.
    Status open(const std::string& db_path);
    void close();
    [[nodiscard]] bool is_open() const noexcept;
    [[nodiscard]] std::string db_path() const;

    /// Make sure `path` has a track row, creating the track if needed, and
    /// report its id.  This is the only way a file becomes a library track.
    ///
    /// Step 1 is a single index lookup on `track_files.file_path`; a file that
    /// is already registered costs nothing and does not touch the disk.  Step 2
    /// (file unknown) reads the fingerprint and the tags and inserts the whole
    /// row set -- that is the only step that costs a file read, about 0.5 ms.
    ///
    /// `path` must be absolute.  Callers normalise with `absoluteFilePath()`
    /// first: `music/a.mp3` and `D:\Music\a.mp3` are the same file but two
    /// different strings, and taking them both at face value puts one song in
    /// the list twice.
    Status register_file(const std::string& path, RegisterResult& out);

    /// Fast path of register_file(): look a path up without touching the file.
    /// Returns NotFound when the path is not registered.
    Status find_track_by_path(const std::string& path, std::int64_t& track_id) const;

    /// Look a track up by content fingerprint.  Returns NotFound when absent.
    Status find_track_by_fingerprint(const std::string& fingerprint,
                                     std::int64_t& track_id) const;

    /// Read one track back, with names and a playable path resolved.
    Status load_track(std::int64_t track_id, TrackInfo& out) const;

    /// Read several tracks.  Ids that no longer exist are skipped, so the output
    /// can be shorter than the input -- a playlist row can outlive its track.
    Status load_tracks(const std::vector<std::int64_t>& track_ids,
                       std::vector<TrackInfo>& out) const;

    /// Number of track rows.  Cheap: one `SELECT COUNT(*)` over an index.
    Status track_count(int& out) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mp3

#endif  // MP3_LIBRARY_H_
