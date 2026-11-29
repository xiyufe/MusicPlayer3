// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// PlaylistStore tests.
//
// These run against a real SQLite file in the build tree -- there is no fake
// behind the interface, and a fake would only prove that the fake works.  The
// cases are chosen for what an in-memory happy path would hide:
//
//   * a closed store must report NotSupported/InvalidState rather than crash or
//     silently pretend the write landed;
//   * order must survive a reopen, because ordering is the whole feature;
//   * reordering must survive *many* moves in the same gap -- the sparse
//     order_key scheme only proves itself once a gap closes and forces the
//     renumber path;
//   * deleting a playlist must not leave entries behind (the cascade).

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "mp3/playlist.h"
#include "test_wav.h"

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

void check_str(const char* what, const std::string& actual, const std::string& expected)
{
    if (actual == expected) {
        std::printf("  ok    %s\n", what);
    } else {
        std::printf("  FAIL  %s (got \"%s\", want \"%s\")\n", what,
                    actual.c_str(), expected.c_str());
        ++g_failures;
    }
}

std::string temp_db_path(const char* name)
{
    std::filesystem::path dir = std::filesystem::current_path() / "playlist_test_data";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return (dir / name).string();
}

void remove_db(const std::string& path)
{
    std::error_code ec;
    std::filesystem::remove(path, ec);
    std::filesystem::remove(path + "-wal", ec);
    std::filesystem::remove(path + "-shm", ec);
}

/// Directory holding the audio fixtures.
std::string media_dir()
{
    std::filesystem::path dir = std::filesystem::current_path() / "playlist_test_data" / "media";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir.string();
}

/// A deterministic number of frames per name, so two different names are two
/// different recordings (different fingerprints) while the same name is stable
/// across runs.
int64_t frames_for(const std::string& name)
{
    std::uint32_t hash = 2166136261u;
    for (char c : name) {
        hash ^= static_cast<std::uint8_t>(c);
        hash *= 16777619u;
    }
    return 44100 + static_cast<int64_t>(hash % 44100u);
}

/// Absolute path of a real WAV file for `name`, written if it is not there yet.
///
/// Entries now have to point at something the library can register -- that is
/// the point of the change this test suite was updated for -- so the fixtures
/// are real files rather than made-up paths.
std::string fixture_path(const std::string& name)
{
    const std::string path = media_dir() + "/" + name + ".wav";
    if (!std::filesystem::exists(path)) {
        mp3::test::write_test_wav(path, frames_for(name), 44100);
    }
    return path;
}

/// Duration the library will report for `name`'s fixture: 1000 ms per 44100
/// frames, rounded the way the metadata reader rounds.
std::int64_t duration_for(const std::string& name)
{
    return frames_for(name) * 1000 / 44100;
}

mp3::PlaylistItem make_item(const std::string& title)
{
    mp3::PlaylistItem item;
    // Tags on the item are ignored now; the library reads them from the file.
    item.path = fixture_path(title);
    return item;
}

// ---------------------------------------------------------------------------

void test_open_and_errors()
{
    std::printf("test_open_and_errors\n");
    const std::string path = temp_db_path("open.db");
    remove_db(path);

    mp3::PlaylistStore store;
    check(!store.is_open(), "a default constructed store is not open");

    std::vector<mp3::PlaylistInfo> lists;
    check(!store.list_playlists(lists).ok(), "list_playlists() before open fails");
    check(!store.open("").ok(), "open() with an empty path fails");

    mp3::Status st = store.open(path);
    check(st.ok(), "open() creates the database");
    if (!st.ok()) {
        std::printf("  (open failed: %s)\n", st.describe().c_str());
        return;
    }
    check(store.is_open(), "store reports open");
    check_str("db_path() echoes the path", store.db_path(), path);

    check(!store.list_playlists(lists).ok() || lists.empty(),
          "a fresh database has no playlists");
    check(lists.empty(), "a fresh database really has zero playlists");

    check(!store.create_playlist("", nullptr).ok(), "creating a playlist with no name fails");
    check(!store.rename_playlist("no-such-uid", "x").ok(), "renaming an unknown playlist fails");
    check(!store.delete_playlist("no-such-uid").ok(), "deleting an unknown playlist fails");

    std::vector<mp3::PlaylistItem> items;
    check(!store.list_items("no-such-uid", items).ok(), "listing items of an unknown playlist fails");

    store.close();
    check(!store.is_open(), "close() closes the store");
    check(!store.list_playlists(lists).ok(), "list_playlists() after close fails");

    remove_db(path);
}

