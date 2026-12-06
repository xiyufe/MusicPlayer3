// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.audio

import android.content.Context
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.withContext
import java.io.Closeable
import java.io.File
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean

/** One row of `library_folders`, as the settings list shows it. */
data class LibraryFolder(val path: String, val checked: Boolean)

/**
 * One row of the track table.
 *
 * Deliberately not the whole `TrackInfo`: the native side hands back sixteen
 * fields because that is what the table draws, and `fingerprint`, `work_key` and
 * `sample_rate` are not among them.  Adding a column means changing the stride on
 * both sides at once, which is why the stride is a named constant there and a
 * named constant here rather than a magic 16.
 */
data class LibraryTrack(
    val id: Long,
    val title: String,
    val artist: String,
    val album: String,
    val durationMs: Long,
    val trackNo: Int,
    val discNo: Int,
    val year: Int,
    val genre: String,
    val codec: String,
    val bitrate: Int,
    val sampleRate: Int,
    val channels: Int,
    val rating: Int,
    val hasFile: Boolean,
    val path: String,
) {
    /** `m:ss`, the same shape the desktop's table and this app's mini player use. */
    val durationText: String
        get() {
            if (durationMs <= 0) return "--:--"
            val total = durationMs / 1000
            return "%d:%02d".format(total / 60, total % 60)
        }

    /** What the second line of a row shows; empty album is common in loose files. */
    val subtitle: String
        get() = listOf(artist, album).filter { it.isNotBlank() }.joinToString(" · ")
}

/** Snapshot of a scan in flight. */
data class ScanProgress(
    val phase: Int,
    val running: Boolean,
    val filesSeen: Long,
    val filesDone: Long,
    val newFiles: Long,
    val renamedFiles: Long,
    val updatedFiles: Long,
    val missingFiles: Long,
) {
    /**
     * 0..1, or null when the total is not known yet.
     *
     * The scanner counts files while it walks and only then starts registering,
     * so `filesSeen` grows first and `filesDone` catches up in the second half.
     * Dividing by `filesSeen` is therefore honest for the registering phase and
     * indeterminate during enumeration -- which is what null means here.
     */
    val fraction: Float?
        get() {
            if (phase < PHASE_REGISTERING) return null
            if (filesSeen <= 0L) return null
            return (filesDone.toFloat() / filesSeen.toFloat()).coerceIn(0f, 1f)
        }

    companion object {
        const val PHASE_IDLE = 0
        const val PHASE_ENUMERATING = 1
        const val PHASE_RECONCILING = 2
        const val PHASE_REGISTERING = 3
        const val PHASE_REFRESHING = 4
        const val PHASE_FINISHED = 5
    }
}

/** Outcome of the last finished scan. */
data class ScanResult(
    val filesSeen: Long,
    val newFiles: Long,
    val renamedFiles: Long,
    val updatedFiles: Long,
    val missingFiles: Long,
    val failedFiles: Long,
    val cancelled: Boolean,
    val finished: Boolean,
)

/**
 * The library, confined to one thread.
 *
 * Same contract as [NativePlayer] and for the same reason: the C++ side holds
 * three SQLite connections and no locks of its own.  Every entry point hops onto
 * a private single-thread dispatcher, so no caller can interleave two statements
 * on the same connection.
 *
 * Why this is a separate thread from the player's: a scan runs for minutes and
 * the player's thread has to keep decoding.  Sharing one would make the audio
 * stutter every time the library was scanned.
 *
 * Why three native connections behind one handle: the scanner takes the write
 * lock for seconds at a time, and the browsing query is what the user is looking
 * at.  WAL lets a reader run alongside a writer, but only if they are different
 * connections -- one connection would block itself.
 */
class LibraryRepository(context: Context) : Closeable {

    private val executor = Executors.newSingleThreadExecutor { runnable ->
        Thread(runnable, "mp3-library").apply {
            // Below playback (which must never miss a buffer) but above the
            // default pool: a scan competing with image decoding for CPU is
            // fine, a scan competing with the decoder is not.
            priority = Thread.NORM_PRIORITY
        }
    }

