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

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "mp3/library.h"
#include "mp3/library_folders.h"
#include "test_file.h"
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
// Tagged fixtures
//
// write_test_wav() produces a bare file with no tags, which is right for the
// registration tests but useless for the grouping and sorting ones: those need
// artists, albums and years to group by.  A WAV carries tags in a LIST/INFO
// chunk, and TagLib reads INAM/IART/IPRD/IPRD out of it, so the fixture can stay
// hand-written and deterministic like the rest.
// ---------------------------------------------------------------------------

void append_u32(std::vector<unsigned char>& out, std::uint32_t value)
{
    out.push_back(static_cast<unsigned char>(value & 0xFF));
    out.push_back(static_cast<unsigned char>((value >> 8) & 0xFF));
    out.push_back(static_cast<unsigned char>((value >> 16) & 0xFF));
    out.push_back(static_cast<unsigned char>((value >> 24) & 0xFF));
}

void append_str(std::vector<unsigned char>& out, const char* text)
{
    out.insert(out.end(), text, text + std::strlen(text));
}

/// Append one LIST/INFO entry.  The payload is NUL terminated and padded to an
/// even length, which is what the RIFF spec asks for.
void append_info_field(std::vector<unsigned char>& out, const char* id, const std::string& text)
{
    append_str(out, id);
    append_u32(out, static_cast<std::uint32_t>(text.size() + 1));
    out.insert(out.end(), text.begin(), text.end());
    out.push_back(0);
    if ((text.size() + 1) % 2 != 0) out.push_back(0);
}

/// Write a WAV with a LIST/INFO tag chunk.  Empty strings are simply not
/// written, so a caller can leave a tag out by passing "".
bool write_tagged_wav(const std::string& path, const std::string& title,
                      const std::string& artist, const std::string& album,
                      const std::string& genre, int year, std::int64_t frames)
{
    if (!mp3::test::write_test_wav(path, frames, 44100)) return false;

    std::FILE* in = mp3::test::utf8_fopen(path, "rb");
    if (in == nullptr) return false;
    std::fseek(in, 0, SEEK_END);
    const long size = std::ftell(in);
    std::fseek(in, 0, SEEK_SET);
    std::vector<unsigned char> bytes(static_cast<std::size_t>(size));
    if (std::fread(bytes.data(), 1, bytes.size(), in) != bytes.size()) {
        std::fclose(in);
        return false;
    }
    std::fclose(in);

    std::vector<unsigned char> list;
    append_str(list, "INFO");
    if (!title.empty()) append_info_field(list, "INAM", title);
    if (!artist.empty()) append_info_field(list, "IART", artist);
    if (!album.empty()) append_info_field(list, "IPRD", album);
    if (!genre.empty()) append_info_field(list, "IGNR", genre);
    if (year > 0) append_info_field(list, "ICRD", std::to_string(year));

    std::vector<unsigned char> out = bytes;
    append_str(out, "LIST");
    append_u32(out, static_cast<std::uint32_t>(list.size()));
    out.insert(out.end(), list.begin(), list.end());

    // The RIFF header's size field counts everything after itself.
    const auto riff = static_cast<std::uint32_t>(out.size() - 8);
    out[4] = static_cast<unsigned char>(riff & 0xFF);
    out[5] = static_cast<unsigned char>((riff >> 8) & 0xFF);
    out[6] = static_cast<unsigned char>((riff >> 16) & 0xFF);
    out[7] = static_cast<unsigned char>((riff >> 24) & 0xFF);

    std::FILE* fp = mp3::test::utf8_fopen(path, "wb");
    if (fp == nullptr) return false;
    const bool written = std::fwrite(out.data(), 1, out.size(), fp) == out.size();
    std::fclose(fp);
    return written;
}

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

// ---------------------------------------------------------------------------
// Grouping, querying, sorting, search and ratings
//
// One database, five tracks, chosen so every branch has something to prove:
// two artists, two albums, two genres, three years, one of them unrated and one
// rated.  A real query can easily return the right *count* while sorting by the
// wrong column, so the assertions below name the expected titles in order rather
// than just checking sizes.
// ---------------------------------------------------------------------------

