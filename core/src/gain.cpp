// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

#include "mp3/gain.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace mp3 {
namespace {

float clamped(float gain) noexcept
{
    if (!(gain > 0.0f)) return 0.0f;   // also catches NaN
    if (gain > 1.0f) return 1.0f;
    return gain;
}

// Unsigned 8-bit is the odd one out: silence is 128, not 0.  Getting this wrong
// does not clip, it adds a DC offset -- which is worse, because it sounds like a
// quiet hum rather than an obvious defect.
inline void scale_u8(uint8_t* samples, int channels, float gain) noexcept
{
    for (int c = 0; c < channels; ++c) {
        const int v = static_cast<int>(samples[c]) - 128;
        const int scaled = static_cast<int>(std::lrint(static_cast<float>(v) * gain));
        samples[c] = static_cast<uint8_t>(std::clamp(scaled + 128, 0, 255));
    }
}

inline void scale_s16(uint8_t* raw, int channels, float gain) noexcept
{
    auto* samples = reinterpret_cast<int16_t*>(raw);
    for (int c = 0; c < channels; ++c) {
        const int scaled =
            static_cast<int>(std::lrint(static_cast<float>(samples[c]) * gain));
        samples[c] = static_cast<int16_t>(std::clamp(scaled, -32768, 32767));
    }
}

inline void scale_s32(uint8_t* raw, int channels, float gain) noexcept
{
    auto* samples = reinterpret_cast<int32_t*>(raw);
    for (int c = 0; c < channels; ++c) {
        // Done in double: an int32 times a float rounds badly near the limits,
        // and the two extremes are exactly where clipping is decided.
        const double scaled =
            std::llround(static_cast<double>(samples[c]) * static_cast<double>(gain));
        if (scaled >= 2147483647.0) {
            samples[c] = 2147483647;
        } else if (scaled <= -2147483648.0) {
            samples[c] = -2147483647 - 1;
        } else {
            samples[c] = static_cast<int32_t>(scaled);
        }
    }
}

inline void scale_f32(uint8_t* raw, int channels, float gain) noexcept
{
    auto* samples = reinterpret_cast<float*>(raw);
    for (int c = 0; c < channels; ++c) {
        samples[c] *= gain;
    }
}

void scale_frame(uint8_t* frame, SampleFormat format, int channels, float gain) noexcept
{
    switch (format) {
        case SampleFormat::U8: scale_u8(frame, channels, gain); break;
        case SampleFormat::S16: scale_s16(frame, channels, gain); break;
        case SampleFormat::S32: scale_s32(frame, channels, gain); break;
        case SampleFormat::F32: scale_f32(frame, channels, gain); break;
        default: break;
    }
}

}  // namespace

bool gain_supported(SampleFormat format) noexcept
{
    switch (format) {
        case SampleFormat::U8:
        case SampleFormat::S16:
        case SampleFormat::S32:
        case SampleFormat::F32:
            return true;
        default:
            return false;
    }
}

void apply_gain(uint8_t* data,
                FrameCount frame_count,
                const AudioFormat& format,
                float gain) noexcept
{
    if (data == nullptr || frame_count <= 0) return;
    if (!gain_supported(format.sample_format)) return;

    const int channels = format.channel_count();
    const int bytes = format.bytes_per_frame();
    if (channels <= 0 || bytes <= 0) return;

    const float g = clamped(gain);
    // Unity is the common case (no slider touched), so skip the arithmetic
    // entirely rather than multiplying by 1.0 -- it also keeps the samples
    // bit-identical, which is what the decoder tests compare.
    if (g == 1.0f) return;

    uint8_t* frame = data;
    for (FrameCount i = 0; i < frame_count; ++i) {
        scale_frame(frame, format.sample_format, channels, g);
        frame += bytes;
    }
}

void apply_gain_ramp(uint8_t* data,
                     FrameCount frame_count,
                     const AudioFormat& format,
                     float from_gain,
                     float to_gain) noexcept
{
    if (data == nullptr || frame_count <= 0) return;
    if (!gain_supported(format.sample_format)) return;

    const int channels = format.channel_count();
    const int bytes = format.bytes_per_frame();
    if (channels <= 0 || bytes <= 0) return;

    const float start = clamped(from_gain);
    const float end = clamped(to_gain);
    if (start == end) {
        apply_gain(data, frame_count, format, end);
        return;
    }

    // Step so that the *last* frame lands exactly on `end`: a ramp that stops
    // one step short leaves a residual click at the block boundary, which is the
    // exact thing this function exists to prevent.
    const float step =
        (end - start) / static_cast<float>(frame_count);

    uint8_t* frame = data;
    for (FrameCount i = 0; i < frame_count; ++i) {
        const float gain = start + step * static_cast<float>(i + 1);
        scale_frame(frame, format.sample_format, channels, gain);
        frame += bytes;
    }
}

}  // namespace mp3
