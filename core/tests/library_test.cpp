// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// LibraryStore tests.
//
// Same policy as playlist_test.cpp: a real SQLite file in the build tree, no
// fake behind the interface.  The cases are picked for what a happy path would
// hide:
//
//   * registering the same path twice must not create a second track, and the
//     second call must take the index-only path (that is the whole point of
//     register_file() having two steps);
//   * the same *content* under two paths is one track -- a copy, or a file the
//     scanner has not noticed was renamed;
//   * different content is two tracks, so the fingerprint is actually doing
//     the work and not just the path;
//   * a UTF-8 path works, because every real library on this platform has one.

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "mp3/library.h"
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
        std::printf("  FAIL  %s (got \"%s\", want \"%s\")\n", what, actual.c_str(),
                    expected.c_str());
        ++g_failures;
    }
}

std::string data_dir()
{
    std::filesystem::path dir = std::filesystem::current_path() / "library_test_data";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir.string();
}

void reset_dir()
{
    std::error_code ec;
    std::filesystem::remove_all(data_dir(), ec);
    std::filesystem::create_directories(data_dir(), ec);
}

std::string temp_db_path(const char* name) { return data_dir() + "/" + name; }

void remove_db(const std::string& path)
{
    std::error_code ec;
    std::filesystem::remove(path, ec);
    std::filesystem::remove(path + "-wal", ec);
    std::filesystem::remove(path + "-shm", ec);
}

/// Absolute path of a fixture file inside the test data directory.
std::string fixture(const std::string& relative) { return data_dir() + "/" + relative; }

// ---------------------------------------------------------------------------

void test_open_and_errors()
{
    std::printf("test_open_and_errors\n");
    const std::string db = temp_db_path("open.db");
    remove_db(db);

    mp3::LibraryStore store;
    check(!store.is_open(), "a default constructed store is not open");

    mp3::RegisterResult result;
    check(!store.register_file("/music/a.flac", result).ok(),
          "register_file() before open fails");
    check(!store.open("").ok(), "open() with an empty path fails");

    const mp3::Status st = store.open(db);
    check(st.ok(), "open() creates the database");
    if (!st.ok()) {
        std::printf("  (open failed: %s)\n", st.describe().c_str());
        return;
    }
    check(store.is_open(), "store reports open");
    check_str("db_path() echoes the path", store.db_path(), db);

    int count = -1;
    check(store.track_count(count).ok(), "track_count() works on an empty library");
    check_int("a fresh library has no tracks", count, 0);
}

void test_register_untagged_wav()
{
    std::printf("test_register_untagged_wav\n");
    const std::string db = temp_db_path("register.db");
    remove_db(db);

    const std::string path = fixture("untagged.wav");
    if (!mp3::test::write_test_wav(path, 4410, 44100)) {
        check(false, "write fixture");
        return;
    }

    mp3::LibraryStore store;
    if (!store.open(db).ok()) {
        check(false, "open");
        return;
    }

    mp3::RegisterResult first;
    mp3::Status st = store.register_file(path, first);
    check(st.ok(), "register_file() succeeds on a new file");
    if (!st.ok()) {
        std::printf("  (register failed: %s)\n", st.describe().c_str());
        return;
    }
    check(first.track_id > 0, "a track id comes back");
    check(first.new_track, "the track row was created");
    check(first.new_file, "the file row was created");

    // Second call: same path, index-only path, nothing new.
    mp3::RegisterResult second;
    st = store.register_file(path, second);
    check(st.ok(), "registering the same path again succeeds");
    check_int("the same path keeps the same track id", second.track_id, first.track_id);
    check(!second.new_track, "re-registering does not create a track");
    check(!second.new_file, "re-registering does not create a file row");

    int count = -1;
    store.track_count(count);
    check_int("one file is one track", count, 1);

    mp3::TrackInfo info;
    st = store.load_track(first.track_id, info);
    check(st.ok(), "load_track() finds the new track");
    if (st.ok()) {
        check_str("an untagged file falls back to its file name", info.title, "untagged");
        check_str("codec is the container extension", info.codec, "wav");
        check(info.has_local_file, "has_local_file is set");
        check_str("path is the registered path", info.path, path);
        check(info.artist.empty(), "artist is empty for an untagged file");
        check(info.duration_ms >= 90 && info.duration_ms <= 110,
              "duration is about 100 ms for 4410 frames at 44.1 kHz");
        check_int("sample rate comes from the container", info.sample_rate, 44100);
        check_int("channels come from the container", info.channels, 2);
    }
}