/// Build the fixture library used by the query tests below.
bool build_query_fixture(mp3::LibraryStore& store)
{
    struct Row {
        const char* file;
        const char* title;
        const char* artist;
        const char* album;
        const char* genre;
        int year;
        int64_t frames;
    };
    // The frame counts differ so each file has a distinct fingerprint.
    const Row rows[] = {
        {"a.wav", "Apple", "Alpha", "First", "Rock", 2019, 4410},
        {"b.wav", "Banana", "Alpha", "First", "Rock", 2019, 8820},
        {"c.wav", "Cherry", "Bravo", "Second", "Jazz", 2020, 13230},
        {"d.wav", "Date", "Bravo", "Second", "Jazz", 2021, 17640},
        {"e.wav", "Elder", "Charlie", "Third", "Rock", 2019, 22050},
    };
    for (const Row& row : rows) {
        const std::string path = fixture(row.file);
        if (!write_tagged_wav(path, row.title, row.artist, row.album, row.genre, row.year,
                              row.frames)) {
            return false;
        }
        mp3::RegisterResult result;
        if (!store.register_file(path, result).ok()) return false;
    }
    return true;
}

void test_group_lists()
{
    std::printf("test_group_lists\n");
    const std::string db = temp_db_path("groups.db");
    remove_db(db);

    mp3::LibraryStore store;
    if (!store.open(db).ok()) {
        check(false, "open");
        return;
    }
    if (!build_query_fixture(store)) {
        check(false, "write fixture");
        return;
    }

    std::vector<mp3::LibraryGroup> groups;
    check(store.load_groups(mp3::GroupKind::Artist, groups).ok(), "artist groups load");
    check_int("three artists", static_cast<long long>(groups.size()), 3);
    if (groups.size() == 3) {
        check_str("artists are in name order", groups[0].name, "Alpha");
        check_str("artists are in name order (2)", groups[1].name, "Bravo");
        check_str("artists are in name order (3)", groups[2].name, "Charlie");
        check_int("Alpha has two tracks", groups[0].track_count, 2);
        check_int("Charlie has one track", groups[2].track_count, 1);
    }

    check(store.load_groups(mp3::GroupKind::Album, groups).ok(), "album groups load");
    check_int("three albums", static_cast<long long>(groups.size()), 3);
    if (groups.size() == 3) {
        check_str("albums are in title order", groups[0].name, "First");
        // The album row carries its artist in the detail column, which is what
        // the list shows next to the title.
        check_str("an album knows its artist", groups[0].detail, "Alpha");
    }

    check(store.load_groups(mp3::GroupKind::Genre, groups).ok(), "genre groups load");
    check_int("two genres", static_cast<long long>(groups.size()), 2);
    if (groups.size() == 2) {
        check_str("Jazz sorts before Rock", groups[0].name, "Jazz");
        check_int("Jazz has two tracks", groups[0].track_count, 2);
        check_int("Rock has three tracks", groups[1].track_count, 3);
    }

    check(store.load_groups(mp3::GroupKind::Year, groups).ok(), "year groups load");
    check_int("three years", static_cast<long long>(groups.size()), 3);
    if (groups.size() == 3) {
        // Newest first: that is what a year list is read for.
        check_str("years run newest first", groups[0].name, "2021");
        check_str("years run newest first (2)", groups[1].name, "2020");
        check_str("years run newest first (3)", groups[2].name, "2019");
        check_int("2019 has three tracks", groups[2].track_count, 3);
    }

    check(store.load_groups(mp3::GroupKind::ArtistAlbum, groups).ok(),
          "artist-album groups load");
    check_int("three artist-album pairs", static_cast<long long>(groups.size()), 3);
}