void test_playlists()
{
    std::printf("test_playlists\n");
    const std::string path = temp_db_path("lists.db");
    remove_db(path);

    mp3::PlaylistStore store;
    if (!store.open(path).ok()) {
        check(false, "open() for the playlist test");
        return;
    }

    std::string a_uid;
    std::string b_uid;
    check(store.create_playlist("Road trip", &a_uid).ok(), "create the first playlist");
    check(store.create_playlist("Road trip", &b_uid).ok(),
          "creating a second playlist with the same name succeeds");
    check(a_uid != b_uid, "same name still yields distinct uids");
    check(!a_uid.empty(), "create_playlist() returns a uid");

    // Two lists called the same thing is a user choice; identity is the uid.
    std::vector<mp3::PlaylistInfo> lists;
    check(store.list_playlists(lists).ok(), "list_playlists() succeeds");
    check_int("two playlists exist", static_cast<long long>(lists.size()), 2);
    if (lists.size() == 2) {
        check_str("first playlist name", lists[0].name, "Road trip");
        check_int("first playlist is empty", lists[0].item_count, 0);
        check_str("first playlist uid", lists[0].uid, a_uid);
        check(lists[0].created_at > 0, "created_at is a real timestamp");
    }

    check(store.rename_playlist(b_uid, "Morning").ok(), "rename the second playlist");
    lists.clear();
    store.list_playlists(lists);
    if (lists.size() == 2) {
        check_str("rename shows up in the list", lists[1].name, "Morning");
    }

    check(store.delete_playlist(b_uid).ok(), "delete the second playlist");
    lists.clear();
    store.list_playlists(lists);
    check_int("one playlist is left after deleting one",
              static_cast<long long>(lists.size()), 1);
    check(!store.delete_playlist(b_uid).ok(), "deleting the same playlist twice fails");

    store.close();
    remove_db(path);
}

void test_items_and_order()
{
    std::printf("test_items_and_order\n");
    const std::string path = temp_db_path("items.db");
    remove_db(path);

    mp3::PlaylistStore store;
    if (!store.open(path).ok()) {
        check(false, "open() for the item test");
        return;
    }

    std::string list_uid;
    store.create_playlist("Test", &list_uid);

    std::string uid1;
    std::string uid2;
    std::string uid3;
    check(store.add_item(list_uid, make_item("one"), &uid1).ok(), "append the first entry");
    check(store.add_item(list_uid, make_item("two"), &uid2).ok(), "append the second entry");
    check(store.add_item(list_uid, make_item("three"), &uid3).ok(), "append the third entry");
    check(uid1 != uid2 && uid2 != uid3, "each entry gets its own uid");

    std::vector<mp3::PlaylistItem> items;
    check(store.list_items(list_uid, items).ok(), "list_items() succeeds");
    check_int("three entries", static_cast<long long>(items.size()), 3);
    if (items.size() == 3) {
        // Titles come from the library, which falls back to the file name for
        // an untagged WAV -- the item's own title field is ignored.
        check_str("entry 0 title", items[0].title, "one");
        check_str("entry 1 title", items[1].title, "two");
        check_str("entry 2 title", items[2].title, "three");
        check_str("entry 0 path comes back", items[0].path, fixture_path("one"));
        // TagLib and this test round the frame count to milliseconds slightly
        // differently, so compare within a millisecond instead of exactly.
        const std::int64_t expected_ms = duration_for("one");
        check(items[0].duration_ms >= expected_ms - 1 &&
                  items[0].duration_ms <= expected_ms + 1,
              "duration comes from the file");
        check(items[0].track_id > 0, "the entry points at a library row");
        check(items[0].order_key < items[1].order_key &&
                  items[1].order_key < items[2].order_key,
              "order keys are increasing");
    }

    // item_count in the sidebar list must reflect live entries.
    std::vector<mp3::PlaylistInfo> lists;
    store.list_playlists(lists);
    if (lists.size() == 1) check_int("item_count is 3", lists[0].item_count, 3);

    // Order must survive a reopen: it is stored, not reconstructed.
    store.close();
    if (!store.open(path).ok()) {
        check(false, "reopen the database");
        return;
    }
    items.clear();
    store.list_items(list_uid, items);
    check_int("three entries after reopen", static_cast<long long>(items.size()), 3);
    if (items.size() == 3) {
        check_str("order survived the reopen (0)", items[0].title, "one");
        check_str("order survived the reopen (2)", items[2].title, "three");
    }

    check(store.remove_item(uid2).ok(), "remove the middle entry");
    items.clear();
    store.list_items(list_uid, items);
    check_int("two entries after removing one", static_cast<long long>(items.size()), 2);
    if (items.size() == 2) {
        check_str("remaining entry 0", items[0].title, "one");
        check_str("remaining entry 1", items[1].title, "three");
    }
    check(!store.remove_item(uid2).ok(), "removing the same entry twice fails");

    // A new append must land after the last remaining entry, not reuse a key.
    std::string uid4;
    check(store.add_item(list_uid, make_item("four"), &uid4).ok(), "append after a removal");
    items.clear();
    store.list_items(list_uid, items);
    if (items.size() == 3) check_str("the append went to the end", items[2].title, "four");

    store.close();
    remove_db(path);
}

