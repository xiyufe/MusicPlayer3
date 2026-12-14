// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// MusicPlayer3 core -- JNI bridge for the Android front end.
//
// This file is the only place where the C++ engine meets jni.h.  Everything
// below the bridge (core/) stays free of Android headers, which is what lets
// the same sources build for Windows and for the NDK.
//
// What the bridge is NOT
// ---------------------
// It is not a second player.  There is one mp3::Player per handle, created by
// nativeCreate() and destroyed by nativeDestroy(); every other entry point is a
// one-line forward.  State that the UI wants to display (position, duration,
// playing) is read from the player on demand rather than mirrored in Kotlin,
// because a mirror is a second source of truth that drifts the moment a track
// ends by itself.
//
// Threading
// ---------
// mp3::Player is owned by exactly one thread, like the rest of the core: no
// internal locking, calls must be serialised by the caller.  The bridge does not
// add a thread of its own, so the Kotlin side must use a single-threaded
// dispatcher for every call on one handle (NativePlayer.kt does exactly that).
// The one exception is volume, which the player documents as safe from any
// thread -- but even that goes through the same dispatcher here, because a
// single rule is easier to keep than an exception to it.

#include <jni.h>

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "mp3/core.h"
#include "mp3/library.h"
#include "mp3/library_folders.h"
#include "mp3/library_scanner.h"
#include "mp3/play_queue.h"
#include "mp3/play_queue_store.h"
#include "mp3/play_stats.h"
#include "mp3/player.h"
#include "mp3/playlist.h"
#include "mp3/settings.h"

namespace {

using mp3::GroupKind;
using mp3::LibraryGroup;
using mp3::LibraryStore;
using mp3::PlayEndReason;
using mp3::Player;
using mp3::PlayHistoryRow;
using mp3::PlaylistInfo;
using mp3::PlaylistItem;
using mp3::PlayRecord;
using mp3::PlayTotals;
using mp3::PlayTopEntry;
using mp3::Status;
using mp3::TrackFilter;
using mp3::TrackQuery;
using mp3::TrackSort;

// --- String conversion -----------------------------------------------------
//
// GetStringUTFChars() gives *modified* UTF-8: characters outside the BMP are
// encoded as a surrogate pair, each half written as a 3-byte sequence.  That is
// not what std::string in the core expects (it is plain UTF-8 everywhere, and
// paths are compared and hashed byte-wise), so the conversion goes through
// UTF-16 and re-encodes by hand.  For ASCII -- which is most paths -- the two
// agree, which is exactly why a bug here would go unnoticed for a long time.

std::string to_utf8(JNIEnv* env, jstring text)
{
    if (text == nullptr) return {};

    const jsize length = env->GetStringLength(text);
    const jchar* chars = env->GetStringChars(text, nullptr);
    if (chars == nullptr) return {};

    std::string out;
    out.reserve(static_cast<std::size_t>(length));
    for (jsize i = 0; i < length; ++i) {
        std::uint32_t code = chars[i];
        if (code >= 0xD800 && code <= 0xDBFF && i + 1 < length) {
            const std::uint32_t low = chars[i + 1];
            if (low >= 0xDC00 && low <= 0xDFFF) {
                code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                ++i;
            }
        }
        if (code < 0x80) {
            out.push_back(static_cast<char>(code));
        } else if (code < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (code >> 6)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        } else if (code < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (code >> 12)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (code >> 18)));
            out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        }
    }
    env->ReleaseStringChars(text, chars);
    return out;
}

jstring to_jstring(JNIEnv* env, std::string_view text)
{
    // Decode UTF-8 to UTF-16 first for the same reason as above: NewStringUTF
    // would take modified UTF-8 and mangle anything outside the BMP.
    std::vector<jchar> units;
    units.reserve(text.size());
    std::size_t i = 0;
    while (i < text.size()) {
        const auto lead = static_cast<unsigned char>(text[i]);
        std::uint32_t code = 0;
        std::size_t extra = 0;
        if (lead < 0x80) {
            code = lead;
        } else if ((lead & 0xE0) == 0xC0) {
            code = lead & 0x1F;
            extra = 1;
        } else if ((lead & 0xF0) == 0xE0) {
            code = lead & 0x0F;
            extra = 2;
        } else if ((lead & 0xF8) == 0xF0) {
            code = lead & 0x07;
            extra = 3;
        } else {
            // Invalid byte: emit U+FFFD rather than throwing.  A tag with one
            // bad byte should still be displayable.
            units.push_back(0xFFFD);
            ++i;
            continue;
        }
        if (i + extra >= text.size()) {
            units.push_back(0xFFFD);
            break;
        }
        for (std::size_t k = 1; k <= extra; ++k) {
            code = (code << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3F);
        }
        i += extra + 1;

        if (code < 0x10000) {
            units.push_back(static_cast<jchar>(code));
        } else {
            code -= 0x10000;
            units.push_back(static_cast<jchar>(0xD800 + (code >> 10)));
            units.push_back(static_cast<jchar>(0xDC00 + (code & 0x3FF)));
        }
    }
    return env->NewString(units.data(), static_cast<jsize>(units.size()));
}

// --- Error reporting -------------------------------------------------------

void throw_illegal_state(JNIEnv* env, const std::string& message)
{
    if (jclass type = env->FindClass("java/lang/IllegalStateException")) {
        env->ThrowNew(type, message.c_str());
    }
}

void throw_illegal_argument(JNIEnv* env, const std::string& message)
{
    if (jclass type = env->FindClass("java/lang/IllegalArgumentException")) {
        env->ThrowNew(type, message.c_str());
    }
}

/// Unwrap a handle that came from nativeCreate().
///
/// A zero handle means the Kotlin object was already closed, which is a caller
/// bug rather than a crash: returning nullptr lets the entry point throw and the
/// JVM unwind normally instead of taking the process down with SIGSEGV.
Player* from_handle(jlong handle)
{
    return reinterpret_cast<Player*>(static_cast<std::intptr_t>(handle));
}

/// Run `body`, turning any escaping C++ exception into a Java exception.
///
/// The core does not throw (it reports Status), but std::bad_alloc and friends
/// can still escape from std::string and std::vector, and an exception crossing
/// the JNI boundary is undefined behaviour -- in practice an abort.
template <typename Body>
void guarded(JNIEnv* env, Body&& body)
{
    try {
        body();
    } catch (const std::bad_alloc&) {
        throw_illegal_state(env, "out of memory in native code");
    } catch (const std::exception& error) {
        throw_illegal_state(env, error.what());
    } catch (...) {
        throw_illegal_state(env, "unknown error in native code");
    }
}

}  // namespace

// ---------------------------------------------------------------------------
// Lifecycle

extern "C" JNIEXPORT jlong JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeCreate(JNIEnv* env, jclass)
{
    jlong handle = 0;
    guarded(env, [&] {
        auto player = std::make_unique<Player>();
        handle = static_cast<jlong>(reinterpret_cast<std::intptr_t>(player.release()));
    });
    return handle;
}

extern "C" JNIEXPORT void JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeDestroy(JNIEnv* env, jclass, jlong handle)
{
    guarded(env, [&] {
        if (Player* player = from_handle(handle)) {
            delete player;
        }
    });
}

// ---------------------------------------------------------------------------
// Transport
//
// Each entry point returns a String that is empty on success and holds the
// error message otherwise.  Exceptions are reserved for programming errors
// (a closed handle); a file that will not decode is an ordinary outcome the UI
// has to render, not an exception.

