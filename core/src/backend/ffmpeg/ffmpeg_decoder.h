// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- FFmpeg decoder backend, internal header.
//
// Only decoder.cpp includes this, and only when MP3_HAVE_FFMPEG is defined.
// The public surface is create_decoder(); nothing here may leak into
// <mp3/decoder.h>, because that header must stay free of third-party types.

#pragma once

#include <memory>

#include "mp3/decoder.h"

namespace mp3::detail {

/// Construct the FFmpeg-backed decoder.  Returns nullptr and fills `status`
/// when the file cannot be opened or has no audio stream.
std::unique_ptr<Decoder> create_ffmpeg_decoder(const std::string& path,
                                               const DecoderOptions& options,
                                               Status& status);

/// Same, but reading from a file descriptor.  Used on Android, where a
/// `content://` URI has no path to hand to libavformat.  The descriptor is
/// duplicated; the caller keeps ownership of the one it passed.
std::unique_ptr<Decoder> create_ffmpeg_decoder_fd(int fd,
                                                  const std::string& display_name,
                                                  const DecoderOptions& options,
                                                  Status& status);

}  // namespace mp3::detail