void test_query_all_and_paging()
{
    std::printf("test_query_all_and_paging\n");
    const std::string db = temp_db_path("query.db");
    remove_db(db);

    mp3::LibraryStore store;
    if (!store.open(db).ok()) {
        check(false, "open");
        return;
    }
    if (!build_query_fixture(store)) {
        check(false, "write fixture");
        return;
    }

    mp3::TrackQuery query;
    std::vector<mp3::TrackInfo> rows;
    int total = 0;

    // Default sort is by title, so the fixture comes back alphabetically.
    check(store.query_tracks(query, rows, total).ok(), "an unfiltered query works");
    check_int("the total counts every track", total, 5);
    check_int("the page holds every track", static_cast<long long>(rows.size()), 5);
    if (rows.size() == 5) {
        check_str("title order (1)", rows[0].title, "Apple");
        check_str("title order (2)", rows[1].title, "Banana");
        check_str("title order (3)", rows[2].title, "Cherry");
        check_str("title order (4)", rows[3].title, "Date");
        check_str("title order (5)", rows[4].title, "Elder");
        check_str("a row carries its artist", rows[0].artist, "Alpha");
        check_str("a row carries its album", rows[0].album, "First");
        check(rows[0].has_local_file, "a row knows it has a file");
        check(!rows[0].path.empty(), "a row carries a playable path");
    }

    // Descending flips the page but not the total.
    query.ascending = false;
    check(store.query_tracks(query, rows, total).ok(), "a descending query works");
    check_int("descending keeps the total", total, 5);
    if (rows.size() == 5) {
        check_str("descending order (1)", rows[0].title, "Elder");
        check_str("descending order (5)", rows[4].title, "Apple");
    }

    // A page in the middle: the offset has to apply to the ORDER BY, not to the
    // table scan, or page 2 would repeat page 1.
    query.ascending = true;
    query.offset = 2;
    query.limit = 2;
    check(store.query_tracks(query, rows, total).ok(), "a paged query works");
    check_int("the total ignores the page window", total, 5);
    check_int("the page is exactly the limit", static_cast<long long>(rows.size()), 2);
    if (rows.size() == 2) {
        check_str("the page starts at the offset", rows[0].title, "Cherry");
        check_str("the page continues", rows[1].title, "Date");
    }

    // Beyond the end: an empty page, still a success, still the full total.
    query.offset = 99;
    check(store.query_tracks(query, rows, total).ok(), "an out-of-range page works");
    check_int("an out-of-range page is empty", static_cast<long long>(rows.size()), 0);
    check_int("an out-of-range page keeps the total", total, 5);
}

void test_query_sort_columns()
{
    std::printf("test_query_sort_columns\n");
    const std::string db = temp_db_path("sort.db");
    remove_db(db);

    mp3::LibraryStore store;
    if (!store.open(db).ok()) {
        check(false, "open");
        return;
    }
    if (!build_query_fixture(store)) {
        check(false, "write fixture");
        return;
    }

    mp3::TrackQuery query;
    std::vector<mp3::TrackInfo> rows;
    int total = 0;

    query.sort = mp3::TrackSort::Artist;
    store.query_tracks(query, rows, total);
    if (rows.size() == 5) {
        check_str("artist order starts with Alpha", rows[0].artist, "Alpha");
        check_str("artist order ends with Charlie", rows[4].artist, "Charlie");
    } else {
        check(false, "artist sort returned five rows");
    }

    query.sort = mp3::TrackSort::Year;
    query.ascending = false;
    store.query_tracks(query, rows, total);
    if (rows.size() == 5) {
        check_int("newest year comes first", rows[0].year, 2021);
        check_int("oldest year comes last", rows[4].year, 2019);
    } else {
        check(false, "year sort returned five rows");
    }

    query.sort = mp3::TrackSort::Album;
    query.ascending = true;
    store.query_tracks(query, rows, total);
    if (rows.size() == 5) {
        check_str("album order starts with First", rows[0].album, "First");
        check_str("album order ends with Third", rows[4].album, "Third");
    } else {
        check(false, "album sort returned five rows");
    }

    // ModifiedAt has no column of its own and sorts by the file's mtime, so all
    // this can assert is that the query is well formed and returns everything.
    query.sort = mp3::TrackSort::ModifiedAt;
    check(store.query_tracks(query, rows, total).ok(), "modified-time sort works");
    check_int("modified-time sort keeps the total", total, 5);
}

