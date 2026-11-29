// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Gain / gain ramp tests.
//
// Everything here is arithmetic on a buffer, so the whole file runs without a
// sound card and without an audio file.  The cases that look pedantic are the
// ones where being off by one is inaudible in a casual listen but wrong:
//
//   * unity gain must leave the bytes *bit-identical* (the decoder tests compare
//     our output against ffmpeg byte for byte, so "multiply by 1.0" would break
//     them the moment a float rounds differently);
//   * a ramp's last frame must land exactly on the target -- one step short
//     leaves a residual step at the block boundary, which is the click the ramp
//     exists to remove;
//   * unsigned 8-bit silence is 128, so a bug there produces a DC offset (a quiet
//     hum) rather than clipping, which is much harder to notice.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "mp3/audio_format.h"
#include "mp3/gain.h"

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

bool nearly_equal(float a, float b, float tolerance)
{
    return std::fabs(a - b) <= tolerance;
}

void check_near(const char* what, float actual, float expected, float tolerance)
{
    if (nearly_equal(actual, expected, tolerance)) {
        std::printf("  ok    %s\n", what);
    } else {
        std::printf("  FAIL  %s (got %.6f, want %.6f)\n", what,
                    static_cast<double>(actual), static_cast<double>(expected));
        ++g_failures;
    }
}

mp3::AudioFormat format_for(mp3::SampleFormat sample_format, int sample_rate = 48000)
{
    mp3::AudioFormat format;
    format.sample_rate = sample_rate;
    format.channels = mp3::ChannelLayout::Stereo;
    format.sample_format = sample_format;
    return format;
}

// A buffer of `frames` stereo frames with a deterministic pattern that exercises
// both signs and, for 8-bit, both sides of the 128 offset.
template <typename Sample>
std::vector<uint8_t> make_pattern(int frames, Sample (*value)(int))
{
    std::vector<uint8_t> data(static_cast<size_t>(frames) * 2 * sizeof(Sample));
    auto* samples = reinterpret_cast<Sample*>(data.data());
    for (int i = 0; i < frames; ++i) {
        samples[i * 2 + 0] = value(i);
        samples[i * 2 + 1] = value(i + 1);
    }
    return data;
}

uint8_t u8_value(int i) { return static_cast<uint8_t>((i * 37) % 256); }
int16_t s16_value(int i) { return static_cast<int16_t>(((i * 1237) % 65536) - 32768); }
int32_t s32_value(int i)
{
    return static_cast<int32_t>((static_cast<long long>(i) * 2654435761LL) %
                                    4294967296LL -
                                2147483648LL);
}
float f32_value(int i) { return static_cast<float>(i % 200 - 100) / 100.0f; }

void test_supported_formats()
{
    std::printf("[supported formats]\n");

    check(mp3::gain_supported(mp3::SampleFormat::U8), "U8 supported");
    check(mp3::gain_supported(mp3::SampleFormat::S16), "S16 supported");
    check(mp3::gain_supported(mp3::SampleFormat::S32), "S32 supported");
    check(mp3::gain_supported(mp3::SampleFormat::F32), "F32 supported");

    // Planar and unknown are refused: the device path never produces planar, so
    // scaling one would be untested code pretending to work.
    check(!mp3::gain_supported(mp3::SampleFormat::S16P), "S16P refused");
    check(!mp3::gain_supported(mp3::SampleFormat::F32P), "F32P refused");
    check(!mp3::gain_supported(mp3::SampleFormat::Unknown), "Unknown refused");
}

void test_unity_is_untouched()
{
    std::printf("[unity gain]\n");

    const int frames = 512;

    {
        auto data = make_pattern<int16_t>(frames, s16_value);
        const auto before = data;
        mp3::apply_gain(data.data(), frames, format_for(mp3::SampleFormat::S16), 1.0f);
        check(std::memcmp(before.data(), data.data(), data.size()) == 0,
              "S16 unity gain leaves bytes bit-identical");
    }
    {
        auto data = make_pattern<float>(frames, f32_value);
        const auto before = data;
        mp3::apply_gain(data.data(), frames, format_for(mp3::SampleFormat::F32), 1.0f);
        check(std::memcmp(before.data(), data.data(), data.size()) == 0,
              "F32 unity gain leaves bytes bit-identical");
    }
    {
        auto data = make_pattern<int32_t>(frames, s32_value);
        const auto before = data;
        mp3::apply_gain_ramp(data.data(), frames, format_for(mp3::SampleFormat::S32),
                             1.0f, 1.0f);
        check(std::memcmp(before.data(), data.data(), data.size()) == 0,
              "S32 ramp from unity to unity leaves bytes bit-identical");
    }
}

