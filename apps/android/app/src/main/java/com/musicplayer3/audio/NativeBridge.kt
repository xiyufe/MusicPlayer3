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

    // --- Library ----------------------------------------------------------
    //
    // The library handle owns three SQLite connections to the same file: one for
    // scanning, one for the folder list, one for browsing.  They are separate so
    // that a scan holding the write lock for seconds does not block the list the
    // user is looking at; WAL gives readers that.
    //
    // Every call on one handle must come from one thread at a time.  The scan
    // itself runs on a thread the native side owns, so scanning does not block
    // the caller -- nativeLibraryScan() returns immediately and the outcome is
    // polled.

    /** Opens (and creates) the library.  Throws IllegalStateException on failure. */
    external fun nativeLibraryOpen(dbPath: String): Long

    /** Closes the library, cancelling a scan in progress and waiting for it. */
    external fun nativeLibraryClose(handle: Long)

    /** Adds or unchecks a folder.  Empty string on success, the error otherwise. */
    external fun nativeLibrarySetFolder(handle: Long, path: String, checked: Boolean): String

    /** Flat array, stride 2: path, then "1"/"0" for checked. */
    external fun nativeLibraryFolders(handle: Long): Array<String>

    /**
     * Subdirectories of [path], full paths, sorted.
     *
     * No handle: this is a filesystem question.  SAF would give back a
     * content:// tree URI, which the scanner cannot stat, so the folder browser
     * walks real paths and records the one the user picks.
     */
    external fun nativeListDirectories(path: String): Array<String>

    /** Starts a scan on a native thread.  Empty string when it started. */
    external fun nativeLibraryScan(handle: Long): String

    /** Asks a running scan to stop at the next file boundary. */
    external fun nativeLibraryCancelScan(handle: Long)

    /**
     * Progress snapshot, 8 longs:
     * phase, running, filesSeen, filesDone, newFiles, renamedFiles,
     * updatedFiles, missingFiles.
     */
    external fun nativeLibraryScanProgress(handle: Long): LongArray

    /**
     * Outcome of the last scan, 8 longs:
     * filesSeen, newFiles, renamedFiles, updatedFiles, missingFiles,
     * failedFiles, cancelled, finished.
     */
    external fun nativeLibraryScanResult(handle: Long): LongArray

    /** Why the last scan did not run to completion; empty when it did. */
    external fun nativeLibraryScanError(handle: Long): String

    /**
     * One page of tracks, flat array of stride 16:
     * id, title, artist, album, durationMs, trackNo, discNo, year, genre,
     * codec, bitrate, sampleRate, channels, rating, hasLocalFile, path.
     *
     * Sorted by title in pinyin order -- the same default the desktop uses.
     * [search] narrows the page to tracks whose title, artist or album contains
     * it; empty lists everything.  The match runs in SQL so it covers the whole
     * library rather than the page the caller happens to hold.
     */
    external fun nativeLibraryTracks(
        handle: Long,
        search: String,
        offset: Int,
        limit: Int,
    ): Array<String>

    /**
     * How many tracks match [search] -- the whole library when it is empty.
     * Used for "200 / 1647", and while searching for "12 / 34".
     */
    external fun nativeLibraryTrackCount(handle: Long, search: String): Int

    /**
     * Sets one track's rating, 0..5, where 0 clears it.  Empty string on
     * success.
     *
     * Ratings are stored by fingerprint rather than track id, so a file that is
     * moved and rescanned keeps the hearts the user gave it.
     */
    external fun nativeLibrarySetRating(handle: Long, trackId: Long, rating: Int): String
}