extern "C" JNIEXPORT jstring JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeOpen(
    JNIEnv* env, jclass, jlong handle, jstring path)
{
    jstring result = nullptr;
    guarded(env, [&] {
        Player* player = from_handle(handle);
        if (player == nullptr) {
            throw_illegal_state(env, "player handle is closed");
            return;
        }
        const std::string native_path = to_utf8(env, path);
        const Status status = player->open(native_path);
        result = to_jstring(env, status.ok() ? std::string_view{} : status.message());
    });
    return result;
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeOpenFd(
    JNIEnv* env, jclass, jlong handle, jint fd, jstring display_name)
{
    jstring result = nullptr;
    guarded(env, [&] {
        Player* player = from_handle(handle);
        if (player == nullptr) {
            throw_illegal_state(env, "player handle is closed");
            return;
        }
        const std::string name = to_utf8(env, display_name);
        const Status status = player->open_fd(static_cast<int>(fd), name);
        result = to_jstring(env, status.ok() ? std::string_view{} : status.message());
    });
    return result;
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativePlay(JNIEnv* env, jclass, jlong handle)
{
    jstring result = nullptr;
    guarded(env, [&] {
        Player* player = from_handle(handle);
        if (player == nullptr) {
            throw_illegal_state(env, "player handle is closed");
            return;
        }
        const Status status = player->play();
        result = to_jstring(env, status.ok() ? std::string_view{} : status.message());
    });
    return result;
}

extern "C" JNIEXPORT void JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativePause(JNIEnv* env, jclass, jlong handle)
{
    guarded(env, [&] {
        if (Player* player = from_handle(handle)) player->pause();
    });
}

extern "C" JNIEXPORT void JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeClose(JNIEnv* env, jclass, jlong handle)
{
    guarded(env, [&] {
        if (Player* player = from_handle(handle)) player->close();
    });
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeSeek(
    JNIEnv* env, jclass, jlong handle, jdouble seconds)
{
    jstring result = nullptr;
    guarded(env, [&] {
        Player* player = from_handle(handle);
        if (player == nullptr) {
            throw_illegal_state(env, "player handle is closed");
            return;
        }
        const Status status = player->seek(seconds);
        result = to_jstring(env, status.ok() ? std::string_view{} : status.message());
    });
    return result;
}

// ---------------------------------------------------------------------------
// State

extern "C" JNIEXPORT jboolean JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeIsOpen(JNIEnv*, jclass, jlong handle)
{
    const Player* player = from_handle(handle);
    return (player != nullptr && player->is_open()) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeIsPlaying(JNIEnv*, jclass, jlong handle)
{
    const Player* player = from_handle(handle);
    return (player != nullptr && player->is_playing()) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jdouble JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativePosition(JNIEnv*, jclass, jlong handle)
{
    const Player* player = from_handle(handle);
    return player != nullptr ? player->position_seconds() : 0.0;
}

extern "C" JNIEXPORT jdouble JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeDuration(JNIEnv*, jclass, jlong handle)
{
    const Player* player = from_handle(handle);
    return player != nullptr ? player->duration_seconds() : 0.0;
}

extern "C" JNIEXPORT jfloat JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeVolume(JNIEnv*, jclass, jlong handle)
{
    const Player* player = from_handle(handle);
    return player != nullptr ? player->volume() : 0.0F;
}

extern "C" JNIEXPORT void JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeSetVolume(JNIEnv*, jclass, jlong handle,
                                                         jfloat volume)
{
    if (Player* player = from_handle(handle)) player->set_volume(volume);
}

/// Must be called regularly (the UI's frame timer is the natural place): the
/// core uses it to notice the end of a track and release the device, and to
/// re-arm a lost output stream.  Nothing else in the bridge does that work.
extern "C" JNIEXPORT void JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativePoll(JNIEnv*, jclass, jlong handle)
{
    if (Player* player = from_handle(handle)) player->poll();
}

/// Path of the open file, empty when nothing is open.
extern "C" JNIEXPORT jstring JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativePath(JNIEnv* env, jclass, jlong handle)
{
    jstring result = nullptr;
    guarded(env, [&] {
        const Player* player = from_handle(handle);
        result = to_jstring(env, player != nullptr ? player->path() : std::string{});
    });
    return result;
}

/// Which formats this build can decode, for the "add a folder" filter and for
/// telling the user why a file was skipped.  Sorted, lower case, no dot.
extern "C" JNIEXPORT jobjectArray JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeSupportedExtensions(JNIEnv* env, jclass)
{
    jobjectArray result = nullptr;
    guarded(env, [&] {
        const std::vector<std::string_view> extensions = mp3::supported_extensions();
        jclass string_class = env->FindClass("java/lang/String");
        if (string_class == nullptr) return;
        result = env->NewObjectArray(static_cast<jsize>(extensions.size()),
                                     string_class, nullptr);
        for (jsize i = 0; i < static_cast<jsize>(extensions.size()); ++i) {
            jstring item = to_jstring(env, extensions[static_cast<std::size_t>(i)]);
            env->SetObjectArrayElement(result, i, item);
            env->DeleteLocalRef(item);
        }
    });
    return result;
}

// ---------------------------------------------------------------------------
// Library
//
// The library is the one part of the core that is not a single object: a scan
// is a long-running job with progress and cancellation, browsing is a stream of
// point questions, and the folder list is written by the settings screen.  The
// handle below owns one of each, because they have different threading rules:
//
//   * `scanner` belongs to the scan thread, one at a time.  A new scan joins the
//     previous one first; two scans writing the same tables is a self-inflicted
//     lock timeout.
//   * `folders` and `store` belong to whichever thread Kotlin serialises its
//     calls on (the bridge makes no promise beyond "one at a time").
//
// Why three connections to the same file: the same reason as the desktop
// (apps/windows/library_controller.cpp) -- a scan holds the write lock for
// seconds, and browsing must not block behind it.  WAL gives readers that.
//
// Progress crosses the thread boundary as a snapshot, not as a callback: the
// scanner invokes its callback on the scan thread, and calling back into the JVM
// from a thread that has no JNIEnv means AttachCurrentThread on every file.  The
// UI polls nativeLibraryScanProgress() instead, which is a mutex copy and costs
// nothing.
//
// Arrays are flat and fixed-stride rather than objects.  A Java object per track
// would mean a FindClass + NewObject + 16 Set*Field calls per row, and the class
// would have to be looked up by name at runtime with no compile-time check --
// the same class of bug as the missing header generator.  A flat String[] of
// stride kTrackStride costs one NewString per field and cannot drift.

namespace {

using mp3::LibraryFolder;
using mp3::LibraryFolderEntry;
using mp3::LibraryFolderStore;
using mp3::LibraryScanner;
using mp3::ScanPhase;
using mp3::ScanProgress;
using mp3::ScanResult;
using mp3::TrackInfo;
using mp3::AddItemsResult;
using mp3::PlaylistStore;
using mp3::PlayQueueStore;
using mp3::QueueEntry;
using mp3::QueueOrigin;
using mp3::PlayQueue;
using mp3::parse_origin;
using mp3::SettingsStore;
using mp3::PlayStatsStore;
using mp3::RecordResult;
using mp3::origin_name;

/// Fields per row in the array returned by nativeLibraryTracks().
///
/// Kept as a plain constant with a comment rather than an enum because both
/// sides index it numerically: NativeBridge.kt documents the same order, and the
/// one thing that must never happen is the two lists disagreeing.
///
/// `fingerprint` and `work_key` are appended at the end rather than slotted in
/// where they sit in mp3::TrackInfo.  Appending keeps every existing index
/// valid, which matters because the order is a contract maintained by hand on
/// two sides of a boundary the compiler cannot check.
constexpr jsize kTrackStride = 18;

/// Fields per row in the array returned by nativeLibraryFolders(): path, then
/// "1"/"0" for checked.
constexpr jsize kFolderStride = 2;

/// Fields per row in the array returned by nativeLibraryFolderEntries():
/// name, full path, track count, total duration in milliseconds.
///
/// The counts cover the whole subtree, which is the number the row shows;
/// keeping them out of the track query means one row costs one int rather
/// than a second round trip per folder.
constexpr jsize kFolderEntryStride = 4;

struct LibraryHandle {
    std::string db_path;

    LibraryScanner scanner;        ///< scan thread only
    LibraryFolderStore folders;    ///< caller thread
    LibraryStore store;            ///< caller thread
    PlaylistStore playlists;       ///< caller thread
    PlayQueueStore queue;          ///< caller thread
    SettingsStore settings;        ///< caller thread; must open before stats
    PlayStatsStore stats;          ///< caller thread

    std::thread worker;
    std::atomic<bool> cancel{false};
    std::atomic<bool> running{false};

    /// Guards everything below.  The worker writes, the caller reads.
    std::mutex mutex;
    ScanProgress progress;
    ScanResult result;
    bool has_result = false;
    std::string error;  ///< empty when the last scan ran to completion

    LibraryHandle() = default;
    LibraryHandle(const LibraryHandle&) = delete;
    LibraryHandle& operator=(const LibraryHandle&) = delete;

    ~LibraryHandle()
    {
        if (worker.joinable()) worker.join();
    }
};

LibraryHandle* from_library_handle(jlong handle)
{
    return reinterpret_cast<LibraryHandle*>(static_cast<std::intptr_t>(handle));
}

void set_string(JNIEnv* env, jobjectArray array, jsize index, std::string_view text)
{
    jstring item = to_jstring(env, text);
    env->SetObjectArrayElement(array, index, item);
    env->DeleteLocalRef(item);
}

jobjectArray new_string_array(JNIEnv* env, jsize length)
{
    jclass string_class = env->FindClass("java/lang/String");
    if (string_class == nullptr) return nullptr;
    return env->NewObjectArray(length, string_class, nullptr);
}

jlongArray new_long_array(JNIEnv* env, const jlong* values, jsize length)
{
    jlongArray array = env->NewLongArray(length);
    if (array != nullptr) env->SetLongArrayRegion(array, 0, length, values);
    return array;
}

/// True when the last path component starts with a dot.
bool is_dot_name(const std::string& path)
{
    const std::size_t slash = path.rfind('/');
    const std::size_t start = slash == std::string::npos ? 0 : slash + 1;
    return start < path.size() && path[start] == '.';
}

/// Subdirectories of `path`, full paths, sorted.
///
/// This exists for the in-app folder browser: SAF would hand back a tree URI
/// (content://...) that the scanner cannot stat, so the browser walks real paths
/// and records the one the user picks.  Read failures return an empty list
/// rather than an error -- an unreadable directory is a fact the browser should
/// show as "empty", not as a crash.
///
/// Dot-directories sort last, not first.  ASCII order puts them first, and a
/// phone's storage root has a screenful of them (`.BBKAppStore`, `.DataStorage`,
/// ...) -- which means the one directory the user came to find is below the fold
/// on a list that does not scroll until you drag it.  They are not hidden: an
/// album folder named `.nomedia`-style is unusual but legal, and hiding a folder
/// the user can see in a file manager is how a picker gets described as broken.
std::vector<std::string> list_subdirectories(std::string path)
{
    while (path.size() > 1 && path.back() == '/') path.pop_back();

    std::vector<std::string> out;
    DIR* directory = ::opendir(path.c_str());
    if (directory == nullptr) return out;

    while (const dirent* entry = ::readdir(directory)) {
        const std::string name = entry->d_name;
        if (name == "." || name == "..") continue;
        const std::string child = path + "/" + name;
        struct stat info {};
        if (::stat(child.c_str(), &info) != 0) continue;
        if (!S_ISDIR(info.st_mode)) continue;
        out.push_back(child);
    }
    ::closedir(directory);

    std::sort(out.begin(), out.end(), [](const std::string& left, const std::string& right) {
        if (is_dot_name(left) != is_dot_name(right)) return is_dot_name(right);
        return left < right;
    });
    return out;
}

}  // namespace

extern "C" JNIEXPORT jlong JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeLibraryOpen(JNIEnv* env, jclass, jstring db_path)
{
    jlong handle = 0;
    guarded(env, [&] {
        const std::string path = to_utf8(env, db_path);
        if (path.empty()) {
            throw_illegal_argument(env, "library database path is empty");
            return;
        }

        auto library = std::make_unique<LibraryHandle>();
        library->db_path = path;

        Status status = library->scanner.open(path);
        if (!status) {
            throw_illegal_state(env, "cannot open library: " + status.message());
            return;
        }
        status = library->folders.open(path);
        if (!status) {
            throw_illegal_state(env, "cannot open library: " + status.message());
            return;
        }
        status = library->store.open(path);
        if (!status) {
            throw_illegal_state(env, "cannot open library: " + status.message());
            return;
        }
        status = library->playlists.open(path);
        if (!status) {
            throw_illegal_state(env, "cannot open playlists: " + status.message());
            return;
        }
        status = library->queue.open(path);
        if (!status) {
            throw_illegal_state(env, "cannot open queue: " + status.message());
            return;
        }
        // Settings before stats, and not the other way round: PlayStatsStore
        // refuses every write when the device id is missing, and the device id
        // is minted by SettingsStore::open().  The desktop opens them in this
        // order for the same reason.
        status = library->settings.open(path);
        if (!status) {
            throw_illegal_state(env, "cannot open settings: " + status.message());
            return;
        }
        status = library->stats.open(path);
        if (!status) {
            throw_illegal_state(env, "cannot open play stats: " + status.message());
            return;
        }

        handle = static_cast<jlong>(reinterpret_cast<std::intptr_t>(library.release()));
    });
    return handle;
}

extern "C" JNIEXPORT void JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeLibraryClose(JNIEnv* env, jclass, jlong handle)
{
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) return;
        // Cancel first: close() is also how a screen that is going away stops a
        // scan, and waiting for 100k files to finish first would look like a
        // hang.  The join is still required -- the worker holds `library`.
        library->cancel.store(true);
        if (library->worker.joinable()) library->worker.join();
        delete library;
    });
}

/// Add or uncheck a folder.  Empty string on success, the error otherwise.
extern "C" JNIEXPORT jstring JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeLibrarySetFolder(
    JNIEnv* env, jclass, jlong handle, jstring path, jboolean checked)
{
    jstring result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        const std::string native_path = to_utf8(env, path);
        const Status status = library->folders.set_checked(native_path, checked != JNI_FALSE);
        result = to_jstring(env, status.ok() ? std::string_view{} : status.message());
    });
    return result;
}

