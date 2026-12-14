// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- the media library: artists, albums, tracks, files.
//
// This is the one place that owns tag data.  A playlist entry or a queue entry
// stores nothing but a `track_id`; everything shown about it comes from here
// (docs/DataModel.md section 2.7.1).  Two consequences worth stating up front:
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

    /// Star rating 0-5; 0 means unrated (docs/DataModel.md 2.14).
    int rating = 0;

    /// Statistics aggregation key, frozen when the track was registered
    /// (docs/DataModel.md 2.10).  Empty for a file with no artist or title tag,
    /// which is what makes it "unidentified" for the play counters.
    ///
    /// Read from `tracks.work_key` rather than recomputed here: the key is built
    /// from the *resolved* artist name, and recomputing it from raw tags would
    /// produce a different string for the same recording.
    std::string work_key;
};

/// What register_file() did.
struct RegisterResult {
    std::int64_t track_id = 0;
    bool new_track = false;  ///< a new `tracks` row was created
    bool new_file = false;   ///< the path was not in `track_files` before
};

/// One row of a browse list: an artist, an album, a genre or a year, with the
/// number of tracks under it.
///
/// `id` is the `artists.id` / `albums.id` for those two kinds and 0 for genre
/// and year, whose identity is their own text.  `detail` carries the second
/// line the UI shows: the album's artist for an album row, empty otherwise.
struct LibraryGroup {
    std::int64_t id = 0;
    std::string name;
    std::string detail;
    int track_count = 0;

    /// The row id `detail` names, when there is one.  Only GroupKind::ArtistAlbum
    /// fills it: there `detail` is the performing artist and `id` is the album,
    /// and expanding a pair has to filter by *both*, or a compilation would show
    /// every collaborator's tracks under every collaborator.
    std::int64_t detail_id = 0;
};

/// One row of the folder hierarchy: a subfolder of the folder being read.
///
/// The counts cover the whole subtree, not just the files sitting directly in
/// `name`, because that is the number the row shows: "Chinese_etc  924 首" has
/// to mean 924 tracks somewhere below it, or opening the row would contradict
/// the number that invited the user in.
struct LibraryFolderEntry {
    std::string name;  ///< the folder's own name, as the row shows it
    std::string path;  ///< its full path, for opening it
    int track_count = 0;
    std::int64_t duration_ms = 0;
};

/// Which browse list to build.  These are the left rail's entries in
/// docs/WindowsUI.md, in the order they appear there.
enum class GroupKind : std::int32_t {
    Artist = 0,
    Album = 1,
    ArtistAlbum = 2,
    Genre = 3,
    Year = 4,
};

/// How a track list is ordered.  docs/WindowsUI.md fixes the set; the *order* is
/// pinyin for the text columns, which is why `tracks.pinyin_key` exists.
enum class TrackSort : std::int32_t {
    Title = 0,
    Artist = 1,
    Album = 2,
    Year = 3,
    AddedAt = 4,
    ModifiedAt = 5,
    Rating = 6,
};

/// Which subset of `tracks` a query returns.  Exactly one field of the query
/// is read, selected by this value, so a caller cannot accidentally combine
/// two filters and get an empty list from a mis-set field.
enum class TrackFilter : std::int32_t {
    All = 0,
    Artist = 1,
    Album = 2,
    Genre = 3,
    Year = 4,
    Folder = 5,
    Search = 6,
    /// One album as performed by one artist.  A compilation holds several
    /// artists under one album id, and the "artist albums" view lists it once
    /// per performer, so expanding one of those rows must not show the other
    /// performers' tracks.
    AlbumArtist = 7,
    /// Tracks whose file sits directly in `folder`, subfolders excluded.
    ///
    /// The folder hierarchy shows a folder's own files, not everything below
    /// it: the subfolders are rows of their own, and listing their tracks here
    /// would show the same song twice on one screen.  Folder (above) is the
    /// other reading of "in this folder" and keeps its prefix semantics.
    FolderOnly = 8,
};

/// A paged track query.  `offset`/`limit` are the cursor pagination from
/// docs/DataModel.md section 6.7: the UI asks for 200 rows at a time rather
/// than materialising 100k rows, and every sort appends `t.id` so pages can
/// neither repeat nor skip a row.
struct TrackQuery {
    TrackFilter filter = TrackFilter::All;

    std::int64_t artist_id = 0;  ///< TrackFilter::Artist, and AlbumArtist
    std::int64_t album_id = 0;   ///< TrackFilter::Album, and AlbumArtist
    std::string genre;           ///< TrackFilter::Genre
    int year = 0;                ///< TrackFilter::Year
    std::string folder;          ///< TrackFilter::Folder, matches this prefix
    std::string search;          ///< TrackFilter::Search, on title/artist/album