void test_query_filters()
{
    std::printf("test_query_filters\n");
    const std::string db = temp_db_path("filters.db");
    remove_db(db);

    mp3::LibraryStore store;
    if (!store.open(db).ok()) {
        check(false, "open");
        return;
    }
    if (!build_query_fixture(store)) {
        check(false, "write fixture");
        return;
    }

    std::vector<mp3::LibraryGroup> artists;
    store.load_groups(mp3::GroupKind::Artist, artists);
    std::int64_t alpha_id = 0;
    for (const mp3::LibraryGroup& group : artists) {
        if (group.name == "Alpha") alpha_id = group.id;
    }
    check(alpha_id != 0, "the Alpha row is findable");

    mp3::TrackQuery query;
    std::vector<mp3::TrackInfo> rows;
    int total = 0;

    query.filter = mp3::TrackFilter::Artist;
    query.artist_id = alpha_id;
    check(store.query_tracks(query, rows, total).ok(), "an artist filter works");
    check_int("Alpha owns two tracks", total, 2);
    if (rows.size() == 2) {
        check_str("the artist filter excluded the others", rows[0].artist, "Alpha");
        check_str("the artist filter excluded the others (2)", rows[1].artist, "Alpha");
    }

    mp3::TrackQuery by_genre;
    by_genre.filter = mp3::TrackFilter::Genre;
    by_genre.genre = "Jazz";
    check(store.query_tracks(by_genre, rows, total).ok(), "a genre filter works");
    check_int("Jazz has two tracks", total, 2);

    mp3::TrackQuery by_year;
    by_year.filter = mp3::TrackFilter::Year;
    by_year.year = 2019;
    store.query_tracks(by_year, rows, total);
    check_int("2019 has three tracks", total, 3);

    // A folder filter matches by prefix, and every fixture is in the data dir.
    mp3::TrackQuery by_folder;
    by_folder.filter = mp3::TrackFilter::Folder;
    by_folder.folder = data_dir();
    store.query_tracks(by_folder, rows, total);
    check_int("a folder prefix matches all five", total, 5);

    by_folder.folder = data_dir() + "/nothing-here";
    store.query_tracks(by_folder, rows, total);
    check_int("a folder prefix that matches nothing returns nothing", total, 0);

    // A genre that no track has: a filter that matches nothing is a success
    // with an empty page, not an error.
    mp3::TrackQuery empty_genre;
    empty_genre.filter = mp3::TrackFilter::Genre;
    empty_genre.genre = "Polka";
    check(store.query_tracks(empty_genre, rows, total).ok(), "an empty result is not an error");
    check_int("the empty filter returns nothing", total, 0);
}

void test_search()
{
    std::printf("test_search\n");
    const std::string db = temp_db_path("search.db");
    remove_db(db);

    mp3::LibraryStore store;
    if (!store.open(db).ok()) {
        check(false, "open");
        return;
    }
    if (!build_query_fixture(store)) {
        check(false, "write fixture");
        return;
    }

    mp3::TrackQuery query;
    query.filter = mp3::TrackFilter::Search;
    std::vector<mp3::TrackInfo> rows;
    int total = 0;

    query.search = "an";
    store.query_tracks(query, rows, total);
    // "Banana" contains "an" twice but must be one row; titles are matched, not
    // counted per hit.
    check_int("a substring hit counts each track once", total, 1);
    if (!rows.empty()) check_str("the search found Banana", rows[0].title, "Banana");

    // Case folding is part of normalisation, so an upper-case query still hits.
    query.search = "APPLE";
    store.query_tracks(query, rows, total);
    check_int("search ignores case", total, 1);

    // Searching also reaches artist and album names, not just titles.
    query.search = "bravo";
    store.query_tracks(query, rows, total);
    check_int("search reaches the artist column", total, 2);

    query.search = "second";
    store.query_tracks(query, rows, total);
    check_int("search reaches the album column", total, 2);

    query.search = "zzzz";
    check(store.query_tracks(query, rows, total).ok(), "a search with no hits succeeds");
    check_int("a search with no hits returns nothing", total, 0);

    // The LIKE metacharacters have to be literal, or a user typing '%' would
    // match the whole library.
    query.search = "%";
    store.query_tracks(query, rows, total);
    check_int("a percent sign is searched literally", total, 0);
}