/// Flat array, stride 2: path, "1"/"0" for checked.
extern "C" JNIEXPORT jobjectArray JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeLibraryFolders(JNIEnv* env, jclass, jlong handle)
{
    jobjectArray result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        std::vector<LibraryFolder> nodes;
        const Status status = library->folders.load(nodes);
        if (!status) {
            throw_illegal_state(env, status.message());
            return;
        }

        const jsize rows = static_cast<jsize>(nodes.size());
        result = new_string_array(env, rows * kFolderStride);
        if (result == nullptr) return;
        for (jsize i = 0; i < rows; ++i) {
            const LibraryFolder& node = nodes[static_cast<std::size_t>(i)];
            set_string(env, result, i * kFolderStride, node.path);
            set_string(env, result, i * kFolderStride + 1, node.checked ? "1" : "0");
        }
    });
    return result;
}

/// Fields per row in the array returned by nativeLibraryFolderEntries(): the
/// folder's own name, its full path, the track count and the total duration of
/// everything below it.
///
/// These rows come out of the library, not out of the filesystem: a folder
/// that the scanner never walked has nothing to show here.  That is the point.
/// The hierarchy is a second way to read the same scanned tracks, so a row can
/// never offer a track the library does not have.
///
/// Both list calls return the same stride so Kotlin has one reader.
///
/// Counts are over the whole subtree, which is what the row displays; see
/// LibraryStore::load_subfolders() for the query.
extern "C" JNIEXPORT jobjectArray JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeLibraryFolderRoots(JNIEnv* env, jclass,
                                                                 jlong handle)
{
    jobjectArray result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        std::vector<LibraryFolderEntry> entries;
        const Status status = library->store.load_folder_roots(entries);
        if (!status) {
            throw_illegal_state(env, status.message());
            return;
        }
        const jsize rows = static_cast<jsize>(entries.size());
        result = new_string_array(env, rows * kFolderEntryStride);
        if (result == nullptr) return;
        for (jsize i = 0; i < rows; ++i) {
            const LibraryFolderEntry& entry = entries[static_cast<std::size_t>(i)];
            const jsize base = i * kFolderEntryStride;
            set_string(env, result, base, entry.name);
            set_string(env, result, base + 1, entry.path);
            set_string(env, result, base + 2, std::to_string(entry.track_count));
            set_string(env, result, base + 3, std::to_string(entry.duration_ms));
        }
    });
    return result;
}

