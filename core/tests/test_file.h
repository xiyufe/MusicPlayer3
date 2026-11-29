// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// UTF-8 file helpers for the tests.
//
// Every path in this project's public interface is UTF-8, and the two sample
// files in test_music/ really do have a non-ASCII character in one name.  On
// Windows, std::fopen narrows its argument through the ANSI code page, so it
// cannot open a UTF-8 path: the metadata test's own fixture write failed with
// exactly that symptom before this helper existed.
//
// The library itself does not need this -- TagLib gets a proper wide FileName
// and FFmpeg opens through its own layer -- but the test harness does, and it
// is better to have the conversion in one place than repeated per test.

#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#if defined(_WIN32)
#include <cwchar>
#endif

namespace mp3::test {

#if defined(_WIN32)

/// UTF-8 -> UTF-16.  Invalid sequences become U+FFFD instead of being dropped:
/// a wrong path is much easier to diagnose than a silently truncated one.
inline std::wstring utf8_to_wide(const std::string& utf8)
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

#endif  // _WIN32

/// fopen() that accepts a UTF-8 path on every platform we build for.
inline std::FILE* utf8_fopen(const std::string& path, const char* mode)
{
#if defined(_WIN32)
    const std::wstring wide_path = utf8_to_wide(path);
    const std::wstring wide_mode(mode, mode + std::strlen(mode));
    return _wfopen(wide_path.c_str(), wide_mode.c_str());
#else
    return std::fopen(path.c_str(), mode);
#endif
}

/// True when the path exists and can be opened for reading.
inline bool file_exists(const std::string& path)
{
    std::FILE* f = utf8_fopen(path, "rb");
    if (f == nullptr) return false;
    std::fclose(f);
    return true;
}

}  // namespace mp3::test
