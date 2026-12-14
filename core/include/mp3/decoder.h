// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- decoder abstraction.
//
// A decoder turns a compressed file into a stream of PCM frames.  The
// interface is pull-based and single-threaded per instance: the audio thread
// calls read() and must never block for long, so implementations buffer ahead
// internally (see the decode-ahead design in docs/Architecture.md).

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "mp3/audio_format.h"
#include "mp3/core.h"

namespace mp3 {

/// A block of decoded PCM.
///
/// Interleaved formats store frames back to back:
///   [L0 R0][L1 R1][L2 R2]...
/// Planar formats store `planes[ch]` pointing at plane `ch`, each holding
/// `frame_count` samples.  The buffer does not own the memory; it points into
/// a Decoder-owned pool that stays valid until the next read() call.
struct AudioBuffer {
    /// Interleaved pointer (null for planar buffers).
    const uint8_t* data = nullptr;
    /// Per-plane pointers (empty for interleaved buffers).
    const uint8_t* planes[8] = {};

    FrameCount frame_count = 0;  ///< frames in this block
    AudioFormat format;          ///< format of the samples in this block

    /// First frame of this block in stream coordinates.
    /// Set by the decoder so downstream stages never have to count.
    FrameCount stream_position = 0;

    [[nodiscard]] bool empty() const noexcept { return frame_count == 0; }
};

/// Static description of a decodable stream, available right after open().
struct StreamInfo {
    AudioFormat format;            ///< native format as stored in the file
    FrameCount total_frames = 0;   ///< 0 when the container does not say
    double duration_seconds = 0.0; ///< 0.0 when unknown
    int64_t bitrate = 0;           ///< average bits per second, 0 if unknown
    std::string codec_name;        ///< e.g. "flac", "mp3", "aac"
    std::string container_name;    ///< e.g. "flac", "mp3", "mov"
    bool seekable = false;

    /// True when the container reports an exact frame count.
    [[nodiscard]] bool has_exact_length() const noexcept
    {
        return total_frames > 0;
    }
};

/// Abstract decoder.
///
/// Threading contract: an instance is owned by exactly one decoding thread.
/// Construct on the owning thread, call open/read/seek/close on that same
/// thread, destroy it there too.  No internal locking is performed.
class MP3_API Decoder {
public:
    virtual ~Decoder() = default;

    Decoder(const Decoder&) = delete;
    Decoder& operator=(const Decoder&) = delete;

    /// Open a file for decoding.  On success, info() returns valid data.
    virtual Status open(const std::string& path) = 0;

    /// Open from an already-open OS file descriptor.
    ///
    /// Android hands out `content://` URIs, which have no filesystem path at
    /// all: the only way to read one is a descriptor from the content resolver.
    /// Without this entry point the app has to copy every picked file into its
    /// own cache first, which is both slow and wrong for a library of any size.
    ///
    /// The decoder takes ownership of a *duplicate*: it dups `fd` internally,
    /// so the caller keeps its descriptor and the two lifetimes never have to
    /// be negotiated.  `display_name` appears in error messages only -- a
    /// descriptor has no name, and "cannot open ''" helps nobody.
    ///
    /// The default implementation reports NotSupported.  A backend that can
    /// only read by path is still a valid decoder; it just cannot serve SAF.
    virtual Status open_fd(int fd, const std::string& display_name);

    /// Release the file handle.  Safe to call on a closed decoder.
    virtual void close() = 0;

    [[nodiscard]] virtual bool is_open() const noexcept = 0;

    /// Description of the stream.  Only valid while is_open().
    [[nodiscard]] virtual const StreamInfo& info() const noexcept = 0;

    /// Decode the next block of frames.
    ///
    /// Returns:
    ///   - ok()               -> `out` holds frame_count > 0 frames
    ///   - end_of_stream()    -> the stream ended cleanly
    ///   - any other failure  -> `out` is untouched
    ///
    /// The returned buffer is valid until the next call to read() or close().
    virtual Status read(AudioBuffer& out) = 0;

    /// Seek to an absolute frame position.
    ///
    /// The decoder lands on the nearest frame it can resume from at or before
    /// `target` and reports where it actually landed via `landed`.  Callers
    /// that need sample accuracy must discard the difference.
    virtual Status seek(FrameCount target, FrameCount& landed) = 0;

protected:
    Decoder() = default;
};

/// Options for creating a decoder.
struct DecoderOptions {
    /// Format the caller wants out of read().  The decoder inserts a
    /// conversion stage when the file's native format differs.
    ///
    /// The default asks for the file's own layout with float samples: a
    /// `sample_rate` of 0 means "keep the file's rate" and
    /// `ChannelLayout::Unknown` means "keep the file's channel count".  That
    /// is the pipeline's default because resampling here and again in the
    /// device is a needless second generation of conversion.
    AudioFormat output_format{0, ChannelLayout::Unknown, SampleFormat::F32};

    /// Maximum frames per read() call.  0 means "decoder's choice".
    int max_frames_per_read = 0;
};

/// Create a decoder for a file.
///
/// Implementations are registered at build time: the default build wires in
/// the FFmpeg backend on desktop and Android alike.  Returns nullptr and sets
/// `status` when no backend understands the file.
MP3_API std::unique_ptr<Decoder> create_decoder(const std::string& path,
                                                const DecoderOptions& options,
                                                Status& status);

/// Create a decoder for an already-open OS file descriptor.
///
/// The descriptor is duplicated, so the caller may close its own copy as soon
/// as this returns; see Decoder::open_fd().  `display_name` is used for error
/// messages only.
///
/// Returns nullptr and sets `status` when no backend can open descriptors.
MP3_API std::unique_ptr<Decoder> create_decoder_fd(int fd,
                                                   const std::string& display_name,
                                                   const DecoderOptions& options,
                                                   Status& status);

/// File extensions the current build can open, lower case, no leading dot.
/// Intended for file dialogs and library scanners.
MP3_API std::vector<std::string_view> supported_extensions();

/// True when the extension is listed by supported_extensions().
///
/// A pure string test: it never touches the disk.  Since it only compares the
/// name, a JPEG renamed to `.mp3` passes here and fails at decode time.  Code
/// that has a real file in hand and wants to avoid that should call
/// is_file_supported() instead.
MP3_API bool is_extension_supported(std::string_view extension) noexcept;

/// True when `path` looks like audio this build can open.
///
/// Reads the first 16 bytes and dispatches on the container signature, then
/// falls back to is_extension_supported() only for the formats whose first
/// bytes carry no signature (raw ADTS/AAC, Monkey's Audio, WavPack, TTA, and
/// anything starting with an ID3v2 tag -- see detail::detect_container()).
/// A file whose extension is known but whose signature says something else is
/// rejected, which is the case this exists for.
///
/// Costs one open + 16-byte read: measured 0.042 ms per file on this machine
/// (3000 files, warm cache), against 0.003 ms for a bare stat.  A folder scan
/// of 100k files therefore pays about 4 seconds extra -- acceptable because the
/// scan already stats every file and fingerprints new ones at 0.5 ms each.
///
/// Returns false when the file cannot be opened.
MP3_API bool is_file_supported(const std::string& path) noexcept;

}  // namespace mp3