    TrackSort sort = TrackSort::Title;
    bool ascending = true;
    int offset = 0;
    int limit = 200;

    /// Skip rows whose file is gone.  The library keeps them (a playlist from
    /// another device may still point at them) but a browse list that shows a
    /// track it cannot play is noise, so the UI asks for the playable ones.
    bool only_present = true;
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
    ///
    Status register_file(const std::string& path, RegisterResult& out);

    /// Delete tracks from the library, leaving the audio files alone.
    ///
    /// A plain `DELETE` on `tracks`, with no tombstone: the library does not
    /// sync, so there is nobody to tell (docs/DataModel.md 2.4).  The cascade
    /// removes `track_files`, `track_artists` and `tracks_search`; playlist
    /// entries keep their row and fall back to `ref_*` because their `track_id`
    /// is `ON DELETE SET NULL` (docs/DataModel.md 2.7).
    ///
    /// Because nothing is recorded, a file that is still on disk will be
    /// registered again by the next scan.  Deleting from the library is
    /// therefore a view-level action unless the caller also removes the file.
    ///
    /// Ids that no longer exist are skipped, not an error: a table row and the
    /// library can disagree for a frame, and failing the whole batch over one
    /// stale id would leave the user with a half-applied delete.
    ///
    /// Returns the number of tracks actually removed in `removed`.
    Status delete_tracks(const std::vector<std::int64_t>& track_ids, int& removed);

    /// Empty the library: every row in `tracks`, `artists`, `albums`,
    /// `track_artists` and `tracks_search`.  Audio files are not touched, and
    /// neither are `library_folders`, the playlists, the queue, the ratings or
    /// the play history -- those are separate tables that only reference tracks
    /// by `fingerprint` or by a `track_id` that becomes NULL.
    ///
    /// Runs `VACUUM` afterwards: after deleting a hundred thousand rows the file
    /// keeps its old size otherwise, and the whole point of this button is to
    /// start over from nothing.
    ///
    /// Returns the number of tracks removed in `removed`.
    Status clear_library(int& removed);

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

    /// Build one left-rail browse list (artists, albums, genres, years).
    ///
    /// Every row carries its track count, so the UI can show "艺术家 (12)"
    /// without a second query, and the list is ordered by pinyin key where one
    /// exists -- `COALESCE(pinyin_key, name_norm)` is the documented order in
    /// docs/DataModel.md section 3.2.
    Status load_groups(GroupKind kind, std::vector<LibraryGroup>& out) const;

    /// One level of the folder hierarchy: the folders directly inside `folder`,
    /// each with the track count and total duration of its whole subtree.
    ///
    /// Read from `track_files`, never from the disk.  A folder that holds no
    /// scanned track has no row here, which is what the screen wants: it shows
    /// the library the scanner built, so a directory the scanner skipped (or
    /// has not reached yet) must not appear as an empty row that opens onto
    /// nothing.  `folder` is normalised first, so a trailing separator or a
    /// backslash names the same folder.
    ///
    /// Ordered by the pinyin key of the folder name, the same rule the other
    /// browse lists follow (docs/DataModel.md 3.2).
    Status load_subfolders(const std::string& folder,
                           std::vector<LibraryFolderEntry>& out) const;

    /// The first level of the folder hierarchy: the folders the user checked
    /// that are not inside another checked one, with their subtree counts.
    ///
    /// The only list built from `library_folders` instead of from a folder's
    /// contents, because it answers "where does my library start".  A root with
    /// no tracks is still a row, with 0 -- the user just ticked it, and a
    /// checkbox that produces nothing visible reads as a broken checkbox.
    Status load_folder_roots(std::vector<LibraryFolderEntry>& out) const;

    /// Tracks and milliseconds under `folder`, subfolders included.  The number
    /// a folder row shows; `load_subfolders()` returns it for a whole level at
    /// once, so this is for a single folder (a root, or one being opened).
    Status folder_summary(const std::string& folder, int& track_count,
                          std::int64_t& duration_ms) const;

    /// One page of tracks for the right-hand table.
    ///
    /// Returns the page in `out` and the number of rows the *whole* filter
    /// matches in `total` (so the UI can say "1-200 of 1482").  A page is cut
    /// with LIMIT/OFFSET and every sort appends `t.id`, which is what keeps
    /// pages from repeating or skipping a row (docs/DataModel.md 6.7).
    Status query_tracks(const TrackQuery& query, std::vector<TrackInfo>& out,
                        int& total) const;

    /// Set (or clear, with 0) one track's star rating.
    ///
    /// Stored against the fingerprint, not the track id, so a re-registered
    /// file keeps its rating (docs/DataModel.md 2.14).
    Status set_track_rating(std::int64_t track_id, int rating);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mp3

#endif  // MP3_LIBRARY_H_