void test_ratings()
{
    std::printf("test_ratings\n");
    const std::string db = temp_db_path("ratings.db");
    remove_db(db);

    mp3::LibraryStore store;
    if (!store.open(db).ok()) {
        check(false, "open");
        return;
    }
    if (!build_query_fixture(store)) {
        check(false, "write fixture");
        return;
    }

    mp3::TrackQuery query;
    std::vector<mp3::TrackInfo> rows;
    int total = 0;
    store.query_tracks(query, rows, total);
    check_int("nothing is rated to begin with", rows.empty() ? -1 : rows[0].rating, 0);

    std::int64_t apple_id = 0;
    std::int64_t banana_id = 0;
    for (const mp3::TrackInfo& row : rows) {
        if (row.title == "Apple") apple_id = row.id;
        if (row.title == "Banana") banana_id = row.id;
    }
    check(apple_id != 0 && banana_id != 0, "the two rows to rate are findable");

    check(store.set_track_rating(banana_id, 5).ok(), "a rating is stored");
    check(store.set_track_rating(apple_id, 2).ok(), "a second rating is stored");

    query.sort = mp3::TrackSort::Rating;
    query.ascending = false;
    store.query_tracks(query, rows, total);
    check_int("rating sort keeps the total", total, 5);
    if (rows.size() == 5) {
        check_str("the five-star track leads", rows[0].title, "Banana");
        check_int("the five-star track reports five", rows[0].rating, 5);
        check_str("the two-star track follows", rows[1].title, "Apple");
        check_int("the two-star track reports two", rows[1].rating, 2);
        check_int("an unrated track reports zero", rows[4].rating, 0);
    }

    // Clearing is a value, not a deletion (docs/DataModel.md 2.14), and the
    // row has to survive as a zero rather than vanish or error.
    check(store.set_track_rating(banana_id, 0).ok(), "a rating can be cleared");
    store.query_tracks(query, rows, total);
    if (!rows.empty()) {
        check_str("the cleared track no longer leads", rows[0].title, "Apple");
    }

    check(!store.set_track_rating(apple_id, 6).ok(), "a rating above five is rejected");
    check(!store.set_track_rating(apple_id, -1).ok(), "a negative rating is rejected");
    check(!store.set_track_rating(999999, 3).ok(), "rating an unknown track fails");
}