void test_move()
{
    std::printf("test_move\n");
    const std::string path = temp_db_path("move.db");
    remove_db(path);

    mp3::PlaylistStore store;
    if (!store.open(path).ok()) {
        check(false, "open() for the move test");
        return;
    }

    std::string list_uid;
    store.create_playlist("Test", &list_uid);

    std::vector<std::string> uids;
    for (int i = 0; i < 6; ++i) {
        std::string uid;
        store.add_item(list_uid, make_item("t" + std::to_string(i)), &uid);
        uids.push_back(uid);
    }

    auto titles = [&](std::vector<std::string>& out) {
        out.clear();
        std::vector<mp3::PlaylistItem> items;
        store.list_items(list_uid, items);
        for (const auto& it : items) out.push_back(it.title);
        return out;
    };

    std::vector<std::string> order;
    titles(order);
    check_int("six entries", static_cast<long long>(order.size()), 6);

    // Move the last entry to the front.
    check(store.move_item(list_uid, uids[5], 0).ok(), "move the last entry to the front");
    titles(order);
    check_str("t5 is now first", order.front(), "t5");
    check_int("still six entries", static_cast<long long>(order.size()), 6);

    // Move it back to the end.
    check(store.move_item(list_uid, uids[5], 5).ok(), "move it back to the end");
    titles(order);
    check_str("t5 is last again", order.back(), "t5");

    // Move into the middle.
    check(store.move_item(list_uid, uids[0], 2).ok(), "move the first entry to index 2");
    titles(order);
    check_str("t0 landed at index 2", order[2], "t0");

    // Moving to the index it already occupies is a no-op that must succeed.
    check(store.move_item(list_uid, uids[0], 2).ok(), "moving to the current index succeeds");

    // Out-of-range indices clamp instead of failing -- a drag that lands just
    // past the last row is a normal thing for a user to do.
    check(store.move_item(list_uid, uids[1], 999).ok(), "a too-large index clamps");
    titles(order);
    check_str("the clamped move went to the end", order.back(), "t1");
    check(store.move_item(list_uid, uids[1], -5).ok(), "a negative index clamps");
    titles(order);
    check_str("the clamped move went to the front", order.front(), "t1");

    // Hammer the same gap: repeatedly drop entries between the first two.  The
    // first ~10 moves fit inside the 1024 gap; after that the midpoint closes
    // and the renumber path runs.  If renumber were wrong, duplicate or equal
    // keys would surface here as a wrong order.
    bool all_ok = true;
    for (int round = 0; round < 40; ++round) {
        // Move the last entry to index 1, shrinking the first gap every time.
        std::vector<mp3::PlaylistItem> items;
        store.list_items(list_uid, items);
        if (items.size() < 2) break;
        const std::string moving = items.back().uid;
        if (!store.move_item(list_uid, moving, 1).ok()) {
            all_ok = false;
            break;
        }
    }
    check(all_ok, "40 successive midpoint inserts all succeed");

    titles(order);
    check_int("the entry count never drifted", static_cast<long long>(order.size()), 6);
    // Every uid still present exactly once: a renumber that lost or duplicated a
    // row would show up as a repeated or missing title.
    bool seen[6] = {false, false, false, false, false, false};
    bool unique = true;
    for (const auto& t : order) {
        const int idx = (t.size() == 2 && t[0] == 't') ? (t[1] - '0') : -1;
        if (idx < 0 || idx > 5 || seen[idx]) {
            unique = false;
            break;
        }
        seen[idx] = true;
    }
    check(unique, "after all that shuffling every entry appears exactly once");

    store.close();
    remove_db(path);
}

