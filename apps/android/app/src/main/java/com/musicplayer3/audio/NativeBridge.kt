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

    /**
     * The top of the folder hierarchy: the checked library folders that are not
     * inside another checked one, stride 4: name, full path, track count, total
     * duration in milliseconds.
     *
     * A checked folder that sits below another checked folder is reachable by
     * drilling down, so listing it again at the top would show the same music
     * twice.  A root with nothing scanned yet still appears, with a count of 0:
     * a checkbox that vanishes reads as a broken checkbox.
     */
    external fun nativeLibraryFolderRoots(handle: Long): Array<String>

    /**
     * Direct subfolders of [folder], stride 4, same layout as
     * [nativeLibraryFolderRoots].  The counts cover each subfolder's whole
     * subtree, not just its own files.
     *
     * These come from the library, not the filesystem: a folder the scanner
     * never walked does not appear, which is the difference between this screen
     * and a file manager.
     */
    external fun nativeLibraryFolderEntries(handle: Long, folder: String): Array<String>

    /**
     * Two longs: track count, then total duration in milliseconds, for
     * everything below [folder].
     *
     * The screen header repeats the number its row showed in the parent list.
     * Asking twice would be a second query for a value already on screen, so the
     * repository caches it; this exists for a deep link, where there is no parent
     * row to read it from.
     */
    external fun nativeLibraryFolderSummary(handle: Long, folder: String): LongArray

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
     * One page of tracks, flat array of stride 18:
     *   id, title, artist, album, duration_ms, track_no, disc_no, year, genre,
     *   codec, bitrate, sample_rate, channels, rating, has_local_file (0/1),
     *   path, fingerprint, work_key.
     *
     * [filter] is mp3::TrackFilter: 0 all, 1 artist, 2 album, 3 genre, 4 year,
     * 5 folder, 6 search, 7 album+artist.  Only the fields that filter reads need
     * to be filled in.  [sort] is mp3::TrackSort: 0 title, 1 artist, 2 album,
     * 3 year, 4 added, 5 modified, 6 rating.
     */
    external fun nativeLibraryTracks(
        handle: Long,
        filter: Int,
        artistId: Long,
        albumId: Long,
        genre: String,
        year: Int,
        folder: String,
        search: String,
        sort: Int,
        ascending: Boolean,
        offset: Int,
        limit: Int,
    ): Array<String>

    /**
     * How many tracks match the same filter, search and folder arguments as
     * [nativeLibraryTracks].  Used for "200 / 1647", and while searching for
     * "12 / 34".
     */
    external fun nativeLibraryTrackCount(
        handle: Long,
        filter: Int,
        artistId: Long,
        albumId: Long,
        genre: String,
        year: Int,
        folder: String,
        search: String,
    ): Int

    /**
     * Sets one track's rating, 0..5, where 0 clears it.  Empty string on
     * success.
     *
     * Ratings are stored by fingerprint rather than track id, so a file that is
     * moved and rescanned keeps the hearts the user gave it.
     */
    external fun nativeLibrarySetRating(handle: Long, trackId: Long, rating: Int): String

    /**
     * Tracks looked up by fingerprint, in the order the fingerprints were given,
     * flat array of stride 18 (same layout as [nativeLibraryTracks]).
     *
     * Play history is keyed by fingerprint, so a page of history turns into rows
     * the user can tap through this.  Fingerprints the library no longer knows are
     * skipped rather than reported: history outlives the library by design.
     */
    external fun nativeLibraryTracksByFingerprint(handle: Long, fingerprints: Array<String>): Array<String>

    /**
     * One of the library's group lists, stride 5:
     * id, name, detail, trackCount, detailId.
     *
     * [kind] is `mp3::GroupKind`: 0 artist, 1 album, 2 artist+album, 3 genre,
     * 4 year.  `detail` and `detailId` only carry meaning for kind 2, where the
     * same album title appears once per performing artist.
     */
    external fun nativeLibraryGroups(handle: Long, kind: Int): Array<String>

    // --- Playlists --------------------------------------------------------

    /** All playlists, stride 5: uid, name, itemCount, createdAt, updatedAt. */
    external fun nativePlaylists(handle: Long): Array<String>

    /**
     * One playlist's items in list order, stride 8:
     * itemUid, trackId, path, title, artist, album, durationMs, orderKey.
     *
     * `trackId` is 0 when the library no longer has the file; the row still
     * comes back so the interface can grey it out instead of hiding it.
     */
    external fun nativePlaylistItems(handle: Long, playlistUid: String): Array<String>

    /** Creates a playlist.  Empty string on success, the error otherwise. */
    external fun nativePlaylistCreate(handle: Long, name: String): String

    /** Renames a playlist.  Empty string on success, the error otherwise. */
    external fun nativePlaylistRename(handle: Long, playlistUid: String, name: String): String

    /** Deletes a playlist and its items.  Empty string on success. */
    external fun nativePlaylistDelete(handle: Long, playlistUid: String): String

    /**
     * Appends file paths to a playlist, returning how many were added.
     *
     * Paths are enough: the store registers each one with the library itself.
     * Duplicates are dropped, so the return value can be smaller than the
     * number of paths passed in.
     */
    external fun nativePlaylistAddPaths(
        handle: Long,
        playlistUid: String,
        paths: Array<String>,
    ): Int

    /** Removes one item from a playlist.  Empty string on success. */
    external fun nativePlaylistRemoveItem(handle: Long, itemUid: String): String

    // --- Play queue -------------------------------------------------------

    /**
     * The saved queue, stride 10:
     * uid, path, origin, trackId, title, artist, album, durationMs,
     * fingerprint, workKey.
     *
     * `trackId` 0 means the file has gone since the queue was saved: the entry
     * is still there, unplayable, and the interface greys it out.
     */
    external fun nativeQueueEntries(handle: Long): Array<String>

    /**
     * Replaces the saved queue, stride 3:
     * path, trackId, origin.
     *
     * [currentIndex] indexes the *caller's* flat array and may be -1 for "nothing
     * playing".  The entry uids are minted natively: the store rewrites the whole
     * table on every save, so an identity made up here would only be a second
     * rule for something that already has one.
     *
     * Rows without a path are skipped -- a `content://` URI picked through SAF has
     * no filesystem path, and a queue row pointing at "" loads back as a
     * permanently unplayable "unknown file".
     *
     * Empty string on success, the error otherwise.
     */
    external fun nativeQueueSave(handle: Long, rows: Array<String>, currentIndex: Int): String

    // --- Play stats -------------------------------------------------------

    /**
     * Opens a handle with only the settings and play-stats stores.
     *
     * The playback service uses this one: it writes play records and never scans
     * or browses, so opening the full library handle there would mean seven
     * `open()` calls and a second set of SQLite connections for two stores.  The
     * handle is closed with [nativeLibraryClose] -- same type, same teardown.
     */
    external fun nativeStatsOpen(dbPath: String): Long

    external fun nativeStatsClose(handle: Long)

    /**
     * Share of a track that has to play for it to count, read from the library's
     * own setting so both ends agree on what "played" means.
     */
    external fun nativeStatsThreshold(handle: Long): Int

    /** Totals, three longs: playedMs, playCount, songCount. */
    external fun nativeStatsTotals(handle: Long): LongArray

    /**
     * Most played tracks, stride 5:
     * statsKey, title, artist, playCount, lastPlayedAtMs.
     */
    external fun nativeStatsTop(handle: Long, limit: Int): Array<String>

    /**
     * One page of play history, newest first, stride 11:
     * uid, trackFingerprint, workKey, playedAtMs, playedMs, durationMs,
     * endReason, title, artist, source, counted.
     *
     * [endReason] is `mp3::PlayEndReason`: 0 completed, 1 skipped, 2 stopped,
     * 3 error.
     */
    external fun nativeStatsHistory(handle: Long, offset: Int, limit: Int): Array<String>

    /** Number of rows in the play history. */
    external fun nativeStatsHistoryCount(handle: Long): Int

    /**
     * Records one finished play.  Empty string on success, the error otherwise.
     *
     * [thresholdPercent] is the share of the track that has to have played for
     * the play to count towards the totals; the store decides, not the caller.
     */
    external fun nativeStatsRecord(
        handle: Long,
        fingerprint: String,
        workKey: String,
        title: String,
        artist: String,
        source: String,
        playedAtMs: Long,
        playedMs: Long,
        durationMs: Long,
        endReason: Int,
        thresholdPercent: Int,
    ): String

    /** Deletes one history entry.  Empty string on success. */
    external fun nativeStatsDeleteHistory(handle: Long, uid: String): String
}