void test_clear_library()
{
    std::printf("test_clear_library\n");
    const std::string db = temp_db_path("clear.db");
    remove_db(db);

    mp3::LibraryStore store;
    if (!store.open(db).ok()) {
        check(false, "open");
        return;
    }
    if (!build_query_fixture(store)) {
        check(false, "write fixture");
        return;
    }

    std::int64_t banana_id = 0;
    {
        std::vector<mp3::TrackInfo> rows;
        int total = 0;
        store.query_tracks(mp3::TrackQuery{}, rows, total);
        for (const mp3::TrackInfo& row : rows) {
            if (row.title == "Banana") banana_id = row.id;
        }
    }
    check(banana_id != 0, "the track to rate is findable");
    check(store.set_track_rating(banana_id, 5).ok(), "a rating is stored");

    int removed = 0;
    check(store.clear_library(removed).ok(), "clearing the library works");
    check_int("every track is counted as removed", removed, 5);

    int count = -1;
    check(store.track_count(count).ok(), "track_count still answers");
    check_int("no tracks are left", count, 0);

    {
        std::vector<mp3::TrackInfo> rows;
        int total = -1;
        check(store.query_tracks(mp3::TrackQuery{}, rows, total).ok(), "query still works");
        check_int("a query returns nothing", total, 0);
        check(rows.empty(), "a query returns no rows");
    }

    // Artists and albums have no cascade from tracks (they are SET NULL from
    // tracks, the other way round), so they are the part most likely to be left
    // behind by a naive clear.
    for (const mp3::GroupKind kind :
         {mp3::GroupKind::Artist, mp3::GroupKind::Album, mp3::GroupKind::ArtistAlbum}) {
        std::vector<mp3::LibraryGroup> groups;
        check(store.load_groups(kind, groups).ok(), "group list still works");
        check(groups.empty(), "no groups are left");
    }

    // Ratings are keyed by fingerprint in their own table, so they outlive a
    // clear and come back when the file is registered again.  That is the
    // documented behaviour: the library is a view, the rating is about the song.
    // Read back through query_tracks() -- load_track() does not join the ratings
    // table, only the browsing query does.
    {
        mp3::RegisterResult again;
        const std::string path = fixture("b.wav");
        check(store.register_file(path, again).ok(), "a file registers again after a clear");
        check(again.track_id != 0, "the re-registered track has an id");

        std::vector<mp3::TrackInfo> rows;
        int total = 0;
        check(store.query_tracks(mp3::TrackQuery{}, rows, total).ok(), "the new row is queryable");
        check_int("one track is back", total, 1);
        if (!rows.empty()) {
            check_str("it is the same song", rows[0].title, "Banana");
            check_int("the rating survived the clear", rows[0].rating, 5);
        }
    }
}

/// The folder hierarchy is derived from track_files, never from the disk.
///
/// The fixture is deliberately shallow and asymmetric: a file at the root, two
/// children, one grandchild, and a sibling whose name shares a prefix with its
/// neighbour ("Beta" and "BetaX").  A bare prefix match would fold BetaX into
/// Beta, and that sibling is the only reason this test needs four folders.
bool build_hierarchy_fixture(mp3::LibraryStore& store, std::string& root)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    root = data_dir() + "/hier";
    // The library stores folders with '/' whatever the platform, so the fixture
    // has to spell them that way too: a backslash path would exercise a second
    // spelling of one directory rather than the hierarchy.
    std::replace(root.begin(), root.end(), '\\', '/');
    for (const char* sub : {"", "/Alpha", "/Beta", "/Beta/Nested", "/BetaX"}) {
        fs::create_directories(root + sub, ec);
    }

    struct Row {
        const char* file;
        const char* title;
        int64_t frames;
    };
    const Row rows[] = {
        {"/root.wav", "Root Song", 4410},
        {"/Alpha/a1.wav", "Alpha One", 8820},
        {"/Alpha/a2.wav", "Alpha Two", 13230},
        {"/Beta/b1.wav", "Beta One", 17640},
        {"/Beta/Nested/n1.wav", "Nested One", 22050},
        {"/BetaX/x1.wav", "BetaX One", 26460},
    };
    for (const Row& row : rows) {
        const std::string path = root + row.file;
        if (!write_tagged_wav(path, row.title, "Hier", "", "", 0, row.frames)) return false;
        mp3::RegisterResult result;
        if (!store.register_file(path, result).ok()) return false;
    }
    return true;
}

