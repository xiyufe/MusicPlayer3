// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// PlayQueueStore: the play queue, saved between runs.
//
// The queue is device-local and never synchronised (docs/DATA_MODEL.md 2.9:
// two devices are in different places in different songs, so merging the two
// queues only ever produces a queue neither user asked for).  That single fact
// decides the whole design here:
//
//   * The table lives in the same SQLite file as the playlists, so there is one
//     database to open, one to back up and one to reason about.
//   * Saving rewrites the queue wholesale inside one transaction instead of
//     doing incremental inserts, moves and tombstones.  Incremental editing is
//     what synced data needs -- so that one change stays one row for the merge
//     to see -- and there is no merge here.  A queue is at most a few thousand
//     rows and the whole rewrite is a millisecond; the complexity it avoids is
//     all the tombstone bookkeeping that would otherwise have to be correct
//     while nothing reads it.
//   * `play_queue.track_id` points at the media library, and the only thing in
//     the side table is the path.  Tags live in the library and nowhere else
//     (docs/DATA_MODEL.md 2.7.1): storing a copy here is how the same song ends
//     up with two different album names on the queue page and the playlist page.
//     `track_id` is nullable, like `playlist_items.track_id`: an entry whose file
//     has since been moved or deleted stays in the queue, with no library row to
//     read tags from, so the interface can show the file name and grey it out
//     instead of the entry vanishing without explanation.
//
// The one thing that is *not* stored here is whether playback was running, and
// nothing about the queue is validated on load: a queue full of files that have
// since been moved must still load, so that the user can see what they had and
// decide what to do about it.  Missing files are an interface problem (grey them
// out), not a reason to throw the queue away.

#ifndef MP3_PLAY_QUEUE_STORE_H_
#define MP3_PLAY_QUEUE_STORE_H_

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "mp3/core.h"
#include "mp3/play_queue.h"

namespace mp3 {

class LibraryStore;

class MP3_API PlayQueueStore {
public:
    PlayQueueStore();
    ~PlayQueueStore();

    PlayQueueStore(const PlayQueueStore&) = delete;
    PlayQueueStore& operator=(const PlayQueueStore&) = delete;

    /// Open (creating if needed) the database at `db_path` and make sure the
    /// queue tables exist.  Point this at the same file the playlist store uses.
    ///
    /// A media library store is opened on the same file too, because loading a
    /// queue resolves its entries through the library and saving has to know
    /// which library row each entry stands for.
    Status open(const std::string& db_path);
    void close();
    [[nodiscard]] bool is_open() const noexcept;
    [[nodiscard]] std::string db_path() const;

    /// Read the saved queue back, in list order.
    ///
    /// `current_uid_out` receives the uid of the entry that was playing, or an
    /// empty string when none was.  A uid is used rather than an index because
    /// the index means nothing once the queue has been edited since the save.
    ///
    /// Entries saved before the library existed have no `track_id`.  This call
    /// registers them by path (about a millisecond each, once) and writes the id
    /// back, so a queue written by an older build keeps working and stops paying
    /// that cost after the first load.  An entry whose file is gone keeps
    /// `track_id == 0` and loads with no tags.
    ///
    /// Not const, for that reason: loading can write the resolved `track_id` back
    /// to the rows it just read.
    Status load(std::vector<QueueEntry>& out, std::string* current_uid_out);

    /// Write the queue out, replacing whatever was there.
    ///
    /// Both the entries and the current uid go in one transaction: a queue that
    /// was half-replaced is a queue the user has to fix by hand.  Entries with
    /// `track_id == 0` are written as NULL, which is what makes them come back
    /// as "missing" rather than as a different song.
    Status save(const std::vector<QueueEntry>& entries, const std::string& current_uid);

    /// Fill in `entry.track_id` and the display fields from the library.
    ///
    /// This is how a caller builds an entry without ever reading a tag itself:
    /// the library is the only place tags live (docs/DATA_MODEL.md 2.7.1), so a
    /// caller that read the file directly would be the second source of truth the
    /// data model exists to avoid.  `entry.path` must already be absolute.
    ///
    /// A file the library cannot register leaves `track_id` at 0 and the tags
    /// empty; that is not an error here, because the queue records intent and a
    /// file that has gone missing must still be shown (greyed out) rather than
    /// refused.
    Status describe(QueueEntry& entry);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mp3

#endif  // MP3_PLAY_QUEUE_STORE_H_
