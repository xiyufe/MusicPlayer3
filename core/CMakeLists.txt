# MusicPlayer3 core -- a pure C++20 static library with no Qt dependency.
#
# Everything platform specific (WASAPI, AAudio) and everything third party
# (FFmpeg, TagLib, SQLite) is optional at configure time: the library always
# builds, and the capabilities it reports at runtime shrink when a backend is
# absent.  That keeps the tree compilable on a bare toolchain.

set(MP3_CORE_SOURCES
    src/core.cpp
    src/audio_format.cpp
    src/decoder.cpp
    src/audio_output.cpp
    src/metadata.cpp
    src/gain.cpp
    src/play_queue.cpp
    src/play_queue_store.cpp
    src/playlist.cpp
    src/text_normalize.cpp
    src/pinyin_data.cpp
    src/fs_util.cpp
    src/sha256.cpp
    src/fingerprint.cpp
    src/library.cpp
    src/library_folders.cpp
    src/library_scanner.cpp
    src/settings.cpp
    src/play_stats.cpp
    src/backend/ffmpeg/ffmpeg_decoder.cpp
    src/backend/taglib/taglib_metadata.cpp
    src/player.cpp
)

# utf8proc -- Unicode normalization (NFC/NFKC) and case folding.
#
# Vendored as source under third_party/, not linked from the system: the MSYS2
# package would add a DLL to ship, and ICU (the alternative) is 30 MB.  Only
# utf8proc.c is compiled; it includes utf8proc_data.c itself.
#
# It is its own target rather than another file in mp3_core because it is C, and
# mp3_core carries C++-only warning flags (-Wold-style-cast and friends) that GCC
# rejects on C translation units.
# The repository root, derived from this file's own location rather than from
# PROJECT_SOURCE_DIR: the Android build adds core/ as a subdirectory of a CMake
# project rooted at apps/android/app/src/main/cpp, where PROJECT_SOURCE_DIR
# points somewhere else entirely.  This file is always at <root>/core.
get_filename_component(MP3_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

set(MP3_UTF8PROC_DIR ${MP3_REPO_ROOT}/third_party/utf8proc)
if(EXISTS ${MP3_UTF8PROC_DIR}/utf8proc.c)
    add_library(mp3_utf8proc STATIC ${MP3_UTF8PROC_DIR}/utf8proc.c)
    target_include_directories(mp3_utf8proc PUBLIC ${MP3_UTF8PROC_DIR})
    # UTF8PROC_STATIC stops the header from declaring the API
    # __declspec(dllimport) on Windows.  PUBLIC because text_normalize.cpp
    # includes the header and must see the same declarations.
    target_compile_definitions(mp3_utf8proc PUBLIC UTF8PROC_STATIC)
    set(MP3_HAVE_UTF8PROC ON)
endif()

# SQLite -- the media library database.
#
# Windows takes it from pkg-config (see further down).  Android cannot: the NDK
# has no SQLite, and the /system/lib64/libsqlite.so that exists on the device is
# a private platform library outside the NDK's stable ABI -- linking it is
# unsupported and breaks whenever an OS update moves something.  So the
# amalgamation is vendored under third_party/ and compiled in for Android only.
#
# It is its own target for the same reason as utf8proc: it is C, and mp3_core
# carries C++-only warning flags that GCC rejects on C translation units.
set(MP3_SQLITE_DIR ${MP3_REPO_ROOT}/third_party/sqlite)
if(ANDROID AND EXISTS ${MP3_SQLITE_DIR}/sqlite3.c)
    add_library(mp3_sqlite STATIC ${MP3_SQLITE_DIR}/sqlite3.c)
    target_include_directories(mp3_sqlite PUBLIC ${MP3_SQLITE_DIR})
    # Feature set, measured at 831 KB of arm64 .so.  Most of what a "trimmed"
    # SQLite build would omit is already absent here: FTS3/4/5, RTREE, JSON and
    # GEOPOLY are opt-in via SQLITE_ENABLE_*, and none are enabled.  There is
    # nothing to turn off for the schema this project uses -- tracks_search is a
    # plain table, not an FTS5 index (docs/ARCHITECTURE.md section 8).
    #
    # SQLITE_OMIT_VIRTUALTABLE is deliberately not set even though nothing here
    # creates a virtual table.  It implies SQLITE_OMIT_ALTERTABLE, which removes
    # the ALTER TABLE implementation -- but the parser shipped in the
    # amalgamation is pre-generated and still calls sqlite3AlterRenameTable()
    # from its action table, so the link fails with a dozen undefined symbols.
    # Omitting it properly means regenerating the parser, which is not worth
    # 70 KB.  This was found the hard way: a probe linked with -shared, where
    # undefined symbols are permitted by default, so it looked fine.
    target_compile_definitions(mp3_sqlite PRIVATE
        SQLITE_OMIT_LOAD_EXTENSION=1
        SQLITE_THREADSAFE=1
        SQLITE_DEFAULT_FOREIGN_KEYS=1
        SQLITE_OMIT_EXPLAIN=1
        SQLITE_OMIT_DESERIALIZE=1
        SQLITE_OMIT_GET_TABLE=1)
    # Third-party C: its warnings are not ours to fix.
    target_compile_options(mp3_sqlite PRIVATE -w)
    set(MP3_HAVE_VENDORED_SQLITE ON)
endif()

# miniaudio -- audio device I/O (WASAPI on Windows, AAudio/OpenSL on Android).
#
# Vendored as a single header under third_party/, so it is not "found", it is
# either checked in or not.  When it is absent the library still builds and
# create_audio_output() reports NotSupported for the real backends.
set(MP3_MINIAUDIO_DIR ${MP3_REPO_ROOT}/third_party/miniaudio)
option(MP3_ENABLE_MINIAUDIO "Build the miniaudio audio output backend" ON)

if(MP3_ENABLE_MINIAUDIO AND EXISTS ${MP3_MINIAUDIO_DIR}/miniaudio.h)
    list(APPEND MP3_CORE_SOURCES
        src/backend/miniaudio/ma_output.cpp
        src/backend/miniaudio/ma_impl.cpp)
    set(MP3_HAVE_MINIAUDIO ON)
elseif(MP3_ENABLE_MINIAUDIO)
    message(STATUS "MusicPlayer3: third_party/miniaudio/miniaudio.h missing -- "
                   "audio output falls back to the null backend")
endif()

add_library(mp3_core STATIC ${MP3_CORE_SOURCES})

add_library(MusicPlayer3::core ALIAS mp3_core)

target_include_directories(mp3_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/backend/miniaudio
        ${MP3_UTF8PROC_DIR}
)

# miniaudio goes in as a SYSTEM include: it is third party code that would
# otherwise flood our build with its own -Wold-style-cast warnings, and we are
# not going to patch a vendored header to satisfy our lint.
if(MP3_HAVE_MINIAUDIO)
    target_include_directories(mp3_core SYSTEM PRIVATE ${MP3_MINIAUDIO_DIR})

    # A SYSTEM include silences most diagnostics from the header, but not the
    # ones GCC emits after inlining it into our translation unit:
    # ma_IMMDeviceEnumerator_Release() dereferences a COM vtable and GCC reports
    # a "potential null pointer dereference" that cannot actually happen
    # (miniaudio checks the pointer before every call site).  Scoped to the one
    # file that compiles the implementation, so our own code keeps the check.
    set_source_files_properties(src/backend/miniaudio/ma_impl.cpp
        PROPERTIES COMPILE_OPTIONS "-Wno-null-dereference")
endif()

if(MP3_HAVE_UTF8PROC)
    # utf8proc is an implementation detail of text_normalize.cpp, not part of
    # the public API, so the link is PRIVATE: nothing downstream has to know
    # that Unicode normalization lives in a vendored C library.
    target_link_libraries(mp3_core PRIVATE mp3_utf8proc)
endif()

target_compile_features(mp3_core PUBLIC cxx_std_20)
target_compile_options(mp3_core PRIVATE ${MP3_WARNING_FLAGS})

target_compile_definitions(mp3_core
    PRIVATE MP3_CORE_BUILD
    PUBLIC
        MP3_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
        MP3_VERSION_MINOR=${PROJECT_VERSION_MINOR}
        MP3_VERSION_PATCH=${PROJECT_VERSION_PATCH}
)

# --- Platform libraries ----------------------------------------------------
#
# Only what the always-built sources need.  Real backends add their own
# requirements as they arrive.

if(WIN32)
    # ole32/uuid: COM for WASAPI.  winmm: miniaudio's multimedia timers.
    # ksuser: the kernel streaming user mode library, which the WASAPI backend
    # links against for device format probing (undocumented but required).
    target_link_libraries(mp3_core PRIVATE ole32 uuid winmm ksuser)
elseif(ANDROID)
    target_link_libraries(mp3_core PRIVATE log android OpenSLES)
elseif(APPLE)
    target_link_libraries(mp3_core PRIVATE "-framework CoreAudio")
endif()

find_package(Threads REQUIRED)
target_link_libraries(mp3_core PUBLIC Threads::Threads)

if(MP3_HAVE_MINIAUDIO)
    target_compile_definitions(mp3_core PUBLIC MP3_HAVE_MINIAUDIO=1)
    message(STATUS "MusicPlayer3: miniaudio backend enabled (${MP3_MINIAUDIO_DIR})")
endif()

# --- Optional backends -----------------------------------------------------
#
# Each block sets MP3_HAVE_<X> so source files can switch between the real
# implementation and the "not compiled in" path.

# FFmpeg -- decoding.  Two ways to find it, and they are mutually exclusive:
#
#   MP3_FFMPEG_ROOT=<prefix>  An explicit FFmpeg install.  The release build
#                             points this at third_party/ffmpeg-audio/win64,
#                             the self-built audio-only FFmpeg (2.7 MB of DLLs
#                             instead of 25 MB).  Expects <prefix>/include and
#                             <prefix>/lib.
#   pkg-config                Whatever the system has -- MSYS2, vcpkg, conan and
#                             every Linux distribution expose it this way.
#
# The two builds must never be mixed inside one process: both export the same
# symbols, and the loader would pick whichever DLL it finds first.  Setting
# MP3_FFMPEG_ROOT skips pkg-config entirely, which is what keeps them apart.
set(MP3_FFMPEG_ROOT "" CACHE PATH
    "Prefix of an FFmpeg install to use instead of pkg-config (audio-only build)")

# pkg-config is also what finds TagLib and SQLite below, so it is looked up
# unconditionally -- not only on the FFmpeg branch that uses it.
#
# Except when cross-compiling for Android.  There the pkg-config on the build
# machine describes the *host*: it happily hands back MSYS2's include directory,
# and the NDK's clang then parses MSVC's corecrt.h and dies on __declspec.  The
# Android build gets its backends from the NDK sysroot or from vendored sources,
# never from whatever is installed next to the compiler running the build.
if(ANDROID)
    message(STATUS "MusicPlayer3: cross-compiling for Android -- skipping pkg-config backends")
    set(PkgConfig_FOUND FALSE)
else()
    find_package(PkgConfig QUIET)
endif()

if(MP3_FFMPEG_ROOT)
    set(MP3_FFMPEG_INCLUDE_DIR "${MP3_FFMPEG_ROOT}/include")
    set(MP3_FFMPEG_LIB_DIR "${MP3_FFMPEG_ROOT}/lib")

    # The major versions are part of the file names (avcodec-63.dll and so on),
    # so they are found rather than hardcoded -- a future major bump must not
    # silently pick up a stale library from the other build.
    #
    # Android takes the explicit path instead of find_library.  The NDK toolchain
    # sets CMAKE_FIND_ROOT_PATH_MODE_LIBRARY to ONLY, which re-roots every search
    # -- including the ones given with PATHS -- under the sysroot, so a prefix
    # outside it can never be found however correct the path is.  There is also
    # nothing to choose between: the vendored directory holds exactly one build
    # of each library, for exactly the ABI being compiled.
    if(ANDROID)
        # The libraries live under <prefix>/lib/<abi>/, the same shape the
        # packaging step wants (jniLibs/<abi>/*.so), so the directory is used as
        # is for both linking and packaging instead of keeping two copies.
        set(_ffmpeg_abi_lib_dir "${MP3_FFMPEG_LIB_DIR}/${ANDROID_ABI}")
        foreach(_fflib avformat avcodec avutil swresample)
            string(TOUPPER "${_fflib}" _fflib_upper)
            set(MP3_${_fflib_upper}_LIB "${_ffmpeg_abi_lib_dir}/lib${_fflib}.so")
            if(NOT EXISTS "${MP3_${_fflib_upper}_LIB}")
                message(FATAL_ERROR
                    "MP3_FFMPEG_ROOT=${MP3_FFMPEG_ROOT} has no "
                    "${_ffmpeg_abi_lib_dir}/lib${_fflib}.so")
            endif()
        endforeach()
    else()
        find_library(MP3_AVFORMAT_LIB NAMES avformat
            PATHS "${MP3_FFMPEG_LIB_DIR}" NO_DEFAULT_PATH REQUIRED)
        find_library(MP3_AVCODEC_LIB NAMES avcodec
            PATHS "${MP3_FFMPEG_LIB_DIR}" NO_DEFAULT_PATH REQUIRED)
        find_library(MP3_AVUTIL_LIB NAMES avutil
            PATHS "${MP3_FFMPEG_LIB_DIR}" NO_DEFAULT_PATH REQUIRED)
        find_library(MP3_SWRESAMPLE_LIB NAMES swresample
            PATHS "${MP3_FFMPEG_LIB_DIR}" NO_DEFAULT_PATH REQUIRED)
    endif()

    if(NOT EXISTS "${MP3_FFMPEG_INCLUDE_DIR}/libavcodec/avcodec.h")
        message(FATAL_ERROR
            "MP3_FFMPEG_ROOT=${MP3_FFMPEG_ROOT} has no headers at "
            "${MP3_FFMPEG_INCLUDE_DIR}/libavcodec/avcodec.h")
    endif()

    add_library(mp3_ffmpeg INTERFACE)
    # SYSTEM: the vendored headers use old-style casts and MKTAG-style macros
    # that trip -Wold-style-cast.  They are third-party and not ours to fix, so
    # they must not pollute the warning output we keep clean.  pkg-config's
    # IMPORTED_TARGET marks its includes SYSTEM for the same reason.
    target_include_directories(mp3_ffmpeg SYSTEM INTERFACE "${MP3_FFMPEG_INCLUDE_DIR}")
    target_link_libraries(mp3_ffmpeg INTERFACE
        "${MP3_AVFORMAT_LIB}" "${MP3_AVCODEC_LIB}"
        "${MP3_AVUTIL_LIB}" "${MP3_SWRESAMPLE_LIB}")

    target_link_libraries(mp3_core PRIVATE mp3_ffmpeg)
    target_compile_definitions(mp3_core PUBLIC MP3_HAVE_FFMPEG=1)
    set(MP3_FFMPEG_FOUND ON)
    message(STATUS "MusicPlayer3: FFmpeg backend from MP3_FFMPEG_ROOT=${MP3_FFMPEG_ROOT}")
else()
    if(PkgConfig_FOUND)
        pkg_check_modules(FFMPEG QUIET IMPORTED_TARGET
            libavformat libavcodec libavutil libswresample)
        if(FFMPEG_FOUND)
            target_link_libraries(mp3_core PRIVATE PkgConfig::FFMPEG)
            target_compile_definitions(mp3_core PUBLIC MP3_HAVE_FFMPEG=1)
            set(MP3_FFMPEG_FOUND ON)
            message(STATUS "MusicPlayer3: FFmpeg backend enabled (${FFMPEG_VERSION})")
        endif()
    endif()
endif()
if(NOT MP3_FFMPEG_FOUND)
    message(STATUS "MusicPlayer3: FFmpeg not found -- decoder reports NotSupported")
endif()

# TagLib -- metadata and cover art.  Compiling without it is fine: read_metadata()
# reports NotSupported and the UI falls back to showing the file name.
#
# Both front ends link the same parser, so a file's tags cannot mean one thing on
# Windows and another on Android.  Windows takes it from pkg-config (MSYS2 ships
# 2.3.2).  Android cannot: the NDK has no TagLib and no pkg-config, and reading
# tags through FFmpeg's AVDictionary cannot write them back, which T-B07 (editing
# tags) will need.  So the source is vendored under third_party/taglib/ and
# compiled in for Android only.
set(MP3_TAGLIB_DIR ${MP3_REPO_ROOT}/third_party/taglib)

if(ANDROID AND EXISTS ${MP3_TAGLIB_DIR}/CMakeLists.txt)
    # TagLib's own options.  BUILD_TESTING must be forced into the cache because
    # its top-level CMakeLists calls include(CTest), which sets it back to ON for
    # the whole tree.  BUILD_BINDINGS adds the C API, which nothing here calls.
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_BINDINGS OFF CACHE BOOL "" FORCE)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(WITH_ZLIB ON CACHE BOOL "" FORCE)
    add_subdirectory(${MP3_TAGLIB_DIR} ${CMAKE_CURRENT_BINARY_DIR}/taglib)

    # TagLib's public headers are spread over 30 directories in the source tree
    # (toolkit/, mpeg/id3v2/, ogg/flac/, ...) but installed flat into
    # include/taglib/.  taglib_metadata.cpp includes them the installed way
    # (<taglib/fileref.h>), so the build tree is given the same shape: copy the
    # headers flat into one directory rather than adding 30 include paths.
    # tlist.tcc and tmap.tcc come along because tlist.h and tmap.h include them
    # by relative name; taglib_config.h is generated by TagLib's configure step,
    # so it is copied after add_subdirectory().
    set(MP3_TAGLIB_FLAT ${CMAKE_CURRENT_BINARY_DIR}/taglib-include/taglib)
    file(MAKE_DIRECTORY ${MP3_TAGLIB_FLAT})
    file(GLOB_RECURSE MP3_TAGLIB_HEADERS
        ${MP3_TAGLIB_DIR}/taglib/*.h
        ${MP3_TAGLIB_DIR}/taglib/*.tcc)
    file(COPY ${MP3_TAGLIB_HEADERS} DESTINATION ${MP3_TAGLIB_FLAT})
    file(COPY ${CMAKE_CURRENT_BINARY_DIR}/taglib/taglib_config.h DESTINATION ${MP3_TAGLIB_FLAT})

    target_include_directories(mp3_core PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/taglib-include)
    target_link_libraries(mp3_core PRIVATE tag)
    target_compile_definitions(mp3_core PUBLIC MP3_HAVE_TAGLIB=1)
    message(STATUS "MusicPlayer3: TagLib enabled (vendored ${MP3_TAGLIB_DIR})")
elseif(PkgConfig_FOUND)
    pkg_check_modules(TAGLIB QUIET IMPORTED_TARGET taglib)
    if(TAGLIB_FOUND)
        target_link_libraries(mp3_core PRIVATE PkgConfig::TAGLIB)
        target_compile_definitions(mp3_core PUBLIC MP3_HAVE_TAGLIB=1)
        message(STATUS "MusicPlayer3: TagLib enabled (${TAGLIB_VERSION})")
    endif()
endif()

# SQLite -- media library.
if(MP3_HAVE_VENDORED_SQLITE)
    target_link_libraries(mp3_core PRIVATE mp3_sqlite)
    target_compile_definitions(mp3_core PUBLIC MP3_HAVE_SQLITE3=1)
    message(STATUS "MusicPlayer3: SQLite enabled (vendored amalgamation)")
elseif(PkgConfig_FOUND)
    pkg_check_modules(SQLITE3 QUIET IMPORTED_TARGET sqlite3)
    if(SQLITE3_FOUND)
        target_link_libraries(mp3_core PRIVATE PkgConfig::SQLITE3)
        target_compile_definitions(mp3_core PUBLIC MP3_HAVE_SQLITE3=1)
        message(STATUS "MusicPlayer3: SQLite enabled (${SQLITE3_VERSION})")
    endif()
endif()

# --- Install ---------------------------------------------------------------

include(GNUInstallDirs)
install(TARGETS mp3_core
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY include/mp3 DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