void test_gain_values()
{
    std::printf("[gain values]\n");

    const int frames = 64;

    {
        auto data = make_pattern<int16_t>(frames, s16_value);
        mp3::apply_gain(data.data(), frames, format_for(mp3::SampleFormat::S16), 0.5f);
        const auto* samples = reinterpret_cast<const int16_t*>(data.data());
        // 0.5 of a value that is representable halves exactly after lrint.
        check_int("S16 half gain sample 0", samples[0], s16_value(0) / 2);
        // Any odd sample must round, not truncate: lrint is what the
        // implementation uses, so compare against the same thing.
        check_int("S16 half gain sample 5", samples[10],
                  static_cast<long long>(std::lrint(s16_value(5) * 0.5f)));
    }
    {
        auto data = make_pattern<float>(frames, f32_value);
        mp3::apply_gain(data.data(), frames, format_for(mp3::SampleFormat::F32), 0.25f);
        const auto* samples = reinterpret_cast<const float*>(data.data());
        check_near("F32 quarter gain sample 0", samples[0], f32_value(0) * 0.25f,
                   1e-6f);
    }
    {
        auto data = make_pattern<uint8_t>(frames, u8_value);
        mp3::apply_gain(data.data(), frames, format_for(mp3::SampleFormat::U8), 1.0f);
        const auto* samples = data.data();
        check_int("U8 unity keeps the offset", samples[0], u8_value(0));

        // 0.5 around the 128 offset, not around zero: sample 0 is 0, i.e. -128
        // from silence, so half gain is 128 - 64 = 64.
        mp3::apply_gain(data.data(), frames, format_for(mp3::SampleFormat::U8), 0.5f);
        check_int("U8 half gain sample 0", samples[0], 64);
        // Sample 1 has value 37 -> -91 from silence -> -45 or -46, either is fine;
        // what must not happen is 37/2 = 18 (that would be scaling toward zero).
        check(samples[1] >= 80 && samples[1] <= 84,
              "U8 half gain keeps the 128-centred offset");
    }
}

void test_silence()
{
    std::printf("[zero gain]\n");

    const int frames = 32;

    {
        auto data = make_pattern<int16_t>(frames, s16_value);
        mp3::apply_gain(data.data(), frames, format_for(mp3::SampleFormat::S16), 0.0f);
        const auto* samples = reinterpret_cast<const int16_t*>(data.data());
        bool all_zero = true;
        for (int i = 0; i < frames * 2; ++i) all_zero = all_zero && samples[i] == 0;
        check(all_zero, "S16 zero gain writes exact digital silence");
    }
    {
        // For 8-bit, silence is 128.  Writing 0 would be full negative swing.
        auto data = make_pattern<uint8_t>(frames, u8_value);
        mp3::apply_gain(data.data(), frames, format_for(mp3::SampleFormat::U8), 0.0f);
        bool all_128 = true;
        for (int i = 0; i < frames * 2; ++i) all_128 = all_128 && data[i] == 128;
        check(all_128, "U8 zero gain writes 128, not 0");
    }
}

void test_clamping()
{
    std::printf("[clamping]\n");

    const int frames = 16;

    {
        // Never amplify above unity: a slider cannot ask for it, and a caller
        // that does is a mistake we contain rather than let clip.
        auto data = make_pattern<int16_t>(frames, s16_value);
        const auto before = data;
        mp3::apply_gain(data.data(), frames, format_for(mp3::SampleFormat::S16), 4.0f);
        check(std::memcmp(before.data(), data.data(), data.size()) == 0,
              "S16 gain above unity is clamped to unity");
    }
    {
        auto data = make_pattern<float>(frames, f32_value);
        mp3::apply_gain(data.data(), frames, format_for(mp3::SampleFormat::F32), -2.0f);
        const auto* samples = reinterpret_cast<const float*>(data.data());
        bool all_zero = true;
        for (int i = 0; i < frames * 2; ++i) all_zero = all_zero && samples[i] == 0.0f;
        check(all_zero, "negative gain is clamped to silence");
    }
    {
        auto data = make_pattern<float>(frames, f32_value);
        const float nan_gain = std::nanf("");
        mp3::apply_gain(data.data(), frames, format_for(mp3::SampleFormat::F32),
                        nan_gain);
        const auto* samples = reinterpret_cast<const float*>(data.data());
        bool all_zero = true;
        for (int i = 0; i < frames * 2; ++i) all_zero = all_zero && samples[i] == 0.0f;
        check(all_zero, "NaN gain is clamped to silence (not propagated into samples)");
    }
}

