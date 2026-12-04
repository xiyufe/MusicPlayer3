// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Decoder factory and extension registry.
//
// The backends themselves live in src/backend/ffmpeg/ and are linked in by
// CMake when the FFmpeg dependency is available.  Until that backend exists,
// create_decoder() reports NotSupported -- the interface is final, only the
// implementation is pending.

#include "mp3/decoder.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>

#include "fs_util.h"

#if MP3_HAVE_FFMPEG
#include "backend/ffmpeg/ffmpeg_decoder.h"
#endif

namespace mp3 {

namespace {

/// Extensions the FFmpeg backend is expected to handle.  Kept in one place so
/// the file dialog and the library scanner cannot disagree with the backend.
/// `dff` (DSDIFF) is deliberately absent: FFmpeg 9.1 has no DSDIFF demuxer
/// (only `dsf`), so listing it would be a promise the backend cannot keep.  It
/// is recorded in docs/TODOLIST.md under "未定" instead of being half-supported.
constexpr std::array<std::string_view, 20> kKnownExtensions = {
    "mp3", "flac", "ogg", "oga", "opus", "m4a", "mp4", "aac", "wav", "aiff",
    "aif", "ape", "wv", "wma", "dsf", "mka", "m4b", "caf", "w64", "tta",
};

}  // namespace

Status Decoder::open_fd(int fd, const std::string& display_name)
{
    (void)fd;
    (void)display_name;
    return make_error(ErrorCode::NotSupported,
                      "this decoder cannot open file descriptors");
}

std::unique_ptr<Decoder> create_decoder(const std::string& path,
                                        const DecoderOptions& options,
                                        Status& status)
{
#if MP3_HAVE_FFMPEG
    return detail::create_ffmpeg_decoder(path, options, status);
#else
    (void)path;
    (void)options;
    status = make_error(ErrorCode::NotSupported,
                        "no decoder backend is compiled in yet");
    return nullptr;
#endif
}

std::unique_ptr<Decoder> create_decoder_fd(int fd,
                                           const std::string& display_name,
                                           const DecoderOptions& options,
                                           Status& status)
{
#if MP3_HAVE_FFMPEG
    return detail::create_ffmpeg_decoder_fd(fd, display_name, options, status);
#else
    (void)fd;
    (void)display_name;
    (void)options;
    status = make_error(ErrorCode::NotSupported,
                        "no decoder backend is compiled in yet");
    return nullptr;
#endif
}

std::vector<std::string_view> supported_extensions()
{
    return {kKnownExtensions.begin(), kKnownExtensions.end()};
}

bool is_extension_supported(std::string_view extension) noexcept
{
    if (extension.empty()) return false;
    // Tolerate a leading dot and mixed case from callers.
    if (extension.front() == '.') extension.remove_prefix(1);

    return std::any_of(
        kKnownExtensions.begin(), kKnownExtensions.end(),
        [extension](std::string_view known) noexcept {
            if (known.size() != extension.size()) return false;
            return std::equal(
                known.begin(), known.end(), extension.begin(),
                [](char a, char b) noexcept {
                    return a == b ||
                           a == static_cast<char>(std::tolower(
                                    static_cast<unsigned char>(b)));
                });
        });
}

namespace {

enum class Signature {
    Unknown,   ///< no signature matched; the extension is the only evidence
    Audio,     ///< a container this build handles
    Rejected,  ///< a signature that proves the file is not audio
};

/// A signature is an offset and a byte string, both fixed.
struct MagicEntry {
    std::size_t offset;
    std::string_view bytes;
    Signature verdict;
};

/// Signatures at the head of the file, checked in order.
///
/// Only entries that are conclusive belong here.  "It does not look like
/// FLAC/Ogg/MP4" is not proof of anything: a raw ADTS stream, Monkey's Audio,
/// WavPack and TTA all start with bytes that carry no useful marker, which is
/// why they are absent and fall through to the extension.
///
/// RIFF is listed twice: WAVE is ours, and `AVI ` / `WEBP` at the same offset
/// are the ones worth rejecting.  A bare "RIFF" is left Unknown on purpose --
/// rejecting every other RIFF form would break formats we have not enumerated.
constexpr MagicEntry kSignatures[] = {
    // Conclusive audio containers.
    {0, "fLaC", Signature::Audio},              // FLAC
    {0, "OggS", Signature::Audio},              // Ogg (Vorbis/Opus/FLAC)
    {0, "MAC ", Signature::Audio},              // Monkey's Audio
    {0, "wvpk", Signature::Audio},              // WavPack
    {0, "TTA1", Signature::Audio},              // TTA
    {0, "ID3", Signature::Audio},               // MP3 with an ID3v2 tag
    {0, "FORM", Signature::Audio},              // AIFF / AIFC; refined below
    {0, "caff", Signature::Audio},              // CAF
    {4, "ftyp", Signature::Audio},              // MP4 / M4A / M4B

    // Conclusive non-audio.  These are the misnamed-file cases: an image or a
    // video renamed to .mp3, which the old extension test accepted.
    {0, "\x89PNG", Signature::Rejected},        // PNG
    {0, "\xFF\xD8\xFF", Signature::Rejected},   // JPEG
    {0, "GIF8", Signature::Rejected},           // GIF
    {0, "BM", Signature::Rejected},             // BMP
    {0, "II*\x00", Signature::Rejected},        // TIFF (little endian)
    {0, "MM\x00*", Signature::Rejected},        // TIFF (big endian)
    {0, "RIFF", Signature::Audio},              // WAV; refined below
    {0, "PK\x03\x04", Signature::Rejected},     // ZIP / OOXML / EPUB
    {0, "Rar!", Signature::Rejected},           // RAR
    {0, "7z\xBC\xAF", Signature::Rejected},     // 7-Zip
    {0, "%PDF", Signature::Rejected},           // PDF
    {0, "{\\rtf", Signature::Rejected},         // RTF
    {0, "\x1F\x8B", Signature::Rejected},       // gzip
};

/// Refine the RIFF family: WAVE and W64 are audio, AVI and WEBP are not.
Signature riff_verdict(const std::uint8_t* head, std::size_t size) noexcept
{
    if (size < 12) return Signature::Unknown;
    const auto* form = reinterpret_cast<const char*>(head + 8);
    if (std::memcmp(form, "WAVE", 4) == 0) return Signature::Audio;
    if (std::memcmp(form, "W64 ", 4) == 0) return Signature::Audio;
    // Any other RIFF form (AVI, WEBP, ANI, ...) is not something we decode.
    return Signature::Rejected;
}

/// Same for IFF: `FORM` wraps AIFF/AIFC as well as ILBM and other images.
Signature form_verdict(const std::uint8_t* head, std::size_t size) noexcept
{
    if (size < 12) return Signature::Unknown;
    const auto* form = reinterpret_cast<const char*>(head + 8);
    if (std::memcmp(form, "AIFF", 4) == 0) return Signature::Audio;
    if (std::memcmp(form, "AIFC", 4) == 0) return Signature::Audio;
    return Signature::Rejected;
}

Signature classify_head(const std::uint8_t* head, std::size_t size) noexcept
{
    for (const MagicEntry& entry : kSignatures) {
        if (size < entry.offset + entry.bytes.size()) continue;
        if (std::memcmp(head + entry.offset, entry.bytes.data(), entry.bytes.size()) != 0) {
            continue;
        }
        if (entry.bytes == "RIFF") return riff_verdict(head, size);
        if (entry.bytes == "FORM") return form_verdict(head, size);
        return entry.verdict;
    }
    return Signature::Unknown;
}

}  // namespace

bool is_file_supported(const std::string& path) noexcept
{
    if (path.empty()) return false;

    // The extension is needed either way: it settles Unknown signatures, and it
    // is also what the scanner will record as the codec.  Deriving it first
    // costs nothing.
    const std::size_t slash = path.find_last_of("/\\");
    const std::string_view name =
        slash == std::string::npos ? std::string_view(path)
                                   : std::string_view(path).substr(slash + 1);
    const std::size_t dot = name.find_last_of('.');
    const std::string_view extension =
        dot == std::string_view::npos ? std::string_view() : name.substr(dot + 1);

    std::FILE* file = detail::open_utf8_file(path, "rb");
    if (file == nullptr) return false;
    std::uint8_t head[16] = {};
    const std::size_t got = std::fread(head, 1, sizeof head, file);
    detail::close_file(file);
    if (got == 0) return false;

    switch (classify_head(head, got)) {
        case Signature::Audio:
            return true;
        case Signature::Rejected:
            return false;
        case Signature::Unknown:
            break;
    }
    return is_extension_supported(extension);
}

}  // namespace mp3
