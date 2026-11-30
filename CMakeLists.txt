cmake_minimum_required(VERSION 3.24)

project(MusicPlayer3
    VERSION 0.1.0
    DESCRIPTION "Open source music player for Windows and Android"
    HOMEPAGE_URL "https://github.com/xiyufe/MusicPlayer3"
    # C is only here for the vendored utf8proc source; everything we write is
    # C++20.  Without it CMake silently skips .c files and the link fails with
    # undefined utf8proc_* symbols.
    LANGUAGES C CXX)

# ---------------------------------------------------------------------------
# Global settings
# ---------------------------------------------------------------------------

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Put every binary in one place so running a build does not require hunting
# through per-target subdirectories.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type" FORCE)
endif()

option(MP3_BUILD_TESTS "Build the core unit tests" ON)
option(MP3_ENABLE_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(MP3_BUILD_WINDOWS_APP "Build the Qt Quick desktop front end" ON)
option(MP3_USE_SYSTEM_FFMPEG
    "Ignore the vendored audio-only FFmpeg and use whatever pkg-config finds" OFF)

# ---------------------------------------------------------------------------
# Which FFmpeg
#
# The vendored audio-only build is the default: same four DLLs every time, 2.07
# MB instead of 25 MB, and nothing depends on what happens to be installed on
# the machine.  pkg-config is kept as the fallback for the case the vendored one
# misbehaves -- MP3_USE_SYSTEM_FFMPEG=ON, or a build tree where
# third_party/ffmpeg-audio/ is missing.
#
# Decided here rather than in core/CMakeLists.txt because the root also needs
# the value, to copy the runtime DLLs next to the executables.
# ---------------------------------------------------------------------------

set(MP3_FFMPEG_VENDORED "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ffmpeg-audio/win64")

if(MP3_USE_SYSTEM_FFMPEG)
    # Explicit opt-out: forget whatever the cache remembers from an earlier
    # configure, otherwise the vendored prefix would keep winning.
    set(MP3_FFMPEG_ROOT "" CACHE PATH
        "Prefix of an FFmpeg install to use instead of pkg-config (audio-only build)"
        FORCE)
elseif(NOT DEFINED MP3_FFMPEG_ROOT OR MP3_FFMPEG_ROOT STREQUAL "")
    if(EXISTS "${MP3_FFMPEG_VENDORED}/lib")
        set(MP3_FFMPEG_ROOT "${MP3_FFMPEG_VENDORED}" CACHE PATH
            "Prefix of an FFmpeg install to use instead of pkg-config (audio-only build)"
            FORCE)
    endif()
endif()

# ---------------------------------------------------------------------------
# Compiler warnings
#
# Kept strict from day one: the core is the part that must stay clean, and it
# is much cheaper to keep warning-free than to get back there later.
# ---------------------------------------------------------------------------

if(MSVC)
    set(MP3_WARNING_FLAGS /W4 /permissive-)
    if(MP3_ENABLE_WARNINGS_AS_ERRORS)
        list(APPEND MP3_WARNING_FLAGS /WX)
    endif()
else()
    set(MP3_WARNING_FLAGS -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor
                          -Wold-style-cast -Wcast-align -Wunused -Woverloaded-virtual
                          -Wnull-dereference -Wdouble-promotion)
    if(MP3_ENABLE_WARNINGS_AS_ERRORS)
        list(APPEND MP3_WARNING_FLAGS -Werror)
    endif()
endif()

# ---------------------------------------------------------------------------
# Subdirectories
# ---------------------------------------------------------------------------

add_subdirectory(core)

# The desktop front end is optional: the core and its tests must be buildable on
# a machine without Qt, which is also how the Android front end will consume it.
if(MP3_BUILD_WINDOWS_APP)
    # QuickDialogs2 is what provides FolderDialog in the settings page.
    find_package(Qt6 6.5 COMPONENTS Quick QuickControls2 QuickDialogs2 QUIET)
    if(Qt6_FOUND)
        add_subdirectory(apps/windows)
    else()
        message(STATUS "Qt6 Quick not found -- the Windows front end is not being built")
    endif()
endif()

if(MP3_BUILD_TESTS)
    enable_testing()
    add_subdirectory(core/tests)
endif()

# ---------------------------------------------------------------------------
# Runtime DLLs for an explicit FFmpeg build
#
# Everything lands in ${CMAKE_BINARY_DIR}/bin, so the DLLs have to be there too
# or the executables only run when MSYS2's bin directory happens to be on PATH.
# Only done for MP3_FFMPEG_ROOT: a pkg-config FFmpeg is the system's own and is
# expected to be found through PATH.
# ---------------------------------------------------------------------------

if(MP3_FFMPEG_ROOT)
    set(MP3_FFMPEG_RUNTIME_DLLS "")
    file(GLOB MP3_FFMPEG_RUNTIME_DLLS "${MP3_FFMPEG_ROOT}/bin/*.dll")
    if(NOT MP3_FFMPEG_RUNTIME_DLLS)
        message(FATAL_ERROR
            "MP3_FFMPEG_ROOT=${MP3_FFMPEG_ROOT} has no DLLs in ${MP3_FFMPEG_ROOT}/bin")
    endif()

    add_custom_target(mp3_ffmpeg_runtime ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${MP3_FFMPEG_RUNTIME_DLLS} "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        COMMENT "Copying FFmpeg runtime DLLs to ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
endif()