void test_ramp_lands_on_target()
{
    std::printf("[ramp endpoint]\n");

    const int frames = 100;
    mp3::AudioFormat format = format_for(mp3::SampleFormat::F32);

    auto data = make_pattern<float>(frames, [](int) { return 1.0f; });
    mp3::apply_gain_ramp(data.data(), frames, format, 1.0f, 0.25f);

    const auto* samples = reinterpret_cast<const float*>(data.data());
    // The first frame is one step in, the last frame is exactly the target.
    check_near("ramp first frame is one step in", samples[0], 1.0f - 0.75f / 100.0f,
               1e-6f);
    check_near("ramp last frame lands exactly on target", samples[(frames - 1) * 2],
               0.25f, 1e-6f);
    check_near("ramp is monotonic", samples[0] > samples[(frames / 2) * 2] &&
                                        samples[(frames / 2) * 2] >
                                            samples[(frames - 1) * 2],
               1.0f, 0.0f);
}

void test_ramp_direction()
{
    std::printf("[ramp direction]\n");

    const int frames = 64;
    mp3::AudioFormat format = format_for(mp3::SampleFormat::F32);

    auto data = make_pattern<float>(frames, [](int) { return 1.0f; });
    mp3::apply_gain_ramp(data.data(), frames, format, 0.0f, 1.0f);
    const auto* samples = reinterpret_cast<const float*>(data.data());
    check_near("ramp up first frame is silent", samples[0], 1.0f / 64.0f, 1e-6f);
    check_near("ramp up last frame is unity", samples[(frames - 1) * 2], 1.0f, 1e-6f);
}

void test_unsupported_untouched()
{
    std::printf("[unsupported formats]\n");

    const int frames = 16;
    std::vector<uint8_t> planar(static_cast<size_t>(frames) * 2 * sizeof(int16_t), 0x5A);
    const auto before = planar;

    mp3::AudioFormat format = format_for(mp3::SampleFormat::S16P);
    mp3::apply_gain(planar.data(), frames, format, 0.5f);
    mp3::apply_gain_ramp(planar.data(), frames, format, 0.0f, 1.0f);
    check(std::memcmp(before.data(), planar.data(), planar.size()) == 0,
          "planar buffer is left untouched");
}

void test_degenerate_arguments()
{
    std::printf("[degenerate arguments]\n");

    mp3::AudioFormat format = format_for(mp3::SampleFormat::S16);

    // Null data and non-positive frame counts are no-ops, not crashes: this runs
    // on the real-time path, where a crash is a dead application.
    mp3::apply_gain(nullptr, 16, format, 0.5f);
    mp3::apply_gain_ramp(nullptr, 16, format, 0.0f, 1.0f);
    check(true, "null data is a no-op");

    int16_t sample = 1000;
    auto* raw = reinterpret_cast<uint8_t*>(&sample);
    mp3::apply_gain(raw, 0, format, 0.5f);
    mp3::apply_gain(raw, -3, format, 0.5f);
    check_int("zero and negative frame counts are no-ops", sample, 1000);

    // A zero-rate or zero-channel format cannot have a meaningful frame stride.
    mp3::AudioFormat broken;
    broken.sample_rate = 0;
    broken.channels = mp3::ChannelLayout::Unknown;
    broken.sample_format = mp3::SampleFormat::S16;
    mp3::apply_gain(raw, 1, broken, 0.5f);
    check_int("degenerate layout is a no-op", sample, 1000);
}

}  // namespace

int main()
{
    std::printf("MusicPlayer3 gain test\n");

    test_supported_formats();
    test_unity_is_untouched();
    test_gain_values();
    test_silence();
    test_clamping();
    test_ramp_lands_on_target();
    test_ramp_direction();
    test_unsupported_untouched();
    test_degenerate_arguments();

    std::printf("\n%s (%d failure%s)\n", g_failures == 0 ? "PASSED" : "FAILED",
                g_failures, g_failures == 1 ? "" : "s");
    return g_failures == 0 ? 0 : 1;
}
