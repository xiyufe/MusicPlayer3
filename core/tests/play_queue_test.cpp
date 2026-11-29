// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// PlayQueue tests.
//
// The cases worth writing down are the ones where a plausible implementation
// looks right in a two-track demo and falls apart in real use:
//
//   * shuffle must produce a *saved order*, so that previous() walks back along
//     the order you actually heard instead of picking another random track;
//   * repeat-one must not swallow an explicit "next" press -- a next button that
//     replays the same song reads as broken;
//   * turning shuffle on must not skip the track that is currently playing.

#include <cstdio>
#include <string>
#include <vector>

#include "mp3/play_queue.h"

namespace {

int g_failures = 0;

void check(bool condition, const char* what)
{
    if (!condition) {
        std::printf("  FAIL  %s\n", what);
        ++g_failures;
    } else {
        std::printf("  ok    %s\n", what);
    }
}

void check_int(const char* what, long long actual, long long expected)
{
    if (actual == expected) {
        std::printf("  ok    %s\n", what);
    } else {
        std::printf("  FAIL  %s (got %lld, want %lld)\n", what, actual, expected);
        ++g_failures;
    }
}

std::vector<std::string> make_items(int count)
{
    std::vector<std::string> items;
    items.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) items.push_back("track" + std::to_string(i));
    return items;
}

// PlayQueue is deliberately non-copyable (it owns an ordering that is expensive
// to duplicate by accident), so fill in place rather than returning by value.
void fill(mp3::PlayQueue& queue, int count)
{
    queue.set_items(make_items(count));
}

// A queue entry with identity, a path and a reason for being there.  Spelled out
// rather than brace-initialised: QueueEntry is no longer a three-field aggregate,
// and a partial braced init zero-fills the rest without saying so.
mp3::QueueEntry entry(const char* uid, const char* path, mp3::QueueOrigin origin)
{
    mp3::QueueEntry e;
    e.uid = uid;
    e.path = path;
    e.origin = origin;
    return e;
}

// A "play next" entry.  Spelled out rather than brace-initialised: QueueEntry
// grew a track_id and lost its role as a plain aggregate, and a partial braced
// init silently zero-fills the rest.
mp3::QueueEntry play_next_entry()
{
    mp3::QueueEntry entry;
    entry.uid = "shot";
    entry.path = "shot.mp3";
    entry.origin = mp3::QueueOrigin::PlayNext;
    return entry;
}

void test_basics()
{
    std::printf("[basics]\n");

    mp3::PlayQueue queue;
    check(queue.empty(), "a fresh queue is empty");
    check_int("fresh queue has no current entry", queue.current(), -1);
    check_int("next on an empty queue is -1", queue.next(false), -1);
    check_int("previous on an empty queue is -1", queue.previous(), -1);

    fill(queue, 3);
    check_int("size after set_items", static_cast<long long>(queue.size()), 3);
    check(!queue.empty(), "queue is not empty after set_items");
    check_int("set_items leaves the cursor unset", queue.current(), -1);

    queue.set_current(1);
    check_int("set_current sticks", queue.current(), 1);
    check_int("at() returns the path", queue.at(1) == "track1" ? 1 : 0, 1);

    queue.set_current(99);
    check_int("out-of-range set_current clears the cursor", queue.current(), -1);

    queue.clear();
    check(queue.empty(), "clear empties the queue");
    check_int("clear resets the cursor", queue.current(), -1);
}

void test_sequential_next_previous()
{
    std::printf("[sequential]\n");

    mp3::PlayQueue queue;
    fill(queue, 4);
    queue.set_current(0);

    check_int("next from 0", queue.next(false), 1);
    check_int("next from 1", queue.next(false), 2);
    check_int("next from 2", queue.next(false), 3);

    // Repeat off: the end of the list stops playback rather than wrapping.
    check_int("next past the end is -1 with repeat off", queue.next(false), -1);
    check_int("the cursor stays on the last entry", queue.current(), 3);

    check_int("previous from 3", queue.previous(), 2);
    check_int("previous from 2", queue.previous(), 1);
    check_int("previous from 1", queue.previous(), 0);
    check_int("previous at the top is -1 with repeat off", queue.previous(), -1);
    check_int("the cursor stays on the first entry", queue.current(), 0);
}

