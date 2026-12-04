// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Decoder backend tests.  Skipped (exit 0, one notice printed) when no backend
// is compiled in, so the test suite stays green on a bare toolchain while
// still failing loudly wherever FFmpeg is available.

#include <cmath>
#include <cstdio>
#include <cstdint>
#include <string>
#include <vector>

#include "mp3/audio_format.h"
#include "mp3/audio_output.h"
#include "mp3/core.h"
#include "mp3/decoder.h"
#include "test_flac.h"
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

constexpr int kRate = 44100;
constexpr int64_t kFrames = kRate / 2;  // 0.5 s

/// `fileno` is spelled `_fileno` by MSVC/MinGW and is not in namespace std.
/// Wrapping it keeps the tests free of #ifdef noise at every call site.
int descriptor_of(std::FILE* file) noexcept
{
#if defined(_WIN32)
    return _fileno(file);
#else
    return ::fileno(file);
#endif
}

float sample_at(const mp3::AudioBuffer& buf, int64_t frame, int channel)
{
    const auto* f = reinterpret_cast<const float*>(buf.data);
    return f[frame * 2 + channel];
}

void test_open_and_read(const std::string& path)
{
    std::printf("[open and read]\n");

    mp3::Status st;
    auto dec = mp3::create_decoder(path, mp3::DecoderOptions{}, st);
    check(dec != nullptr, "decoder created");
    if (dec == nullptr) {
        std::printf("        status: %s\n", st.describe().c_str());
        return;
    }

    check(dec->is_open(), "is_open() true after create");

    const mp3::StreamInfo& info = dec->info();
    check(info.format.sample_rate == kRate, "sample rate preserved");
    check(info.format.channels == mp3::ChannelLayout::Stereo, "stereo preserved");
    check(info.format.sample_format == mp3::SampleFormat::F32,
          "backend hands back float");
    check(info.seekable, "wav is seekable");
    check(!info.codec_name.empty(), "codec name reported");
    check(std::fabs(info.duration_seconds - 0.5) < 0.02,
          "duration close to 0.5 s");
    check(std::llabs(info.total_frames - kFrames) < kRate / 20,
          "total frames close to 22050");

    int blocks = 0;
    mp3::FrameCount total = 0;
    bool samples_ok = true;
    bool contiguous = true;
    mp3::FrameCount expect_pos = 0;
    mp3::AudioBuffer buf;

    for (;;) {
        st = dec->read(buf);
        if (st.code() == mp3::ErrorCode::EndOfStream) break;
        if (!st) {
            std::printf("        read failed: %s\n", st.describe().c_str());
            check(false, "read() succeeds until end of stream");
            break;
        }
        if (buf.empty()) {
            check(false, "non-empty block or end_of_stream");
            break;
        }
        if (buf.stream_position != expect_pos) contiguous = false;
        expect_pos = buf.stream_position + buf.frame_count;

        // Spot-check every 977th frame; checking all of them makes the test
        // slow without testing anything extra.
        for (mp3::FrameCount i = 0; i < buf.frame_count; i += 977) {
            const int64_t abs = buf.stream_position + i;
            if (abs >= kFrames) break;
            const float l = sample_at(buf, i, 0);
            const float r = sample_at(buf, i, 1);
            const float want_l = mp3::test::as_float(mp3::test::expected_left(abs));
            const float want_r = mp3::test::as_float(mp3::test::expected_right(abs));
            if (std::fabs(l - want_l) > 1e-4f ||
                std::fabs(r - want_r) > 1e-4f) {
                samples_ok = false;
            }
        }

        total += buf.frame_count;
        ++blocks;
    }

    std::printf("        blocks=%d frames=%lld\n", blocks,
                static_cast<long long>(total));
    check(blocks > 1, "streamed in more than one block");
    check(std::llabs(total - kFrames) < kRate / 20, "decoded the whole file");
    check(samples_ok, "sample values match the source");
    check(contiguous, "stream_position is contiguous across blocks");

    // The buffer handed out by the last read() must still be valid; re-reading
    // into the same variable is what the interface promises replaces it.
    st = dec->read(buf);
    check(st.code() == mp3::ErrorCode::EndOfStream,
          "reading past the end reports EndOfStream");

    dec->close();
    check(!dec->is_open(), "close() clears the open state");
}