    private val dispatcher: CoroutineDispatcher = executor.asCoroutineDispatcher()

    /**
     * `getDatabasePath` is the conventional home for a SQLite file: the system
     * knows to exclude it from the automatic backup, and it is inside the app's
     * private directory, which is the only place `opendir`/`stat` from native
     * code may look.
     *
     * The directory is created here because `getDatabasePath` only computes a
     * path -- it does not make the folder, and SQLite will not either.
     */
    private val databaseFile: File = context.getDatabasePath(DATABASE_NAME).also { file ->
        file.parentFile?.mkdirs()
    }

    private var handle: Long = 0L
    private val closed = AtomicBoolean(false)

    val isOpen: Boolean get() = handle != 0L

    /**
     * Opens the library, creating the schema on first launch.
     *
     * @return null on success, or the engine's error message.
     */
    suspend fun open(): String? = withContext(dispatcher) {
        if (closed.get()) return@withContext "library is closed"
        if (handle != 0L) return@withContext null
        handle = try {
            NativeBridge.nativeLibraryOpen(databaseFile.absolutePath)
        } catch (failure: IllegalStateException) {
            return@withContext failure.message ?: "曲库打不开"
        }
        null
    }

    /** Stops a scan in flight and waits for the thread, then frees the handle. */
    suspend fun closeLibrary() = withContext(dispatcher) {
        if (handle == 0L) return@withContext
        NativeBridge.nativeLibraryClose(handle)
        handle = 0L
    }

    /** Every folder ever added, checked or not, newest first. */
    suspend fun folders(): List<LibraryFolder> = withContext(dispatcher) {
        if (handle == 0L) return@withContext emptyList()
        val flat = NativeBridge.nativeLibraryFolders(handle)
        val result = ArrayList<LibraryFolder>(flat.size / FOLDER_STRIDE)
        var index = 0
        while (index + 1 < flat.size) {
            result += LibraryFolder(path = flat[index], checked = flat[index + 1] == "1")
            index += FOLDER_STRIDE
        }
        result
    }

    /**
     * Adds a folder, or checks/unchecks one that is already there.
     *
     * @return null on success, or the engine's error message.
     */
    suspend fun setFolder(path: String, checked: Boolean): String? = withContext(dispatcher) {
        if (handle == 0L) return@withContext "曲库还没打开"
        NativeBridge.nativeLibrarySetFolder(handle, path, checked).ifEmpty { null }
    }

    /**
     * Subdirectories of [path], full paths, sorted.
     *
     * Does not need the library to be open: it is a filesystem question.  The
     * folder picker walks from `/storage/emulated/0` down, because that is the
     * path the scanner will record and later `stat`.
     */
    suspend fun directories(path: String): List<String> = withContext(dispatcher) {
        NativeBridge.nativeListDirectories(path).toList()
    }

    /** Starts a scan.  @return null if it started, or why it did not. */
    suspend fun startScan(): String? = withContext(dispatcher) {
        if (handle == 0L) return@withContext "曲库还没打开"
        NativeBridge.nativeLibraryScan(handle).ifEmpty { null }
    }

    suspend fun cancelScan() = withContext(dispatcher) {
        if (handle == 0L) return@withContext
        NativeBridge.nativeLibraryCancelScan(handle)
    }

    suspend fun progress(): ScanProgress = withContext(dispatcher) {
        if (handle == 0L) return@withContext IDLE_PROGRESS
        val raw = NativeBridge.nativeLibraryScanProgress(handle)
        if (raw.size < PROGRESS_STRIDE) return@withContext IDLE_PROGRESS
        ScanProgress(
            phase = raw[0].toInt(),
            running = raw[1] != 0L,
            filesSeen = raw[2],
            filesDone = raw[3],
            newFiles = raw[4],
            renamedFiles = raw[5],
            updatedFiles = raw[6],
            missingFiles = raw[7],
        )
    }