void test_same_content_two_paths()
{
    std::printf("test_same_content_two_paths\n");
    const std::string db = temp_db_path("same_content.db");
    remove_db(db);

    // write_test_wav() is deterministic, so these two files are byte-identical
    // and therefore have the same fingerprint.
    const std::string a = fixture("same_a.wav");
    const std::string b = fixture("same_b.wav");
    if (!mp3::test::write_test_wav(a, 4410, 44100) ||
        !mp3::test::write_test_wav(b, 4410, 44100)) {
        check(false, "write fixtures");
        return;
    }

    mp3::LibraryStore store;
    if (!store.open(db).ok()) {
        check(false, "open");
        return;
    }

    mp3::RegisterResult first;
    mp3::RegisterResult second;
    check(store.register_file(a, first).ok(), "register the first path");
    check(store.register_file(b, second).ok(), "register the second path");

    check_int("identical content is one track, not two", second.track_id, first.track_id);
    check(!second.new_track, "the second path did not create a track");
    check(second.new_file, "the second path did create a file row");

    int count = -1;
    store.track_count(count);
    check_int("library still holds one track", count, 1);

    // Both paths resolve to that track.
    std::int64_t by_a = 0;
    std::int64_t by_b = 0;
    check(store.find_track_by_path(a, by_a).ok(), "find_track_by_path(a) works");
    check(store.find_track_by_path(b, by_b).ok(), "find_track_by_path(b) works");
    check_int("both paths map to the same track", by_b, by_a);
}

void test_different_content()
{
    std::printf("test_different_content\n");
    const std::string db = temp_db_path("different.db");
    remove_db(db);

    const std::string a = fixture("diff_a.wav");
    const std::string b = fixture("diff_b.wav");
    if (!mp3::test::write_test_wav(a, 4410, 44100) ||
        !mp3::test::write_test_wav(b, 8820, 44100)) {
        check(false, "write fixtures");
        return;
    }

    mp3::LibraryStore store;
    if (!store.open(db).ok()) {
        check(false, "open");
        return;
    }

    mp3::RegisterResult first;
    mp3::RegisterResult second;
    check(store.register_file(a, first).ok(), "register the first file");
    check(store.register_file(b, second).ok(), "register the second file");

    check(first.track_id != second.track_id, "different content is two tracks");
    check(second.new_track, "the second file created its own track");

    int count = -1;
    store.track_count(count);
    check_int("two tracks in the library", count, 2);
}

void test_utf8_path()
{
    std::printf("test_utf8_path\n");
    const std::string db = temp_db_path("utf8.db");
    remove_db(db);

    // A Chinese folder and file name: the normal case on this platform, and the
    // case where a narrow fopen() would silently fail.
    const std::string path = fixture("中文目录/测试音乐.wav");
    std::error_code ec;
    std::filesystem::create_directories(fixture("中文目录"), ec);
    if (!mp3::test::write_test_wav(path, 4410, 44100)) {
        check(false, "write fixture with a UTF-8 path");
        return;
    }

    mp3::LibraryStore store;
    if (!store.open(db).ok()) {
        check(false, "open");
        return;
    }

    mp3::RegisterResult result;
    const mp3::Status st = store.register_file(path, result);
    check(st.ok(), "register_file() works on a UTF-8 path");
    if (!st.ok()) {
        std::printf("  (register failed: %s)\n", st.describe().c_str());
        return;
    }

    mp3::TrackInfo info;
    check(store.load_track(result.track_id, info).ok(), "the track loads back");
    check_str("the UTF-8 path round-trips", info.path, path);
    check_str("the file name becomes the title", info.title, "测试音乐");
}

void test_lookups()
{
    std::printf("test_lookups\n");
    const std::string db = temp_db_path("lookup.db");
    remove_db(db);

    const std::string path = fixture("lookup.wav");
    if (!mp3::test::write_test_wav(path, 4410, 44100)) {
        check(false, "write fixture");
        return;
    }

    mp3::LibraryStore store;
    if (!store.open(db).ok()) {
        check(false, "open");
        return;
    }

    mp3::RegisterResult result;
    if (!store.register_file(path, result).ok()) {
        check(false, "register");
        return;
    }

    std::int64_t id = 0;
    check(store.find_track_by_path(path, id).ok(), "find_track_by_path() finds it");
    check_int("by-path id matches the registration", id, result.track_id);

    const mp3::Status missing = store.find_track_by_path("/music/not-here.flac", id);
    check(!missing.ok(), "find_track_by_path() fails for an unregistered path");
    check(missing.code() == mp3::ErrorCode::NotFound, "the failure is NotFound");

    mp3::TrackInfo info;
    if (!store.load_track(result.track_id, info).ok()) {
        check(false, "load_track");
        return;
    }
    check(!info.fingerprint.empty(), "the track carries a fingerprint");
    check_int("the fingerprint is 64 hex characters",
              static_cast<long long>(info.fingerprint.size()), 64);

    std::int64_t by_fp = 0;
    check(store.find_track_by_fingerprint(info.fingerprint, by_fp).ok(),
          "find_track_by_fingerprint() finds it");
    check_int("by-fingerprint id matches", by_fp, result.track_id);

    const mp3::Status no_fp =
        store.find_track_by_fingerprint("00000000000000000000000000000000"
                                        "00000000000000000000000000000000",
                                        by_fp);
    check(!no_fp.ok(), "an unknown fingerprint is not found");
    check(no_fp.code() == mp3::ErrorCode::NotFound, "the failure is NotFound");

    const mp3::Status gone = store.load_track(999999, info);
    check(!gone.ok(), "load_track() on a missing id fails");
    check(gone.code() == mp3::ErrorCode::NotFound, "the failure is NotFound");
}