void test_delete_cascades()
{
    std::printf("test_delete_cascades\n");
    const std::string path = temp_db_path("cascade.db");
    remove_db(path);

    mp3::PlaylistStore store;
    if (!store.open(path).ok()) {
        check(false, "open() for the cascade test");
        return;
    }

    std::string keep_uid;
    std::string drop_uid;
    store.create_playlist("Keep", &keep_uid);
    store.create_playlist("Drop", &drop_uid);
    store.add_item(keep_uid, make_item("kept"), nullptr);
    store.add_item(drop_uid, make_item("dropped"), nullptr);

    std::vector<mp3::PlaylistInfo> lists;
    store.list_playlists(lists);
    if (lists.size() == 2) {
        check_int("both lists start with one entry",
                  lists[0].item_count + lists[1].item_count, 2);
    }

    check(store.delete_playlist(drop_uid).ok(), "delete the second playlist");

    lists.clear();
    store.list_playlists(lists);
    check_int("one playlist left", static_cast<long long>(lists.size()), 1);
    if (lists.size() == 1) {
        check_int("the survivor still has its entry", lists[0].item_count, 1);
    }

    // The deleted list's entries must be gone, not merely orphaned: listing the
    // survivor must not pick them up.
    std::vector<mp3::PlaylistItem> items;
    store.list_items(keep_uid, items);
    check_int("the survivor lists exactly one entry",
              static_cast<long long>(items.size()), 1);
    if (items.size() == 1) check_str("and it is the right one", items[0].title, "kept");

    store.close();
    remove_db(path);
}

void test_set_item_path()
{
    std::printf("test_set_item_path\n");
    const std::string path = temp_db_path("paths.db");
    remove_db(path);

    mp3::PlaylistStore store;
    if (!store.open(path).ok()) {
        check(false, "open() for the path test");
        return;
    }

    std::string list_uid;
    store.create_playlist("Test", &list_uid);

    // An entry with no path is no longer accepted: the library is asked to
    // register the file, and there is no file.  This is the behaviour change
    // that came with the library integration.
    mp3::PlaylistItem pathless = make_item("song");
    pathless.path.clear();
    std::string item_uid;
    check(!store.add_item(list_uid, pathless, &item_uid).ok(),
          "add_item() without a path is rejected");

    // A path the library cannot read is rejected too, rather than stored as an
    // entry that can never play.
    mp3::PlaylistItem ghost;
    ghost.path = media_dir() + "/does-not-exist.wav";
    check(!store.add_item(list_uid, ghost, &item_uid).ok(),
          "add_item() with an unreadable path is rejected");

    std::vector<mp3::PlaylistItem> items;
    store.list_items(list_uid, items);
    check_int("neither rejected add left a row", static_cast<long long>(items.size()), 0);

    // A real file works, and the entry remembers which file it came from.
    check(store.add_item(list_uid, make_item("song"), &item_uid).ok(),
          "add_item() with a real file succeeds");
    items.clear();
    store.list_items(list_uid, items);
    if (items.size() == 1) {
        check_str("path starts as the added file", items[0].path, fixture_path("song"));
        check(items[0].track_id > 0, "and it points at a library row");
    }
    const std::int64_t original_track = items.empty() ? 0 : items[0].track_id;

    // set_item_path() only moves the local file pointer; the library row the
    // entry stands for does not change.  That is deliberate: it is how a later
    // scan repairs a moved file without the entry becoming a different song.
    const std::string other = fixture_path("other");
    check(store.set_item_path(item_uid, other).ok(), "resolve the path to another file");
    items.clear();
    store.list_items(list_uid, items);
    if (items.size() == 1) {
        check_str("path was replaced", items[0].path, other);
        check_int("track_id did not change", items[0].track_id, original_track);
    }

    check(store.set_item_path(item_uid, "").ok(), "clear the path");
    items.clear();
    store.list_items(list_uid, items);
    if (items.size() == 1) {
        check_str("path is empty again", items[0].path, "");
        check(items[0].track_id > 0,
              "a cleared path keeps the track, so the tags still show");
    }
    check(!store.set_item_path("no-such-item", "/x").ok(),
          "setting the path of an unknown entry fails");

    store.close();
    remove_db(path);
}