/// Subfolders of [folder], same stride and same meanings as the roots call.
///
/// Only one level: each row is a direct child, and the counts are its subtree.
extern "C" JNIEXPORT jobjectArray JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeLibraryFolderEntries(JNIEnv* env, jclass,
                                                                   jlong handle, jstring folder)
{
    jobjectArray result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        std::vector<LibraryFolderEntry> entries;
        const Status status = library->store.load_subfolders(to_utf8(env, folder), entries);
        if (!status) {
            throw_illegal_state(env, status.message());
            return;
        }
        const jsize rows = static_cast<jsize>(entries.size());
        result = new_string_array(env, rows * kFolderEntryStride);
        if (result == nullptr) return;
        for (jsize i = 0; i < rows; ++i) {
            const LibraryFolderEntry& entry = entries[static_cast<std::size_t>(i)];
            const jsize base = i * kFolderEntryStride;
            set_string(env, result, base, entry.name);
            set_string(env, result, base + 1, entry.path);
            set_string(env, result, base + 2, std::to_string(entry.track_count));
            set_string(env, result, base + 3, std::to_string(entry.duration_ms));
        }
    });
    return result;
}

/// Two longs: the track count and the total duration below [folder].
///
/// The header of a folder screen shows the same number its row in the parent
/// screen showed, and this is how it gets it without loading the tracks.
extern "C" JNIEXPORT jlongArray JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeLibraryFolderSummary(JNIEnv* env, jclass,
                                                                   jlong handle, jstring folder)
{
    jlongArray result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        int tracks = 0;
        std::int64_t duration_ms = 0;
        const Status status =
            library->store.folder_summary(to_utf8(env, folder), tracks, duration_ms);
        if (!status) {
            throw_illegal_state(env, status.message());
            return;
        }
        const jlong values[2] = {static_cast<jlong>(tracks), static_cast<jlong>(duration_ms)};
        result = new_long_array(env, values, 2);
    });
    return result;
}

/// Subdirectories of `path` for the folder browser.  No handle: this is a
/// filesystem question, not a library question.
extern "C" JNIEXPORT jobjectArray JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeListDirectories(JNIEnv* env, jclass, jstring path)
{
    jobjectArray result = nullptr;
    guarded(env, [&] {
        const std::vector<std::string> children = list_subdirectories(to_utf8(env, path));
        const jsize rows = static_cast<jsize>(children.size());
        result = new_string_array(env, rows);
        if (result == nullptr) return;
        for (jsize i = 0; i < rows; ++i) {
            set_string(env, result, i, children[static_cast<std::size_t>(i)]);
        }
    });
    return result;
}

/// Starts a scan on its own thread.  Empty string when it started; the outcome
/// is read later through nativeLibraryScanResult().
extern "C" JNIEXPORT jstring JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeLibraryScan(JNIEnv* env, jclass, jlong handle)
{
    jstring result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        if (library->running.load()) {
            result = to_jstring(env, std::string_view{"scan already running"});
            return;
        }

        // Join before touching any of the shared fields: the previous worker may
        // still be in its last file, and starting a second one would give two
        // threads one sqlite connection.
        if (library->worker.joinable()) library->worker.join();

        library->cancel.store(false);
        {
            std::lock_guard<std::mutex> lock(library->mutex);
            library->progress = ScanProgress{};
            library->result = ScanResult{};
            library->has_result = false;
            library->error.clear();
        }
        library->running.store(true);

        library->worker = std::thread([library] {
            ScanResult outcome;
            const Status status = library->scanner.scan(
                &library->cancel,
                [library](const ScanProgress& snapshot) {
                    std::lock_guard<std::mutex> lock(library->mutex);
                    library->progress = snapshot;
                },
                outcome);

            std::lock_guard<std::mutex> lock(library->mutex);
            library->progress.phase = ScanPhase::Finished;
            library->result = outcome;
            library->has_result = true;
            if (!status.ok()) library->error = status.message();
            library->running.store(false);
        });

        result = to_jstring(env, std::string_view{});
    });
    return result;
}

extern "C" JNIEXPORT void JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeLibraryCancelScan(JNIEnv* env, jclass, jlong handle)
{
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) return;
        library->cancel.store(true);
    });
}

/// Snapshot, 8 longs:
///   0 phase (ScanPhase), 1 running (0/1), 2 files_seen, 3 files_done,
///   4 new_files, 5 renamed_files, 6 updated_files, 7 missing_files.
extern "C" JNIEXPORT jlongArray JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeLibraryScanProgress(JNIEnv* env, jclass,
                                                                   jlong handle)
{
    jlongArray result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        jlong values[8] = {};
        {
            std::lock_guard<std::mutex> lock(library->mutex);
            values[0] = static_cast<jlong>(library->progress.phase);
            values[1] = library->running.load() ? 1 : 0;
            values[2] = static_cast<jlong>(library->progress.files_seen);
            values[3] = static_cast<jlong>(library->progress.files_done);
            values[4] = static_cast<jlong>(library->progress.new_files);
            values[5] = static_cast<jlong>(library->progress.renamed_files);
            values[6] = static_cast<jlong>(library->progress.updated_files);
            values[7] = static_cast<jlong>(library->progress.missing_files);
        }
        result = new_long_array(env, values, 8);
    });
    return result;
}

/// Outcome of the last scan, 8 longs:
///   0 files_seen, 1 new_files, 2 renamed_files, 3 updated_files,
///   4 missing_files, 5 failed_files, 6 cancelled (0/1), 7 finished (0/1).
extern "C" JNIEXPORT jlongArray JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeLibraryScanResult(JNIEnv* env, jclass, jlong handle)
{
    jlongArray result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        jlong values[8] = {};
        {
            std::lock_guard<std::mutex> lock(library->mutex);
            values[0] = static_cast<jlong>(library->result.files_seen);
            values[1] = static_cast<jlong>(library->result.new_files);
            values[2] = static_cast<jlong>(library->result.renamed_files);
            values[3] = static_cast<jlong>(library->result.updated_files);
            values[4] = static_cast<jlong>(library->result.missing_files);
            values[5] = static_cast<jlong>(library->result.failed_files);
            values[6] = library->result.cancelled ? 1 : 0;
            values[7] = library->has_result ? 1 : 0;
        }
        result = new_long_array(env, values, 8);
    });
    return result;
}