void test_repeat_all()
{
    std::printf("[repeat all]\n");

    mp3::PlayQueue queue;
    fill(queue, 3);
    queue.set_repeat(mp3::RepeatMode::All);
    queue.set_current(0);

    check_int("repeat all: next 0->1", queue.next(false), 1);
    check_int("repeat all: next 1->2", queue.next(false), 2);
    check_int("repeat all: next 2 wraps to 0", queue.next(false), 0);
    check_int("repeat all: previous at 0 wraps to 2", queue.previous(), 2);
}

void test_repeat_one()
{
    std::printf("[repeat one]\n");

    mp3::PlayQueue queue;
    fill(queue, 3);
    queue.set_repeat(mp3::RepeatMode::One);
    queue.set_current(1);

    check_int("repeat one: end of track repeats it", queue.next(false), 1);
    check_int("repeat one: still on the same entry", queue.current(), 1);

    // The button must not look broken: an explicit press moves on.
    check_int("repeat one: manual next moves on", queue.next(true), 2);
}

void test_shuffle_is_a_saved_order()
{
    std::printf("[shuffle]\n");

    mp3::PlayQueue queue;
    fill(queue, 8);
    queue.set_current(3);
    check_int("current before enabling shuffle", queue.current(), 3);

    queue.set_shuffle(true);
    check_int("enabling shuffle keeps the playing track", queue.current(), 3);

    // Walk the whole order and remember it; previous() must retrace that exact
    // path rather than draw a second random sequence.
    std::vector<long long> forward;
    forward.push_back(queue.current());
    for (int i = 0; i < 7; ++i) {
        const long long step = queue.next(false);
        check(step >= 0, "shuffle next yields an entry");
        forward.push_back(step);
    }
    check_int("shuffle reaches the end of the order", queue.next(false), -1);

    // Every entry appears exactly once.
    std::vector<int> seen(8, 0);
    for (long long index : forward) seen[static_cast<std::size_t>(index)] += 1;
    bool all_once = true;
    for (int count : seen) all_once = all_once && count == 1;
    check(all_once, "shuffle visits every entry exactly once per round");

    // previous() retraces the same order.
    std::vector<long long> backward;
    for (int i = 0; i < 7; ++i) backward.push_back(queue.previous());
    bool retraces = true;
    for (int i = 0; i < 7; ++i) {
        retraces = retraces &&
                   backward[static_cast<std::size_t>(i)] ==
                       forward[static_cast<std::size_t>(6 - i)];
    }
    check(retraces, "shuffle previous() retraces the same order");
}

void test_shuffle_deterministic_within_a_round()
{
    std::printf("[shuffle stability]\n");

    mp3::PlayQueue queue;
    fill(queue, 12);
    queue.set_current(0);
    queue.set_shuffle(true);

    // Walking forward from the same starting point twice must agree: the order
    // is stored, not regenerated per call.  A "pick a random track each time"
    // implementation fails this immediately.
    const long long start = queue.current();
    std::vector<long long> first;
    for (int i = 0; i < 11; ++i) first.push_back(queue.next(false));

    queue.set_current(start);
    check_int("rewinding to the head of the order", queue.current(), start);
    std::vector<long long> second;
    for (int i = 0; i < 11; ++i) second.push_back(queue.next(false));

    check(first == second, "the shuffle order is stored, not re-rolled per call");
}

void test_shuffle_off_restores_sequence()
{
    std::printf("[shuffle off]\n");

    mp3::PlayQueue queue;
    fill(queue, 6);
    queue.set_current(2);
    queue.set_shuffle(true);
    (void)queue.next(false);
    queue.set_shuffle(false);

    // Off means sequential again, and the cursor must sit on the entry that is
    // playing -- not at index 0, which would make "next" jump backwards.
    const long long now = queue.current();
    check(now >= 0, "shuffle off keeps a valid current entry");
    const long long after = queue.next(false);
    if (now + 1 < 6) {
        check_int("shuffle off: next follows the list order", after, now + 1);
    } else {
        check_int("shuffle off: next past the end is -1", after, -1);
    }
}

void test_single_item()
{
    std::printf("[single item]\n");

    mp3::PlayQueue queue;
    fill(queue, 1);
    queue.set_current(0);

    check_int("one item, repeat off: next stops", queue.next(false), -1);
    queue.set_repeat(mp3::RepeatMode::All);
    check_int("one item, repeat all: next repeats it", queue.next(false), 0);
    queue.set_repeat(mp3::RepeatMode::One);
    check_int("one item, repeat one: next repeats it", queue.next(false), 0);
}