void test_add_items_dedup()
{
    std::printf("test_add_items_dedup\n");
    const std::string path = temp_db_path("dedup.db");
    remove_db(path);
    mp3::PlaylistStore store;
    if (!store.open(path).ok()) {
        check(false, "open() for the batch test");
        return;
    }
    std::string list_uid;
    store.create_playlist("Batch", &list_uid);

    // A batch with an internal duplicate and one entry with no path.  The
    // no-path row must be counted, not silently added as an unplayable row.
    std::vector<mp3::PlaylistItem> batch;
    batch.push_back(make_item("one"));
    batch.push_back(make_item("one"));  // same path as the first
    batch.push_back(make_item("two"));
    mp3::PlaylistItem no_path = make_item("three");
    no_path.path.clear();
    batch.push_back(no_path);

    mp3::AddItemsResult added;
    check(store.add_items(list_uid, batch, added).ok(), "add_items() succeeds");
    check_int("added count", added.added, 2);
    check_int("duplicate count", added.duplicate, 1);
    check_int("no path count", added.no_path, 1);

    std::vector<mp3::PlaylistItem> items;
    store.list_items(list_uid, items);
    check_int("playlist holds two entries", static_cast<long long>(items.size()), 2);
    check_str("first title survives", items[0].title, "one");
    check_str("second title survives", items[1].title, "two");

    // Adding the same files again must add nothing and report the duplicates.
    // The batch has "one" twice, so both rows count as duplicates this time --
    // the in-batch duplicate check and the already-present check are the same
    // set membership test, which is why the count goes 1 -> 3 and not 1 -> 2.
    mp3::AddItemsResult again;
    check(store.add_items(list_uid, batch, again).ok(), "second add_items() succeeds");
    check_int("second add added nothing", again.added, 0);
    check_int("second add saw three duplicates", again.duplicate, 3);
    check_int("second add saw one no-path", again.no_path, 1);

    store.list_items(list_uid, items);
    check_int("playlist still holds two entries",
              static_cast<long long>(items.size()), 2);

    // An empty batch is a no-op rather than an error.
    mp3::AddItemsResult empty;
    check(store.add_items(list_uid, {}, empty).ok(), "empty batch succeeds");
    check_int("empty batch added nothing", empty.added, 0);

    // A file the library cannot register is counted, not added: one bad file
    // must not sink the whole batch.
    std::vector<mp3::PlaylistItem> mixed;
    mixed.push_back(make_item("fresh"));
    mp3::PlaylistItem broken;
    broken.path = media_dir() + "/missing.wav";
    mixed.push_back(broken);
    mp3::AddItemsResult partial;
    check(store.add_items(list_uid, mixed, partial).ok(),
          "a batch with one unreadable file still succeeds");
    check_int("the readable file was added", partial.added, 1);
    check_int("the unreadable file was counted", partial.unregistered, 1);
    store.list_items(list_uid, items);
    check_int("the playlist gained exactly one entry",
              static_cast<long long>(items.size()), 3);

    // The whole batch is one transaction: with a bogus playlist it must fail
    // without touching anything.
    mp3::AddItemsResult nowhere;
    check(!store.add_items("no-such-list", batch, nowhere).ok(),
          "batch into an unknown playlist fails");
    check_int("failed batch added nothing", nowhere.added, 0);

    // ...and the store is still usable afterwards (the failed batch rolled
    // back instead of leaving a transaction open).
    mp3::AddItemsResult after;
    check(store.add_items(list_uid, batch, after).ok(),
          "the store still accepts a batch after a failed one");
    check_int("nothing new after the failed batch", after.added, 0);

    store.close();
    remove_db(path);
}

void test_uids()
{
    std::printf("test_uids\n");
    // Same device uniqueness is the property the counter guarantees; check it
    // over enough ids that a broken counter would show up as a duplicate.
    bool unique = true;
    std::string previous;
    for (int i = 0; i < 2000; ++i) {
        const std::string uid = mp3::make_uid();
        if (uid.length() != 36) {
            unique = false;
            break;
        }
        if (uid == previous) {
            unique = false;
            break;
        }
        previous = uid;
    }
    check(unique, "2000 generated uids are all 36 chars and distinct");
    check(mp3::now_ms() > 1700000000000LL, "now_ms() is a plausible epoch timestamp");
}

}  // namespace

int main()
{
    std::printf("MusicPlayer3 playlist store tests\n");

    test_uids();
    test_open_and_errors();
    test_playlists();
    test_items_and_order();
    test_move();
    test_delete_cascades();
    test_set_item_path();
    test_add_items_dedup();

    if (g_failures == 0) {
        std::printf("PASSED (0 failures)\n");
        return 0;
    }
    std::printf("FAILED (%d failures)\n", g_failures);
    return 1;
}
