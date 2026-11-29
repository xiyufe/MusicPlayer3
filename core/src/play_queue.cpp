// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

#include "mp3/play_queue.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <numeric>
#include <random>

namespace mp3 {
namespace {

// Position of `index` in `order`, or -1 when it is not there.
std::int64_t position_of(const std::vector<std::size_t>& order, std::size_t index)
{
    const auto it = std::find(order.begin(), order.end(), index);
    if (it == order.end()) return -1;
    return static_cast<std::int64_t>(it - order.begin());
}

// Entry identity, minted here when the caller has none to offer.  It only has to
// be unique within one queue and stable across a save/restore round trip, so a
// per-process counter plus a random tie-breaker is enough -- and it keeps this
// module from depending on the playlist store for a uuid.
std::string mint_uid()
{
    static std::atomic<std::uint64_t> counter{0};
    static thread_local std::mt19937_64 rng{std::random_device{}()};
    const std::uint64_t seq = counter.fetch_add(1, std::memory_order_relaxed);
    const std::uint64_t salt = rng();
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "q%08llx%08llx",
                  static_cast<unsigned long long>(salt & 0xFFFFFFFFull),
                  static_cast<unsigned long long>(seq & 0xFFFFFFFFull));
    return buffer;
}

}  // namespace

const char* origin_name(QueueOrigin origin) noexcept
{
    switch (origin) {
        case QueueOrigin::User: return "user";
        case QueueOrigin::PlayNext: return "play_next";
        case QueueOrigin::Context: return "context";
        case QueueOrigin::Shuffle: return "shuffle";
    }
    return "user";
}

bool parse_origin(std::string_view text, QueueOrigin& out) noexcept
{
    if (text == "user") { out = QueueOrigin::User; return true; }
    if (text == "play_next") { out = QueueOrigin::PlayNext; return true; }
    if (text == "context") { out = QueueOrigin::Context; return true; }
    if (text == "shuffle") { out = QueueOrigin::Shuffle; return true; }
    return false;
}

PlayQueue::PlayQueue() = default;
PlayQueue::~PlayQueue() = default;

void PlayQueue::clear()
{
    items_.clear();
    order_.clear();
    current_ = -1;
    cursor_ = 0;
}

void PlayQueue::set_items(std::vector<std::string> paths)
{
    std::vector<QueueEntry> entries;
    entries.reserve(paths.size());
    for (std::string& path : paths) {
        QueueEntry entry;
        entry.uid = mint_uid();
        entry.path = std::move(path);
        entry.origin = QueueOrigin::User;
        entries.push_back(std::move(entry));
    }
    set_entries(std::move(entries));
}

void PlayQueue::set_entries(std::vector<QueueEntry> entries)
{
    items_ = std::move(entries);
    for (QueueEntry& entry : items_) {
        if (entry.uid.empty()) entry.uid = mint_uid();
    }
    current_ = -1;
    rebuild_order();
}

bool PlayQueue::empty() const noexcept { return items_.empty(); }

std::size_t PlayQueue::size() const noexcept { return items_.size(); }

const std::string& PlayQueue::at(std::size_t index) const { return items_[index].path; }

const QueueEntry& PlayQueue::entry_at(std::size_t index) const { return items_[index]; }

const std::vector<QueueEntry>& PlayQueue::entries() const noexcept { return items_; }

std::int64_t PlayQueue::current() const noexcept
{
    if (current_ < 0 || current_ >= static_cast<std::int64_t>(items_.size()))
        return -1;
    return current_;
}

void PlayQueue::set_current(std::int64_t index) noexcept
{
    if (index < 0 || index >= static_cast<std::int64_t>(items_.size())) {
        current_ = -1;
        return;
    }
    current_ = index;
    // Keep the cursor consistent with the shuffle order.  The entry stays where
    // the order put it; we just move the cursor to it.
    const std::int64_t pos = position_of(order_, static_cast<std::size_t>(index));
    if (pos >= 0) cursor_ = pos;
}

RepeatMode PlayQueue::repeat() const noexcept { return repeat_; }

void PlayQueue::set_repeat(RepeatMode mode) noexcept { repeat_ = mode; }

