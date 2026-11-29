// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Metadata reader tests.
//
// Two kinds of case here, and both matter:
//
//   * synthetic files we write ourselves -- deterministic, always available,
//     and they cover the "no tags at all" path that real music files rarely hit;
//   * the two files in test_music/ -- real TagLib output from real encoders,
//     including a path with a non-ASCII character in it.  Those are skipped
//     (not failed) when the directory is absent, so a fresh clone or a CI run
//     without the sample music still passes.
//
// The assertions that look fussy (exact duration, bitrate in bps) are there
// because the right answers are already known from ffprobe, and a silent unit
// regression (kbps vs bps, seconds vs ms) is otherwise invisible until a user
// sees "2.1 kbps" or a slider that does not line up with the audio.

#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <string>

#include "mp3/core.h"
#include "mp3/metadata.h"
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

void check_str(const char* what, const std::string& actual, const char* expected)
{
    if (actual == expected) {
        std::printf("  ok    %s\n", what);
    } else {
        std::printf("  FAIL  %s (got '%s', want '%s')\n", what, actual.c_str(),
                    expected);
        ++g_failures;
    }
}

/// Path to a file under test_music/, or empty when the sample set is absent.
///
/// ctest runs the tests with the build directory as the working directory, so
/// the sample directory is reached through a relative hop back to the source
/// tree, configured through MUSIC_TEST_DIR when the build knows it.
std::string sample(const char* name)
{
#ifdef MP3_TEST_MUSIC_DIR
    const std::string path = std::string(MP3_TEST_MUSIC_DIR) + "/" + name;
    if (mp3::test::file_exists(path)) return path;
#endif
    const std::string local = std::string("test_music/") + name;
    if (mp3::test::file_exists(local)) return local;
    return {};
}

void test_untagged_wav(const std::string& dir)
{
    std::printf("[untagged wav]\n");

    const std::string path = dir + "/untagged.wav";
    if (!mp3::test::write_test_wav(path, 4410, 44100)) {
        check(false, "write fixture");
        return;
    }

    mp3::TrackMetadata meta;
    const mp3::Status st = mp3::read_metadata(path, meta);
    check(st.ok(), "read_metadata ok");
    if (!st.ok()) {
        std::printf("        status: %s\n", st.describe().c_str());
        std::remove(path.c_str());
        return;
    }

    // A file with no tags is a normal case, not an error: the UI falls back to
    // showing the file name, and it must not show a broken row.
    check(!meta.has_tags(), "has_tags() false for untagged file");
    check(meta.title.empty(), "title empty");
    check(meta.artist.empty(), "artist empty");
    check_int("year 0 when absent", meta.year, 0);
    check_int("track 0 when absent", meta.track, 0);

    check_int("wav sample_rate", meta.audio.sample_rate, 44100);
    check_int("wav channels", meta.audio.channels, 2);
    // 4410 frames at 44100 Hz is exactly 100 ms.
    check_int("wav duration_ms", meta.audio.duration_ms, 100);

    mp3::CoverArt cover;
    const mp3::Status cs = mp3::read_cover(path, cover);
    check(cs.ok(), "read_cover ok");
    check(cover.empty(), "no embedded cover");

    std::remove(path.c_str());
}

void test_real_files()
{
    // Values cross-checked against ffprobe.  duration_ms is TagLib's number,
    // which for MP3 includes encoder delay -- see taglib_metadata.cpp.
    struct Expectation {
        const char* file;
        const char* title;
        const char* artist;
        int sample_rate;
        int64_t duration_ms;
        std::size_t cover_bytes_min;
    };

    const Expectation expected[] = {
        {"Bandari - Snowdreams.flac", "Snowdreams", "Bandari", 44100, 293427,
         40000},
        {"Binary Haze Interactive、Mili - North.mp3", "North",
         "Binary Haze Interactive/Mili", 44100, 225855, 18000},
    };

    for (const Expectation& e : expected) {
        std::printf("[%s]\n", e.file);
        const std::string path = sample(e.file);
        if (path.empty()) {
            std::printf("  skip  sample not present\n");
            continue;
        }

        mp3::TrackMetadata meta;
        const mp3::Status st = mp3::read_metadata(path, meta);
        check(st.ok(), "read ok");
        if (!st.ok()) {
            std::printf("        status: %s\n", st.describe().c_str());
            continue;
        }

        check_str("title", meta.title, e.title);
        check_str("artist", meta.artist, e.artist);
        check(meta.has_tags(), "has_tags() true");
        check_int("sample_rate", meta.audio.sample_rate, e.sample_rate);
        check_int("channels", meta.audio.channels, 2);
        check_int("duration_ms", meta.audio.duration_ms, e.duration_ms);
        // TagLib reports kbps; the interface promises bits per second.
        check(meta.audio.bitrate >= 100000, "bitrate stored in bps");
        check(meta.track > 0, "track number parsed");

        mp3::CoverArt cover;
        const mp3::Status cs = mp3::read_cover(path, cover);
        check(cs.ok(), "cover read ok");
        check(!cover.empty(), "cover present");
        check(cover.front, "cover declared front");
        check_str("cover mime", cover.mime_type, "image/jpeg");
        check(cover.data.size() >= 2 && cover.data[0] == 0xFF &&
                  cover.data[1] == 0xD8,
              "cover payload starts with the JPEG SOI marker");
        check(cover.data.size() >= e.cover_bytes_min, "cover size sane");
    }
}