void test_load_tracks()
{
    std::printf("test_load_tracks\n");
    const std::string db = temp_db_path("batch.db");
    remove_db(db);

    const std::string a = fixture("batch_a.wav");
    const std::string b = fixture("batch_b.wav");
    if (!mp3::test::write_test_wav(a, 4410, 44100) ||
        !mp3::test::write_test_wav(b, 8820, 44100)) {
        check(false, "write fixtures");
        return;
    }

    mp3::LibraryStore store;
    if (!store.open(db).ok()) {
        check(false, "open");
        return;
    }

    mp3::RegisterResult ra;
    mp3::RegisterResult rb;
    if (!store.register_file(a, ra).ok() || !store.register_file(b, rb).ok()) {
        check(false, "register");
        return;
    }

    // A playlist row can outlive its track, so a missing id in the middle must
    // shorten the result rather than fail the whole batch.
    std::vector<mp3::TrackInfo> out;
    const mp3::Status st = store.load_tracks({ra.track_id, 999999, rb.track_id}, out);
    check(st.ok(), "load_tracks() tolerates a missing id");
    check_int("the missing id is skipped, not an error", static_cast<long long>(out.size()), 2);
    if (out.size() == 2) {
        check_int("results keep the requested order", out[0].id, ra.track_id);
        check_int("results keep the requested order (2)", out[1].id, rb.track_id);
    }

    std::vector<mp3::TrackInfo> empty;
    check(store.load_tracks({}, empty).ok(), "load_tracks() with no ids succeeds");
    check(empty.empty(), "load_tracks() with no ids returns nothing");
}

void test_missing_file()
{
    std::printf("test_missing_file\n");
    const std::string db = temp_db_path("missing.db");
    remove_db(db);

    mp3::LibraryStore store;
    if (!store.open(db).ok()) {
        check(false, "open");
        return;
    }

    mp3::RegisterResult result;
    const mp3::Status st = store.register_file(fixture("does_not_exist.wav"), result);
    check(!st.ok(), "register_file() fails for a file that is not there");
    check(st.code() == mp3::ErrorCode::NotFound, "the failure is NotFound");
    check_int("nothing was registered", result.track_id, 0);

    int count = -1;
    store.track_count(count);
    check_int("the failed registration wrote nothing", count, 0);
}

void test_reopen()
{
    std::printf("test_reopen\n");
    const std::string db = temp_db_path("reopen.db");
    remove_db(db);

    const std::string path = fixture("reopen.wav");
    if (!mp3::test::write_test_wav(path, 4410, 44100)) {
        check(false, "write fixture");
        return;
    }

    std::int64_t track_id = 0;
    {
        mp3::LibraryStore store;
        if (!store.open(db).ok()) {
            check(false, "open");
            return;
        }
        mp3::RegisterResult result;
        if (!store.register_file(path, result).ok()) {
            check(false, "register");
            return;
        }
        track_id = result.track_id;
        store.close();
        check(!store.is_open(), "close() closes the store");
    }

    mp3::LibraryStore reopened;
    check(reopened.open(db).ok(), "the database reopens");
    int count = -1;
    reopened.track_count(count);
    check_int("the track survived the reopen", count, 1);

    mp3::TrackInfo info;
    check(reopened.load_track(track_id, info).ok(), "the track loads after reopen");
    check_str("the path survived", info.path, path);

    // Registering again after a reopen must still take the fast path.
    mp3::RegisterResult again;
    check(reopened.register_file(path, again).ok(), "re-register after reopen");
    check(!again.new_track, "the fast path is used after a reopen");
    check_int("the id is stable across reopen", again.track_id, track_id);
}

}  // namespace

int main()
{
    std::printf("MusicPlayer3 library store tests\n");

    reset_dir();

    test_open_and_errors();
    test_register_untagged_wav();
    test_same_content_two_paths();
    test_different_content();
    test_utf8_path();
    test_lookups();
    test_load_tracks();
    test_missing_file();
    test_reopen();

    if (g_failures == 0) {
        std::printf("PASSED (0 failures)\n");
        return 0;
    }
    std::printf("FAILED (%d failures)\n", g_failures);
    return 1;
}