void test_folder_hierarchy()
{
    std::printf("test_folder_hierarchy\n");
    const std::string db = temp_db_path("hierarchy.db");
    remove_db(db);

    mp3::LibraryStore store;
    if (!store.open(db).ok()) {
        check(false, "open");
        return;
    }
    std::string root;
    if (!build_hierarchy_fixture(store, root)) {
        check(false, "write fixture");
        return;
    }

    // The roots are the checked folders no other checked folder contains.
    {
        mp3::LibraryFolderStore folders;
        if (!folders.open(db).ok()) {
            check(false, "open folder store");
            return;
        }
        check(folders.set_checked(root, true).ok(), "check the parent");
        check(folders.set_checked(root + "/Alpha", true).ok(), "check a child");
        check(folders.set_checked(root + "/Beta", true).ok(), "check another child");
    }

    std::vector<mp3::LibraryFolderEntry> roots;
    check(store.load_folder_roots(roots).ok(), "load_folder_roots works");
    check_int("only the outermost checked folder is a root",
              static_cast<long long>(roots.size()), 1);
    if (roots.size() == 1) {
        check_str("the root keeps its full path", roots[0].path, root);
        check_str("the root row shows only the last segment", roots[0].name, "hier");
        check_int("the root counts its whole subtree", roots[0].track_count, 6);
    }

    // One level down: two folders, the grandchild folded into Beta, and the
    // sibling with the shared prefix standing on its own.
    std::vector<mp3::LibraryFolderEntry> level;
    check(store.load_subfolders(root, level).ok(), "load_subfolders works");
    check_int("three subfolders, one level only", static_cast<long long>(level.size()), 3);
    if (level.size() == 3) {
        check_str("sorted by name, first", level[0].name, "Alpha");
        check_str("sorted by name, second", level[1].name, "Beta");
        check_str("sorted by name, third", level[2].name, "BetaX");
        check_str("a child carries its full path", level[0].path, root + "/Alpha");
        check_int("Alpha counts its files", level[0].track_count, 2);
        check_int("Beta counts the grandchild too", level[1].track_count, 2);
        check_int("BetaX is not folded into Beta", level[2].track_count, 1);
    }

    // The grandchild is a folder of Beta, not of the root.
    std::vector<mp3::LibraryFolderEntry> nested;
    check(store.load_subfolders(root + "/Beta", nested).ok(), "load_subfolders on a child works");
    check_int("one folder below Beta", static_cast<long long>(nested.size()), 1);
    if (nested.size() == 1) {
        check_str("the grandchild is Nested", nested[0].name, "Nested");
        check_int("the grandchild counts its file", nested[0].track_count, 1);
    }

    // A child's counts are its own subtree, never its parent's.
    int count = 0;
    std::int64_t duration = 0;
    check(store.folder_summary(root, count, duration).ok(), "folder_summary on the root");
    check_int("the root summary counts the subtree", count, 6);
    const std::int64_t root_duration = duration;

    int alpha_count = 0;
    std::int64_t alpha_duration = 0;
    check(store.folder_summary(root + "/Alpha", alpha_count,
                                                          alpha_duration).ok(), "folder_summary on Alpha");
    check_int("Alpha summary", alpha_count, 2);

    // The durations add up: parent == own direct file + each child's subtree.
    // Asserting the identity rather than a hard-coded sum keeps the test off
    // whatever rounding the WAV header implies.
    mp3::TrackQuery direct;
    direct.filter = mp3::TrackFilter::FolderOnly;
    direct.folder = root;
    std::vector<mp3::TrackInfo> direct_rows;
    int direct_total = 0;
    check(store.query_tracks(direct, direct_rows, direct_total).ok(), "a FolderOnly query works");
    check_int("only the file sitting in the root", direct_total, 1);
    std::int64_t own = 0;
    for (const mp3::TrackInfo& info : direct_rows) own += info.duration_ms;

    std::int64_t children = 0;
    for (const mp3::LibraryFolderEntry& entry : level) children += entry.duration_ms;
    check(root_duration == own + children, "the subtree total is the direct files plus the children");

    // FolderOnly is equality, not a prefix: Alpha's two files are not in the
    // root's direct listing, and the root's file is not in Alpha's.
    mp3::TrackQuery alpha_direct;
    alpha_direct.filter = mp3::TrackFilter::FolderOnly;
    alpha_direct.folder = root + "/Alpha";
    std::vector<mp3::TrackInfo> alpha_rows;
    int alpha_total = 0;
    check(store.query_tracks(alpha_direct, alpha_rows, alpha_total).ok(), "a FolderOnly query on a child works");
    check_int("Alpha has two direct files", alpha_total, 2);
    for (const mp3::TrackInfo& info : alpha_rows) {
        check(info.path.rfind(root + "/Alpha/", 0) == 0, "a direct row really is in Alpha");
    }

    // A folder that holds nothing is not a row, but asking about it still
    // answers zero rather than failing.
    check(store.folder_summary(root + "/BetaX/empty", count, duration).ok(), "folder_summary on a folder with nothing in it");
    check_int("an empty folder counts zero", count, 0);

    // The hierarchy never invents a row for a folder that holds no track, even
    // when the folder exists on disk.
    std::vector<mp3::LibraryFolderEntry> under_betax;
    check(store.load_subfolders(root + "/BetaX", under_betax).ok(), "load_subfolders on a folder with nothing in it");
    check_int("the empty folder has no child rows",
              static_cast<long long>(under_betax.size()), 0);

    // An explicitly checked child stays hidden: its ancestor root already
    // speaks for its whole subtree, so the list must not show it twice.
    {
        mp3::LibraryFolderStore folders;
        check(folders.open(db).ok(), "open the folder store again");
        check(folders.set_checked(root + "/BetaX", true).ok(), "check an unscanned folder");
    }
    std::vector<mp3::LibraryFolderEntry> roots_again;
    check(store.load_folder_roots(roots_again).ok(), "load_folder_roots again");
    check_int("still one root", static_cast<long long>(roots_again.size()), 1);
    std::vector<mp3::LibraryFolderEntry> level_again;
    check(store.load_subfolders(root, level_again).ok(), "load_subfolders again");
    check_int("the folders are unchanged", static_cast<long long>(level_again.size()), 3);
}