/// Message from the last scan, empty when it completed without an error.
/// Separate from the result array because the reason a scan refused to start
/// ("no music folders are checked") is a string, not a number.
extern "C" JNIEXPORT jstring JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeLibraryScanError(JNIEnv* env, jclass, jlong handle)
{
    jstring result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        std::string message;
        {
            std::lock_guard<std::mutex> lock(library->mutex);
            message = library->error;
        }
        result = to_jstring(env, message);
    });
    return result;
}

/// One page of tracks, flat array of stride 18:
///   id, title, artist, album, duration_ms, track_no, disc_no, year, genre,
///   codec, bitrate, sample_rate, channels, rating, has_local_file (0/1), path,
///   fingerprint, work_key.
///
/// The last two exist so the player can write a play record for the row it is
/// playing: `mp3::PlayRecord` is keyed by fingerprint (and by work_key when the
/// library could work out which performances are the same piece), and asking for
/// them again at record time would be a second query on the playback thread for
/// something the list already had.
///
/// The arguments mirror mp3::TrackQuery one for one.  It is a long parameter
/// list, and it stays that way on purpose: every field has a different type and
/// a different meaning, so packing them into an int[] would trade a readable
/// signature for an index that has to be kept in sync by hand -- exactly the
/// drift the flat-array decision above was meant to avoid.
///
/// An empty [search] lists everything; a non-empty one narrows the page to
/// tracks whose title, artist or album contains it.  The matching happens in
/// SQL against the `tracks_search` table, not here, because it has to apply to
/// the whole library rather than to the page the UI happens to hold.
///
/// [filter] is mp3::TrackFilter: 0 all, 1 artist, 2 album, 3 genre, 4 year,
/// 5 folder, 6 search, 7 album+artist.  Only the fields that filter reads need
/// to be filled in; the rest are ignored.
extern "C" JNIEXPORT jobjectArray JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeLibraryTracks(
    JNIEnv* env, jclass, jlong handle, jint filter, jlong artist_id, jlong album_id, jstring genre,
    jint year, jstring folder, jstring search, jint sort, jboolean ascending, jint offset,
    jint limit)
{
    jobjectArray result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }

        TrackQuery query;
        query.filter = static_cast<TrackFilter>(filter);
        query.artist_id = static_cast<std::int64_t>(artist_id);
        query.album_id = static_cast<std::int64_t>(album_id);
        query.genre = to_utf8(env, genre);
        query.year = year;
        query.folder = to_utf8(env, folder);
        query.search = to_utf8(env, search);
        query.sort = static_cast<TrackSort>(sort);
        query.ascending = ascending != JNI_FALSE;
        query.offset = offset;
        query.limit = limit;
        query.only_present = true;

        std::vector<TrackInfo> rows;
        int total = 0;
        const Status status = library->store.query_tracks(query, rows, total);
        if (!status) {
            throw_illegal_state(env, status.message());
            return;
        }

        const jsize count = static_cast<jsize>(rows.size());
        result = new_string_array(env, count * kTrackStride);
        if (result == nullptr) return;
        for (jsize i = 0; i < count; ++i) {
            const TrackInfo& track = rows[static_cast<std::size_t>(i)];
            const jsize base = i * kTrackStride;
            set_string(env, result, base, std::to_string(track.id));
            set_string(env, result, base + 1, track.title);
            set_string(env, result, base + 2, track.artist);
            set_string(env, result, base + 3, track.album);
            set_string(env, result, base + 4, std::to_string(track.duration_ms));
            set_string(env, result, base + 5, std::to_string(track.track_no));
            set_string(env, result, base + 6, std::to_string(track.disc_no));
            set_string(env, result, base + 7, std::to_string(track.year));
            set_string(env, result, base + 8, track.genre);
            set_string(env, result, base + 9, track.codec);
            set_string(env, result, base + 10, std::to_string(track.bitrate));
            set_string(env, result, base + 11, std::to_string(track.sample_rate));
            set_string(env, result, base + 12, std::to_string(track.channels));
            set_string(env, result, base + 13, std::to_string(track.rating));
            set_string(env, result, base + 14, track.has_local_file ? "1" : "0");
            set_string(env, result, base + 15, track.path);
            set_string(env, result, base + 16, track.fingerprint);
            set_string(env, result, base + 17, track.work_key);
        }
    });
    return result;
}

/// How many tracks the library holds, honouring the same [search] as the page
/// call so the header can say "200 / 1647" and, while searching, "12 / 34".
///
/// Implemented as a one-row query rather than `LibraryStore::track_count()`:
/// the latter counts the whole table, and the number the UI needs is the size
/// of the current filter, not of the library.
extern "C" JNIEXPORT jint JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeLibraryTrackCount(JNIEnv* env, jclass, jlong handle,
                                                                jint filter, jlong artist_id,
                                                                jlong album_id, jstring genre, jint year,
                                                                jstring folder, jstring search)
{
    jint result = 0;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }

        TrackQuery query;
        query.filter = static_cast<TrackFilter>(filter);
        query.artist_id = static_cast<std::int64_t>(artist_id);
        query.album_id = static_cast<std::int64_t>(album_id);
        query.genre = to_utf8(env, genre);
        query.year = year;
        query.folder = to_utf8(env, folder);
        query.search = to_utf8(env, search);
        query.sort = TrackSort::Title;
        query.ascending = true;
        query.offset = 0;
        // One row is enough: `total` is counted separately from the page.
        query.limit = 1;
        query.only_present = true;

        std::vector<TrackInfo> rows;
        int total = 0;
        const Status status = library->store.query_tracks(query, rows, total);
        if (!status) {
            throw_illegal_state(env, status.message());
            return;
        }
        result = static_cast<jint>(total);
    });
    return result;
}

/// Sets the rating of one track, 0..5, where 0 means "not rated".
///
/// Ratings live in `track_ratings` keyed by fingerprint, not by track id, so a
/// file that is moved and re-scanned keeps the heart count the user gave it.
/// The store clamps nothing, hence the range check here: a UI bug that sends 9
/// should be a loud error rather than five hearts and a confused grid.
extern "C" JNIEXPORT jstring JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeLibrarySetRating(JNIEnv* env, jclass, jlong handle,
                                                                jlong track_id, jint rating)
{
    jstring result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        if (rating < 0 || rating > 5) {
            throw_illegal_argument(env, "rating must be between 0 and 5");
            return;
        }
        const Status status =
            library->store.set_track_rating(static_cast<std::int64_t>(track_id), rating);
        result = to_jstring(env, status.ok() ? std::string_view{} : status.message());
    });
    return result;
}

// --- Groups ----------------------------------------------------------------

/// Fields per row in the array returned by nativeLibraryGroups().
constexpr jsize kGroupStride = 5;

/// One row of the library's artist / album / artist-album / genre / year lists.
///
/// [kind] is mp3::GroupKind: 0 artist, 1 album, 2 artist+album, 3 genre,
/// 4 year.  Stride 5: id, name, detail, track_count, detail_id.
///
/// `detail` and `detail_id` are only meaningful for kind 2, where the same album
/// title can appear several times (once per performing artist).  Everything else
/// leaves them empty and 0.  They are sent anyway rather than left out of the
/// stride, because a row whose width depends on the kind is a row the caller has
/// to special-case before it can even read the id.
extern "C" JNIEXPORT jobjectArray JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeLibraryGroups(JNIEnv* env, jclass, jlong handle,
                                                             jint kind)
{
    jobjectArray result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }

        std::vector<LibraryGroup> rows;
        const Status status = library->store.load_groups(static_cast<GroupKind>(kind), rows);
        if (!status) {
            throw_illegal_state(env, status.message());
            return;
        }

        const jsize count = static_cast<jsize>(rows.size());
        result = new_string_array(env, count * kGroupStride);
        if (result == nullptr) return;
        for (jsize i = 0; i < count; ++i) {
            const LibraryGroup& group = rows[static_cast<std::size_t>(i)];
            const jsize base = i * kGroupStride;
            set_string(env, result, base, std::to_string(group.id));
            set_string(env, result, base + 1, group.name);
            set_string(env, result, base + 2, group.detail);
            set_string(env, result, base + 3, std::to_string(group.track_count));
            set_string(env, result, base + 4, std::to_string(group.detail_id));
        }
    });
    return result;
}