/// A path whose directory part is non-ASCII as well as the file name.
///
/// On Windows TagLib's char* FileName constructor mangles anything above
/// ASCII -- the file then fails to open with "Could not open file" -- so this
/// is the regression test for the UTF-8 to UTF-16 conversion.  Without it the
/// bug only shows up for users with Chinese or accented song titles.
void test_non_ascii_path(const std::string& dir)
{
    std::printf("[non-ascii path]\n");

    const std::string nested = dir + "/\xE4\xB8\xAD\xE6\x96\x87";
    std::error_code ec;
    // reinterpret_cast rather than u8path(): the latter is deprecated in C++20
    // and would warn in our own code, which we keep warning-clean.
    std::filesystem::create_directories(
        std::filesystem::path(
            reinterpret_cast<const char8_t*>(nested.c_str())),
        ec);
    if (ec) {
        check(false, "create directory");
        return;
    }

    const std::string path = nested + "/untagged\xE3\x80\x81name.wav";
    if (!mp3::test::write_test_wav(path, 4800, 48000)) {
        check(false, "write fixture");
        return;
    }

    mp3::TrackMetadata meta;
    const mp3::Status st = mp3::read_metadata(path, meta);
    check(st.ok(), "non-ascii path opens");
    if (st.ok()) check_int("non-ascii sample_rate", meta.audio.sample_rate, 48000);
    else std::printf("        status: %s\n", st.describe().c_str());

    std::remove(path.c_str());

    // Remove the directory too, not just the file: this test runs in whatever
    // directory the binary was started from, so leaving the non-ASCII directory
    // behind pollutes the source tree whenever the test is run by hand instead
    // of through ctest (which sets a working directory under build/).
    std::filesystem::remove_all(
        std::filesystem::path(
            reinterpret_cast<const char8_t*>(nested.c_str())),
        ec);
}

void test_error_paths()
{
    std::printf("[error paths]\n");

    mp3::TrackMetadata meta;
    check(!mp3::read_metadata("", meta).ok(), "empty path rejected");
    check(!mp3::read_metadata("no/such/file.flac", meta).ok(),
          "missing file fails");

    const std::string junk = "not_really_audio.bin";
    if (std::FILE* f = std::fopen(junk.c_str(), "wb")) {
        static const char payload[] = "this is not an audio file, not even close";
        std::fwrite(payload, 1, sizeof(payload), f);
        std::fclose(f);
        check(!mp3::read_metadata(junk, meta).ok(), "garbage file fails");
        std::remove(junk.c_str());
    } else {
        check(false, "write junk fixture");
    }

    mp3::CoverArt cover;
    check(!mp3::read_cover("", cover).ok(), "empty path rejected (cover)");
    check(!mp3::read_cover("no/such/file.flac", cover).ok(),
          "missing file fails (cover)");

    check(mp3::metadata_supported(), "metadata_supported() true");
}

}  // namespace

int main()
{
    if (!mp3::metadata_supported()) {
        std::printf("SKIPPED: no metadata backend compiled in\n");
        return 0;
    }

    std::printf("MusicPlayer3 metadata test\n");

    // Fixtures go next to the executable, never into the source tree.
    const std::string dir = ".";
    test_untagged_wav(dir);
    test_real_files();
    test_non_ascii_path(dir);
    test_error_paths();

    std::printf("\n%s (%d failure%s)\n", g_failures == 0 ? "PASSED" : "FAILED",
                g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
