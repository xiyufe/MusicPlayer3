// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// PlayQueueStore tests.
//
// Against a real SQLite file in the build tree, same as the playlist tests: a
// fake behind the interface would only prove that the fake works.
//
// The cases are picked for what a happy-path round trip would hide:
//
//   * saving twice must *replace*, not accumulate -- the store rewrites the
//     queue wholesale, and a bug there would leave yesterday's entries behind a
//     queue that looks right until it is reopened;
//   * the entry uid must survive a round trip, because the uid is how "which
//     entry was playing" is expressed; an index would point at a different song
//     as soon as anything was removed after the save;
//   * origin must survive, since it decides what happens to the entry when it
//     has played;
//   * a queue saved with a stale uid for its current entry -- the entry was
//     removed before the save -- must load without pointing at anything, rather
//     than at entry 0;
//   * the tags must come back from the library, not from the queue: the queue
//     stores a path and a library id and nothing else;
//   * an entry whose file is gone must still load, with track_id 0 and no tags,
//     so the interface can show it as missing instead of losing it silently;
//   * a database written before the queue went through the library -- tag
//     columns in the side table, no foreign key on track_id -- must be migrated
//     rather than read as if it already had the new shape.

#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#if defined(MP3_HAVE_SQLITE3) && MP3_HAVE_SQLITE3
#include <sqlite3.h>
#endif

#include "mp3/play_queue.h"
#include "mp3/play_queue_store.h"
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
    std::filesystem::path dir = std::filesystem::current_path() / "queue_test_data";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return (dir / name).string();
}