// --- Playlists -------------------------------------------------------------

/// Fields per row in the array returned by nativePlaylists().
constexpr jsize kPlaylistStride = 5;

/// Fields per row in the array returned by nativePlaylistItems().
constexpr jsize kPlaylistItemStride = 8;

/// All playlists, stride 5: uid, name, item_count, created_at, updated_at.
extern "C" JNIEXPORT jobjectArray JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativePlaylists(JNIEnv* env, jclass, jlong handle)
{
    jobjectArray result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }

        std::vector<PlaylistInfo> rows;
        const Status status = library->playlists.list_playlists(rows);
        if (!status) {
            throw_illegal_state(env, status.message());
            return;
        }

        const jsize count = static_cast<jsize>(rows.size());
        result = new_string_array(env, count * kPlaylistStride);
        if (result == nullptr) return;
        for (jsize i = 0; i < count; ++i) {
            const PlaylistInfo& info = rows[static_cast<std::size_t>(i)];
            const jsize base = i * kPlaylistStride;
            set_string(env, result, base, info.uid);
            set_string(env, result, base + 1, info.name);
            set_string(env, result, base + 2, std::to_string(info.item_count));
            set_string(env, result, base + 3, std::to_string(info.created_at));
            set_string(env, result, base + 4, std::to_string(info.updated_at));
        }
    });
    return result;
}

/// The tracks of one playlist, in list order, stride 8:
///   item_uid, track_id, path, title, artist, album, duration_ms, order_key.
///
/// `track_id` is 0 when the library no longer has the file; the row still comes
/// back, with an empty title, so the interface can show the file name and grey
/// it out instead of the entry disappearing.
extern "C" JNIEXPORT jobjectArray JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativePlaylistItems(JNIEnv* env, jclass, jlong handle,
                                                             jstring playlist_uid)
{
    jobjectArray result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }

        std::vector<PlaylistItem> rows;
        const Status status = library->playlists.list_items(to_utf8(env, playlist_uid), rows);
        if (!status) {
            throw_illegal_state(env, status.message());
            return;
        }

        const jsize count = static_cast<jsize>(rows.size());
        result = new_string_array(env, count * kPlaylistItemStride);
        if (result == nullptr) return;
        for (jsize i = 0; i < count; ++i) {
            const PlaylistItem& item = rows[static_cast<std::size_t>(i)];
            const jsize base = i * kPlaylistItemStride;
            set_string(env, result, base, item.uid);
            set_string(env, result, base + 1, std::to_string(item.track_id));
            set_string(env, result, base + 2, item.path);
            set_string(env, result, base + 3, item.title);
            set_string(env, result, base + 4, item.artist);
            set_string(env, result, base + 5, item.album);
            set_string(env, result, base + 6, std::to_string(item.duration_ms));
            set_string(env, result, base + 7, std::to_string(item.order_key));
        }
    });
    return result;
}

/// Creates a playlist.  Empty string on success, otherwise the error.
extern "C" JNIEXPORT jstring JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativePlaylistCreate(JNIEnv* env, jclass, jlong handle,
                                                              jstring name)
{
    jstring result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        std::string uid;
        const Status status = library->playlists.create_playlist(to_utf8(env, name), &uid);
        result = to_jstring(env, status.ok() ? std::string_view{} : status.message());
    });
    return result;
}

/// Renames a playlist.  Empty string on success, otherwise the error.
extern "C" JNIEXPORT jstring JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativePlaylistRename(JNIEnv* env, jclass, jlong handle,
                                                              jstring playlist_uid, jstring name)
{
    jstring result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        const Status status =
            library->playlists.rename_playlist(to_utf8(env, playlist_uid), to_utf8(env, name));
        result = to_jstring(env, status.ok() ? std::string_view{} : status.message());
    });
    return result;
}

/// Deletes a playlist and its items.  Empty string on success, otherwise the error.
extern "C" JNIEXPORT jstring JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativePlaylistDelete(JNIEnv* env, jclass, jlong handle,
                                                              jstring playlist_uid)
{
    jstring result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        const Status status = library->playlists.delete_playlist(to_utf8(env, playlist_uid));
        result = to_jstring(env, status.ok() ? std::string_view{} : status.message());
    });
    return result;
}

/// Appends file paths to a playlist.  Returns the number of items added.
///
/// Paths are enough: PlaylistStore::add_items() registers each one with the
/// library itself, so the caller does not have to look up a track id first.
/// Duplicates are counted and dropped by the store, which is why the return
/// value can be smaller than the number of paths passed in.
extern "C" JNIEXPORT jint JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativePlaylistAddPaths(JNIEnv* env, jclass, jlong handle,
                                                                jstring playlist_uid,
                                                                jobjectArray paths)
{
    jint result = -1;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }

        const jsize count = paths == nullptr ? 0 : env->GetArrayLength(paths);
        std::vector<PlaylistItem> items;
        items.reserve(static_cast<std::size_t>(count));
        for (jsize i = 0; i < count; ++i) {
            auto text = static_cast<jstring>(env->GetObjectArrayElement(paths, i));
            PlaylistItem item;
            item.path = to_utf8(env, text);
            env->DeleteLocalRef(text);
            if (!item.path.empty()) items.push_back(std::move(item));
        }

        AddItemsResult added;
        const Status status =
            library->playlists.add_items(to_utf8(env, playlist_uid), items, added);
        if (!status) {
            throw_illegal_state(env, status.message());
            return;
        }
        result = static_cast<jint>(added.added);
    });
    return result;
}

/// Removes one item from a playlist.  Empty string on success.
extern "C" JNIEXPORT jstring JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativePlaylistRemoveItem(JNIEnv* env, jclass, jlong handle,
                                                                  jstring item_uid)
{
    jstring result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        const Status status = library->playlists.remove_item(to_utf8(env, item_uid));
        result = to_jstring(env, status.ok() ? std::string_view{} : status.message());
    });
    return result;
}

// --- Play queue ------------------------------------------------------------

/// Fields per row in the array returned by nativeQueueEntries().
constexpr jsize kQueueStride = 10;

/// The saved queue, stride 10:
///   uid, path, origin, track_id, title, artist, album, duration_ms,
///   fingerprint, work_key.
///
/// `track_id` 0 means the library does not have this file any more: the row is
/// still there, unplayable, with no tags.  `fingerprint` and `work_key` come
/// from the library for the same reason -- the player needs them to write a play
/// record and should not open a second connection to ask what it just played.
extern "C" JNIEXPORT jobjectArray JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeQueueEntries(JNIEnv* env, jclass, jlong handle)
{
    jobjectArray result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }

        std::vector<QueueEntry> rows;
        const Status status = library->queue.load(rows, nullptr);
        if (!status) {
            throw_illegal_state(env, status.message());
            return;
        }

        const jsize count = static_cast<jsize>(rows.size());
        result = new_string_array(env, count * kQueueStride);
        if (result == nullptr) return;
        for (jsize i = 0; i < count; ++i) {
            const QueueEntry& entry = rows[static_cast<std::size_t>(i)];
            const jsize base = i * kQueueStride;
            set_string(env, result, base, entry.uid);
            set_string(env, result, base + 1, entry.path);
            set_string(env, result, base + 2, origin_name(entry.origin));
            set_string(env, result, base + 3, std::to_string(entry.track_id));
            set_string(env, result, base + 4, entry.title);
            set_string(env, result, base + 5, entry.artist);
            set_string(env, result, base + 6, entry.album);
            set_string(env, result, base + 7, std::to_string(entry.duration_ms));
            set_string(env, result, base + 8, entry.fingerprint);
            set_string(env, result, base + 9, entry.work_key);
        }
    });
    return result;
}

