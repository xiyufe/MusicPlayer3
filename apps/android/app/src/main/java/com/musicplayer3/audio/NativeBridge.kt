// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.audio

/**
 * Kotlin side of the C++ engine, one instance per [com.musicplayer3.NativePlayer].
 *
 * Every method here is a `external fun`, resolved against `libmp3jni.so` by
 * name.  The names must stay in sync with the `Java_com_musicplayer3_audio_
 * NativePlayer_nativeXxx` symbols in `src/main/cpp/jni_bridge.cpp` -- there is no
 * header generator in this build, and a typo shows up as
 * `UnsatisfiedLinkError` at the first call rather than at compile time.
 *
 * Threading: the core player is owned by one thread and does not lock.  The
 * Kotlin wrapper ([NativePlayer]) confines every call to a single dispatcher, so
 * these functions are never entered concurrently for one handle.  Do not call
 * them from arbitrary coroutines.
 */
internal object NativeBridge {

    /**
     * Loading the library is done once, in the class initialiser, so a missing
     * .so fails loudly at first use with the ABI named in the message rather
     * than as a null pointer three calls later.
     */
    init {
        System.loadLibrary("mp3jni")
    }

    // --- lifecycle ---------------------------------------------------------

    /** Creates a player and returns its opaque handle (0 on failure). */
    external fun nativeCreate(): Long

    /** Frees the player behind [handle].  The handle is unusable afterwards. */
    external fun nativeDestroy(handle: Long)

    // --- transport ---------------------------------------------------------

    /** Opens [path] and prepares it.  Returns "" on success, a message otherwise. */
    external fun nativeOpen(handle: Long, path: String): String

    /**
     * Opens an already-open file descriptor and prepares it.
     *
     * This is the entry point for `content://` URIs: Storage Access Framework
     * hands out a document id, not a filesystem path, so the only way to reach
     * the bytes is `ContentResolver.openFileDescriptor`.  The native side
     * duplicates [fd], so the caller closes its own descriptor as soon as this
     * returns.  [displayName] is used in error messages only.
     *
     * Returns "" on success, a message otherwise.
     */
    external fun nativeOpenFd(handle: Long, fd: Int, displayName: String): String

    external fun nativePlay(handle: Long): String

    external fun nativePause(handle: Long)

    external fun nativeClose(handle: Long)

    external fun nativeSeek(handle: Long, seconds: Double): String

    // --- state -------------------------------------------------------------

    external fun nativeIsOpen(handle: Long): Boolean

    external fun nativeIsPlaying(handle: Long): Boolean

    external fun nativePosition(handle: Long): Double

    external fun nativeDuration(handle: Long): Double

    external fun nativeVolume(handle: Long): Float

    external fun nativeSetVolume(handle: Long, volume: Float)

    /**
     * Advances the engine's internal state machine.
     *
     * The core uses this to notice that a track ended and to release the output
     * device, and to re-arm a stream that went away.  Nothing else does that
     * work, so it has to be called regularly while anything is open -- the
     * playback screen's ticker is what calls it.
     */
    external fun nativePoll(handle: Long)

    external fun nativePath(handle: Long): String

    /** Lower-case extensions this build can decode, without the leading dot. */
    external fun nativeSupportedExtensions(): Array<String>
}
