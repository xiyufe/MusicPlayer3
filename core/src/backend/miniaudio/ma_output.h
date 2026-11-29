// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- miniaudio backed AudioOutput.
//
// Same pattern as the FFmpeg decoder: this header leaks none of miniaudio's
// types, so callers only ever see <mp3/audio_output.h>.

#pragma once

#include <memory>

#include "mp3/audio_output.h"

namespace mp3::detail {

/// Create an output device backed by miniaudio.
///
/// `backend` selects which miniaudio backend to force:
///   - Wasapi  -> ma_backend_wasapi
///   - AAudio  -> ma_backend_aaudio
///   - OpenSL  -> ma_backend_opensl
///   - Auto    -> whatever miniaudio picks for this platform
///
/// Creating the object only initialises the backend context; no device is
/// opened until open() is called.  If the backend cannot be initialised at all
/// (no driver, no device) the status carries the reason and nullptr is
/// returned.
std::unique_ptr<AudioOutput> create_miniaudio_output(OutputBackend backend,
                                                     Status& status);

}  // namespace mp3::detail
