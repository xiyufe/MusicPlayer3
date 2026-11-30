// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// PlayQueue: what plays after this one, and in what order.
//
// An ordered list of entries, each carrying a path and an origin.  The origin is
// data, not decoration: it decides what happens to the entry once it has played.
// A "play next" entry is a one-shot -- the user asked for this song right now,
// not for it to become a permanent part of the queue -- so it is dropped when the
// queue moves off it.  Everything else stays until the user removes it.
//
// The order is kept as an explicit permutation (`order_`) rather than shuffling
// the items themselves, because two things must survive a shuffle: the items are
// listed in the order the user added them (that is what the panel shows), and the
// current entry must not move when shuffle is switched on or off mid-track.
//
// The one design rule carried over from the data model: shuffling generates an
// order *once and keeps it*.  "Pick a random track each time" looks the same for
// two songs and is visibly wrong for a hundred: it repeats tracks it just played
// and makes "previous" meaningless, because the track you came from is not
// necessarily the one before you in any order.

#ifndef MP3_PLAY_QUEUE_H_
#define MP3_PLAY_QUEUE_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "mp3/core.h"

namespace mp3 {

enum class RepeatMode : std::uint8_t {
    Off = 0,  ///< Play through once, then stop.
    All = 1,  ///< Wrap around to the first entry.
    One = 2,  ///< Repeat the current entry; an explicit "next" still moves on.
};

/// Why an entry is in the queue.  Only PlayNext is one-shot; the distinction
/// between the others matters to the data model (and later to sync), and only
/// PlayNext is worth colouring in the interface -- four colours would ask the
/// user to memorise four rules for no benefit.
enum class QueueOrigin : std::uint8_t {
    User = 0,      ///< Added deliberately (a playlist, a file the user picked).
    PlayNext = 1,  ///< Inserted to play right after the current entry, once.
    Context = 2,   ///< Everything that came with the thing that is playing.
    Shuffle = 3,   ///< Produced by shuffling a context.
};

MP3_API const char* origin_name(QueueOrigin origin) noexcept;

/// Inverse of origin_name().  Returns false for an unknown string rather than
/// picking a default: a queue restored from a database we do not understand must
/// not silently turn into a different queue.
MP3_API bool parse_origin(std::string_view text, QueueOrigin& out) noexcept;

struct QueueEntry {
    /// Stable identity, assigned by whoever builds the entry.  It is what lets a
    /// removal be expressed without depending on positions, which shift.
    std::string uid;
    std::string path;
    QueueOrigin origin = QueueOrigin::User;

    /// The library row this entry stands for, or 0 when the library does not
    /// have it -- the file was removed or moved since the queue was saved.
    ///
    /// 0 is a real state, not a placeholder: a queue whose files have gone must
    /// still load, so the user can see what they had and decide what to do about
    /// it.  An entry with 0 has no tags (there is no row to read them from) and
    /// is not playable; the interface shows the file name and greys it out.
    std::int64_t track_id = 0;

    // Display text, filled from the library when the queue is loaded.  Nothing
    // here is stored: the queue holds paths and library ids, and the library is
    // the only place tags live (docs/DATA_MODEL.md 2.7.1).  An empty title means
    // "the library does not have this file", never "this file has no name".
    std::string title;
    std::string artist;
    std::string album;
    std::int64_t duration_ms = 0;

    /// Content fingerprint and statistics aggregation key, filled from the
    /// library alongside the display fields and stored nowhere.
    ///
    /// The player needs them to write a play record, and reading them from the
    /// entry it is already holding beats opening a second library connection
    /// just to ask "what did I just play".  Empty when there is no library row,
    /// which is also when a play cannot be recorded at all.
    std::string fingerprint;
    std::string work_key;
};

class MP3_API PlayQueue {
public:
    PlayQueue();
    ~PlayQueue();

    PlayQueue(const PlayQueue&) = delete;
    PlayQueue& operator=(const PlayQueue&) = delete;

    /// Drop every entry and reset the cursor and the shuffle order.
    void clear();

    /// Replace the contents with plain paths, all marked User and given fresh
    /// uids.  The cursor is left at -1 (nothing selected); the caller picks a
    /// starting point with set_current().
    void set_items(std::vector<std::string> paths);

    /// Replace the contents, keeping the uids and origins the caller supplied.
    void set_entries(std::vector<QueueEntry> entries);

    [[nodiscard]] bool empty() const noexcept;
    [[nodiscard]] std::size_t size() const noexcept;

    /// Absolute path of entry `index`.  Precondition: index < size().
    [[nodiscard]] const std::string& at(std::size_t index) const;

    /// Full entry `index`.  Precondition: index < size().
    [[nodiscard]] const QueueEntry& entry_at(std::size_t index) const;

    /// All entries, in list order (not play order).
    [[nodiscard]] const std::vector<QueueEntry>& entries() const noexcept;

    /// Index of the playing entry, or -1 when nothing is selected.
    [[nodiscard]] std::int64_t current() const noexcept;
    void set_current(std::int64_t index) noexcept;

    [[nodiscard]] RepeatMode repeat() const noexcept;
    void set_repeat(RepeatMode mode) noexcept;

    [[nodiscard]] bool shuffle() const noexcept;
    void set_shuffle(bool enabled) noexcept;

    /// Generate a fresh shuffle order, keeping the current entry first so the
    /// track that is playing does not jump.
    void reshuffle();

    /// Insert `entry` so that it plays after the current one.  Returns its index.
    ///
    /// This is what "play next" means: the entry goes *into the middle* of the
    /// queue, not at the end -- appending it would make the button mean "add to
    /// queue", and the user pressing it expects to hear the song next.
    std::int64_t insert_after_current(QueueEntry entry);

    /// Add `entry` at the end of the queue, leaving the cursor alone.  Returns
    /// its index.  Distinct from insert_after_current() because "add to queue"
    /// and "play next" are different buttons that must not be the same call.
    std::int64_t append(QueueEntry entry);

    /// Remove entry `index`.  Entries after it shift down; if the removed entry
    /// was the current one, nothing is current afterwards.
    void remove_at(std::size_t index);

    /// Index to play after the current one, or -1 when playback should stop.
    ///
    /// `manual` distinguishes the next-track button from the track ending by
    /// itself: repeat-one repeats on its own, but a user who presses "next"
    /// plainly wants the next track, not the same song again.
    [[nodiscard]] std::int64_t next(bool manual) noexcept;

    /// Index to play before the current one, or -1 when there is none.
    [[nodiscard]] std::int64_t previous() noexcept;

private:
    void rebuild_order();
    void advance_round();
    /// Erase items_[index], keeping order_ a valid permutation and moving the
    /// cursor/current along with the shift.  current_ becomes -1 if it pointed at
    /// the removed entry; callers that are moving somewhere else set it after.
    void erase_item(std::size_t index);
    [[nodiscard]] std::int64_t index_of_uid(const std::string& uid) const noexcept;

    std::vector<QueueEntry> items_;
    /// Play order as indices into items_.  Identity order when shuffle is off.
    std::vector<std::size_t> order_;
    /// Where the cursor sits inside order_ (not inside items_ -- with shuffle on
    /// those two are different, and conflating them is exactly the bug that
    /// makes "previous" jump to an unrelated track).
    std::int64_t cursor_ = 0;
    std::int64_t current_ = -1;
    RepeatMode repeat_ = RepeatMode::Off;
    bool shuffle_ = false;
};

}  // namespace mp3

#endif  // MP3_PLAY_QUEUE_H_