void test_reshuffle_keeps_current()
{
    std::printf("[reshuffle]\n");

    mp3::PlayQueue queue;
    fill(queue, 10);
    queue.set_current(4);
    queue.set_shuffle(true);
    const long long before = queue.current();

    queue.reshuffle();
    check_int("reshuffle keeps the playing entry", queue.current(), before);
}

// Entries carry identity and a reason for being in the queue.  Both matter:
// without a uid a removal cannot be expressed ("remove entry 3" means something
// different after anything shifts), and the origin is what decides whether the
// entry survives being played.
void test_entries_carry_identity_and_origin()
{
    std::printf("[entries]\n");

    std::vector<mp3::QueueEntry> entries;
    entries.push_back(entry("u1", "a.mp3", mp3::QueueOrigin::User));
    entries.push_back(entry("u2", "b.mp3", mp3::QueueOrigin::PlayNext));
    entries.push_back(entry("u3", "c.mp3", mp3::QueueOrigin::Context));

    mp3::PlayQueue queue;
    queue.set_entries(entries);

    check_int("set_entries keeps the count", static_cast<long long>(queue.size()), 3);
    check(queue.entry_at(0).uid == "u1", "the uid survives set_entries");
    check(queue.entry_at(1).path == "b.mp3", "the path survives set_entries");
    check(queue.entry_at(1).origin == mp3::QueueOrigin::PlayNext,
          "the origin survives set_entries");
    check(queue.current() < 0, "set_entries leaves the cursor unset");

    // A bare path has no identity to offer, so one is minted -- and it must not
    // be empty, because an empty uid would collide with every other empty one.
    mp3::PlayQueue minted;
    fill(minted, 3);
    check(!minted.entry_at(0).uid.empty(), "set_items mints a uid");
    check(minted.entry_at(0).uid != minted.entry_at(1).uid, "minted uids differ");
    check(minted.entry_at(0).origin == mp3::QueueOrigin::User,
          "set_items marks entries as user origin");
}

void test_origin_round_trip()
{
    std::printf("[origin names]\n");

    // These strings are the on-disk spelling from the data model; a typo here
    // would silently reinterpret a restored queue, so they are pinned.
    check(std::string(mp3::origin_name(mp3::QueueOrigin::User)) == "user", "user");
    check(std::string(mp3::origin_name(mp3::QueueOrigin::PlayNext)) == "play_next", "play_next");
    check(std::string(mp3::origin_name(mp3::QueueOrigin::Context)) == "context", "context");
    check(std::string(mp3::origin_name(mp3::QueueOrigin::Shuffle)) == "shuffle", "shuffle");

    for (const mp3::QueueOrigin origin :
         {mp3::QueueOrigin::User, mp3::QueueOrigin::PlayNext,
          mp3::QueueOrigin::Context, mp3::QueueOrigin::Shuffle}) {
        mp3::QueueOrigin parsed = mp3::QueueOrigin::Shuffle;
        const bool ok = mp3::parse_origin(mp3::origin_name(origin), parsed);
        check(ok && parsed == origin, "parse_origin accepts what origin_name writes");
    }

    mp3::QueueOrigin ignored = mp3::QueueOrigin::User;
    check(!mp3::parse_origin("playnext", ignored),
          "parse_origin rejects an unknown name");
}

// "Play next" means the entry goes into the middle of the queue.  Appending it
// would make the button mean "add to queue", which is a different action, and
// the difference is invisible until the queue is longer than one song.
void test_play_next_inserts_in_the_middle()
{
    std::printf("[play next]\n");

    mp3::PlayQueue queue;
    fill(queue, 4);
    queue.set_current(0);

    const std::int64_t inserted =
        queue.insert_after_current(play_next_entry());
    check_int("insert lands right after the current entry", inserted, 1);
    check_int("the queue grew", static_cast<long long>(queue.size()), 5);
    check(queue.at(1) == "shot.mp3", "the inserted entry is where it was inserted");
    check(queue.at(2) == "track1", "the displaced entries shifted, not vanished");

    // The point of the whole exercise: the next call must yield the one-shot.
    const std::int64_t after = queue.next(true);
    check_int("next plays the one-shot", after, 1);
    check(queue.at(static_cast<std::size_t>(after)) == "shot.mp3", "the one-shot is now current");

    // And once it has played, it is gone -- the queue is one entry shorter and
    // the entry that used to follow the original track follows it again.
    const std::int64_t following = queue.next(false);
    check_int("advancing consumes the one-shot", static_cast<long long>(queue.size()), 4);
    check(queue.at(static_cast<std::size_t>(following)) == "track1",
          "what follows is the entry after the original");
}

