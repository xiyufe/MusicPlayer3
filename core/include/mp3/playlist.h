// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// PlaylistStore: named playlists in SQLite.
//
// This is the storage half of the playlist feature.  It stores what the user
// built by hand -- a list of names, each holding an ordered set of entries --
// and nothing else.
//
// Entries do not carry tags.  Each entry records `track_id`, a pointer into the
// media library, and `list_items()` joins `tracks` to read the title, artist,
// album and duration from there (docs/DATA_MODEL.md 2.7.1).  One copy of the
// tags means editing a tag once, not once per list that happens to contain the
// song.
//
// The local file path still lives in a device-local side table
// (`playlist_item_sources`), *not* in the entry: a path means nothing on
// another machine, so putting it inside a row that gets merged would let the
// other device's path overwrite ours.
//
// The `ref_*` columns are the sync fallback, not a second source of truth.  They
// are filled from the library at the moment an entry is added and are what a
// peer uses to find the same song again; local display reads `tracks`.
//
// Sync columns are `updated_at` / `updated_by` / `deleted_at`.  They are filled
// in so the schema does not have to change when sync lands, but nothing reads
// them yet.
//
// Ordering uses sparse `order_key` integers (gap 1024) rather than a dense
// position column: moving one entry between two neighbours is a single UPDATE
// with a midpoint key, instead of renumbering every row after it.  When a gap
// closes below 2 the whole playlist is renumbered once -- amortised cheap, and
// it keeps the sync story honest, because touching one entry stays one entry.

#ifndef MP3_PLAYLIST_H_
#define MP3_PLAYLIST_H_

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "mp3/core.h"

namespace mp3 {

class LibraryStore;

/// A playlist as shown in the sidebar.  `item_count` counts live entries, so a
/// renamed or emptied list still reports the number the user expects to see.
struct PlaylistInfo {
    std::string uid;
    std::string name;
    std::int64_t created_at = 0;
    std::int64_t updated_at = 0;
    int item_count = 0;
};

/// One entry.  `path` is the local file this device resolved the entry to; it
/// is empty when the file is gone, and the UI shows the entry greyed out rather
/// than dropping it -- a missing file today may be a copied folder tomorrow.
///
/// `title` / `artist` / `album` / `duration_ms` are read from the library when
/// listing, so they are always current.  They are empty only when `track_id` is
/// 0, which means the entry has no library row on this device yet.
struct PlaylistItem {
    std::string uid;
    std::int64_t track_id = 0;
    std::string path;
    std::string title;
    std::string artist;
    std::string album;
    std::int64_t duration_ms = 0;
    std::int64_t order_key = 0;
};

/// What a batch add actually did.  Reported instead of returning a bare count
/// because "added 3 of 10" invites the question "what happened to the other 7",
/// and the answers (duplicate, no path, unregistered) are things the user can
/// act on.
struct AddItemsResult {
    int added = 0;
    int duplicate = 0;
    int no_path = 0;
    int unregistered = 0;
};

class MP3_API PlaylistStore {
public:
    PlaylistStore();
    ~PlaylistStore();

    PlaylistStore(const PlaylistStore&) = delete;
    PlaylistStore& operator=(const PlaylistStore&) = delete;

    /// Open (creating if needed) the database at `db_path` and make sure the
    /// schema exists.  Fails rather than running without a database: a playlist
    /// feature that silently forgets everything on exit is worse than an error
    /// the caller can show.
    Status open(const std::string& db_path);
    void close();
    [[nodiscard]] bool is_open() const noexcept;
    [[nodiscard]] std::string db_path() const;

    // -- playlists ---------------------------------------------------------

    /// Every playlist, ordered by creation time so the sidebar does not jump
    /// around when one is renamed.
    Status list_playlists(std::vector<PlaylistInfo>& out) const;

    /// Create an empty playlist.  Names are not unique on purpose: two lists
    /// called "Mix" are a user choice, and the `uid` is what identifies them.
    Status create_playlist(const std::string& name, std::string* uid_out);

    Status rename_playlist(const std::string& uid, const std::string& name);

    /// Delete a playlist and its entries (ON DELETE CASCADE does the entries).
    Status delete_playlist(const std::string& uid);

    // -- entries -----------------------------------------------------------

    /// Live entries of one playlist, in play order.
    Status list_items(const std::string& playlist_uid,
                      std::vector<PlaylistItem>& out) const;

    /// Append one entry.  `item.uid` is ignored (a fresh one is generated) and
    /// `item.order_key` is ignored; pass them empty/zero.
    ///
    /// `item.path` must be an absolute path.  The library is asked to register
    /// it (LibraryStore::register_file) and the resulting `track_id` is stored;
    /// the tags on the item are ignored.  A path the library cannot register --
    /// missing file, unreadable, no audio -- fails the whole call.
    Status add_item(const std::string& playlist_uid, const PlaylistItem& item,
                    std::string* uid_out);

    /// Append a batch, skipping entries whose local path is already in the
    /// playlist.  One transaction for the whole batch: a folder-sized add either
    /// lands complete or not at all, and a single COMMIT keeps the sidebar from
    /// being reloaded once per file.
    ///
    /// Deduplication is by path, not by audio content.  Two copies of the same
    /// song at different paths are two entries; that is a known limitation.
    /// Entries with an empty path are counted in `no_path` and not added --
    /// there is nothing to point at, and a row with no file is a row the user
    /// can never play.  A path the library cannot register is counted in
    /// `unregistered` and skipped, so one bad file in a folder does not lose the
    /// rest of the batch.
    Status add_items(const std::string& playlist_uid,
                     const std::vector<PlaylistItem>& items, AddItemsResult& out);

    Status remove_item(const std::string& item_uid);

    /// Move the entry to position `new_index` within its playlist (0 = first).
    /// Out-of-range indices are clamped, so a drag that lands slightly past the
    /// last row still does the obvious thing instead of failing.
    Status move_item(const std::string& playlist_uid, const std::string& item_uid,
                     int new_index);

    /// Resolve (or forget) the local file of one entry.  Kept separate from
    /// add_item() because a later scan may fill it in or drop it.
    Status set_item_path(const std::string& item_uid, const std::string& path);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// UUIDv4-shaped identifier, lowercase hex with dashes.
///
/// Not RFC 4122 in the cryptographic sense: the bits come from a mixer over the
/// high resolution clock, a process-wide counter and std::random_device.  The
/// properties that matter here are "unique within a device" (guaranteed by the
/// counter) and "extremely unlikely to collide across devices" (the clock and
/// the system entropy).  Documented because a caller might reasonably assume a
/// real UUID and use it as a secret, which it is not.
MP3_API std::string make_uid();

/// Milliseconds since the Unix epoch, the timestamp unit used by every table.
MP3_API std::int64_t now_ms() noexcept;

}  // namespace mp3

#endif  // MP3_PLAYLIST_H_
