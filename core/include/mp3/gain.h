// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Gain ramp: the one bit of DSP a volume slider needs.
//
// Applying a gain is trivial; applying it *without a click* is the part worth a
// separate file.  Jumping from one gain to another in a single sample produces a
// step in the waveform, which is audible as a click on quiet passages and on
// headphones.  So the gain is ramped linearly across one device block (~10 ms at
// the period size we ask for), which is short enough to feel instant and long
// enough to be inaudible.
//
// This is deliberately a free function on a raw buffer rather than a method on
// Player: the arithmetic is the risky part (four sample formats, saturation at
// both ends, unsigned 8-bit offset by 128), and it is the only way to unit test
// it without a sound card.

#ifndef MP3_GAIN_H_
#define MP3_GAIN_H_

#include <cstdint>

#include "mp3/audio_format.h"

namespace mp3 {

/// True when `apply_gain_ramp()` can scale this format in place.
///
/// Planar formats are excluded on purpose: the audio device path rejects them
/// before they reach us (see `AudioOutput::open`), so nothing downstream would
/// ever see one, and pretending to support them would be untested code.
[[nodiscard]] bool gain_supported(SampleFormat format) noexcept;

/// Scale `frame_count` interleaved frames in place, ramping the gain linearly
/// from `from_gain` to `to_gain` across the block.
///
/// Gains are linear amplitudes, not decibels: 0.0 is silence, 1.0 is unity.
/// Values outside [0, 1] are clamped, because a slider cannot ask for more than
/// unity and a caller that does is making a mistake worth containing rather than
/// clipping.  Unsupported or planar formats are left untouched.
void apply_gain_ramp(uint8_t* data,
                     FrameCount frame_count,
                     const AudioFormat& format,
                     float from_gain,
                     float to_gain) noexcept;

/// Scale a block by a constant gain, no ramp.  Same rules as above.
void apply_gain(uint8_t* data,
                FrameCount frame_count,
                const AudioFormat& format,
                float gain) noexcept;

}  // namespace mp3

#endif  // MP3_GAIN_H_
