// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

#include "mp3/fingerprint.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "fs_util.h"
#include "sha256.h"

namespace mp3 {
namespace {

constexpr std::int64_t kWindowBytes = 256 * 1024;
constexpr std::int64_t kId3HeaderBytes = 10;
constexpr std::int64_t kId3v1Bytes = 128;
constexpr std::int64_t kApeFooterBytes = 32;
constexpr std::int64_t kApeHeaderBytes = 32;
constexpr std::int64_t kLyrics3v2SuffixBytes = 15;  // 6 size digits + "LYRICS200"
constexpr int kMaxTailStrips = 8;

/// First 16 bytes of the file, used for magic-number dispatch.
struct HeadBytes {
    std::array<std::uint8_t, 16> data{};
    std::size_t size = 0;
};

std::uint32_t read_be32(const std::uint8_t* p) noexcept
{
    return (static_cast<std::uint32_t>(p[0]) << 24) |
           (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) |
           static_cast<std::uint32_t>(p[3]);
}

std::uint32_t read_le32(const std::uint8_t* p) noexcept
{
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

std::uint32_t read_be24(const std::uint8_t* p) noexcept
{
    return (static_cast<std::uint32_t>(p[0]) << 16) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           static_cast<std::uint32_t>(p[2]);
}

bool starts_with(const HeadBytes& head, const char* magic, std::size_t length) noexcept
{
    return head.size >= length &&
           std::memcmp(head.data.data(), magic, length) == 0;
}

/// ID3v2 tag length at the head, 0 when there is none.
///
/// The size field is "syncsafe": 28 bits spread over four bytes, seven bits per
/// byte.  A plain 32-bit read would be wrong for tags over 256 bytes.
std::int64_t id3v2_length(const std::uint8_t* head, std::size_t head_size)
{
    if (head_size < kId3HeaderBytes) return 0;
    if (std::memcmp(head, "ID3", 3) != 0) return 0;
    const std::uint32_t size = (static_cast<std::uint32_t>(head[6] & 0x7F) << 21) |
                               (static_cast<std::uint32_t>(head[7] & 0x7F) << 14) |
                               (static_cast<std::uint32_t>(head[8] & 0x7F) << 7) |
                               static_cast<std::uint32_t>(head[9] & 0x7F);
    const std::int64_t footer = (head[5] & 0x10) != 0 ? kId3HeaderBytes : 0;
    return kId3HeaderBytes + static_cast<std::int64_t>(size) + footer;
}

/// Strip trailing ID3v1 / APEv2 / Lyrics3v2 tags.  Returns the new end offset.
///
/// Loops because they stack: a file can carry APEv2 then ID3v1 after it.  The
/// bound of eight iterations is far above anything real and keeps a corrupt
/// file from spinning.
std::int64_t strip_tail_tags(std::FILE* file, std::int64_t begin, std::int64_t end)
{
    std::array<std::uint8_t, 128> tail{};

    for (int round = 0; round < kMaxTailStrips; ++round) {
        const std::int64_t length = end - begin;
        if (length <= 0) break;

        // ID3v1: exactly 128 bytes, starting with "TAG".
        if (length >= kId3v1Bytes) {
            if (detail::read_at(file, end - kId3v1Bytes, tail.data(), kId3v1Bytes) &&
                std::memcmp(tail.data(), "TAG", 3) == 0) {
                end -= kId3v1Bytes;
                continue;
            }
        }

        // Lyrics3v2: "LYRICS200" at the end, preceded by six size digits that
        // count from "LYRICSBEGIN" up to the digits.
        if (length >= kLyrics3v2SuffixBytes) {
            if (detail::read_at(file, end - kLyrics3v2SuffixBytes, tail.data(),
                                kLyrics3v2SuffixBytes) &&
                std::memcmp(tail.data() + 6, "LYRICS200", 9) == 0) {
                std::int64_t size = 0;
                bool digits = true;
                for (int i = 0; i < 6; ++i) {
                    const std::uint8_t c = tail[static_cast<std::size_t>(i)];
                    if (c < '0' || c > '9') {
                        digits = false;
                        break;
                    }
                    size = size * 10 + (c - '0');
                }
                if (digits && size > 0 && size + kLyrics3v2SuffixBytes <= length) {
                    end -= size + kLyrics3v2SuffixBytes;
                    continue;
                }
            }
        }

        // APEv2: 32-byte footer starting with "APETAGEX"; its size field counts
        // items plus footer, and the header (another 32 bytes) may precede them.
        if (length >= kApeFooterBytes) {
            if (detail::read_at(file, end - kApeFooterBytes, tail.data(),
                                kApeFooterBytes) &&
                std::memcmp(tail.data(), "APETAGEX", 8) == 0) {
                const std::uint32_t size = read_le32(tail.data() + 12);
                const std::uint32_t flags = read_le32(tail.data() + 20);
                if (size >= kApeFooterBytes &&
                    static_cast<std::int64_t>(size) <= length) {
                    end -= size;
                    if ((flags & 0x80000000u) != 0 && end - begin >= kApeHeaderBytes) {
                        end -= kApeHeaderBytes;
                    }
                    continue;
                }
            }
        }

        break;
    }
    return end;
}

/// MP3 / MP2 / AAC(ADTS) / APE / WavPack / TTA: tags at both ends, audio between.
Status locate_by_stripping_tags(std::FILE* file, std::int64_t size, AudioRange& out)
{
    std::array<std::uint8_t, 16> head{};
    const std::size_t head_size =
        static_cast<std::size_t>(std::min<std::int64_t>(size, head.size()));
    if (head_size > 0 && !detail::read_at(file, 0, head.data(), head_size)) {
        return make_error(ErrorCode::IoError, "cannot read file header");
    }

    const std::int64_t begin = id3v2_length(head.data(), head_size);
    if (begin >= size) {
        return make_error(ErrorCode::IoError, "tag larger than file");
    }
    const std::int64_t end = strip_tail_tags(file, begin, size);
    out.offset = begin;
    out.length = end - begin;
    return Status::success();
}

/// FLAC: "fLaC", then metadata blocks; audio starts after the last one.
Status locate_flac(std::FILE* file, std::int64_t size, AudioRange& out)
{
    std::int64_t offset = 4;  // past "fLaC"
    std::array<std::uint8_t, 4> block{};
    for (int guard = 0; guard < 1024; ++guard) {
        if (offset + 4 > size) {
            return make_error(ErrorCode::IoError, "truncated FLAC metadata");
        }
        if (!detail::read_at(file, offset, block.data(), block.size())) {
            return make_error(ErrorCode::IoError, "cannot read FLAC metadata");
        }
        const bool last = (block[0] & 0x80) != 0;
        const std::uint32_t length = read_be24(block.data() + 1);
        offset += 4 + static_cast<std::int64_t>(length);
        if (last) break;
    }
    if (offset >= size) {
        return make_error(ErrorCode::IoError, "FLAC has no audio frames");
    }
    out.offset = offset;
    out.length = size - offset;
    return Status::success();
}

/// MP4 / M4A / M4B: the top-level `mdat` box holds the audio.
///
/// `moov` can come before or after `mdat`, so this walks boxes instead of
/// assuming an offset.  `mdat` size 0 means "to end of file".
Status locate_mp4(std::FILE* file, std::int64_t size, AudioRange& out)
{
    std::int64_t offset = 0;
    std::array<std::uint8_t, 16> box{};
    for (int guard = 0; guard < 1024; ++guard) {
        if (offset + 8 > size) break;
        if (!detail::read_at(file, offset, box.data(), 8)) {
            return make_error(ErrorCode::IoError, "cannot read MP4 box header");
        }
        std::int64_t box_size = read_be32(box.data());
        const char* type = reinterpret_cast<const char*>(box.data() + 4);
        std::int64_t header = 8;
        if (box_size == 1) {
            if (offset + 16 > size ||
                !detail::read_at(file, offset + 8, box.data() + 8, 8)) {
                return make_error(ErrorCode::IoError, "cannot read MP4 64-bit box");
            }
            box_size = static_cast<std::int64_t>(
                (static_cast<std::uint64_t>(read_be32(box.data() + 8)) << 32) |
                read_be32(box.data() + 12));
            header = 16;
        } else if (box_size == 0) {
            box_size = size - offset;
        }
        if (box_size < header || offset + box_size > size) {
            return make_error(ErrorCode::IoError, "malformed MP4 box");
        }
        if (std::memcmp(type, "mdat", 4) == 0) {
            out.offset = offset + header;
            out.length = box_size - header;
            return Status::success();
        }
        offset += box_size;
    }
    return make_error(ErrorCode::IoError, "MP4 has no mdat box");
}

/// One contiguous run of audio payload bytes inside a file.
struct AudioSegment {
    std::int64_t offset = 0;
    std::int64_t length = 0;
};

/// Audio payload as a logical byte stream: segments in file order.
///
/// Most containers are a single segment.  OGG is not: its audio bytes are split
/// across pages, with a page header between consecutive runs, and every page
/// header carries a stream serial and a CRC that change whenever the file is
/// remuxed.  Hashing the raw span from the first audio byte to EOF would hash
/// those headers too, so a remux would change the fingerprint even though not
/// one audio byte moved.  The fingerprint is therefore taken over the segments,
/// never over the bytes between them.
struct PayloadStream {
    std::vector<AudioSegment> segments;
    std::int64_t total = 0;
};

/// OGG / OGA / OPUS: skip the header packets, then collect every page payload.
///
/// Packet boundaries need the segment table of each page: a page is a run of
/// segments, and a packet ends at the first segment shorter than 255 bytes.
/// Packets may straddle pages, so this counts completed packets, not pages.
Status collect_ogg_segments(std::FILE* file, std::int64_t size, PayloadStream& out)
{
    std::array<std::uint8_t, 27> page_header{};
    std::vector<std::uint8_t> segments(255);

    // How many header packets before the audio: Vorbis 3, Opus 2, everything
    // else 2 (Speex, FLAC-in-OGG and friends all have two or fewer).
    std::int64_t header_packets = 2;

    std::int64_t offset = 0;
    int packet_index = 0;
    bool in_audio = false;
    for (int guard = 0; guard < 1000000; ++guard) {
        if (offset + 27 > size) break;
        if (!detail::read_at(file, offset, page_header.data(), 27)) {
            return make_error(ErrorCode::IoError, "cannot read OGG page");
        }
        if (std::memcmp(page_header.data(), "OggS", 4) != 0) break;

        const int page_segments = page_header[26];
        if (page_segments > 0 &&
            !detail::read_at(file, offset + 27, segments.data(),
                             static_cast<std::size_t>(page_segments))) {
            return make_error(ErrorCode::IoError, "cannot read OGG segment table");
        }

        // Identify the codec from the first packet's first bytes.
        if (offset == 0 && page_segments > 0) {
            const std::int64_t payload = offset + 27 + page_segments;
            std::array<std::uint8_t, 8> first{};
            if (payload + 8 <= size &&
                detail::read_at(file, payload, first.data(), first.size())) {
                if (std::memcmp(first.data(), "\x01vorbis", 7) == 0) {
                    header_packets = 3;
                } else if (std::memcmp(first.data(), "OpusHead", 8) == 0) {
                    header_packets = 2;
                }
            }
        }

        std::int64_t payload_length = 0;
        for (int i = 0; i < page_segments; ++i) {
            payload_length += segments[static_cast<std::size_t>(i)];
        }
        const std::int64_t payload_begin = offset + 27 + page_segments;
        const std::int64_t payload_end = payload_begin + payload_length;

        // Find where the audio begins: after the last header packet.  That can
        // land in the middle of a page, and the rest of the page is audio.
        std::int64_t audio_begin = payload_begin;
        if (!in_audio) {
            std::int64_t cursor = payload_begin;
            for (int i = 0; i < page_segments; ++i) {
                const std::uint8_t length = segments[static_cast<std::size_t>(i)];
                cursor += length;
                if (length < 255) {
                    ++packet_index;
                    if (packet_index == header_packets) {
                        audio_begin = cursor;
                        in_audio = true;
                        break;
                    }
                }
            }
        }

        if (in_audio && payload_end > audio_begin) {
            out.segments.push_back(AudioSegment{audio_begin, payload_end - audio_begin});
            out.total += payload_end - audio_begin;
        }

        // Advance to the next page: header plus segment table plus payload.
        offset = payload_end;
    }

    if (out.segments.empty()) {
        return make_error(ErrorCode::IoError, "OGG has no audio packets");
    }
    return Status::success();
}

/// Contiguous span from the first audio byte to EOF.
///
/// For OGG that span contains the page headers between payloads, so it is not
/// what gets hashed; compute_fingerprint() hashes the segments instead.  It is
/// still the useful answer for "where does the audio start".
Status locate_ogg(std::FILE* file, std::int64_t size, AudioRange& out)
{
    PayloadStream stream;
    Status status = collect_ogg_segments(file, size, stream);
    if (!status) return status;
    out.offset = stream.segments.front().offset;
    out.length = size - out.offset;
    return Status::success();
}

enum class Container { Tagged, Flac, Mp4, Ogg, Whole };

Container detect_container(const HeadBytes& head, const std::string& path)
{
    if (starts_with(head, "fLaC", 4)) return Container::Flac;
    if (starts_with(head, "OggS", 4)) return Container::Ogg;
    if (head.size >= 12 && std::memcmp(head.data.data() + 4, "ftyp", 4) == 0) {
        return Container::Mp4;
    }
    if (starts_with(head, "ID3", 3)) return Container::Tagged;
    if (starts_with(head, "MAC ", 4)) return Container::Tagged;   // Monkey's Audio
    if (starts_with(head, "wvpk", 4)) return Container::Tagged;   // WavPack
    if (head.size >= 2 && head.data[0] == 0xFF && (head.data[1] & 0xF6) == 0xF0) {
        return Container::Tagged;  // ADTS sync word
    }

    // No magic matched: fall back to the extension for the formats whose first
    // bytes are not distinctive.
    const auto dot = path.find_last_of('.');
    if (dot != std::string::npos) {
        std::string ext = path.substr(dot + 1);
        std::transform(ext.begin(), ext.end(), ext.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ext == "mp3" || ext == "mp2" || ext == "aac" || ext == "ape" ||
            ext == "wv" || ext == "tta") {
            return Container::Tagged;
        }
        if (ext == "flac") return Container::Flac;
        if (ext == "m4a" || ext == "mp4" || ext == "m4b") return Container::Mp4;
        if (ext == "ogg" || ext == "oga" || ext == "opus") return Container::Ogg;
    }
    return Container::Whole;
}

}  // namespace

Status locate_audio_range(const std::string& path, AudioRange& out)
{
    out = {};
    std::FILE* file = detail::open_utf8_file(path, "rb");
    if (file == nullptr) {
        return make_error(ErrorCode::IoError, "cannot open " + path);
    }
    const std::int64_t size = detail::file_size_of(file);
    if (size <= 0) {
        detail::close_file(file);
        return make_error(ErrorCode::IoError, "cannot determine size of " + path);
    }

    HeadBytes head;
    head.size = static_cast<std::size_t>(std::min<std::int64_t>(size, head.data.size()));
    if (head.size > 0 && !detail::read_at(file, 0, head.data.data(), head.size)) {
        detail::close_file(file);
        return make_error(ErrorCode::IoError, "cannot read header of " + path);
    }

    Status status;
    switch (detect_container(head, path)) {
        case Container::Flac:
            status = locate_flac(file, size, out);
            break;
        case Container::Mp4:
            status = locate_mp4(file, size, out);
            break;
        case Container::Ogg:
            status = locate_ogg(file, size, out);
            break;
        case Container::Tagged:
            status = locate_by_stripping_tags(file, size, out);
            break;
        case Container::Whole:
            out.offset = 0;
            out.length = size;
            status = Status::success();
            break;
    }

    detail::close_file(file);
    return status;
}

/// Build the payload stream for a file: the bytes the fingerprint is taken
/// over, as an ordered list of segments.
///
/// Every container but OGG is one contiguous run, so its locator result becomes
/// a single segment.  OGG is split across pages and needs the segment list.
Status collect_payload(std::FILE* file, std::int64_t size, const HeadBytes& head,
                       const std::string& path, PayloadStream& out)
{
    switch (detect_container(head, path)) {
        case Container::Ogg:
            return collect_ogg_segments(file, size, out);
        default:
            break;
    }

    AudioRange range;
    Status status = Status::success();
    switch (detect_container(head, path)) {
        case Container::Flac:
            status = locate_flac(file, size, range);
            break;
        case Container::Mp4:
            status = locate_mp4(file, size, range);
            break;
        case Container::Tagged:
            status = locate_by_stripping_tags(file, size, range);
            break;
        case Container::Whole:
            range.offset = 0;
            range.length = size;
            break;
        case Container::Ogg:
            break;  // handled above
    }
    if (!status) return status;
    if (range.empty()) {
        return make_error(ErrorCode::IoError, "empty audio payload in " + path);
    }
    out.segments.push_back(AudioSegment{range.offset, range.length});
    out.total = range.length;
    return Status::success();
}

/// Read `count` bytes at logical offset `offset` of the payload stream.
///
/// The logical stream is the concatenation of the segments, so a window can
/// span a page boundary.  The bytes between segments -- OGG page headers --
/// are skipped, never hashed.
bool read_payload(std::FILE* file, const PayloadStream& stream, std::int64_t offset,
                  std::size_t count, std::uint8_t* out)
{
    if (offset < 0) return false;
    if (static_cast<std::int64_t>(count) > stream.total - offset) return false;

    std::size_t written = 0;
    std::int64_t cursor = 0;
    for (const AudioSegment& segment : stream.segments) {
        if (written == count) break;
        const std::int64_t segment_end = cursor + segment.length;
        if (offset < segment_end) {
            const std::int64_t skip = offset > cursor ? offset - cursor : 0;
            const std::int64_t logical_begin = cursor + skip;
            const std::int64_t available = segment_end - logical_begin;
            const auto take = static_cast<std::size_t>(std::min<std::int64_t>(
                available, static_cast<std::int64_t>(count - written)));
            if (take > 0) {
                if (!detail::read_at(file, segment.offset + skip, out + written, take)) {
                    return false;
                }
                written += take;
            }
        }
        cursor = segment_end;
    }
    return written == count;
}

Status compute_fingerprint(const std::string& path, std::string& hex_out)
{
    hex_out.clear();

    std::FILE* file = detail::open_utf8_file(path, "rb");
    if (file == nullptr) {
        return make_error(ErrorCode::IoError, "cannot open " + path);
    }
    const std::int64_t size = detail::file_size_of(file);
    if (size <= 0) {
        detail::close_file(file);
        return make_error(ErrorCode::IoError, "cannot determine size of " + path);
    }

    HeadBytes head;
    head.size = static_cast<std::size_t>(std::min<std::int64_t>(size, head.data.size()));
    if (head.size > 0 && !detail::read_at(file, 0, head.data.data(), head.size)) {
        detail::close_file(file);
        return make_error(ErrorCode::IoError, "cannot read header of " + path);
    }

    PayloadStream stream;
    Status status = collect_payload(file, size, head, path, stream);
    if (!status) {
        detail::close_file(file);
        return status;
    }

    detail::Sha256 hasher;

    // Audio length first, so two files that share a head but differ in length
    // (a truncated copy) cannot collide on the windows alone.
    std::uint8_t length_bytes[8];
    const auto length = static_cast<std::uint64_t>(stream.total);
    for (int i = 0; i < 8; ++i) {
        length_bytes[i] = static_cast<std::uint8_t>(length >> (i * 8));
    }
    hasher.update(length_bytes, sizeof(length_bytes));

    std::vector<std::uint8_t> window(static_cast<std::size_t>(kWindowBytes));
    const std::int64_t window_size = std::min(kWindowBytes, stream.total);

    const auto hash_window = [&](std::int64_t offset) {
        const auto count = static_cast<std::size_t>(window_size);
        if (!read_payload(file, stream, offset, count, window.data())) return false;
        hasher.update(window.data(), count);
        return true;
    };

    // Head window, then tail window.  For payloads shorter than one window the
    // two windows are the same bytes and get hashed twice; that is harmless and
    // keeps the formula uniform instead of special-casing small files.
    if (!hash_window(0) || !hash_window(stream.total - window_size)) {
        detail::close_file(file);
        return make_error(ErrorCode::IoError, "cannot read audio payload of " + path);
    }

    detail::close_file(file);

    std::uint8_t digest[detail::Sha256::kDigestBytes];
    hasher.finish(digest);
    hex_out = detail::sha256_hex(digest);
    return Status::success();
}

}  // namespace mp3
