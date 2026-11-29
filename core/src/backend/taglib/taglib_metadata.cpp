// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Metadata reader -- TagLib backend.
//
// Two things here are less obvious than they look.
//
// 1. Every path we are handed is UTF-8 (that is what the rest of core uses, and
//    what Qt and the scanner will produce).  On Windows, TagLib::FileName is a
//    *class* that stores a wchar_t name and only has wchar_t*/char* constructors
//    -- and the char* one is passed straight to CreateFileA-ish machinery, so a
//    UTF-8 path with any non-ASCII byte in it silently fails to open.  Measured
//    on test_music/... 、Mili - North.mp3: the char* constructor gives
//    isNull()==true and TagLib prints "Could not open file"; the same path
//    converted to UTF-16 opens fine.  So we always convert.
//
// 2. TagLib reports duration from the container header, and for MP3 that count
//    includes encoder delay and padding.  Measured on the two real files: FLAC
//    agrees with ffprobe exactly (293427 ms), MP3 says 225855 ms where the
//    decoder actually produces 225.818 s.  The difference is one MP3 frame plus
//    padding.  So duration_ms here is for *display*; the seek bar must use the
//    decoder's own frame count, or the slider will not line up with the audio.

#include "taglib_metadata.h"

#include <string>
#include <vector>

#if defined(MP3_HAVE_TAGLIB) && MP3_HAVE_TAGLIB

#include <taglib/audioproperties.h>
#include <taglib/fileref.h>
#include <taglib/tag.h>
#include <taglib/tpropertymap.h>
#include <taglib/tstring.h>
#include <taglib/tvariant.h>

