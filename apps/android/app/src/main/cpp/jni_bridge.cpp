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
#include "mp3/player.h"

namespace {

using mp3::Player;
using mp3::Status;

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
using mp3::LibraryFolderStore;
using mp3::LibraryScanner;
using mp3::LibraryStore;
using mp3::ScanPhase;
using mp3::ScanProgress;
using mp3::ScanResult;
using mp3::Status;
using mp3::TrackFilter;
using mp3::TrackInfo;
using mp3::TrackQuery;
using mp3::TrackSort;

/// Fields per row in the array returned by nativeLibraryTracks().
///
/// Kept as a plain constant with a comment rather than an enum because both
/// sides index it numerically: NativeBridge.kt documents the same order, and the
/// one thing that must never happen is the two lists disagreeing.
constexpr jsize kTrackStride = 16;

/// Fields per row in the array returned by nativeLibraryFolders(): path, then
/// "1"/"0" for checked.
constexpr jsize kFolderStride = 2;

struct LibraryHandle {
    std::string db_path;

    LibraryScanner scanner;        ///< scan thread only
    LibraryFolderStore folders;    ///< caller thread
    LibraryStore store;            ///< caller thread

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

/// One page of tracks, flat array of stride 16:
///   id, title, artist, album, duration_ms, track_no, disc_no, year, genre,
///   codec, bitrate, sample_rate, channels, rating, has_local_file (0/1), path.
///
/// Sorted by title in pinyin order, which is the same default the desktop uses
/// for a library with no other instruction.
///
/// An empty [search] lists everything; a non-empty one narrows the page to
/// tracks whose title, artist or album contains it.  The matching happens in
/// SQL against the `tracks_search` table, not here, because it has to apply to
/// the whole library rather than to the page the UI happens to hold.
extern "C" JNIEXPORT jobjectArray JNICALL
Java_com_musicplayer3_audio_NativeBridge_nativeLibraryTracks(JNIEnv* env, jclass, jlong handle,
                                                             jstring search, jint offset, jint limit)
{
    jobjectArray result = nullptr;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }

        TrackQuery query;
        query.filter = TrackFilter::All;
        query.sort = TrackSort::Title;
        query.ascending = true;
        query.offset = offset;
        query.limit = limit;
        query.only_present = true;
        query.search = to_utf8(env, search);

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
                                                                jstring search)
{
    jint result = 0;
    guarded(env, [&] {
        LibraryHandle* library = from_library_handle(handle);
        if (library == nullptr) {
            throw_illegal_state(env, "library handle is closed");
            return;
        }

        TrackQuery query;
        query.filter = TrackFilter::All;
        query.sort = TrackSort::Title;
        query.ascending = true;
        query.offset = 0;
        // One row is enough: `total` is counted separately from the page.
        query.limit = 1;
        query.only_present = true;
        query.search = to_utf8(env, search);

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