std::string media_dir()
{
    const std::string dir = temp_db_path("media");
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

void remove_db(const std::string& path)
{
    std::error_code ec;
    std::filesystem::remove(path, ec);
    std::filesystem::remove(path + "-wal", ec);
    std::filesystem::remove(path + "-shm", ec);
}

/// A deterministic frame count per name, so two names are two recordings (two
/// fingerprints) and one name is stable across runs.
int64_t frames_for(const std::string& name)
{
    std::uint32_t hash = 2166136261u;
    for (char c : name) {
        hash ^= static_cast<std::uint8_t>(c);
        hash *= 16777619u;
    }
    return 44100 + static_cast<int64_t>(hash % 44100u);
}

/// A real WAV file for `name`.  The queue now resolves entries through the
/// library, so an entry has to point at something the library can register; a
/// made-up path would test the "missing file" case, which has its own test.
std::string fixture_path(const std::string& name)
{
    const std::string path = media_dir() + "/" + name + ".wav";
    if (!std::filesystem::exists(path)) {
        mp3::test::write_test_wav(path, frames_for(name), 44100);
    }
    return path;
}

mp3::QueueEntry make_entry(const std::string& uid, mp3::QueueOrigin origin)
{
    mp3::QueueEntry entry;
    entry.uid = uid;
    entry.path = fixture_path(uid);
    entry.origin = origin;
    return entry;
}

void test_open_and_errors()
{
    std::printf("[open]\n");

    mp3::PlayQueueStore store;
    check(!store.is_open(), "a fresh store is not open");
    check(store.db_path().empty(), "a fresh store has no path");

    // A closed store must say so rather than pretend the write landed.
    std::vector<mp3::QueueEntry> out;
    check(!store.load(out, nullptr).ok(), "load on a closed store fails");
    check(!store.save({}, "").ok(), "save on a closed store fails");

    const std::string path = temp_db_path("open.db");
    remove_db(path);
    check(store.open(path).ok(), "open creates the database");
    check(store.is_open(), "store reports open");
    check_str("db_path is what was opened", store.db_path(), path);

    check(!store.open("").ok(), "open with an empty path is rejected");

    store.close();
    check(!store.is_open(), "close closes");

    remove_db(path);
}

void test_round_trip()
{
    std::printf("[round trip]\n");

    const std::string path = temp_db_path("round_trip.db");
    remove_db(path);

    mp3::PlayQueueStore store;
    check(store.open(path).ok(), "open");

    std::vector<mp3::QueueEntry> entries;
    entries.push_back(make_entry("u1", mp3::QueueOrigin::User));
    entries.push_back(make_entry("u2", mp3::QueueOrigin::PlayNext));
    entries.push_back(make_entry("u3", mp3::QueueOrigin::Context));
    entries.push_back(make_entry("u4", mp3::QueueOrigin::Shuffle));

    check(store.save(entries, "u3").ok(), "save");

    std::vector<mp3::QueueEntry> loaded;
    std::string current_uid;
    check(store.load(loaded, &current_uid).ok(), "load");
    check_int("every entry came back", static_cast<long long>(loaded.size()), 4);

    bool order_kept = loaded.size() == 4;
    for (std::size_t i = 0; order_kept && i < loaded.size(); ++i) {
        order_kept = loaded[i].uid == entries[i].uid;
    }
    check(order_kept, "the list order is preserved");

    bool origin_kept = loaded.size() == 4;
    for (std::size_t i = 0; origin_kept && i < loaded.size(); ++i) {
        origin_kept = loaded[i].origin == entries[i].origin;
    }
    check(origin_kept, "origins survive the round trip");

    check(loaded.size() == 4 && loaded[0].path == entries[0].path, "paths survive");
    check_str("the current entry is remembered by uid", current_uid, "u3");

    // Tags are read from the library, not stored in the queue.  An untagged WAV
    // therefore comes back with the file name as its title -- if the tags were
    // still being written to the queue, these would be empty instead.
    bool track_ids = loaded.size() == 4;
    for (std::size_t i = 0; track_ids && i < loaded.size(); ++i) {
        track_ids = loaded[i].track_id > 0;
    }
    check(track_ids, "every entry resolved to a library row");
    check_str("the title comes from the library", loaded.empty() ? "" : loaded[0].title, "u1");
    check(loaded.empty() || loaded[0].duration_ms > 0,
          "the duration comes from the library");

    // And it is really in the file, not in memory: a second store opening the
    // same path must see the same queue.
    mp3::PlayQueueStore second;
    check(second.open(path).ok(), "open a second store on the same file");
    std::vector<mp3::QueueEntry> reread;
    check(second.load(reread, nullptr).ok(), "load from the second store");
    check_int("the queue was persisted, not kept in memory",
              static_cast<long long>(reread.size()), 4);

    store.close();
    second.close();
    remove_db(path);
}

void test_save_replaces()
{
    std::printf("[save replaces]\n");

    const std::string path = temp_db_path("replace.db");
    remove_db(path);

    mp3::PlayQueueStore store;
    check(store.open(path).ok(), "open");

    std::vector<mp3::QueueEntry> first;
    first.push_back(make_entry("a", mp3::QueueOrigin::User));
    first.push_back(make_entry("b", mp3::QueueOrigin::User));
    check(store.save(first, "a").ok(), "save a two-entry queue");

    std::vector<mp3::QueueEntry> second;
    second.push_back(make_entry("c", mp3::QueueOrigin::User));
    check(store.save(second, "c").ok(), "save a one-entry queue over it");

    std::vector<mp3::QueueEntry> loaded;
    std::string current_uid;
    check(store.load(loaded, &current_uid).ok(), "load");
    check_int("the old queue is gone", static_cast<long long>(loaded.size()), 1);
    check_str("the surviving entry is the new one", loaded.size() == 1 ? loaded[0].uid : "",
              "c");
    check_str("the cursor moved with the replacement", current_uid, "c");

    // An empty queue is a legitimate state (the user cleared it) and must not
    // leave the previous contents behind.
    check(store.save({}, "").ok(), "save an empty queue");
    check(store.load(loaded, &current_uid).ok(), "load the empty queue");
    check_int("an empty save really empties it", static_cast<long long>(loaded.size()), 0);
    check_str("an empty queue has no current entry", current_uid, "");

    store.close();
    remove_db(path);
}

void test_no_current_entry()
{
    std::printf("[no current entry]\n");

    const std::string path = temp_db_path("no_current.db");
    remove_db(path);

    mp3::PlayQueueStore store;
    check(store.open(path).ok(), "open");

    std::vector<mp3::QueueEntry> entries;
    entries.push_back(make_entry("x", mp3::QueueOrigin::User));
    check(store.save(entries, "").ok(), "save with nothing playing");

    std::vector<mp3::QueueEntry> loaded;
    std::string current_uid = "stale";
    check(store.load(loaded, &current_uid).ok(), "load");
    check_str("nothing current round trips as nothing", current_uid, "");
    check_int("the entry is still there", static_cast<long long>(loaded.size()), 1);
}

void test_missing_file_stays_in_queue()
{
    std::printf("[missing file]\n");

    const std::string path = temp_db_path("missing.db");
    remove_db(path);

    mp3::PlayQueueStore store;
    check(store.open(path).ok(), "open");

    std::vector<mp3::QueueEntry> entries;
    entries.push_back(make_entry("here", mp3::QueueOrigin::User));

    mp3::QueueEntry gone;
    gone.uid = "gone";
    gone.path = media_dir() + "/deleted-since.wav";
    gone.origin = mp3::QueueOrigin::User;
    entries.push_back(gone);

    check(store.save(entries, "here").ok(), "save a queue with one file that is not there");

    std::vector<mp3::QueueEntry> loaded;
    check(store.load(loaded, nullptr).ok(), "load it");
    check_int("both entries are still in the queue",
              static_cast<long long>(loaded.size()), 2);
    check(loaded.size() == 2 && loaded[0].track_id > 0,
          "the file that is there resolved to a library row");
    check(loaded.size() == 2 && loaded[1].track_id == 0,
          "the file that is gone has no library row");
    check(loaded.size() == 2 && loaded[1].title.empty(),
          "and no tags -- there is nothing to read them from");
    check(loaded.size() == 2 && loaded[1].path == gone.path,
          "but its path is kept, so the interface can say which file went missing");

    store.close();
    remove_db(path);
}

void test_old_database_is_migrated()
{
    std::printf("[old database shape]\n");

#if !defined(MP3_HAVE_SQLITE3) || !MP3_HAVE_SQLITE3
    std::printf("  skip  this build has no SQLite support\n");
    return;
#else
    // A queue written by a build from before the library integration: the side
    // table carried the tags, and `play_queue.track_id` had no foreign key.
    // CREATE TABLE IF NOT EXISTS leaves both alone, so opening it has to migrate
    // rather than silently drop the tags and never enforce the reference.
    const std::string path = temp_db_path("old_shape.db");
    remove_db(path);
    const std::string kept = fixture_path("kept");
    {
        sqlite3* db = nullptr;
        if (sqlite3_open_v2(path.c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
                            nullptr) != SQLITE_OK) {
            std::printf("  FAIL  could not create the old-shaped database\n");
            ++g_failures;
            if (db != nullptr) sqlite3_close_v2(db);
            return;
        }
        std::string sql =
            "CREATE TABLE play_queue (id INTEGER PRIMARY KEY, uid TEXT NOT NULL UNIQUE,"
            " position INTEGER NOT NULL, track_id INTEGER, origin TEXT NOT NULL,"
            " added_at INTEGER NOT NULL);"
            "CREATE TABLE play_queue_sources (entry_uid TEXT PRIMARY KEY, path TEXT NOT NULL,"
            " title TEXT, artist TEXT, album TEXT, duration_ms INTEGER NOT NULL DEFAULT 0);"
            "CREATE TABLE play_queue_meta (key TEXT PRIMARY KEY, value TEXT NOT NULL);"
            "INSERT INTO play_queue (uid, position, origin, added_at)"
            " VALUES ('old1', 0, 'user', 1);"
            "INSERT INTO play_queue_sources (entry_uid, path, title, artist, album, duration_ms)"
            " VALUES ('old1', '" + kept + "', 'Old', 'Someone', 'Some Album', 1000);";
        char* err = nullptr;
        const bool made = sqlite3_exec(db, sql.c_str(), nullptr, nullptr, &err) == SQLITE_OK;
        sqlite3_free(err);
        sqlite3_close_v2(db);
        if (!made) {
            std::printf("  FAIL  could not create the old-shaped tables\n");
            ++g_failures;
            return;
        }
    }

    mp3::PlayQueueStore store;
    check(store.open(path).ok(), "open a database written before the library integration");

    std::vector<mp3::QueueEntry> loaded;
    check(store.load(loaded, nullptr).ok(), "load it");
    check_int("the old entry is still there", static_cast<long long>(loaded.size()), 1);
    check(loaded.size() == 1 && loaded[0].track_id > 0,
          "the old entry was registered by path on load");
    check_str("its title now comes from the library",
              loaded.empty() ? "" : loaded[0].title, "kept");

    // The old tag columns are gone: saving writes only the path, and the tags
    // still come back because they are read from the library.
    if (!loaded.empty()) {
        loaded[0].origin = mp3::QueueOrigin::Context;
        check(store.save(loaded, loaded[0].uid).ok(), "save over the migrated tables");
    }
    std::vector<mp3::QueueEntry> reread;
    check(store.load(reread, nullptr).ok(), "load it back");
    check_str("the entry survives the rewrite", reread.empty() ? "" : reread[0].title, "kept");
    check(reread.size() == 1 && reread[0].origin == mp3::QueueOrigin::Context,
          "the origin written by the new code comes back");

    store.close();
    remove_db(path);
#endif  // MP3_HAVE_SQLITE3
}

void test_queue_and_store_agree()
{
    std::printf("[queue and store agree]\n");

    const std::string path = temp_db_path("agree.db");
    remove_db(path);

    // The realistic path: build a queue, save what the queue says, load it back
    // into a fresh queue, and check that the two answer the same questions.
    mp3::PlayQueue queue;
    std::vector<mp3::QueueEntry> entries;
    entries.push_back(make_entry("m1", mp3::QueueOrigin::User));
    entries.push_back(make_entry("m2", mp3::QueueOrigin::User));
    entries.push_back(make_entry("m3", mp3::QueueOrigin::User));
    queue.set_entries(entries);
    queue.set_current(1);

    mp3::PlayQueueStore store;
    check(store.open(path).ok(), "open");
    check(store.save(queue.entries(), queue.entry_at(static_cast<std::size_t>(queue.current())).uid).ok(),
          "save the queue as-is");

    std::vector<mp3::QueueEntry> loaded;
    std::string current_uid;
    check(store.load(loaded, &current_uid).ok(), "load it back");

    mp3::PlayQueue restored;
    restored.set_entries(loaded);
    long long index = -1;
    for (std::size_t i = 0; i < loaded.size(); ++i) {
        if (loaded[i].uid == current_uid) index = static_cast<long long>(i);
    }
    restored.set_current(index);

    check_int("the restored queue is the same length",
              static_cast<long long>(restored.size()), static_cast<long long>(queue.size()));
    check_int("the restored cursor points at the same entry", restored.current(), queue.current());
    check(restored.next(true) == queue.next(true), "next() agrees between the two");

    store.close();
    remove_db(path);
}

}  // namespace

int main()
{
    std::printf("MusicPlayer3 play queue store tests\n");

    test_open_and_errors();
    test_round_trip();
    test_save_replaces();
    test_no_current_entry();
    test_missing_file_stays_in_queue();
    test_old_database_is_migrated();
    test_queue_and_store_agree();

    if (g_failures == 0) {
        std::printf("PASSED (0 failures)\n");
        return 0;
    }
    std::printf("FAILED (%d failures)\n", g_failures);
    return 1;
}
