// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// LibraryScanner / LibraryFolderStore / SettingsStore tests.
//
// Same policy as library_test.cpp: a real SQLite file and real files on disk,
// because every interesting failure here is a disagreement between the
// database and the filesystem.  The cases are picked for what a happy path
// would hide:
//
//   * a second scan of an unchanged tree must change nothing -- otherwise the
//     scanner rewrites rows forever and the "incremental" claim is false;
//   * a renamed file must keep its track id, because the fingerprint is
//     supposed to survive a move and the UNIQUE index on file_path will throw
//     if the rename is mistaken for a new file;
//   * an unchecked subtree must not be walked, including when it sits below a
//     checked parent;
//   * a deleted file must become present = 0 with its row intact, so a
//     temporary unplug does not lose the track;
//   * cancelling must not leave half-reconciled `present` flags.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "mp3/library.h"
#include "mp3/library_folders.h"
#include "mp3/library_scanner.h"
#include "mp3/settings.h"
#include "test_wav.h"

namespace {

int g_failures = 0;

// Note the argument order differs from library_test.cpp on purpose: this file
// has far more single-condition checks than multi-value ones, so the label
// comes first and the condition reads as its tail.
void check(const char* what, bool condition)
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
    std::filesystem::path dir = std::filesystem::current_path() / "scanner_test_data";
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

// Helpers return normalised (forward-slash) paths.  The library's documented
// invariant is that callers normalise before registering -- the scanner does,
// and Qt's path strings already use '/' -- so a test that fed backslash paths
// would be asserting behaviour the app never produces.
std::string make_dir(const std::string& relative)
{
    const std::string path = data_dir() + "/" + relative;
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
    return mp3::normalize_folder_path(path);
}

std::string make_wav(const std::string& relative, int64_t frames)
{
    const std::string path = data_dir() + "/" + relative;
    if (!mp3::test::write_test_wav(path, frames, 44100)) {
        std::printf("  (could not write fixture %s)\n", path.c_str());
    }
    return mp3::normalize_folder_path(path);
}

// ---------------------------------------------------------------------------
// Folder path normalisation and the in-memory tri-state rules.  No database:
// this is the part the settings page runs on every visible row.
// ---------------------------------------------------------------------------

void test_folder_path_normalisation()
{
    std::printf("test_folder_path_normalisation\n");
    check_str("backslashes become separators", mp3::normalize_folder_path("D:\\Music\\Rock"),
              "D:/Music/Rock");
    check_str("a trailing separator is dropped", mp3::normalize_folder_path("D:/Music/"),
              "D:/Music");
    check_str("duplicate separators collapse", mp3::normalize_folder_path("D:/Music//Rock"),
              "D:/Music/Rock");
    check_str("a drive root keeps its colon", mp3::normalize_folder_path("D:/"), "D:");
    check_str("the filesystem root survives", mp3::normalize_folder_path("/"), "/");
    check_str("case is preserved", mp3::normalize_folder_path("D:/Music"), "D:/Music");

    check_str("the key lowercases ASCII", mp3::folder_path_key("D:/Music/Rock"),
              "d:/music/rock");

    check("a child is a descendant", mp3::folder_is_descendant("D:/Music/Rock", "D:/Music"));
    check("a deep child is a descendant", mp3::folder_is_descendant("D:/Music/Rock/1999", "D:/Music"));
    check("a sibling is not a descendant", !mp3::folder_is_descendant("D:/Movies", "D:/Music"));
    check("a node is not its own descendant", !mp3::folder_is_descendant("D:/Music", "D:/Music"));
    // The separator check: "D:/Music2" must not look like it is inside "D:/Music".
    check("a shared prefix without a separator is not a descendant", !mp3::folder_is_descendant("D:/Music2", "D:/Music"));
}

void test_folder_rules_tristate()
{
    std::printf("test_folder_rules_tristate\n");

    mp3::LibraryFolderRules rules;
    rules.reset({});

    check("with no nodes nothing is checked", !rules.is_checked("D:/Music"));
    check("with no nodes every node is unchecked", rules.state_of("D:/Music") == mp3::FolderCheckState::Unchecked);

    // Check the root: everything below inherits.
    rules.reset({{"D:/Music", true}});
    check("a checked root checks itself", rules.is_checked("D:/Music"));
    check("a checked root checks its child", rules.is_checked("D:/Music/Rock"));
    check("a checked root shows Checked", rules.state_of("D:/Music") == mp3::FolderCheckState::Checked);

    // Check the root, uncheck one child.  The root is now partial and the child
    // is explicitly off -- the shape the tree must render.
    rules.reset({{"D:/Music", true}, {"D:/Music/Rock", false}});
    check("an explicitly unchecked child stays off", !rules.is_checked("D:/Music/Rock"));
    check("its own subtree follows it", !rules.is_checked("D:/Music/Rock/1999"));
    check("an unrelated sibling still inherits", rules.is_checked("D:/Music/Jazz"));
    check("the root shows Partial", rules.state_of("D:/Music") == mp3::FolderCheckState::Partial);
    check("the unchecked child shows Unchecked", rules.state_of("D:/Music/Rock") == mp3::FolderCheckState::Unchecked);
    check("the sibling shows Checked", rules.state_of("D:/Music/Jazz") == mp3::FolderCheckState::Checked);

    // The reverse: nothing checked at the root, one child explicitly on.
    rules.reset({{"D:/Music/Rock", true}});
    check("an unchecked root is not checked", !rules.is_checked("D:/Music"));
    check("its explicitly checked child is", rules.is_checked("D:/Music/Rock"));
    check("the root shows Partial", rules.state_of("D:/Music") == mp3::FolderCheckState::Partial);

    // Two levels of explicit nodes: the nearest one wins.
    rules.reset({{"D:/Music", true}, {"D:/Music/Rock", false}, {"D:/Music/Rock/1999", true}});
    check("the nearest ancestor decides", rules.is_checked("D:/Music/Rock/1999/January"));
}

// ---------------------------------------------------------------------------
// LibraryFolderStore: the rules above, persisted.
// ---------------------------------------------------------------------------

void test_folder_store_persists()
{
    std::printf("test_folder_store_persists\n");
    const std::string db = temp_db_path("folders.db");
    remove_db(db);

    {
        mp3::LibraryFolderStore store;
        check("a default constructed folder store is not open", !store.is_open());
        check("open() with an empty path fails", !store.open("").ok());

        const mp3::Status st = store.open(db);
        check("open() creates the database", st.ok());
        if (!st.ok()) {
            std::printf("  (open failed: %s)\n", st.describe().c_str());
            return;
        }

        std::vector<mp3::LibraryFolder> nodes;
        check("load() works on an empty table", store.load(nodes).ok());
        check_int("a fresh table is empty", static_cast<long long>(nodes.size()), 0);

        check("set_checked() writes a node", store.set_checked("D:/Music", true).ok());
        check("load() after write", store.load(nodes).ok());
        check_int("one row after one write", static_cast<long long>(nodes.size()), 1);
    }

    {
        // Reopen: the row must survive, and the case-insensitive match must
        // find it rather than adding a second row.
        mp3::LibraryFolderStore store;
        check("reopen", store.open(db).ok());
        std::vector<mp3::LibraryFolder> nodes;
        store.load(nodes);
        check_int("the row survived the reopen", static_cast<long long>(nodes.size()), 1);
        if (!nodes.empty()) {
            check_str("the stored path is normalised", nodes[0].path, "D:/Music");
            check("the stored flag is set", nodes[0].checked);
        }

        // Different case, same folder: update in place.
        check("set_checked() with other case", store.set_checked("d:/music", false).ok());
        store.load(nodes);
        check_int("a case variant does not create a second row",
                  static_cast<long long>(nodes.size()), 1);
        if (!nodes.empty()) check("the flag was updated", !nodes[0].checked);

        // Writing a parent drops every explicit descendant.
        check("check a child", store.set_checked("D:/Music/Rock", true).ok());
        check("check a grandchild", store.set_checked("D:/Music/Rock/1999", true).ok());
        store.load(nodes);
        check_int("three explicit nodes", static_cast<long long>(nodes.size()), 3);

        check("check the parent", store.set_checked("D:/Music", true).ok());
        store.load(nodes);
        check_int("checking the parent dropped both descendants",
                  static_cast<long long>(nodes.size()), 1);

        check("clear() removes the node", store.clear("D:/Music").ok());
        store.load(nodes);
        check_int("the table is empty again", static_cast<long long>(nodes.size()), 0);
        check("clearing a missing node is an error", !store.clear("D:/Music").ok());
    }
}

// ---------------------------------------------------------------------------
// SettingsStore: typed round trips, defaults, and the device id.
// ---------------------------------------------------------------------------

void test_settings_round_trip()
{
    std::printf("test_settings_round_trip\n");
    const std::string db = temp_db_path("settings.db");
    remove_db(db);

    mp3::SettingsStore store;
    check("open() with an empty path fails", !store.open("").ok());
    if (!store.open(db).ok()) {
        check("open() creates the database", false);
        return;
    }

    check("a device id is created on first open", !store.device_id().empty());
    check_int("the device id is 32 hex digits",
              static_cast<long long>(store.device_id().size()), 32);

    // Defaults: a missing row is not an error.
    bool flag = true;
    check("reading a missing bool works", store.get_bool("library.scan_on_start", false, flag).ok());
    check("a missing bool returns the default", !flag);

    std::int64_t number = 0;
    check("reading a missing int", store.get_int("library.scan_delay_seconds", 30, number).ok());
    check_int("a missing int returns the default", number, 30);

    std::string text;
    check("reading a missing string", store.get_string("ui.theme", "system", text).ok());
    check_str("a missing string returns the default", text, "system");

    // Round trips.
    check("write a bool", store.set_bool("library.scan_on_start", true, mp3::SettingScope::Device).ok());
    check("read it back", store.get_bool("library.scan_on_start", false, flag).ok());
    check("the bool round-tripped", flag);

    check("write an int", store.set_int("library.scan_delay_seconds", 45, mp3::SettingScope::Device).ok());
    check("read it back", store.get_int("library.scan_delay_seconds", 0, number).ok());
    check_int("the int round-tripped", number, 45);

    // A string with quotes and a newline: the JSON encoder has to escape both
    // and the decoder has to undo exactly what it wrote.
    const std::string tricky = "a \"quoted\" value\nwith a newline\\and a backslash";
    check("write a string needing escapes", store.set_string("ui.custom_seed_name", tricky, mp3::SettingScope::Shared).ok());
    check("read it back", store.get_string("ui.custom_seed_name", "", text).ok());
    check_str("the escaped string round-tripped", text, tricky);

    // A UTF-8 value, because every label in this app is Chinese.
    check("write a UTF-8 string", store.set_string("ui.language", "中文", mp3::SettingScope::Shared).ok());
    check("read it back", store.get_string("ui.language", "", text).ok());
    check_str("the UTF-8 string round-tripped", text, "中文");

    // Overwriting must update, not insert a second row.
    check("overwrite a bool", store.set_bool("library.scan_on_start", false, mp3::SettingScope::Device).ok());
    check("read the overwrite", store.get_bool("library.scan_on_start", true, flag).ok());
    check("the overwrite took effect", !flag);

    // The device id is stable across reopen, and different rows record it.
    const std::string device_id = store.device_id();
    store.close();
    if (store.open(db).ok()) {
        check_str("the device id survives a reopen", store.device_id(), device_id);
    }

    check("remove() deletes a row", store.remove("ui.language").ok());
    check("read after remove", store.get_string("ui.language", "fallback", text).ok());
    check_str("a removed key falls back to the default", text, "fallback");
}

// ---------------------------------------------------------------------------
// The scanner itself.
// ---------------------------------------------------------------------------

void test_scan_finds_and_is_idempotent()
{
    std::printf("test_scan_finds_and_is_idempotent\n");
    const std::string db = temp_db_path("scan.db");
    remove_db(db);

    const std::string root = make_dir("library");
    make_wav("library/one.wav", 4410);
    make_wav("library/two.wav", 8820);
    const std::string nested = make_dir("library/album");
    make_wav("library/album/three.wav", 13230);
    // Not audio: must be ignored.
    {
        const std::string junk = root + "/notes.txt";
        if (std::FILE* file = std::fopen(junk.c_str(), "wb")) std::fclose(file);
    }

    mp3::LibraryFolderStore folders;
    if (!folders.open(db).ok()) {
        check("open folder store", false);
        return;
    }
    check("check the library root", folders.set_checked(root, true).ok());

    mp3::LibraryScanner scanner;
    if (!scanner.open(db).ok()) {
        check("open scanner", false);
        return;
    }

    mp3::ScanResult first;
    const mp3::Status st = scanner.scan(nullptr, {}, first);
    check("the first scan succeeds", st.ok());
    if (!st.ok()) {
        std::printf("  (scan failed: %s)\n", st.describe().c_str());
        return;
    }
    check_int("three audio files were seen", static_cast<long long>(first.files_seen), 3);
    check_int("three files were registered", static_cast<long long>(first.new_files), 3);
    check_int("nothing was missing", static_cast<long long>(first.missing_files), 0);

    {
        mp3::LibraryStore library;
        library.open(db);
        int count = -1;
        library.track_count(count);
        check_int("the library has three tracks", count, 3);
    }

    // Second scan: no changes at all.  This is the claim the whole incremental
    // design rests on.
    mp3::ScanResult second;
    check("the second scan succeeds", scanner.scan(nullptr, {}, second).ok());
    check_int("the same three files were seen", static_cast<long long>(second.files_seen), 3);
    check_int("no new files the second time", static_cast<long long>(second.new_files), 0);
    check_int("no renames the second time", static_cast<long long>(second.renamed_files), 0);
    check_int("no updates the second time", static_cast<long long>(second.updated_files), 0);
    check_int("nothing went missing", static_cast<long long>(second.missing_files), 0);

    // The progress callback saw the phases in order and finished.
    std::vector<mp3::ScanPhase> phases;
    mp3::ScanResult third;
    scanner.scan(nullptr,
                 [&phases](const mp3::ScanProgress& progress) {
                     if (phases.empty() || phases.back() != progress.phase) {
                         phases.push_back(progress.phase);
                     }
                 },
                 third);
    check("progress was reported", !phases.empty());
    if (!phases.empty()) {
        check("the last phase is Finished", phases.back() == mp3::ScanPhase::Finished);
        check("enumeration came first", phases.front() == mp3::ScanPhase::Enumerating);
    }
}

void test_scan_detects_rename()
{
    std::printf("test_scan_detects_rename\n");
    const std::string db = temp_db_path("rename.db");
    remove_db(db);

    const std::string root = make_dir("rename_library");
    make_wav("rename_library/old_name.wav", 4410);

    mp3::LibraryFolderStore folders;
    folders.open(db);
    folders.set_checked(root, true);

    mp3::LibraryScanner scanner;
    scanner.open(db);
    mp3::ScanResult first;
    scanner.scan(nullptr, {}, first);
    check_int("one file registered", static_cast<long long>(first.new_files), 1);

    std::int64_t track_before = 0;
    {
        mp3::LibraryStore library;
        library.open(db);
        int count = 0;
        library.track_count(count);
        check_int("one track", count, 1);
        // Read the id via the path lookup.
        library.find_track_by_path(root + "/old_name.wav", track_before);
    }
    check("the track id is readable before the rename", track_before > 0);

    // Rename on disk: same bytes, same size, same mtime (rename does not touch
    // content).  This is exactly the case the (size, mtime) test exists for.
    std::error_code ec;
    std::filesystem::rename(root + "/old_name.wav", root + "/new_name.wav", ec);
    check("the fixture was renamed on disk", !ec);

    mp3::ScanResult second;
    check("the scan after the rename succeeds", scanner.scan(nullptr, {}, second).ok());
    check_int("the rename was recognised", static_cast<long long>(second.renamed_files), 1);
    check_int("the rename did not create a file", static_cast<long long>(second.new_files), 0);
    check_int("the rename did not report a deletion",
              static_cast<long long>(second.missing_files), 0);

    {
        mp3::LibraryStore library;
        library.open(db);
        int count = 0;
        library.track_count(count);
        check_int("still one track after the rename", count, 1);

        std::int64_t track_after = 0;
        const mp3::Status found = library.find_track_by_path(root + "/new_name.wav", track_after);
        check("the new path is in the library", found.ok());
        check_int("the rename kept the track id", track_after, track_before);
    }
}

void test_scan_marks_missing()
{
    std::printf("test_scan_marks_missing\n");
    const std::string db = temp_db_path("missing.db");
    remove_db(db);

    const std::string root = make_dir("missing_library");
    const std::string file = make_wav("missing_library/gone.wav", 4410);

    mp3::LibraryFolderStore folders;
    folders.open(db);
    folders.set_checked(root, true);

    mp3::LibraryScanner scanner;
    scanner.open(db);
    mp3::ScanResult first;
    scanner.scan(nullptr, {}, first);

    std::error_code ec;
    std::filesystem::remove(file, ec);
    check("the fixture was deleted on disk", !ec);

    mp3::ScanResult second;
    check("the scan after the delete succeeds", scanner.scan(nullptr, {}, second).ok());
    check_int("one file is now missing", static_cast<long long>(second.missing_files), 1);

    {
        mp3::LibraryStore library;
        library.open(db);
        int count = 0;
        library.track_count(count);
        // The row stays: an unplugged drive must not erase the library.
        check_int("the track row is kept", count, 1);

        mp3::TrackInfo info;
        std::int64_t id = 0;
        library.find_track_by_path(file, id);
        if (id != 0 && library.load_track(id, info).ok()) {
            check("has_local_file is cleared", !info.has_local_file);
            check("the path is no longer reported", info.path.empty());
        }
    }
}

void test_scan_skips_unchecked_subtree()
{
    std::printf("test_scan_skips_unchecked_subtree\n");
    const std::string db = temp_db_path("unchecked.db");
    remove_db(db);

    const std::string root = make_dir("unchecked_library");
    make_wav("unchecked_library/keep.wav", 4410);
    const std::string skip = make_dir("unchecked_library/skip");
    make_wav("unchecked_library/skip/ignored.wav", 8820);

    mp3::LibraryFolderStore folders;
    folders.open(db);
    folders.set_checked(root, true);
    folders.set_checked(skip, false);

    mp3::LibraryScanner scanner;
    scanner.open(db);
    mp3::ScanResult result;
    check("the scan succeeds", scanner.scan(nullptr, {}, result).ok());
    check_int("only the kept file was seen", static_cast<long long>(result.files_seen), 1);
    check_int("only one file was registered", static_cast<long long>(result.new_files), 1);

    // A checked folder under an unchecked one must still be reachable: the walk
    // goes through the unchecked parent without registering anything in it.
    const std::string deep = make_dir("unchecked_library/skip/deep");
    make_wav("unchecked_library/skip/deep/wanted.wav", 13230);
    {
        mp3::LibraryFolderStore again;
        again.open(db);
        again.set_checked(deep, true);
    }

    mp3::ScanResult third;
    check("the scan with a deep checked folder succeeds", scanner.scan(nullptr, {}, third).ok());
    check_int("the deep file was found", static_cast<long long>(third.new_files), 1);
    check_int("the unchecked middle file stayed out",
              static_cast<long long>(third.files_seen), 2);
}

void test_scan_cancel_leaves_library_intact()
{
    std::printf("test_scan_cancel_leaves_library_intact\n");
    const std::string db = temp_db_path("cancel.db");
    remove_db(db);

    const std::string root = make_dir("cancel_library");
    make_wav("cancel_library/a.wav", 4410);

    mp3::LibraryFolderStore folders;
    folders.open(db);
    folders.set_checked(root, true);

    mp3::LibraryScanner scanner;
    scanner.open(db);
    mp3::ScanResult first;
    scanner.scan(nullptr, {}, first);

    // Add a file and cancel before the scanner can finish.  An already-set
    // cancel flag is the deterministic version of "the user pressed stop".
    make_wav("cancel_library/b.wav", 8820);
    std::atomic<bool> cancel{true};
    mp3::ScanResult second;
    const mp3::Status st = scanner.scan(&cancel, {}, second);
    check("a cancelled scan is not an error", st.ok());
    check("the result says it was cancelled", second.cancelled);

    {
        mp3::LibraryStore library;
        library.open(db);
        int count = 0;
        library.track_count(count);
        check_int("the existing track is still there", count, 1);
    }
}

void test_scan_without_folders_is_an_error()
{
    std::printf("test_scan_without_folders_is_an_error\n");
    const std::string db = temp_db_path("nofolders.db");
    remove_db(db);

    mp3::LibraryScanner scanner;
    scanner.open(db);
    mp3::ScanResult result;
    const mp3::Status st = scanner.scan(nullptr, {}, result);
    check("scanning with no checked folder is an error", !st.ok());
    check("the error is InvalidState", st.code() == mp3::ErrorCode::InvalidState);
}

void test_scan_ignores_non_audio()
{
    std::printf("test_scan_ignores_non_audio\n");
    const std::string db = temp_db_path("nonaudio.db");
    remove_db(db);

    const std::string root = make_dir("nonaudio_library");
    make_wav("nonaudio_library/song.wav", 4410);
    for (const char* name : {"readme.txt", "cover.jpg", "data.bin"}) {
        const std::string path = root + "/" + name;
        if (std::FILE* file = std::fopen(path.c_str(), "wb")) std::fclose(file);
    }

    mp3::LibraryFolderStore folders;
    folders.open(db);
    folders.set_checked(root, true);

    mp3::LibraryScanner scanner;
    scanner.open(db);
    mp3::ScanResult result;
    scanner.scan(nullptr, {}, result);
    check_int("only the audio file was seen", static_cast<long long>(result.files_seen), 1);
}

/// The regression this covers: the scan filter used to compare only the
/// extension, so a JPEG renamed to `.mp3` was adopted into the library and then
/// failed at decode time.  It must now be dropped during enumeration.
// ---------------------------------------------------------------------------
// The scan split into enumerate() + ingest().
//
// The split exists so a platform that can only enumerate from its own language
// (a SAF tree on Android, where the only entry point is ContentResolver.query()
// from Kotlin) can hand the list to ingest() instead of reimplementing the
// reconcile and register passes.  The tests below are about the seam: the two
// halves must be usable alone, and scan() must still behave exactly as before.
// ---------------------------------------------------------------------------

void test_enumerate_does_not_write()
{
    std::printf("test_enumerate_does_not_write\n");
    const std::string db = temp_db_path("enumerate.db");
    remove_db(db);

    const std::string root = make_dir("enumerate_library");
    make_wav("enumerate_library/one.wav", 4410);
    make_wav("enumerate_library/two.wav", 8820);

    mp3::LibraryFolderStore folders;
    folders.open(db);
    folders.set_checked(root, true);

    mp3::LibraryScanner scanner;
    scanner.open(db);

    std::vector<mp3::ScannedFile> files;
    mp3::ScanResult walked;
    const mp3::Status st = scanner.enumerate(nullptr, {}, files, walked);
    check("enumerate succeeds", st.ok());
    check_int("enumerate returns both files", static_cast<long long>(files.size()), 2);
    check_int("the result reports both files", static_cast<long long>(walked.files_seen), 2);

    // The list carries what the reconcile pass needs, and nothing else.
    bool found_one = false;
    for (const mp3::ScannedFile& file : files) {
        if (file.name == "one.wav") {
            found_one = true;
            check("the folder is recorded", file.folder == root);
            check("the size was stat()ed", file.size > 0);
            check("the mtime was stat()ed", file.mtime_ms > 0);
        }
    }
    check("the enumerated names are the file names", found_one);

    {
        mp3::LibraryStore library;
        library.open(db);
        int count = -1;
        library.track_count(count);
        check_int("enumerate alone registered nothing", count, 0);
    }
}

void test_ingest_accepts_an_external_list()
{
    std::printf("test_ingest_accepts_an_external_list\n");
    const std::string db = temp_db_path("ingest.db");
    remove_db(db);

    const std::string root = make_dir("ingest_library");
    const std::string song = make_wav("ingest_library/song.wav", 4410);

    mp3::LibraryFolderStore folders;
    folders.open(db);
    folders.set_checked(root, true);

    // Hand-built on purpose: this is the shape a Kotlin enumerator would
    // produce.  ingest() must not ask the disk where the files are -- it only
    // needs the (size, mtime) pair, which comes from the caller's own stat().
    mp3::ScannedFile entry;
    entry.path = song;
    entry.folder = root;
    entry.name = "song.wav";
    {
        std::error_code ec;
        entry.size = static_cast<std::int64_t>(std::filesystem::file_size(song, ec));
        check("the fixture size is readable", !ec);
        const auto mtime = std::filesystem::last_write_time(song, ec);
        check("the fixture mtime is readable", !ec);
        // Milliseconds since the epoch, the unit track_files stores.  Clamping
        // at zero is fine: the value is only compared against itself later.
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            mtime.time_since_epoch())
                            .count();
        entry.mtime_ms = ms;
    }

