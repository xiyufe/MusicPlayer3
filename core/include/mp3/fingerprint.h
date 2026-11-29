// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- content fingerprint and audio-range location.
//
// A fingerprint answers "is this the same recording", independent of where the
// file sits, when it was copied, and what tags were written into it.  The
// recipe is in docs/DATA_MODEL.md section 4:
//
//   fingerprint = SHA-256( audio_length (8 bytes, little endian)
//                        | first 256 KiB of the audio payload
//                        | last  256 KiB of the audio payload )
//
// "Audio payload" means the audio region only -- the tag area is excluded.
// That distinction is what makes re-tagging a no-op: appending 217 bytes of
// ID3v2 changes a whole-file hash but not this one.  See locate_audio_range().

#ifndef MP3_FINGERPRINT_H_
#define MP3_FINGERPRINT_H_

#include <cstdint>
#include <string>

#include "mp3/core.h"

namespace mp3 {

/// Byte range of the audio payload inside a file, tags excluded.
struct AudioRange {
    std::int64_t offset = 0;
    std::int64_t length = 0;

    [[nodiscard]] bool empty() const noexcept { return length <= 0; }
};

/// Locate the audio payload.
///
/// Four container families get an exact answer, because a wrong answer here
/// silently breaks the library's primary key:
///
///   MP3 / MP2 / AAC(ADTS) / APE / WavPack  strip ID3v2 at the head and
///                                          ID3v1 / APEv2 / Lyrics3 at the tail
///   FLAC                                   walk the metadata block chain
///   MP4 / M4A / M4B                        find the top-level `mdat` box
///   OGG / OGA / OPUS                       walk pages past the header packets
///
/// Everything else falls back to the whole file.  That is a real limitation,
/// not an oversight: for a WAV or an AIFF the tag chunks sit between audio
/// chunks and stripping them needs a per-container parser too.  The fallback
/// still produces a stable fingerprint for files whose tags never change.
///
/// Dispatch is by magic number first (`fLaC`, `OggS`, `ftyp`, `ID3`, `MAC `,
/// `wvpk`, ADTS sync) and by extension second, so a mislabelled file still
/// parses as what it actually is.
///
/// For OGG this returns the span from the first audio byte to the end of the
/// file, which still contains the page headers that follow.  That span is fine
/// for "where does the audio start" but it is NOT what gets hashed: an OGG
/// page header carries the stream serial and a CRC over itself, so re-muxing
/// the same audio rewrites every header.  compute_fingerprint() therefore
/// hashes the concatenated page payloads and never the bytes between them.
MP3_API Status locate_audio_range(const std::string& path, AudioRange& out);

/// Compute the fingerprint of a file, as 64 lowercase hex characters.
///
/// Reads at most 512 KiB plus a handful of container headers, so the cost is
/// the same for a 3 MB MP3 and a 300 MB DSF.  Fails when the file cannot be
/// opened or is shorter than the range it claims.
MP3_API Status compute_fingerprint(const std::string& path, std::string& hex_out);

}  // namespace mp3

#endif  // MP3_FINGERPRINT_H_