void test_play_next_with_shuffle_on()
{
    std::printf("[play next under shuffle]\n");

    mp3::PlayQueue queue;
    fill(queue, 6);
    queue.set_current(2);
    queue.set_shuffle(true);

    queue.insert_after_current(play_next_entry());
    const std::int64_t after = queue.next(true);

    // Under shuffle the list order and the play order disagree, so this is the
    // case where "insert at index current+1" is not enough on its own.
    check(queue.at(static_cast<std::size_t>(after)) == "shot.mp3",
          "shuffle still plays the one-shot next");
}

void test_remove_at()
{
    std::printf("[remove]\n");

    mp3::PlayQueue queue;
    fill(queue, 4);
    queue.set_current(2);

    queue.remove_at(1);
    check_int("the queue shrank", static_cast<long long>(queue.size()), 3);
    check(queue.at(1) == "track2", "the right entry was removed");
    check_int("the current entry followed the shift", queue.current(), 1);

    // Removing what is playing leaves nothing current; the caller then decides
    // where to go.  Leaving a stale index behind would play the wrong file.
    queue.remove_at(1);
    check(queue.current() < 0, "removing the current entry clears it");

    queue.remove_at(99);
    check_int("removing out of range is ignored", static_cast<long long>(queue.size()), 2);
}

// An entry that is only supposed to play once must not leak into the next lap:
// with repeat-all on, reaching the end of the queue is exactly the moment the
// one-shot has been used up.
void test_play_next_is_not_carried_into_the_next_round()
{
    std::printf("[play next at the end of a round]\n");

    mp3::PlayQueue queue;
    fill(queue, 1);
    queue.set_current(0);
    queue.set_repeat(mp3::RepeatMode::All);

    queue.insert_after_current(play_next_entry());
    check_int("one-shot inserted", static_cast<long long>(queue.size()), 2);

    const std::int64_t shot = queue.next(false);
    check(queue.at(static_cast<std::size_t>(shot)) == "shot.mp3", "the one-shot plays");

    // Next lap: the one-shot is consumed and only the real entry remains.
    (void)queue.next(false);
    (void)queue.next(false);
    check_int("the one-shot does not survive the lap", static_cast<long long>(queue.size()), 1);
    check(queue.at(0) == "track0", "the remaining entry is the real one");
}

// Going back is an override: the one-shot has not been "used up" by stepping
// over it, so it must still be there to return to.
void test_previous_does_not_consume_a_one_shot()
{
    std::printf("[play next and previous]\n");

    mp3::PlayQueue queue;
    fill(queue, 3);
    queue.set_current(0);
    queue.insert_after_current(play_next_entry());

    const std::int64_t shot = queue.next(true);
    check(queue.at(static_cast<std::size_t>(shot)) == "shot.mp3", "the one-shot is playing");

    const std::int64_t back = queue.previous();
    check_int("previous goes back to where the one-shot was inserted after", back, 0);
    check_int("previous did not consume the one-shot", static_cast<long long>(queue.size()), 4);
}

}  // namespace

int main()
{
    std::printf("MusicPlayer3 play queue test\n");

    test_basics();
    test_sequential_next_previous();
    test_repeat_all();
    test_repeat_one();
    test_shuffle_is_a_saved_order();
    test_shuffle_deterministic_within_a_round();
    test_shuffle_off_restores_sequence();
    test_single_item();
    test_reshuffle_keeps_current();
    test_entries_carry_identity_and_origin();
    test_origin_round_trip();
    test_play_next_inserts_in_the_middle();
    test_play_next_with_shuffle_on();
    test_remove_at();
    test_play_next_is_not_carried_into_the_next_round();
    test_previous_does_not_consume_a_one_shot();

    std::printf("\n%s (%d failure%s)\n", g_failures == 0 ? "PASSED" : "FAILED",
                g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