void test_pinyin_order()
{
    std::printf("test_pinyin_order\n");
    const std::string db = temp_db_path("pinyin.db");
    remove_db(db);

    mp3::LibraryStore store;
    if (!store.open(db).ok()) {
        check(false, "open");
        return;
    }

    // 阿 is "a", 波 is "bo", 陈 is "chen".  Byte order would put them in code
    // point order, which is not the order a reader expects, so this is the test
    // that the pinyin key is actually being used.
    struct Row {
        const char* file;
        const char* title;
        int64_t frames;
    };
    const Row rows[] = {
        {"zh_chen.wav", "\u9648", 4410},
        {"zh_a.wav", "\u963f", 8820},
        {"zh_bo.wav", "\u6ce2", 13230},
    };
    for (const Row& row : rows) {
        const std::string path = fixture(row.file);
        if (!write_tagged_wav(path, row.title, "\u6b4c\u624b", "", "", 0, row.frames)) {
            check(false, "write fixture");
            return;
        }
        mp3::RegisterResult result;
        if (!store.register_file(path, result).ok()) {
            check(false, "register fixture");
            return;
        }
    }

    mp3::TrackQuery query;
    query.sort = mp3::TrackSort::Title;
    std::vector<mp3::TrackInfo> out;
    int total = 0;
    check(store.query_tracks(query, out, total).ok(), "a pinyin-sorted query works");
    check_int("all three tracks are in the library", total, 3);
    if (out.size() == 3) {
        check_str("阿 (a) leads", out[0].title, "\u963f");
        check_str("波 (bo) is second", out[1].title, "\u6ce2");
        check_str("陈 (chen) is last", out[2].title, "\u9648");
    }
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
    test_group_lists();
    test_query_all_and_paging();
    test_query_sort_columns();
    test_query_filters();
    test_search();
    test_ratings();
    test_clear_library();
    test_folder_hierarchy();
    test_pinyin_order();

    if (g_failures == 0) {
        std::printf("PASSED (0 failures)\n");
        return 0;
    }
    std::printf("FAILED (%d failures)\n", g_failures);
    return 1;
}