    mp3::LibraryScanner scanner;
    scanner.open(db);

    std::vector<mp3::ScannedFile> files{entry};
    mp3::ScanResult result;
    const mp3::Status st = scanner.ingest(files, nullptr, {}, result);
    check("ingest succeeds", st.ok());
    check_int("the result saw one file", static_cast<long long>(result.files_seen), 1);
    check_int("the file was registered", static_cast<long long>(result.new_files), 1);
    check_int("nothing was reported missing",
              static_cast<long long>(result.missing_files), 0);

    {
        mp3::LibraryStore library;
        library.open(db);
        int count = -1;
        library.track_count(count);
        check_int("the library has the track", count, 1);
    }

    // A second ingest of the *same* hand-built list is deliberately not
    // asserted to be a no-op: register_file() records the size and mtime it
    // stat()s itself, and a value computed another way can differ by rounding,
    // which would read as "the bytes changed".  The no-op guarantee is asserted
    // in test_scan_equals_enumerate_then_ingest, where the list comes from
    // enumerate() and therefore from the same stat() as the stored row.
}

void test_scan_equals_enumerate_then_ingest()
{
    std::printf("test_scan_equals_enumerate_then_ingest\n");
    const std::string db = temp_db_path("split.db");
    remove_db(db);

    const std::string root = make_dir("split_library");
    make_wav("split_library/a.wav", 4410);
    make_wav("split_library/b.wav", 8820);
    make_dir("split_library/sub");
    make_wav("split_library/sub/c.wav", 13230);

    mp3::LibraryFolderStore folders;
    folders.open(db);
    folders.set_checked(root, true);

    mp3::LibraryScanner scanner;
    scanner.open(db);

    std::vector<mp3::ScannedFile> files;
    mp3::ScanResult walked;
    check("enumerate succeeds", scanner.enumerate(nullptr, {}, files, walked).ok());

    mp3::ScanResult ingested;
    check("ingest succeeds", scanner.ingest(files, nullptr, {}, ingested).ok());
    check_int("the split scan registered the same three",
              static_cast<long long>(ingested.new_files), 3);
    check_int("the split scan saw the same three",
              static_cast<long long>(ingested.files_seen), 3);
    check_int("nothing was missing", static_cast<long long>(ingested.missing_files), 0);

    // scan() on the same tree changes nothing, which also proves the two paths
    // leave the database in the same state.
    mp3::ScanResult whole;
    check("scan succeeds", scanner.scan(nullptr, {}, whole).ok());
    check_int("scan sees the same three", static_cast<long long>(whole.files_seen), 3);
    check_int("scan found no new files", static_cast<long long>(whole.new_files), 0);
    check_int("scan found no renames", static_cast<long long>(whole.renamed_files), 0);
    check_int("scan found nothing missing", static_cast<long long>(whole.missing_files), 0);
}