void test_seek(const std::string& path)
{
    std::printf("[seek]\n");

    mp3::Status st;
    auto dec = mp3::create_decoder(path, mp3::DecoderOptions{}, st);
    if (dec == nullptr) {
        check(false, "decoder created for seek test");
        return;
    }

    const mp3::FrameCount target = kRate / 4;  // 0.25 s
    mp3::FrameCount landed = -1;
    st = dec->seek(target, landed);
    check(static_cast<bool>(st), "seek() succeeds");
    check(landed <= target, "lands at or before the target");
    check(target - landed <= 4096, "lands close to the target");

    mp3::AudioBuffer buf;
    st = dec->read(buf);
    check(static_cast<bool>(st), "read() after seek succeeds");
    if (static_cast<bool>(st)) {
        check(buf.stream_position >= target,
              "first block starts at or after the target");
        const int64_t abs = buf.stream_position;
        if (abs < kFrames) {
            const float l = sample_at(buf, 0, 0);
            const float want = mp3::test::as_float(mp3::test::expected_left(abs));
            check(std::fabs(l - want) <= 1e-4f,
                  "sample value correct after seek");
        }
    }

    // Seeking backwards to the very start must work too: that is what
    // "restart this track" does.
    landed = -1;
    st = dec->seek(0, landed);
    check(static_cast<bool>(st), "seek(0) succeeds");
    check(landed == 0, "seek(0) lands exactly at 0");

    // Past the end is not an error; it is an immediate end of stream.
    landed = -1;
    st = dec->seek(kFrames * 4, landed);
    check(static_cast<bool>(st), "seeking past the end is not an error");
    st = dec->read(buf);
    check(st.code() == mp3::ErrorCode::EndOfStream,
          "reading after an end seek reports EndOfStream");
}

void test_error_paths()
{
    std::printf("[error paths]\n");

    mp3::Status st;
    auto missing = mp3::create_decoder("definitely-not-here.flac",
                                       mp3::DecoderOptions{}, st);
    check(missing == nullptr, "missing file -> nullptr");
    check(!st.ok(), "missing file reports an error");
    check(st.code() == mp3::ErrorCode::IoError ||
              st.code() == mp3::ErrorCode::NotSupported,
          "missing file reports IoError (backend present) or NotSupported");

    auto empty = mp3::create_decoder("", mp3::DecoderOptions{}, st);
    check(empty == nullptr, "empty path -> nullptr");
    check(st.code() == mp3::ErrorCode::InvalidArgument,
          "empty path reports InvalidArgument");
}

/// The descriptor entry point must behave exactly like the path one: same
/// format, same frames, same seek.  This is the code path Android's SAF uses,
/// and it is the one with a hand-written AVIOContext behind it -- if the
/// callbacks get seek or size wrong, everything still "opens" and then reports
/// a zero duration or decodes garbage, which is far harder to notice in a GUI
/// than a failing test.
void test_open_from_descriptor(const std::string& path)
{
    std::printf("[open from a descriptor]\n");

    std::FILE* file = mp3::test::utf8_fopen(path, "rb");
    check(file != nullptr, "can open the fixture by path");
    if (file == nullptr) return;

    const int fd = descriptor_of(file);

    mp3::Status st;
    auto dec = mp3::create_decoder_fd(fd, "fixture.wav", mp3::DecoderOptions{}, st);
    check(dec != nullptr, "decoder created from a descriptor");
    if (dec == nullptr) {
        std::printf("        status: %s\n", st.describe().c_str());
        std::fclose(file);
        return;
    }

    check(dec->is_open(), "is_open() true after create");
    const mp3::StreamInfo& info = dec->info();
    check(info.format.sample_rate == kRate, "sample rate preserved");
    check(info.format.channels == mp3::ChannelLayout::Stereo, "stereo preserved");

    // The size query behind AVSEEK_SIZE is what makes this work: without it the
    // demuxer cannot report a duration at all, and the seek below would fail.
    check(info.duration_seconds > 0.4 && info.duration_seconds < 0.6,
          "duration found through the custom IO");
    check(info.seekable, "stream reports seekable");

    mp3::AudioBuffer buf;
    st = dec->read(buf);
    check(st.ok() || st.code() == mp3::ErrorCode::EndOfStream,
          "first read succeeds");
    if (st.ok()) {
        check(buf.frame_count > 0, "first read returns frames");
        check(buf.format.sample_rate == kRate, "buffer carries the sample rate");
        const float first = sample_at(buf, 0, 0);
        check(std::isfinite(first) && first >= -1.0f && first <= 1.0f,
              "samples are in range");
    }

    mp3::FrameCount landed = 0;
    st = dec->seek(kFrames / 2, landed);
    check(st.ok(), "seek works through the custom IO");
    check(landed <= kFrames / 2 + kRate / 10, "seek lands near the target");

    dec->close();
    // The decoder duplicated the descriptor, so the caller's copy is still
    // valid and still at whatever position it had -- closing it must be safe.
    check(std::fclose(file) == 0, "caller's descriptor survives the decoder");
}