// --- Play stats ------------------------------------------------------------

/// Fields per row in the array returned by nativeStatsHistory().
constexpr jsize kHistoryStride = 11;

/// Fields per entry in the array passed to nativeQueueSave(): path, track_id,
/// origin.
constexpr jsize kQueueSaveStride = 3;

/// Replaces the saved queue.
///
/// The caller already knows every field: `track_id` and the path come from the
/// media items it is playing, so nothing here reads a tag or touches a file.
/// That is the whole point of the flat array -- a queue of a thousand entries
/// saves without a single `open()`.
///
/// Entries with an empty path are skipped rather than written: a `content://`
/// URI the user picked through SAF has no filesystem path, and a queue row
/// pointing at "" would load back as a permanently unplayable "unknown file".
///
/// `current_index` is an index into the *caller's* array, not into what survives
/// the skip above; -1 means nothing is playing.  The uid is minted here rather
/// than by the caller because it only has to be unique within one queue and the
/// store rewrites the whole table on every save -- an identity the Kotlin side
/// made up would be a second rule for the same thing.
///
/// Empty string on success, the error otherwise.
extern "C" JNIEXPORT jstring JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeQueueSave(JNIEnv* env, jclass, jlong handle,
                                                         jobjectArray rows, jint current_index)
{
    jstring result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }

        const jsize count = rows == nullptr ? 0 : env->GetArrayLength(rows) / kQueueSaveStride;
        std::vector<QueueEntry> entries;
        entries.reserve(static_cast<std::size_t>(count));
        // The cursor is given as an index into the caller's array, but rows with
        // no path are dropped below, so it has to be translated while walking
        // rather than applied afterwards -- otherwise one SAF entry before the
        // current one would move the cursor onto the wrong song.
        jint mapped_current = -1;
        for (jsize i = 0; i < count; ++i) {
            const jsize base = i * kQueueSaveStride;
            auto field = [&](jsize offset) {
                auto text = static_cast<jstring>(env->GetObjectArrayElement(rows, base + offset));
                std::string value = to_utf8(env, text);
                env->DeleteLocalRef(text);
                return value;
            };
            QueueEntry entry;
            entry.path = field(0);
            const std::string track_id = field(1);
            const std::string origin = field(2);
            if (entry.path.empty()) continue;
            if (!track_id.empty()) {
                try {
                    entry.track_id = std::stoll(track_id);
                } catch (...) {
                    entry.track_id = 0;
                }
            }
            QueueOrigin parsed = QueueOrigin::User;
            (void)parse_origin(origin, parsed);
            entry.origin = parsed;
            if (i == current_index) mapped_current = static_cast<jint>(entries.size());
            entries.push_back(std::move(entry));
        }

        // Mint the uids and resolve the cursor.  PlayQueue already owns both
        // rules (a blank uid gets a fresh one; the cursor is a position in the
        // list), so they are borrowed instead of restated here.
        PlayQueue queue;
        queue.set_entries(std::move(entries));
        std::string current_uid;
        if (mapped_current >= 0 && static_cast<std::size_t>(mapped_current) < queue.size()) {
            current_uid = queue.entry_at(static_cast<std::size_t>(mapped_current)).uid;
        }

        const Status status = library->queue.save(queue.entries(), current_uid);
        result = to_jstring(env, status.ok() ? std::string_view{} : status.message());
    });
    return result;
}

/// Fields per row in the array returned by nativeStatsTop().
constexpr jsize kTopStride = 5;

/// Totals, three longs: played_ms, play_count, song_count.
extern "C" JNIEXPORT jlongArray JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeStatsTotals(JNIEnv* env, jclass, jlong handle)
{
    jlongArray result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        PlayTotals totals;
        const Status status = library->stats.totals(totals);
        if (!status) {
            throw_illegal_state(env, status.message());
            return;
        }
        const jlong values[3] = {static_cast<jlong>(totals.played_ms),
                                 static_cast<jlong>(totals.play_count),
                                 static_cast<jlong>(totals.song_count)};
        result = new_long_array(env, values, 3);
    });
    return result;
}

/// The most played tracks, stride 5:
///   stats_key, title, artist, play_count, last_played_at_ms.
extern "C" JNIEXPORT jobjectArray JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeStatsTop(JNIEnv* env, jclass, jlong handle,
                                                        jint limit)
{
    jobjectArray result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        std::vector<PlayTopEntry> rows;
        const Status status = library->stats.top_played(limit, rows);
        if (!status) {
            throw_illegal_state(env, status.message());
            return;
        }
        const jsize count = static_cast<jsize>(rows.size());
        result = new_string_array(env, count * kTopStride);
        if (result == nullptr) return;
        for (jsize i = 0; i < count; ++i) {
            const PlayTopEntry& entry = rows[static_cast<std::size_t>(i)];
            const jsize base = i * kTopStride;
            set_string(env, result, base, entry.stats_key);
            set_string(env, result, base + 1, entry.title);
            set_string(env, result, base + 2, entry.artist);
            set_string(env, result, base + 3, std::to_string(entry.play_count));
            set_string(env, result, base + 4, std::to_string(entry.last_played_at_ms));
        }
    });
    return result;
}

/// One page of the play history, newest first, stride 11:
///   uid, track_fingerprint, work_key, played_at_ms, played_ms, duration_ms,
///   end_reason, title, artist, source, counted (0/1).
///
/// The page size is the caller's; the total is fetched separately by
/// nativeStatsHistoryCount() so that scrolling does not have to count rows it
/// already knows about.
extern "C" JNIEXPORT jobjectArray JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeStatsHistory(JNIEnv* env, jclass, jlong handle,
                                                            jint offset, jint limit)
{
    jobjectArray result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        std::vector<PlayHistoryRow> rows;
        int total = 0;
        const Status status = library->stats.load_history(offset, limit, rows, total);
        if (!status) {
            throw_illegal_state(env, status.message());
            return;
        }
        const jsize count = static_cast<jsize>(rows.size());
        result = new_string_array(env, count * kHistoryStride);
        if (result == nullptr) return;
        for (jsize i = 0; i < count; ++i) {
            const PlayHistoryRow& row = rows[static_cast<std::size_t>(i)];
            const jsize base = i * kHistoryStride;
            set_string(env, result, base, row.uid);
            set_string(env, result, base + 1, row.track_fingerprint);
            set_string(env, result, base + 2, row.work_key);
            set_string(env, result, base + 3, std::to_string(row.played_at_ms));
            set_string(env, result, base + 4, std::to_string(row.played_ms));
            set_string(env, result, base + 5, std::to_string(row.duration_ms));
            set_string(env, result, base + 6, to_string(row.end_reason));
            set_string(env, result, base + 7, row.title);
            set_string(env, result, base + 8, row.artist);
            set_string(env, result, base + 9, row.source);
            set_string(env, result, base + 10, row.counted ? "1" : "0");
        }
    });
    return result;
}

/// Number of rows in the play history.
extern "C" JNIEXPORT jint JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeStatsHistoryCount(JNIEnv* env, jclass, jlong handle)
{
    jint result = 0;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        std::int64_t count = 0;
        const Status status = library->stats.history_count(count);
        if (!status) {
            throw_illegal_state(env, status.message());
            return;
        }
        result = static_cast<jint>(count);
    });
    return result;
}