void test_ingest_without_open_is_an_error()
{
    std::printf("test_ingest_without_open_is_an_error\n");
    mp3::LibraryScanner scanner;
    std::vector<mp3::ScannedFile> files;
    mp3::ScanResult result;
    const mp3::Status st = scanner.ingest(files, nullptr, {}, result);
    check("ingest on a closed scanner is an error", !st.ok());
    check("the error is InvalidState", st.code() == mp3::ErrorCode::InvalidState);
}

void test_scan_ignores_misnamed_audio()
{
    std::printf("test_scan_ignores_misnamed_audio\n");
    const std::string db = temp_db_path("misnamed.db");
    remove_db(db);

    const std::string root = make_dir("misnamed_library");
    // A real WAV wearing a `.mp3` name: the signature decides, so this is kept.
    // Metadata reading still keys on the extension, so TagLib prints "Could not
    // find an MPEG frame in the stream" here -- expected, not a failure.
    make_wav("misnamed_library/song.mp3", 4410);

    // A real JPEG (SOI + APP0) wearing an audio extension.
    {
        const unsigned char jpeg[] = {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 'J', 'F',
                                      'I',  'F',  0x00, 0x01, 0x01, 0x00, 0x00, 0x01};
        if (std::FILE* file = std::fopen((root + "/cover.mp3").c_str(), "wb")) {
            std::fwrite(jpeg, 1, sizeof jpeg, file);
            std::fclose(file);
        }
    }
    // A PNG wearing `.flac`.
    {
        const unsigned char png[] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
        if (std::FILE* file = std::fopen((root + "/art.flac").c_str(), "wb")) {
            std::fwrite(png, 1, sizeof png, file);
            std::fclose(file);
        }
    }

    mp3::LibraryFolderStore folders;
    folders.open(db);
    folders.set_checked(root, true);

    mp3::LibraryScanner scanner;
    scanner.open(db);
    mp3::ScanResult result;
    scanner.scan(nullptr, {}, result);
    check_int("misnamed images are not counted as files",
              static_cast<long long>(result.files_seen), 1);
}

}  // namespace

int main()
{
    reset_dir();

    test_folder_path_normalisation();
    test_folder_rules_tristate();
    test_folder_store_persists();
    test_settings_round_trip();
    test_scan_finds_and_is_idempotent();
    test_scan_detects_rename();
    test_scan_marks_missing();
    test_scan_skips_unchecked_subtree();
    test_scan_cancel_leaves_library_intact();
    test_scan_without_folders_is_an_error();
    test_scan_ignores_non_audio();
    test_scan_ignores_misnamed_audio();
    test_enumerate_does_not_write();
    test_ingest_accepts_an_external_list();
    test_scan_equals_enumerate_then_ingest();
    test_ingest_without_open_is_an_error();

    if (g_failures == 0) {
        std::printf("\nPASSED (0 failures)\n");
        return 0;
    }
    std::printf("\nFAILED (%d failures)\n", g_failures);
    return 1;
}