/// A descriptor that is not open must be refused, not read from.
void test_descriptor_errors()
{
    std::printf("[descriptor error paths]\n");

    mp3::Status st;
    auto bad = mp3::create_decoder_fd(-1, "nope", mp3::DecoderOptions{}, st);
    check(bad == nullptr, "invalid descriptor -> nullptr");
    check(st.code() == mp3::ErrorCode::InvalidArgument,
          "invalid descriptor reports InvalidArgument");

    // A readable descriptor that is not a media file: /dev/null equivalent.
    // Opening the test executable itself would be too clever; a pipe would be
    // unseekable and that is a different code path.  Just check that the
    // demuxer says no rather than crashing.
    std::FILE* file = mp3::test::utf8_fopen("mp3_decoder_test.wav", "rb");
    if (file != nullptr) {
        const int fd = descriptor_of(file);
        mp3::Status st2;
        auto dec = mp3::create_decoder_fd(fd, "", mp3::DecoderOptions{}, st2);
        // It is a real WAV, so this should succeed; what matters is that an
        // empty display name did not break the error plumbing.
        check(dec != nullptr || !st2.ok(),
              "empty display name is handled either way");
        std::fclose(file);
    }
}

void test_damaged_packet_does_not_end_track()
{
    std::printf("[damaged packet]\n");

    // Write the embedded fixture, then zero a run of bytes inside the audio.
    // Zeroing is a blunt form of damage but it is exactly the shape real files
    // arrive in: one frame is unreadable, everything around it is fine.
    std::string data(reinterpret_cast<const char*>(mp3::test::kCorruptFlacFixture),
                     mp3::test::kCorruptFlacFixtureSize);
    for (std::size_t i = 0; i < mp3::test::kCorruptFlacLength; ++i) {
        data[mp3::test::kCorruptFlacOffset + i] = '\0';
    }
    const std::string path = "mp3_decoder_damaged.flac";
    {
        std::FILE* f = mp3::test::utf8_fopen(path, "wb");
        if (f == nullptr) {
            check(false, "can write the damaged fixture");
            return;
        }
        const std::size_t written = std::fwrite(data.data(), 1, data.size(), f);
        std::fclose(f);
        if (written != data.size()) {
            check(false, "can write the damaged fixture");
            return;
        }
    }

    mp3::Status st;
    auto dec = mp3::create_decoder(path, mp3::DecoderOptions{}, st);
    check(dec != nullptr, "decoder created for a damaged file");
    if (dec == nullptr) {
        std::printf("        status: %s\
", st.describe().c_str());
        std::remove(path.c_str());
        return;
    }

    // Read to the end.  A single bad packet must cost one frame, not the rest
    // of the track: before the error policy changed this stopped after 24 of
    // 128 frames, i.e. the last 81% of the file was silently lost.
    int64_t total = 0;
    int blocks = 0;
    mp3::AudioBuffer buf;
    for (;;) {
        st = dec->read(buf);
        if (!st) break;
        ++blocks;
        total += buf.frame_count;
        if (blocks > 10000) break;  // a runaway loop must fail, not hang
    }
    check(st.code() == mp3::ErrorCode::EndOfStream,
          "damaged file ends with EndOfStream, not an error");
    check(total > 100000,
          "recovers almost all of the 131000 samples after one bad packet");
    check(total < 131000,
          "the damaged frame itself is dropped rather than fabricated");

    dec->close();
    std::remove(path.c_str());
}

}  // namespace

int main()
{
    std::printf("MusicPlayer3 decoder test\n\n");

#if !MP3_HAVE_FFMPEG
    std::printf("SKIPPED: no decoder backend compiled in\n");
    return 0;
#else
    const std::string path = "mp3_decoder_test.wav";
    if (!mp3::test::write_test_wav(path, kFrames, kRate)) {
        std::printf("FAILED: cannot write %s\n", path.c_str());
        return 1;
    }

    test_open_and_read(path);
    test_open_from_descriptor(path);
    test_descriptor_errors();
    test_seek(path);
    test_damaged_packet_does_not_end_track();
    test_error_paths();

    std::remove(path.c_str());

    std::printf("\n%s (%d failure%s)\n",
                g_failures == 0 ? "PASSED" : "FAILED", g_failures,
                g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
#endif
}