namespace mp3::detail {
namespace {

/// UTF-8 -> std::wstring, used only on Windows where TagLib wants wide chars.
///
/// Written out rather than using std::wstring_convert (deprecated in C++17 and
/// removed from libc++), and it handles surrogate pairs so that non-BMP
/// characters in a filename do not get mangled into two lone halves.
std::wstring utf8_to_wide(const std::string& utf8)
{
    std::wstring out;
    out.reserve(utf8.size());

    std::size_t i = 0;
    while (i < utf8.size()) {
        const auto lead = static_cast<unsigned char>(utf8[i]);
        char32_t cp = 0;
        int extra = 0;

        if (lead < 0x80) {
            cp = lead;
        } else if ((lead & 0xE0) == 0xC0) {
            cp = lead & 0x1Fu;
            extra = 1;
        } else if ((lead & 0xF0) == 0xE0) {
            cp = lead & 0x0Fu;
            extra = 2;
        } else if ((lead & 0xF8) == 0xF0) {
            cp = lead & 0x07u;
            extra = 3;
        } else {
            // Not valid UTF-8.  Emit U+FFFD rather than silently truncating the
            // path -- a wrong path is easier to debug than a missing suffix.
            out.push_back(static_cast<wchar_t>(0xFFFD));
            ++i;
            continue;
        }

        ++i;
        bool truncated = false;
        for (int k = 0; k < extra; ++k, ++i) {
            if (i >= utf8.size()) {
                truncated = true;
                break;
            }
            const auto cont = static_cast<unsigned char>(utf8[i]);
            if ((cont & 0xC0) != 0x80) {
                truncated = true;
                break;
            }
            cp = (cp << 6) | (cont & 0x3Fu);
        }
        if (truncated) {
            out.push_back(static_cast<wchar_t>(0xFFFD));
            break;
        }

        if (cp <= 0xFFFF) {
            out.push_back(static_cast<wchar_t>(cp));
        } else {
            const char32_t v = cp - 0x10000;
            out.push_back(static_cast<wchar_t>(0xD800 + (v >> 10)));
            out.push_back(static_cast<wchar_t>(0xDC00 + (v & 0x3FF)));
        }
    }
    return out;
}

/// Build the value TagLib wants, from the UTF-8 path the interface uses.
///
/// This is a small helper rather than an #ifdef at every call site so the two
/// functions below stay readable.  Note that TagLib::FileName is neither
/// default-constructible nor assignable on Windows (it wraps a const
/// std::wstring), so it cannot be a member -- value() hands back a fresh one.
struct TagFileName {
#if defined(_WIN32)
    explicit TagFileName(const std::string& utf8) : wide(utf8_to_wide(utf8)) {}
    [[nodiscard]] TagLib::FileName value() const
    {
        return TagLib::FileName(wide.c_str());
    }
    std::wstring wide;
#else
    explicit TagFileName(const std::string& utf8) : narrow(utf8) {}
    [[nodiscard]] TagLib::FileName value() const
    {
        return TagLib::FileName(narrow.c_str());
    }
    std::string narrow;
#endif
};

std::string to_utf8(const TagLib::String& s)
{
    // true == write a BOM?  No: for String::to8Bit the argument is
    // "unicode" -- pass true so the output is UTF-8 rather than Latin-1.
    return s.to8Bit(true);
}

/// Property lookup that tolerates a missing key.
std::string property(const TagLib::PropertyMap& map, const char* key)
{
    const auto it = map.find(TagLib::String(key, TagLib::String::UTF8));
    if (it == map.end()) return {};
    return to_utf8(it->second.front());
}

/// Parse a leading integer out of a tag string.
///
/// Track numbers in the wild are "8", "08", "8/12", " 8 " and occasionally
/// "A8"; we take the first run of digits and ignore everything after a slash.
int leading_int(const std::string& text)
{
    int value = 0;
    bool seen = false;
    for (const char c : text) {
        if (c >= '0' && c <= '9') {
            value = value * 10 + (c - '0');
            seen = true;
            if (value > 100000) return 0;  // garbage, give up
        } else if (seen) {
            break;  // stop at "/" or trailing junk
        }
    }
    return seen ? value : 0;
}

/// Fill the fields TagLib keeps on Tag but exposes weakly.
///
/// Tag::year() is deprecated-ish in 2.x and Tag::track() returns 0 for files
/// that store the number only in a property map (common for Vorbis comments),
/// so the property map is the source of truth and Tag is the fallback.
void fill_from_properties(TagLib::FileRef& ref, TrackMetadata& out)
{
    const TagLib::PropertyMap map = ref.file()->properties();

    out.title = property(map, "TITLE");
    out.artist = property(map, "ARTIST");
    out.album = property(map, "ALBUM");
    out.album_artist = property(map, "ALBUMARTIST");
    out.genre = property(map, "GENRE");
    out.comment = property(map, "COMMENT");
    out.date = property(map, "DATE");

    out.track = leading_int(property(map, "TRACKNUMBER"));
    out.disc = leading_int(property(map, "DISCNUMBER"));

    if (out.year == 0) out.year = leading_int(out.date);
}

}  // namespace

Status taglib_read_metadata(const std::string& path, TrackMetadata& out)
{
    out = TrackMetadata{};
    if (path.empty()) {
        return make_error(ErrorCode::InvalidArgument, "read_metadata: empty path");
    }

    const TagFileName name(path);
    TagLib::FileRef ref(name.value(), true, TagLib::AudioProperties::Fast);
    if (ref.isNull() || ref.file() == nullptr) {
        return make_error(ErrorCode::IoError,
                          "read_metadata: cannot open '" + path +
                              "' (unknown format or unreadable file)");
    }

    // Tag object first: it exists even for formats whose property map is empty.
    if (const TagLib::Tag* tag = ref.tag()) {
        out.title = to_utf8(tag->title());
        out.artist = to_utf8(tag->artist());
        out.album = to_utf8(tag->album());
        out.genre = to_utf8(tag->genre());
        out.comment = to_utf8(tag->comment());
        out.year = static_cast<int>(tag->year());
        out.track = static_cast<int>(tag->track());
    }

    // Then the property map, which sees keys Tag has no slot for
    // (ALBUMARTIST, DISCNUMBER) and the raw DATE string we want to keep verbatim.
    fill_from_properties(ref, out);

    if (const TagLib::AudioProperties* ap = ref.audioProperties()) {
        out.audio.sample_rate = ap->sampleRate();
        out.audio.channels = ap->channels();
        out.audio.bitrate = ap->bitrate() * 1000;  // TagLib reports kbps
        out.audio.duration_ms = ap->lengthInMilliseconds();
    }

    return Status::success();
}

Status taglib_read_cover(const std::string& path, CoverArt& out)
{
    out = CoverArt{};
    if (path.empty()) {
        return make_error(ErrorCode::InvalidArgument, "read_cover: empty path");
    }

    const TagFileName name(path);
    // Audio properties are not needed for a picture; false keeps it cheap.
    TagLib::FileRef ref(name.value(), false);
    if (ref.isNull() || ref.file() == nullptr) {
        return make_error(ErrorCode::IoError,
                          "read_cover: cannot open '" + path + "'");
    }

    const TagLib::List<TagLib::VariantMap> pictures =
        ref.file()->complexProperties("PICTURE");
    if (pictures.isEmpty()) {
        return Status::success();  // out stays empty: "this file has no cover"
    }

    // Prefer the one the file declares as the front cover; otherwise take the
    // first.  Files with several pictures (artist, back, disc label) are common
    // enough that taking [0] blindly shows the wrong image.
    const TagLib::VariantMap* chosen = nullptr;
    for (const TagLib::VariantMap& picture : pictures) {
        const auto type = picture.find("pictureType");
        if (type == picture.end()) continue;
        if (to_utf8(type->second.toString()) == "Front Cover") {
            chosen = &picture;
            out.front = true;
            break;
        }
    }
    if (chosen == nullptr) {
        chosen = &pictures.front();
        const auto type = chosen->find("pictureType");
        out.front = type != chosen->end() &&
                    to_utf8(type->second.toString()) == "Front Cover";
    }

    const auto mime = chosen->find("mimeType");
    if (mime != chosen->end()) out.mime_type = to_utf8(mime->second.toString());

    const auto desc = chosen->find("description");
    if (desc != chosen->end()) out.description = to_utf8(desc->second.toString());

    const auto data = chosen->find("data");
    if (data == chosen->end() || data->second.type() != TagLib::Variant::ByteVector) {
        return make_error(ErrorCode::Internal,
                          "read_cover: PICTURE block has no byte vector");
    }

    const TagLib::ByteVector bytes = data->second.toByteVector();
    out.data.assign(bytes.begin(), bytes.end());
    return Status::success();
}

}  // namespace mp3::detail

#endif  // MP3_HAVE_TAGLIB
