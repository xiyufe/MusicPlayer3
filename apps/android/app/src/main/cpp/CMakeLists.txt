# The C++ core, built for Android.
#
# This file exists so Gradle has a CMakeLists.txt to point at inside the app
# module; the target definitions themselves stay in core/CMakeLists.txt, which is
# shared with the desktop build.  Adding the repository root as the project
# source dir is what makes that possible: core/CMakeLists.txt resolves
# third_party/ and include/ relative to PROJECT_SOURCE_DIR.
cmake_minimum_required(VERSION 3.24)

project(musicplayer3_android LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The NDK toolchain defines ANDROID/__ANDROID__ and picks the ABI; nothing to
# configure here beyond where the core lives.

# Same warning set the desktop build uses, minus -Wcast-align, which fires on
# every bionic struct that packs a pointer at an unaligned offset.  Those are
# platform headers, not our code, and the warning cannot be acted on.
set(MP3_WARNING_FLAGS
    -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor
    -Wold-style-cast -Wunused -Woverloaded-virtual
    -Wnull-dereference -Wdouble-promotion)

set(MP3_VERSION_MAJOR 0)
set(MP3_VERSION_MINOR 1)
set(MP3_VERSION_PATCH 0)

# Repository root, six levels up from apps/android/app/src/main/cpp.
# Resolved rather than written as ../.. because CMake normalises it once here
# instead of on every include path below.
get_filename_component(MP3_ROOT
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../../" ABSOLUTE)

if(NOT EXISTS "${MP3_ROOT}/core/CMakeLists.txt")
    message(FATAL_ERROR
        "core/CMakeLists.txt not found at ${MP3_ROOT}/core -- the path from "
        "apps/android/app/src/main/cpp to the repository root is wrong")
endif()

add_subdirectory("${MP3_ROOT}/core" "${CMAKE_CURRENT_BINARY_DIR}/core")

# --- JNI bridge ------------------------------------------------------------
#
# A shared library of its own rather than JNI glue linked into mp3_core: the
# core is deliberately free of platform headers, and jni.h is as platform as it
# gets.  Gradle packages the resulting libmp3jni.so next to the system libraries
# it links.
add_library(mp3jni SHARED jni_bridge.cpp)

target_link_libraries(mp3jni PRIVATE MusicPlayer3::core log)

# Anything the JVM looks up by name (JNIEXPORT symbols) has no C++ caller, so a
# Release build would strip nothing -- but a static archive member that nothing
# references would be dropped.  Keeping the whole archive is the cheap, explicit
# way to say "these entry points are reachable from outside".
target_link_options(mp3jni PRIVATE "-Wl,--whole-archive"
                                  "$<TARGET_FILE:mp3_core>"
                                  "-Wl,--no-whole-archive")

# C++ exceptions must not cross the JNI boundary; the bridge catches everything
# and turns it into a Java exception.  The flag makes the compiler assume the
# same and keeps the unwind tables it needs.
target_compile_options(mp3jni PRIVATE -fexceptions)
