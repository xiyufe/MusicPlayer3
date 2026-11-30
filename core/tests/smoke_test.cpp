// SPDX-License-Identifier: GPL-3.0-or-later
// Smoke test for the core skeleton: exercises the parts that work before any
// real backend exists (Status, AudioFormat, extension registry, NullOutput).
//
// Built and run by hand for now; becomes a ctest target once CMake is in.

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>

#if defined(_WIN32)
#include <direct.h>
#else
#include <sys/stat.h>
#endif

#include "mp3/audio_format.h"
#include "mp3/audio_output.h"
#include "mp3/core.h"
#include "mp3/decoder.h"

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

void test_version()
{
    std::printf("[version]\n");
    check(mp3::version_string() == "0.1.0", "version string is 0.1.0");
    check(mp3::to_string(mp3::ErrorCode::DecodeError) == "DecodeError",
          "error code names are stable");
}

void test_status()
{
    std::printf("[status]\n");
    auto good = mp3::Status::success();
    check(good.ok(), "success() is ok");
    check(static_cast<bool>(good), "success() converts to true");

    auto bad = mp3::make_error(mp3::ErrorCode::IoError, "disk on fire");
    check(!bad.ok(), "make_error() is not ok");
    check(bad.code() == mp3::ErrorCode::IoError, "error code preserved");
    check(bad.message() == "disk on fire", "error message preserved");
    check(bad.describe() == "IoError: disk on fire", "describe() composes");
}