bool PlayQueue::shuffle() const noexcept { return shuffle_; }

void PlayQueue::set_shuffle(bool enabled) noexcept
{
    if (shuffle_ == enabled) return;
    shuffle_ = enabled;
    rebuild_order();
}

void PlayQueue::rebuild_order()
{
    order_.resize(items_.size());
    std::iota(order_.begin(), order_.end(), std::size_t{0});
    cursor_ = 0;

    if (shuffle_ && !order_.empty()) {
        reshuffle();
        return;
    }

    // Unshuffled: the cursor follows the playing entry so that turning shuffle
    // off mid-track does not silently change which track is "current".
    if (current_ >= 0) {
        const std::int64_t pos = position_of(order_, static_cast<std::size_t>(current_));
        if (pos >= 0) cursor_ = pos;
    }
}

void PlayQueue::reshuffle()
{
    if (order_.empty()) return;

    // The playing entry stays put: reshuffling is something the user asks for
    // while listening, and yanking the current track out from under them would
    // skip the song they are in the middle of.
    const std::int64_t keep = current();
    std::vector<std::size_t> rest;
    rest.reserve(order_.size());
    for (std::size_t i = 0; i < items_.size(); ++i) {
        if (static_cast<std::int64_t>(i) != keep) rest.push_back(i);
    }

    // A fixed-seed engine would give the same "random" order every launch; the
    // seed comes from the system so two runs actually differ.
    static thread_local std::mt19937 rng{std::random_device{}()};
    std::shuffle(rest.begin(), rest.end(), rng);

    order_.clear();
    order_.reserve(items_.size());
    if (keep >= 0) order_.push_back(static_cast<std::size_t>(keep));
    order_.insert(order_.end(), rest.begin(), rest.end());
    cursor_ = 0;
}

void PlayQueue::advance_round()
{
    // A full pass finished.  With shuffle on, a fresh order is generated so the
    // next lap is not the same sequence again; the just-finished track is kept
    // out of the front slot so it does not immediately repeat.
    if (shuffle_) {
        const std::int64_t keep = current();
        std::vector<std::size_t> rest;
        rest.reserve(order_.size());
        for (std::size_t i = 0; i < items_.size(); ++i) {
            if (static_cast<std::int64_t>(i) != keep) rest.push_back(i);
        }
        static thread_local std::mt19937 rng{std::random_device{}()};
        std::shuffle(rest.begin(), rest.end(), rng);
        order_ = std::move(rest);
        cursor_ = 0;
        current_ = order_.empty() ? -1 : static_cast<std::int64_t>(order_.front());
        return;
    }
    cursor_ = 0;
    if (!order_.empty()) current_ = static_cast<std::int64_t>(order_.front());
}

std::int64_t PlayQueue::index_of_uid(const std::string& uid) const noexcept
{
    for (std::size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].uid == uid) return static_cast<std::int64_t>(i);
    }
    return -1;
}

void PlayQueue::erase_item(std::size_t index)
{
    if (index >= items_.size()) return;

    items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(index));

    // Keep order_ a valid permutation of the remaining entries: drop the removed
    // one and shift every later index down by one.
    order_.erase(std::remove(order_.begin(), order_.end(), index), order_.end());
    for (std::size_t& value : order_) {
        if (value > index) --value;
    }

    if (current_ == static_cast<std::int64_t>(index)) {
        current_ = -1;
    } else if (current_ > static_cast<std::int64_t>(index)) {
        --current_;
    }

    if (current_ >= 0) {
        const std::int64_t pos = position_of(order_, static_cast<std::size_t>(current_));
        cursor_ = pos >= 0 ? pos : 0;
    } else {
        cursor_ = 0;
    }
}

