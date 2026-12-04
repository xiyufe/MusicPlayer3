// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

#include "fs_util.h"

#include <cstdint>
#include <cstdio>
#include <string>

#if defined(_WIN32)
#    include <windows.h>

#    include <cstdlib>
#else
#    include <dirent.h>
#    include <sys/stat.h>
#endif

namespace mp3::detail {
namespace {

#if defined(_WIN32)

/// UTF-8 to UTF-16.  Same conversion as taglib_metadata.cpp; duplicated rather
/// than shared because that one lives in a backend directory that is not
/// compiled when TagLib is absent, while this file always is.
std::wstring utf8_to_wide(const std::string& utf8)
{
    if (utf8.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, utf8.data(),
                                         static_cast<int>(utf8.size()), nullptr, 0);
    if (size <= 0) return {};
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
                        wide.data(), size);
    return wide;
}

#endif

}  // namespace

std::FILE* open_utf8_file(const std::string& utf8_path, const char* mode)
{
#if defined(_WIN32)
    const std::wstring wide_path = utf8_to_wide(utf8_path);
    if (wide_path.empty()) return nullptr;
    const std::wstring wide_mode(mode, mode + std::char_traits<char>::length(mode));
    return _wfopen(wide_path.c_str(), wide_mode.c_str());
#else
    return std::fopen(utf8_path.c_str(), mode);
#endif
}

void close_file(std::FILE* file) noexcept
{
    if (file != nullptr) std::fclose(file);
}

std::int64_t file_size_of(std::FILE* file)
{
    if (file == nullptr) return -1;
#if defined(_WIN32)
    // 64-bit seek: an audio file over 2 GB is unusual but a long FLAC or a
    // video-container audio track can get there, and a 32-bit ftell would
    // silently report a wrong size (which then goes into the database).
    if (_fseeki64(file, 0, SEEK_END) != 0) return -1;
    const __int64 size = _ftelli64(file);
#else
    if (std::fseek(file, 0, SEEK_END) != 0) return -1;
    const long size = std::ftell(file);
#endif
    if (size < 0) return -1;
    return static_cast<std::int64_t>(size);
}

bool read_at(std::FILE* file, std::int64_t offset, void* buffer, std::size_t size)
{
    if (file == nullptr || buffer == nullptr) return false;
    if (offset < 0) return false;
#if defined(_WIN32)
    // Not std::_fseeki64: the CRT declares it at global scope only.
    if (_fseeki64(file, offset, SEEK_SET) != 0) return false;
#else
    // Not std::fseeko: like _fseeki64 above, the POSIX name is declared at global
    // scope.  libc++ on Android does not pull it into namespace std at all.
    if (fseeko(file, static_cast<off_t>(offset), SEEK_SET) != 0) return false;
#endif
    return std::fread(buffer, 1, size, file) == size;
}

FileStat file_stat(const std::string& utf8_path)
{
    FileStat out;
#if defined(_WIN32)
    const std::wstring wide_path = utf8_to_wide(utf8_path);
    if (wide_path.empty()) return out;

    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (GetFileAttributesExW(wide_path.c_str(), GetFileExInfoStandard, &data) == 0) {
        return out;
    }
    if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) return out;

    const ULARGE_INTEGER size{{data.nFileSizeLow, data.nFileSizeHigh}};
    out.size = static_cast<std::int64_t>(size.QuadPart);

    // FILETIME counts 100 ns ticks since 1601-01-01; 11644473600 seconds
    // separate that from the Unix epoch.
    const ULARGE_INTEGER ticks{{data.ftLastWriteTime.dwLowDateTime,
                                data.ftLastWriteTime.dwHighDateTime}};
    const std::int64_t ticks_since_1601 = static_cast<std::int64_t>(ticks.QuadPart);
    out.mtime_ms = ticks_since_1601 / 10000 - 11644473600000LL;
#else
    struct stat info {};
    if (stat(utf8_path.c_str(), &info) != 0) return out;
    if (!S_ISREG(info.st_mode)) return out;

    out.size = static_cast<std::int64_t>(info.st_size);
    out.mtime_ms = static_cast<std::int64_t>(info.st_mtim.tv_sec) * 1000
                   + static_cast<std::int64_t>(info.st_mtim.tv_nsec) / 1000000;
#endif
    out.valid = true;
    return out;
}

bool list_directory(const std::string& utf8_dir, std::vector<DirEntry>& out)
{
    out.clear();
    if (utf8_dir.empty()) return false;

#if defined(_WIN32)
    const std::wstring wide_dir = utf8_to_wide(utf8_dir);
    if (wide_dir.empty()) return false;

    // "dir\\*" -- FindFirstFileW wants a pattern, not a directory name.  A
    // trailing separator is already gone from the normalised paths the scanner
    // passes in, but a caller may hand us one, so drop it here rather than
    // producing "dir\\\\*".
    std::wstring pattern = wide_dir;
    while (pattern.size() > 1 && (pattern.back() == L'\\' || pattern.back() == L'/')) {
        pattern.pop_back();
    }
    pattern += L"\\*";

    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW(pattern.c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return false;

    do {
        const std::wstring name(data.cFileName);
        if (name == L"." || name == L"..") continue;

        DirEntry entry;
        // UTF-16 to UTF-8.  A name that does not convert is skipped: it cannot
        // be opened again by path, so listing it would only produce an error
        // one step later.
        const int size = WideCharToMultiByte(CP_UTF8, 0, name.data(),
                                             static_cast<int>(name.size()), nullptr, 0,
                                             nullptr, nullptr);
        if (size <= 0) continue;
        entry.name.resize(static_cast<std::size_t>(size));
        WideCharToMultiByte(CP_UTF8, 0, name.data(), static_cast<int>(name.size()),
                            entry.name.data(), size, nullptr, nullptr);
        entry.is_directory = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        out.push_back(std::move(entry));
    } while (FindNextFileW(find, &data) != 0);

    const DWORD last_error = GetLastError();
    FindClose(find);
    // ERROR_NO_MORE_FILES is how the loop above normally ends; anything else
    // means the listing stopped early and the caller must not treat the partial
    // result as the whole directory (it would mark present files as missing).
    return last_error == ERROR_NO_MORE_FILES;
#else
    DIR* dir = opendir(utf8_dir.c_str());
    if (dir == nullptr) return false;

    errno = 0;
    for (;;) {
        const dirent* item = readdir(dir);
        if (item == nullptr) break;
        const std::string name(item->d_name);
        if (name == "." || name == "..") continue;

        DirEntry entry;
        entry.name = name;
        entry.is_directory = item->d_type == DT_DIR;
        if (item->d_type == DT_UNKNOWN) {
            // Some filesystems (and most FUSE mounts) do not report a type in
            // readdir; one stat per such entry is the price of correctness.
            struct stat info {};
            const std::string full = utf8_dir + "/" + name;
            if (stat(full.c_str(), &info) == 0) entry.is_directory = S_ISDIR(info.st_mode);
        }
        out.push_back(std::move(entry));
    }

    const bool complete = errno == 0;
    closedir(dir);
    return complete;
#endif
}

}  // namespace mp3::detail
