// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- SHA-256 (private header).
//
// A local implementation rather than libavutil's, because the media library
// must build without FFmpeg (MP3_HAVE_FFMPEG=0 is a supported configuration,
// see docs/DEPENDENCIES.md) and the fingerprint is the library's primary key.
// Pulling in 25 MB of codec for one hash would be the wrong trade.
//
// This is plain FIPS 180-4 SHA-256: ~120 lines, no tables, no allocations.
// It is not constant-time and does not need to be -- the inputs are music files.

#ifndef MP3_SRC_SHA256_H_
#define MP3_SRC_SHA256_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace mp3::detail {

class Sha256 {
public:
    static constexpr std::size_t kDigestBytes = 32;

    Sha256();

    void update(const void* data, std::size_t size);

    /// Finish the hash and write 32 raw bytes to `out`.
    /// The object is left unusable; call reset() to hash again.
    void finish(std::uint8_t* out);

    void reset() noexcept;

private:
    void compress(const std::uint8_t* block);

    std::array<std::uint32_t, 8> state_{};
    std::array<std::uint8_t, 64> buffer_{};
    std::size_t buffered_ = 0;
    std::uint64_t total_bytes_ = 0;
};

/// Lowercase hex of the 32-byte digest: 64 characters, the format stored in
/// `tracks.fingerprint`.
std::string sha256_hex(const std::uint8_t* digest);

}  // namespace mp3::detail

#endif  // MP3_SRC_SHA256_H_