std::int64_t PlayQueue::insert_after_current(QueueEntry entry)
{
    if (entry.uid.empty()) entry.uid = mint_uid();

    // Nothing is playing: "play next" has no anchor, so the entry simply joins
    // the queue at the end.  Pretending otherwise would put it in front of a
    // queue the user never started.
    if (current() < 0) {
        items_.push_back(std::move(entry));
        order_.push_back(items_.size() - 1);
        return static_cast<std::int64_t>(items_.size()) - 1;
    }

    const auto index = static_cast<std::size_t>(current_ + 1);
    items_.insert(items_.begin() + static_cast<std::ptrdiff_t>(index), std::move(entry));

    // The new entry sits at list position `index`; every later item moved up.
    for (std::size_t& value : order_) {
        if (value >= index) ++value;
    }

    // And in play order it goes directly after the current entry, which is what
    // makes it play next even when shuffle is on.
    const std::int64_t pos = position_of(order_, static_cast<std::size_t>(current_));
    const auto insertion = pos >= 0 ? static_cast<std::size_t>(pos + 1) : order_.size();
    order_.insert(order_.begin() + static_cast<std::ptrdiff_t>(insertion), index);
    cursor_ = pos >= 0 ? static_cast<std::int64_t>(pos) : 0;

    return static_cast<std::int64_t>(index);
}

void PlayQueue::remove_at(std::size_t index) { erase_item(index); }

std::int64_t PlayQueue::append(QueueEntry entry)
{
    if (entry.uid.empty()) entry.uid = mint_uid();

    items_.push_back(std::move(entry));
    // Appending at the end of the list is also the end of the play order: the
    // entry is only reachable once everything ahead of it has played.
    order_.push_back(items_.size() - 1);

    // With shuffle on, `order_` is a permutation built earlier, and pushing to
    // its tail keeps it one.  Nothing else moves, so the cursor still points at
    // the same entry.
    return static_cast<std::int64_t>(items_.size()) - 1;
}

std::int64_t PlayQueue::next(bool manual) noexcept
{
    if (order_.empty()) return -1;

    // Repeat-one means "play this again when it ends".  A deliberate press of
    // the next button is an instruction to move on; honouring repeat-one there
    // would make the button look broken.
    if (repeat_ == RepeatMode::One && !manual) {
        current_ = static_cast<std::int64_t>(order_[static_cast<std::size_t>(cursor_)]);
        return current_;
    }

    std::int64_t target = -1;
    if (cursor_ + 1 < static_cast<std::int64_t>(order_.size())) {
        target = static_cast<std::int64_t>(order_[static_cast<std::size_t>(cursor_ + 1)]);
    } else if (repeat_ == RepeatMode::All) {
        // A one-shot that was the last entry is consumed before the lap wraps,
        // otherwise it would be carried into the next round.
        const std::int64_t leaving = current();
        if (leaving >= 0 && items_[static_cast<std::size_t>(leaving)].origin == QueueOrigin::PlayNext)
            erase_item(static_cast<std::size_t>(leaving));
        if (order_.empty()) return -1;
        advance_round();
        return current();
    } else {
        return -1;
    }

    // Moving off a "play next" entry is the moment it was kept for, so it goes
    // away now.  It stays visible while it plays -- dropping it on start would
    // make the entry vanish from under the user's eyes before it had played.
    const std::int64_t leaving = current();
    if (leaving >= 0 && items_[static_cast<std::size_t>(leaving)].origin == QueueOrigin::PlayNext) {
        erase_item(static_cast<std::size_t>(leaving));
        if (target > leaving) --target;
    }

    current_ = target;
    const std::int64_t pos = position_of(order_, static_cast<std::size_t>(target));
    cursor_ = pos >= 0 ? pos : cursor_;
    return current_;
}

std::int64_t PlayQueue::previous() noexcept
{
    if (order_.empty()) return -1;

    // Going back does not consume a one-shot entry: the user overrode the
    // forward motion, so the entry they skipped past has not been "used up".
    if (cursor_ > 0) {
        --cursor_;
        current_ = static_cast<std::int64_t>(order_[static_cast<std::size_t>(cursor_)]);
        return current_;
    }

    if (repeat_ == RepeatMode::All) {
        cursor_ = static_cast<std::int64_t>(order_.size()) - 1;
        current_ = static_cast<std::int64_t>(order_[static_cast<std::size_t>(cursor_)]);
        return current_;
    }

    // At the top of the queue with repeat off there is nothing before this, so
    // the caller should restart the current track instead of stopping.
    return -1;
}

}  // namespace mp3