    suspend fun result(): ScanResult? = withContext(dispatcher) {
        if (handle == 0L) return@withContext null
        val raw = NativeBridge.nativeLibraryScanResult(handle)
        if (raw.size < RESULT_STRIDE || raw[7] == 0L) return@withContext null
        ScanResult(
            filesSeen = raw[0],
            newFiles = raw[1],
            renamedFiles = raw[2],
            updatedFiles = raw[3],
            missingFiles = raw[4],
            failedFiles = raw[5],
            cancelled = raw[6] != 0L,
            finished = true,
        )
    }

    /** Why the last scan refused to run; empty when it did. */
    suspend fun scanError(): String? = withContext(dispatcher) {
        if (handle == 0L) return@withContext null
        NativeBridge.nativeLibraryScanError(handle).ifEmpty { null }
    }

    /**
     * One page of tracks, title order, narrowed by [search] when it is not
     * blank.
     *
     * [limit] must be positive: the core treats `limit <= 0` as "no rows", not
     * as "no limit", so asking for zero here returns an empty page rather than
     * everything.
     */
    suspend fun tracks(search: String, offset: Int, limit: Int): List<LibraryTrack> =
        withContext(dispatcher) {
            if (handle == 0L) return@withContext emptyList()
            val flat = NativeBridge.nativeLibraryTracks(handle, search, offset, limit)
            val result = ArrayList<LibraryTrack>(flat.size / TRACK_STRIDE)
            var index = 0
            while (index + TRACK_STRIDE <= flat.size) {
                result += LibraryTrack(
                    id = flat[index].toLongOrNull() ?: 0L,
                    title = flat[index + 1],
                    artist = flat[index + 2],
                    album = flat[index + 3],
                    durationMs = flat[index + 4].toLongOrNull() ?: 0L,
                    trackNo = flat[index + 5].toIntOrNull() ?: 0,
                    discNo = flat[index + 6].toIntOrNull() ?: 0,
                    year = flat[index + 7].toIntOrNull() ?: 0,
                    genre = flat[index + 8],
                    codec = flat[index + 9],
                    bitrate = flat[index + 10].toIntOrNull() ?: 0,
                    sampleRate = flat[index + 11].toIntOrNull() ?: 0,
                    channels = flat[index + 12].toIntOrNull() ?: 0,
                    rating = flat[index + 13].toIntOrNull() ?: 0,
                    hasFile = flat[index + 14] == "1",
                    path = flat[index + 15],
                )
                index += TRACK_STRIDE
            }
            result
        }

    suspend fun trackCount(search: String): Int = withContext(dispatcher) {
        if (handle == 0L) return@withContext 0
        NativeBridge.nativeLibraryTrackCount(handle, search)
    }

    /**
     * Sets one track's rating, 0..5 (0 clears it).  Returns null on success and
     * the reason on failure.
     */
    suspend fun setRating(trackId: Long, rating: Int): String? = withContext(dispatcher) {
        if (handle == 0L) return@withContext "曲库还没打开"
        NativeBridge.nativeLibrarySetRating(handle, trackId, rating).ifEmpty { null }
    }

    /**
     * Releases the native handle from whatever thread is tearing down.
     *
     * `Closeable.close()` is not `suspend`, so it has to block to keep the
     * single-thread contract.  That is acceptable here because the only caller is
     * the ViewModel's `onCleared`, which already runs off the UI thread's critical
     * path, and because the native close cancels a scan before joining rather than
     * waiting for it to finish.
     */
    override fun close() {
        if (!closed.compareAndSet(false, true)) return
        // A failure here means the handle was already gone; the thread still has
        // to be shut down either way, and there is nothing left to report to.
        try {
            kotlinx.coroutines.runBlocking { closeLibrary() }
        } catch (ignored: Exception) {
        }
        executor.shutdown()
    }

    private companion object {
        const val DATABASE_NAME = "playlists.db"
        const val TRACK_STRIDE = 16
        const val FOLDER_STRIDE = 2
        const val PROGRESS_STRIDE = 8
        const val RESULT_STRIDE = 8

        val IDLE_PROGRESS = ScanProgress(
            phase = ScanProgress.PHASE_IDLE,
            running = false,
            filesSeen = 0,
            filesDone = 0,
            newFiles = 0,
            renamedFiles = 0,
            updatedFiles = 0,
            missingFiles = 0,
        )
    }
}