/// Records one finished play.  Empty string on success, otherwise the error.
///
/// [end_reason] is mp3::PlayEndReason: 0 completed, 1 skipped, 2 stopped,
/// 3 error.  The threshold is a percentage of the track, and the store decides
/// whether the play counts towards the totals -- the caller passes how long it
/// actually played and does not get to decide what "played" means.
extern "C" JNIEXPORT jstring JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeStatsRecord(
    JNIEnv* env, jclass, jlong handle, jstring fingerprint, jstring work_key, jstring title,
    jstring artist, jstring source, jlong played_at_ms, jlong played_ms, jlong duration_ms,
    jint end_reason, jint threshold_percent)
{
    jstring result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        PlayRecord record;
        record.track_fingerprint = to_utf8(env, fingerprint);
        record.work_key = to_utf8(env, work_key);
        record.title = to_utf8(env, title);
        record.artist = to_utf8(env, artist);
        record.source = to_utf8(env, source);
        record.played_at_ms = static_cast<std::int64_t>(played_at_ms);
        record.played_ms = static_cast<std::int64_t>(played_ms);
        record.duration_ms = static_cast<std::int64_t>(duration_ms);
        record.end_reason = static_cast<PlayEndReason>(end_reason);
        RecordResult counted;
        const Status status = library->stats.record_play(record, threshold_percent, counted);
        result = to_jstring(env, status.ok() ? std::string_view{} : status.message());
    });
    return result;
}

/// Opens a handle with only the settings and play-stats stores.
///
/// This exists for the playback service, which writes play records but never
/// scans or browses.  Opening the full library handle there would mean the
/// player and the library screen each held their own SQLite connection to the
/// same file on two different threads for no reason -- and, worse, that the
/// service would pay for seven `open()` calls at startup to use two of them.
///
/// The returned handle is a [LibraryHandle] with the other stores left closed,
/// so `nativeStatsRecord()` and friends work on it unchanged, and
/// `nativeLibraryClose()` releases it.  Reusing the type rather than defining a
/// second one keeps the record path single-implementation: there is one place
/// that builds a `PlayRecord`, not two that can disagree.
///
/// Settings before stats, same as the library handle: the device id that
/// `record_play()` requires is minted by `SettingsStore::open()`.
extern "C" JNIEXPORT jlong JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeStatsOpen(JNIEnv* env, jclass, jstring db_path)
{
    jlong handle = 0;
    guarded(env, [&] {
        const std::string path = to_utf8(env, db_path);
        if (path.empty()) {
            throw_illegal_argument(env, "play stats database path is empty");
            return;
        }

        auto library = std::make_unique<LibraryHandle>();
        library->db_path = path;

        Status status = library->settings.open(path);
        if (!status) {
            throw_illegal_state(env, "cannot open settings: " + status.message());
            return;
        }
        status = library->stats.open(path);
        if (!status) {
            throw_illegal_state(env, "cannot open play stats: " + status.message());
            return;
        }
        // The queue lives here too, because the service is what owns it: the
        // screen that built a queue can be destroyed at any moment, and the
        // queue has to survive that.  Opening it costs two connections (the
        // store, plus the library store it reads tags through) rather than the
        // seven a full handle needs.
        status = library->queue.open(path);
        if (!status) {
            throw_illegal_state(env, "cannot open play queue: " + status.message());
            return;
        }

        handle = static_cast<jlong>(reinterpret_cast<std::intptr_t>(library.release()));
    });
    return handle;
}

/// Releases a handle from nativeStatsOpen().  Same contract as
/// nativeLibraryClose(), and deliberately the same code path: the handle is a
/// LibraryHandle either way, and a second teardown would be a second thing to
/// keep in step.
extern "C" JNIEXPORT void JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeStatsClose(JNIEnv* env, jclass, jlong handle)
{
    Java_com_musicplayer3_audio_NativeBridge_nativeLibraryClose(env, nullptr, handle);
}

/// Share of a track that has to play for it to count towards the totals.
///
/// Read from the same setting the desktop reads (`library.play_count_threshold`)
/// so that a song counts the same on both ends.  Returned rather than assumed on
/// the Kotlin side because the setting is per library, not per build.
extern "C" JNIEXPORT jint JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeStatsThreshold(JNIEnv* env, jclass, jlong handle)
{
    jint result = 50;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        std::int64_t stored = 50;
        const Status status = library->settings.get_int("library.play_count_threshold", 50, stored);
        if (status.ok() && stored >= 0 && stored <= 100) {
            result = static_cast<jint>(stored);
        }
    });
    return result;
}

/// Deletes one history entry.  Empty string on success.
extern "C" JNIEXPORT jstring JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeStatsDeleteHistory(JNIEnv* env, jclass, jlong handle,
                                                                  jstring uid)
{
    jstring result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        const Status status = library->stats.delete_history_entry(to_utf8(env, uid));
        result = to_jstring(env, status.ok() ? std::string_view{} : status.message());
    });
    return result;
}

/// Looks up tracks by fingerprint, in the order the fingerprints were given.
///
/// Play history stores fingerprints rather than track ids: a file that is moved
/// and rescanned keeps its identity, and a file the library no longer has keeps
/// its history row.  Turning a page of history into rows the user can tap
/// therefore needs a lookup by fingerprint, and doing it one call per row would
/// be one SQLite round trip per row on the library thread.
///
/// Missing fingerprints are skipped rather than reported: history legitimately
/// outlives the library (the file was deleted, or its folder was unchecked), and
/// a history page with holes in it is the honest rendering of that.
extern "C" JNIEXPORT jobjectArray JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeLibraryTracksByFingerprint(
    JNIEnv* env, jclass, jlong handle, jobjectArray fingerprints) {
    jobjectArray result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }
        const jsize requested = fingerprints == nullptr ? 0 : env->GetArrayLength(fingerprints);
        std::vector<TrackInfo> rows;
        rows.reserve(static_cast<std::size_t>(requested));
        for (jsize i = 0; i < requested; ++i) {
            auto element = static_cast<jstring>(env->GetObjectArrayElement(fingerprints, i));
            const std::string key = to_utf8(env, element);
            env->DeleteLocalRef(element);
            if (key.empty()) continue;
            std::int64_t track_id = 0;
            const Status found = library->store.find_track_by_fingerprint(key, track_id);
            if (!found || track_id == 0) continue;
            TrackInfo track;
            const Status loaded = library->store.load_track(track_id, track);
            if (!loaded) continue;
            rows.push_back(std::move(track));
        }

        const jsize count = static_cast<jsize>(rows.size());
        result = new_string_array(env, count * kTrackStride);
        if (result == nullptr) return;
        for (jsize i = 0; i < count; ++i) {
            const TrackInfo& track = rows[static_cast<std::size_t>(i)];
            const jsize base = i * kTrackStride;
            set_string(env, result, base, std::to_string(track.id));
            set_string(env, result, base + 1, track.title);
            set_string(env, result, base + 2, track.artist);
            set_string(env, result, base + 3, track.album);
            set_string(env, result, base + 4, std::to_string(track.duration_ms));
            set_string(env, result, base + 5, std::to_string(track.track_no));
            set_string(env, result, base + 6, std::to_string(track.disc_no));
            set_string(env, result, base + 7, std::to_string(track.year));
            set_string(env, result, base + 8, track.genre);
            set_string(env, result, base + 9, track.codec);
            set_string(env, result, base + 10, std::to_string(track.bitrate));
            set_string(env, result, base + 11, std::to_string(track.sample_rate));
            set_string(env, result, base + 12, std::to_string(track.channels));
            set_string(env, result, base + 13, std::to_string(track.rating));
            set_string(env, result, base + 14, track.has_local_file ? "1" : "0");
            set_string(env, result, base + 15, track.path);
            set_string(env, result, base + 16, track.fingerprint);
            set_string(env, result, base + 17, track.work_key);
        }
    });
    return result;
}
