// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

#include "mp3/text_normalize.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
#include "utf8proc.h"
}

#include "pinyin_data.h"

namespace mp3 {
namespace {

/// Run one utf8proc transformation and return the result as std::string.
///
/// Returns `text` unchanged when the input is not valid UTF-8.  That is not a
/// silent data loss: the caller stores the result as a *derived* key, and a
/// tag we cannot decode is still displayable in its raw form.  Failing the
/// whole registration over one broken tag would be worse.
std::string map_utf8(std::string_view text, unsigned int options)
{
    if (text.empty()) return {};

    utf8proc_uint8_t* out = nullptr;
    const auto input = reinterpret_cast<const utf8proc_uint8_t*>(text.data());
    const auto length = static_cast<utf8proc_ssize_t>(text.size());
    const utf8proc_ssize_t written = utf8proc_map(input, length, &out, options);
    if (written < 0 || out == nullptr) {
        return std::string{text};
    }
    std::string result(reinterpret_cast<const char*>(out),
                       static_cast<std::size_t>(written));
    utf8proc_free(out);
    return result;
}

/// Decode one code point from UTF-8 at `pos`, advancing it.  Returns -1 and
/// leaves `pos` untouched at the end of the string or on a malformed byte.
std::int32_t next_code_point(std::string_view text, std::size_t& pos)
{
    if (pos >= text.size()) return -1;
    utf8proc_int32_t cp = 0;
    const auto* data = reinterpret_cast<const utf8proc_uint8_t*>(text.data() + pos);
    const auto remaining = static_cast<utf8proc_ssize_t>(text.size() - pos);
    const utf8proc_ssize_t consumed = utf8proc_iterate(data, remaining, &cp);
    if (consumed <= 0) {
        // Malformed byte: skip exactly one byte so the loop always terminates.
        ++pos;
        return -1;
    }
    pos += static_cast<std::size_t>(consumed);
    return cp;
}

void append_code_point(std::string& out, std::int32_t cp)
{
    utf8proc_uint8_t buffer[4];
    const utf8proc_ssize_t written = utf8proc_encode_char(cp, buffer);
    if (written > 0) {
        out.append(reinterpret_cast<const char*>(buffer),
                   static_cast<std::size_t>(written));
    }
}

bool is_unicode_space(std::int32_t cp) noexcept
{
    // The Unicode White_Space property.  Listed explicitly instead of using the
    // general category: Zs misses TAB / LF / CR, which do appear in tags copied
    // out of a spreadsheet.
    switch (cp) {
        case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D:
        case 0x20: case 0x85: case 0xA0:
        case 0x1680:
        case 0x2000: case 0x2001: case 0x2002: case 0x2003: case 0x2004:
        case 0x2005: case 0x2006: case 0x2007: case 0x2008: case 0x2009:
        case 0x200A:
        case 0x2028: case 0x2029: case 0x202F: case 0x205F: case 0x3000:
            return true;
        default:
            return false;
    }
}

/// Punctuation removed from a work key (docs/DATA_MODEL.md 4.6).
///
/// Both the ASCII and the full-width forms are listed even though NFKC already
/// folds most of the latter, because the list is also the specification: adding
/// a character here changes the aggregation key, so it should be readable.
bool is_work_punctuation(std::int32_t cp) noexcept
{
    switch (cp) {
        case '-': case '_':
        case '.': case ',':
        case '!': case '?':
        case '\'': case '"':
        case '(': case ')':
        case '[': case ']':
        case 0x00B7:  // MIDDLE DOT
        case 0x30FB:  // KATAKANA MIDDLE DOT
        case 0x3001:  // 、
        case 0x3002:  // 。
        case 0x3010: case 0x3011:  // 【】
        case 0xFF01:  // ！
        case 0xFF08: case 0xFF09:  // （）
        case 0xFF0C:  // ，
        case 0xFF1F:  // ？
        case 0x2018: case 0x2019:  // ‘’
        case 0x201C: case 0x201D:  // “”
            return true;
        default:
            return false;
    }
}

/// Bytes of one covered code point, or an empty view when it is not covered.
std::string_view syllable_for(std::int32_t cp) noexcept
{
    if (cp < 0) return {};
    const auto value = static_cast<std::uint32_t>(cp);
    if (value < detail::kPinyinBase) return {};
    const std::uint32_t offset = value - detail::kPinyinBase;
    if (offset >= detail::kPinyinCount) return {};
    const std::uint16_t index = detail::kPinyinIndex[offset];
    if (index == detail::kNoSyllable) return {};
    const std::uint16_t begin = detail::kSyllableOffsets[index];
    const std::uint16_t end = detail::kSyllableOffsets[index + 1];
    return std::string_view{detail::kSyllablePool + begin,
                            static_cast<std::size_t>(end - begin)};
}

}  // namespace

std::string normalize_name(std::string_view text)
{
    // NFC + casefold + strip marks in one pass.  UTF8PROC_STRIPMARK removes all
    // combining marks, which is exactly "drop the accent" for Latin text and a
    // no-op for Han (their readings are separate code points, not marks).
    const std::string folded = map_utf8(text, UTF8PROC_STABLE | UTF8PROC_COMPOSE |
                                                  UTF8PROC_CASEFOLD |
                                                  UTF8PROC_STRIPMARK);
    std::string out;
    out.reserve(folded.size());
    bool pending_space = false;
    std::size_t pos = 0;
    while (true) {
        const std::int32_t cp = next_code_point(folded, pos);
        if (cp < 0) break;
        if (is_unicode_space(cp)) {
            pending_space = !out.empty();
            continue;
        }
        if (pending_space) {
            out.push_back(' ');
            pending_space = false;
        }
        append_code_point(out, cp);
    }

    // Step 5: drop a leading "the ".  Done after collapsing so "The   Beatles"
    // and "the beatles" both end up as "beatles".
    constexpr std::string_view kArticle = "the ";
    if (out.size() > kArticle.size() &&
        std::string_view{out}.substr(0, kArticle.size()) == kArticle) {
        out.erase(0, kArticle.size());
    }
    return out;
}

std::string make_work_key(std::string_view artist, std::string_view title)
{
    const auto part = [](std::string_view value) {
        const std::string folded =
            map_utf8(value, UTF8PROC_STABLE | UTF8PROC_COMPOSE | UTF8PROC_COMPAT |
                                UTF8PROC_CASEFOLD);
        std::string out;
        out.reserve(folded.size());
        std::size_t pos = 0;
        while (true) {
            const std::int32_t cp = next_code_point(folded, pos);
            if (cp < 0) break;
            if (is_unicode_space(cp) || is_work_punctuation(cp)) continue;
            append_code_point(out, cp);
        }
        return out;
    };

    std::string key = part(artist);
    key.push_back('\x1f');
    key += part(title);
    return key;
}

std::string make_pinyin_key(std::string_view text)
{
    std::string out;
    out.reserve(text.size() * 2);
    std::size_t pos = 0;
    bool first = true;
    while (true) {
        const std::int32_t cp = next_code_point(text, pos);
        if (cp < 0) break;
        if (!first) out.push_back('\x00');
        first = false;

        const std::string_view syllable = syllable_for(cp);
        if (!syllable.empty()) {
            out += syllable;
            continue;
        }
        // Not in the table: fall back to the character itself, lower-cased so
        // that "Beyond" and "beyond" sort together.  Code point order is the
        // documented fallback for Han characters ICU has no reading for.
        append_code_point(out, utf8proc_tolower(cp));
    }
    return out;
}

bool has_han_characters(std::string_view text) noexcept
{
    std::size_t pos = 0;
    while (true) {
        const std::int32_t cp = next_code_point(text, pos);
        if (cp < 0) break;
        if (!syllable_for(cp).empty()) return true;
    }
    return false;
}

}  // namespace mp3
