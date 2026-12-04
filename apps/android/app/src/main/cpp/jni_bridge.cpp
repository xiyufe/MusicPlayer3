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

#include <cstdint>
#include <exception>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "mp3/core.h"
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