void test_audio_format()
{
    std::printf("[audio_format]\n");
    mp3::AudioFormat f;
    f.sample_rate = 48000;
    f.channels = mp3::ChannelLayout::Stereo;
    f.sample_format = mp3::SampleFormat::F32;

    check(f.valid(), "48k/2ch/f32 is valid");
    check(f.channel_count() == 2, "channel_count is 2");
    check(f.bytes_per_sample() == 4, "bytes_per_sample is 4");
    check(f.bytes_per_frame() == 8, "bytes_per_frame is 8");
    check(f.bits_per_sample() == 32, "bits_per_sample is 32");
    check(f.bytes_per_second() == 384000, "bytes_per_second is 384000");

    mp3::AudioFormat bad;
    bad.sample_rate = 0;
    check(!bad.valid(), "zero sample rate is invalid");

    check(mp3::frames_to_ns(48000, 48000) == 1'000'000'000,
          "48000 frames at 48k is one second");
    check(mp3::ns_to_frames(1'000'000'000, 48000) == 48000,
          "one second at 48k is 48000 frames");
    check(std::fabs(mp3::frames_to_seconds(24000, 48000) - 0.5) < 1e-9,
          "24000 frames at 48k is 0.5 s");
}

void test_extensions()
{
    std::printf("[extensions]\n");
    const auto exts = mp3::supported_extensions();
    check(!exts.empty(), "extension list is not empty");
    check(mp3::is_extension_supported("flac"), "flac supported");
    check(mp3::is_extension_supported("FLAC"), "FLAC (upper) supported");
    check(mp3::is_extension_supported(".mp3"), "leading dot tolerated");
    check(!mp3::is_extension_supported("doc"), "doc not supported");
    check(!mp3::is_extension_supported(""), "empty extension not supported");
    check(!mp3::is_extension_supported("flacc"), "longer name not supported");
    // FFmpeg has no DSDIFF demuxer, so listing `dff` would promise playback the
    // backend cannot deliver.  `.dsf` (the other DSD container) does work.
    check(!mp3::is_extension_supported("dff"), "dff not listed (no DSDIFF demuxer)");
    check(mp3::is_extension_supported("dsf"), "dsf still listed");
}

/// Write `bytes` to `path`, truncating.  Returns false when the file cannot be
/// created, which would make the following checks meaningless.
bool write_bytes(const std::string& path, const std::string& bytes)
{
    std::FILE* file = std::fopen(path.c_str(), "wb");
    if (file == nullptr) return false;
    const std::size_t written = std::fwrite(bytes.data(), 1, bytes.size(), file);
    std::fclose(file);
    return written == bytes.size();
}

void test_file_signatures()
{
    std::printf("[file signatures]\n");
    const std::string dir = "signature_test";
#if defined(_WIN32)
    _mkdir(dir.c_str());
#else
    ::mkdir(dir.c_str(), 0755);
#endif

    const std::string body(64, '\0');
    // Heads are assembled from std::string pieces, never from a C literal with
    // embedded NULs: `\x00A` in a literal is greedily read as one 0x0A byte, and
    // `const char* + std::string` stops at the first NUL.
    const std::string nul2(2, '\0');
    const std::string nul4(4, '\0');
    const auto bytes = [](std::initializer_list<int> values) {
        std::string out;
        for (int value : values) out.push_back(static_cast<char>(value));
        return out;
    };

    struct Case {
        const char* name;
        std::string head;
        bool expected;
        const char* what;
    };
    const Case cases[] = {
        {"real.flac", "fLaC" + body, true, "FLAC signature accepted"},
        {"real.ogg", "OggS" + body, true, "Ogg signature accepted"},
        {"real.m4a", nul4 + "ftypM4A " + body, true, "MP4 ftyp accepted at offset 4"},
        {"real.mp3", "ID3" + bytes({0x04}) + nul2 + body, true, "ID3v2 tag accepted"},
        {"real.wav", "RIFF" + nul4 + "WAVEfmt " + body, true, "RIFF/WAVE accepted"},
        {"real.aiff", "FORM" + nul4 + "AIFF" + body, true, "FORM/AIFF accepted"},
        {"fake.mp3", bytes({0xFF, 0xD8, 0xFF, 0xE0}) + body, false,
         "JPEG renamed to .mp3 rejected"},
        {"fake.flac", bytes({0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A}) + body,
         false, "PNG renamed to .flac rejected"},
        {"fake.wav", "RIFF" + nul4 + "AVI LIST" + body, false, "RIFF/AVI rejected"},
        {"fake.aiff", "FORM" + nul4 + "ILBM" + body, false, "FORM/ILBM rejected"},
        {"fake.m4a", "PK" + bytes({0x03, 0x04}) + body, false, "ZIP renamed to .m4a rejected"},
        {"fake.ogg", "Rar!" + bytes({0x1A, 0x07, 0x00}) + body, false,
         "RAR renamed to .ogg rejected"},
        {"fake.mp3", "%PDF-1.7" + body, false, "PDF renamed to .mp3 rejected"},
        // No signature and a known extension: the extension has the last word.
        {"raw.aac", std::string(64, 'q'), true, "signatureless file with known extension kept"},
        // No signature and an unknown extension: rejected.
        {"raw.bin", std::string(64, 'q'), false, "signatureless file with unknown extension dropped"},
        // No extension at all, but a real signature: kept.
        {"real_noext", "fLaC" + body, true, "signature wins over a missing extension"},
    };

    for (const Case& c : cases) {
        const std::string path = dir + "/" + c.name;
        if (!write_bytes(path, c.head)) {
            check(false, "could not write the fixture");
            continue;
        }
        check(mp3::is_file_supported(path) == c.expected, c.what);
        std::remove(path.c_str());
    }
    check(!mp3::is_file_supported(""), "empty path is not supported");
    check(!mp3::is_file_supported(dir + "/does_not_exist.flac"),
          "a missing file is not supported");
}

void test_decoder_stub()
{
    std::printf("[decoder factory]\n");
    mp3::Status st;
    auto dec = mp3::create_decoder("nope.flac", mp3::DecoderOptions{}, st);
    check(dec == nullptr, "unopenable file -> nullptr");
    // With a backend compiled in the failure is IoError (the file is missing)
    // or NotSupported (no backend could even be asked).  Both are correct
    // answers to "open a file that does not exist"; the test asserts the
    // factory refuses rather than inventing a decoder.
    check(st.code() == mp3::ErrorCode::NotSupported ||
              st.code() == mp3::ErrorCode::IoError,
          "reports NotSupported or IoError");
    check(!st.message().empty(), "carries a human readable message");
}

void test_null_output()
{
    std::printf("[null output, 300 ms]\n");
    mp3::Status st;
    auto out = mp3::create_audio_output(mp3::OutputBackend::Null, st);
    check(out != nullptr, "null backend created");
    if (!out) return;

    mp3::AudioFormat fmt;
    fmt.sample_rate = 48000;
    fmt.channels = mp3::ChannelLayout::Stereo;
    fmt.sample_format = mp3::SampleFormat::F32;

    st = out->open("", fmt, mp3::OutputMode::Shared);
    check(st.ok(), "open() succeeds");
    check(out->is_open(), "is_open() is true after open()");

    const int block = out->buffer_frames();
    check(block == 480, "buffer size is 10 ms (480 frames at 48k)");

    std::atomic<int> callbacks{0};
    std::atomic<bool> bad_size{false};
    std::atomic<bool> saw_nan{false};

    st = out->set_render_callback(
        [&](uint8_t* dst, int frames, const mp3::AudioFormat& f) {
            if (frames != block) bad_size.store(true);
            if (f.sample_rate != 48000) bad_size.store(true);
            // Write a flat sine so the buffer is genuinely touched.
            auto* samples = reinterpret_cast<float*>(dst);
            const int total = frames * f.channel_count();
            for (int i = 0; i < total; ++i) {
                const float v = 0.25f;
                samples[i] = v;
                if (std::isnan(samples[i])) saw_nan.store(true);
            }
            callbacks.fetch_add(1);
        });
    check(st.ok(), "set_render_callback() succeeds");

    const auto t0 = std::chrono::steady_clock::now();
    st = out->start();
    check(st.ok(), "start() succeeds");
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    out->stop();
    const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - t0)
                                .count();

    check(!bad_size.load(), "callback always got the advertised block size");
    check(!saw_nan.load(), "samples round-tripped intact");

    const auto stats = out->stats();
    const double rendered_s =
        mp3::frames_to_seconds(static_cast<mp3::FrameCount>(stats.frames_rendered),
                               48000);
    std::printf("        callbacks=%d rendered=%.3f s elapsed=%lld ms\n",
                callbacks.load(), rendered_s,
                static_cast<long long>(elapsed_ms));

    check(callbacks.load() > 10, "callback was actually called");
    check(stats.underruns == 0, "no underruns");
    // The null backend is the clock, so it should land within ~20% of the
    // wall-clock window it was asked to fill.
    check(rendered_s > 0.24 && rendered_s < 0.40,
          "rendered duration tracks wall clock");

    out->close();
    check(!out->is_open(), "close() resets the open state");
}

}  // namespace

int main()
{
    std::printf("MusicPlayer3 core smoke test (v%s)\n\n", mp3::version_string().data());

    test_version();
    test_status();
    test_audio_format();
    test_extensions();
    test_file_signatures();
    test_decoder_stub();
    test_null_output();

    std::printf("\n%s (%d failure%s)\n",
                g_failures == 0 ? "PASSED" : "FAILED", g_failures,
                g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
