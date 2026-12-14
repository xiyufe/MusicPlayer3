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
 * One folder row of the hierarchy: a subfolder of the folder being read.
 *
 * [trackCount] and [durationMs] cover the whole subtree, not just the files
 * sitting directly in this folder.  That is the number the row shows, and it is
 * the number the row has to keep: opening it must not contradict the count that
 * invited the user in.
 *
 * A row here can only exist for a folder the scanner has walked -- the whole
 * hierarchy is a second reading of `track_files`, never a listing of the disk.
 */
data class FolderRow(
    val name: String,
    val path: String,
    val trackCount: Int,
    val durationMs: Long,
)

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
    val fingerprint: String = "",
    val workKey: String = "",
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

/**
 * One row of the library's artist / album / artist+album / genre / year lists.
 *
 * `detail` and `detailId` only mean something for [GroupKind.ARTIST_ALBUM],
 * where the same album title appears once per performing artist: `detail` is the
 * artist name and `detailId` their id.  Everything else leaves them empty and 0.
 */
data class LibraryGroup(
    val id: Long,
    val name: String,
    val detail: String,
    val trackCount: Int,
    val detailId: Long,
)

/** Numbers behind `mp3::GroupKind`; the native side casts them straight back. */
object GroupKind {
    const val ARTIST = 0
    const val ALBUM = 1
    const val ARTIST_ALBUM = 2
    const val GENRE = 3
    const val YEAR = 4
}

/** Numbers behind `mp3::TrackFilter`. */
object LibraryFilter {
    const val ALL = 0
    const val ARTIST = 1
    const val ALBUM = 2
    const val GENRE = 3
    const val YEAR = 4
    const val FOLDER = 5
    const val SEARCH = 6
    const val ALBUM_ARTIST = 7

    /** Tracks whose file sits directly in the folder, subfolders excluded. */
    const val FOLDER_ONLY = 8
}

/** Numbers behind `mp3::TrackSort`. */
object LibrarySort {
    const val TITLE = 0
    const val ARTIST = 1
    const val ALBUM = 2
    const val YEAR = 3
    const val ADDED_AT = 4
    const val MODIFIED_AT = 5
    const val RATING = 6
}

/**
 * What to list, in what order.
 *
 * A mirror of `mp3::TrackQuery` rather than a dozen parameters on every call:
 * the same value is passed to both the page query and the count query, and two
 * long argument lists that have to agree are two chances to pass them in the
 * wrong order.
 *
 * Defaults are "everything, by title" -- the state a freshly opened library is
 * in.
 */
data class TrackQuery(
    val filter: Int = LibraryFilter.ALL,
    val artistId: Long = 0L,
    val albumId: Long = 0L,
    val genre: String = "",
    val year: Int = 0,
    val folder: String = "",
    val search: String = "",
    val sort: Int = LibrarySort.TITLE,
    val ascending: Boolean = true,
) {
    companion object {
        val ALL = TrackQuery()

        fun artist(id: Long) = TrackQuery(filter = LibraryFilter.ARTIST, artistId = id)

        fun album(id: Long) = TrackQuery(filter = LibraryFilter.ALBUM, albumId = id)

        /** One album as performed by one artist; both ids are required. */
        fun albumOfArtist(albumId: Long, artistId: Long) = TrackQuery(
            filter = LibraryFilter.ALBUM_ARTIST,
            albumId = albumId,
            artistId = artistId,
        )

        fun genre(name: String) = TrackQuery(filter = LibraryFilter.GENRE, genre = name)

        fun year(value: Int) = TrackQuery(filter = LibraryFilter.YEAR, year = value)

        /** Everything below [path], this folder's own files included. */
        fun folder(path: String) = TrackQuery(filter = LibraryFilter.FOLDER, folder = path)

        /**
         * Only the files sitting directly in [path].
         *
         * Separate from [folder] because the two are different questions and the
         * screen asks both: the list shows the direct files, the setting decides
         * whether playing them drags the subfolders along.
         */
        fun folderOnly(path: String) =
            TrackQuery(filter = LibraryFilter.FOLDER_ONLY, folder = path)

        fun rated(sortDescending: Boolean = true) =
            TrackQuery(sort = LibrarySort.RATING, ascending = !sortDescending)
    }
}

/** One row of `playlists`, as the playlist list shows it. */
data class PlaylistSummary(
    val uid: String,
    val name: String,
    val itemCount: Int,
) {
    /** "12 首" or "空列表", the second line of a playlist row. */
    val countText: String
        get() = if (itemCount <= 0) "空列表" else "$itemCount 首"
}

/**
 * One row of `playlist_items`.
 *
 * `trackId == 0` means the library no longer has this file: the row is kept so
 * the user can see what the playlist contained, but there are no tags to show
 * and nothing to play.  [displayTitle] falls back to the file name for exactly
 * that case -- an empty title renders as a blank line, which looks like a bug
 * rather than like a missing file.
 */
data class PlaylistEntry(
    val itemUid: String,
    val trackId: Long,
    val path: String,
    val title: String,
    val artist: String,
    val album: String,
    val durationMs: Long,
) {
    val playable: Boolean get() = trackId != 0L && path.isNotBlank()

    val displayTitle: String
        get() = title.ifBlank { path.substringAfterLast('/').ifBlank { "（未知文件）" } }

    val durationText: String
        get() {
            if (durationMs <= 0) return ""
            val total = durationMs / 1000
            return "%d:%02d".format(total / 60, total % 60)
        }
}

/**
 * One entry of the saved play queue.
 *
 * Same `trackId == 0` rule as [PlaylistEntry]: the queue keeps entries whose
 * files have gone, so the user can see what they had.  `fingerprint` and
 * `workKey` are what a play record needs, and they are read here rather than
 * asked for again later.
 */
data class QueueEntry(
    val uid: String,
    val path: String,
    val origin: String,
    val trackId: Long,
    val title: String,
    val artist: String,
    val album: String,
    val durationMs: Long,
    val fingerprint: String,
    val workKey: String,
) {
    val playable: Boolean get() = trackId != 0L && path.isNotBlank()

    val displayTitle: String
        get() = title.ifBlank { path.substringAfterLast('/').ifBlank { "（未知文件）" } }

    val durationText: String
        get() {
            if (durationMs <= 0) return ""
            val total = durationMs / 1000
            return "%d:%02d".format(total / 60, total % 60)
        }
}

/** Library-wide play totals. */
data class PlayTotals(
    val playedMs: Long,
    val playCount: Long,
    val songCount: Long,
)

/** One row of the "most played" list. */
data class PlayTopEntry(
    val statsKey: String,
    val title: String,
    val artist: String,
    val playCount: Long,
    val lastPlayedAtMs: Long,
)

/**
 * One row of the play history.
 *
 * `endReason` is `mp3::PlayEndReason`: 0 completed, 1 skipped, 2 stopped,
 * 3 error.  `counted` says whether the store counted this play towards the
 * totals -- a play shorter than the threshold is still history, but not a play
 * in the statistics.
 */
data class PlayHistoryEntry(
    val uid: String,
    val fingerprint: String,
    val workKey: String,
    val playedAtMs: Long,
    val playedMs: Long,
    val durationMs: Long,
    val endReason: Int,
    val title: String,
    val artist: String,
    val source: String,
    val counted: Boolean,
) {
    val displayTitle: String get() = title.ifBlank { "（未知曲目）" }
}

/** Numbers behind `mp3::PlayEndReason`. */
object PlayEndReason {
    const val COMPLETED = 0
    const val SKIPPED = 1
    const val STOPPED = 2
    const val ERROR = 3
}

/**
 * One finished listen, ready to be written.
 *
 * Built by [com.musicplayer3.audio.PlayRecorder] and handed to
 * [LibraryRepository.recordPlayAsync].  It carries the track's identity as
 * fingerprint and work key rather than a row id, because `mp3::PlayStatsStore`
 * keys plays that way: a file that is moved and re-scanned is still the same
 * song, and its play history has to follow it.
 */
data class RecordedPlay(
    val fingerprint: String,
    val workKey: String,
    val title: String,
    val artist: String,
    val playedAtMs: Long,
    val playedMs: Long,
    val durationMs: Long,
    val endReason: Int,
)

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

    /**
     * Narrow handle used by the playback service: settings, play stats and the
     * play queue.
     *
     * Opened and closed independently of [handle], because the service runs with
     * no screen and must not open the seven stores a full library handle needs.
     */
    private var serviceHandle: Long = 0L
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

    /**
     * The top of the hierarchy: the checked folders that are not inside another
     * checked one.
     *
     * A checked folder below another checked folder is reachable by drilling
     * down, so listing it here too would show the same music on two rows.  A root
     * with nothing scanned yet is still listed, with a count of zero: the row is
     * the only thing confirming the folder was added at all.
     */
    suspend fun folderRoots(): List<FolderRow> = withContext(dispatcher) {
        if (handle == 0L) return@withContext emptyList()
        unpackFolders(NativeBridge.nativeLibraryFolderRoots(handle))
    }

    /** The direct subfolders of [path], each carrying its subtree's totals. */
    suspend fun subfolders(path: String): List<FolderRow> = withContext(dispatcher) {
        if (handle == 0L || path.isEmpty()) return@withContext emptyList()
        unpackFolders(NativeBridge.nativeLibraryFolderEntries(handle, path))
    }

    /**
     * Track count and total duration below [folder].
     *
     * Used by the screen header, which repeats the number the folder's own row
     * showed in the parent list.  Reading it again rather than passing it along
     * keeps the header correct when the screen is restored without its parent.
     */
    suspend fun folderSummary(folder: String): Pair<Int, Long> = withContext(dispatcher) {
        if (handle == 0L || folder.isEmpty()) return@withContext 0 to 0L
        val raw = NativeBridge.nativeLibraryFolderSummary(handle, folder)
        if (raw.size < 2) return@withContext 0 to 0L
        raw[0].toInt() to raw[1]
    }

    private fun unpackFolders(flat: Array<String>): List<FolderRow> {
        val result = ArrayList<FolderRow>(flat.size / FOLDER_ENTRY_STRIDE)
        var index = 0
        while (index + FOLDER_ENTRY_STRIDE <= flat.size) {
            result += FolderRow(
                name = flat[index],
                path = flat[index + 1],
                trackCount = flat[index + 2].toIntOrNull() ?: 0,
                durationMs = flat[index + 3].toLongOrNull() ?: 0L,
            )
            index += FOLDER_ENTRY_STRIDE
        }
        return result
    }

    /**
     * Every row [query] selects, read page by page.
     *
     * The hierarchy asks for one folder's contents at a time and then draws them
     * as one list, so paging has no visible benefit -- but a folder can hold a
     * thousand files, and asking for them in one query would build a thousand-row
     * String[] on the native side in one go.
     */
    suspend fun allTracks(query: TrackQuery, pageSize: Int = 200): List<LibraryTrack> {
        val rows = ArrayList<LibraryTrack>()
        var offset = 0
        while (true) {
            val page = tracks(query, offset, pageSize)
            if (page.isEmpty()) break
            rows += page
            offset += page.size
            if (page.size < pageSize) break
        }
        return rows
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
     * One page of tracks.
     *
     * The arguments mirror `mp3::TrackQuery`: [filter] picks the category,
     * [sort] the order, [search] narrows whatever the filter selected.  See
     * [LibraryFilter] and [LibrarySort] for the numbers.
     *
     * [limit] must be positive: the core treats `limit <= 0` as "no rows", not
     * as "no limit", so asking for zero here returns an empty page rather than
     * everything.
     */
    suspend fun tracks(query: TrackQuery, offset: Int, limit: Int): List<LibraryTrack> =
        withContext(dispatcher) {
            if (handle == 0L) return@withContext emptyList()
            val flat = NativeBridge.nativeLibraryTracks(
                handle,
                query.filter,
                query.artistId,
                query.albumId,
                query.genre,
                query.year,
                query.folder,
                query.search,
                query.sort,
                query.ascending,
                offset,
                limit,
            )
            unpackTracks(flat)
        }

    /**
     * Turns the flat stride-18 array into rows.
     *
     * Shared by the paged query and the fingerprint lookup: both return the same
     * layout, and two copies of an eighteen-field unpack is how a column silently
     * shifts when one of them gains a field.
     */
    private fun unpackTracks(flat: Array<String>): List<LibraryTrack> {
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
                fingerprint = flat[index + 16],
                workKey = flat[index + 17],
            )
            index += TRACK_STRIDE
        }
        return result
    }

    /**
     * Tracks for the given fingerprints, in the order asked for.
     *
     * Play history is keyed by fingerprint, not by track id, so a page of history
     * becomes rows the user can tap through this.  Fingerprints the library no
     * longer knows come back missing: the history row is kept (the file may come
     * back), and the caller shows what it can.
     */
    suspend fun tracksByFingerprint(fingerprints: List<String>): List<LibraryTrack> =
        withContext(dispatcher) {
            if (handle == 0L || fingerprints.isEmpty()) return@withContext emptyList()
            unpackTracks(
                NativeBridge.nativeLibraryTracksByFingerprint(handle, fingerprints.toTypedArray()),
            )
        }

    suspend fun trackCount(query: TrackQuery): Int = withContext(dispatcher) {
        if (handle == 0L) return@withContext 0
        NativeBridge.nativeLibraryTrackCount(
            handle,
            query.filter,
            query.artistId,
            query.albumId,
            query.genre,
            query.year,
            query.folder,
            query.search,
        )
    }

    /**
     * One of the library's group lists.
     *
     * [kind] is [GroupKind]: artists, albums, artist+album pairs, genres, years.
     * The whole list comes back in one call: they are a few hundred to a couple
     * of thousand rows, and paging a list the user scrolls in one gesture would
     * cost more in round trips than it saves in memory.
     */
    suspend fun groups(kind: Int): List<LibraryGroup> = withContext(dispatcher) {
        if (handle == 0L) return@withContext emptyList()
        val flat = NativeBridge.nativeLibraryGroups(handle, kind)
        val result = ArrayList<LibraryGroup>(flat.size / GROUP_STRIDE)
        var index = 0
        while (index + GROUP_STRIDE <= flat.size) {
            result += LibraryGroup(
                id = flat[index].toLongOrNull() ?: 0L,
                name = flat[index + 1],
                detail = flat[index + 2],
                trackCount = flat[index + 3].toIntOrNull() ?: 0,
                detailId = flat[index + 4].toLongOrNull() ?: 0L,
            )
            index += GROUP_STRIDE
        }
        result
    }

    /**
     * Sets one track's rating, 0..5 (0 clears it).  Returns null on success and
     * the reason on failure.
     */
    suspend fun setRating(trackId: Long, rating: Int): String? = withContext(dispatcher) {
        if (handle == 0L) return@withContext "曲库还没打开"
        NativeBridge.nativeLibrarySetRating(handle, trackId, rating).ifEmpty { null }
    }

    // --- Playlists --------------------------------------------------------

    suspend fun playlists(): List<PlaylistSummary> = withContext(dispatcher) {
        if (handle == 0L) return@withContext emptyList()
        val flat = NativeBridge.nativePlaylists(handle)
        val result = ArrayList<PlaylistSummary>(flat.size / PLAYLIST_STRIDE)
        var index = 0
        while (index + PLAYLIST_STRIDE <= flat.size) {
            result += PlaylistSummary(
                uid = flat[index],
                name = flat[index + 1],
                itemCount = flat[index + 2].toIntOrNull() ?: 0,
            )
            index += PLAYLIST_STRIDE
        }
        result
    }

    suspend fun playlistItems(playlistUid: String): List<PlaylistEntry> = withContext(dispatcher) {
        if (handle == 0L) return@withContext emptyList()
        val flat = NativeBridge.nativePlaylistItems(handle, playlistUid)
        val result = ArrayList<PlaylistEntry>(flat.size / PLAYLIST_ITEM_STRIDE)
        var index = 0
        while (index + PLAYLIST_ITEM_STRIDE <= flat.size) {
            result += PlaylistEntry(
                itemUid = flat[index],
                trackId = flat[index + 1].toLongOrNull() ?: 0L,
                path = flat[index + 2],
                title = flat[index + 3],
                artist = flat[index + 4],
                album = flat[index + 5],
                durationMs = flat[index + 6].toLongOrNull() ?: 0L,
            )
            index += PLAYLIST_ITEM_STRIDE
        }
        result
    }

    suspend fun createPlaylist(name: String): String? = withContext(dispatcher) {
        if (handle == 0L) return@withContext "曲库还没打开"
        NativeBridge.nativePlaylistCreate(handle, name).ifEmpty { null }
    }

    suspend fun renamePlaylist(playlistUid: String, name: String): String? =
        withContext(dispatcher) {
            if (handle == 0L) return@withContext "曲库还没打开"
            NativeBridge.nativePlaylistRename(handle, playlistUid, name).ifEmpty { null }
        }

    suspend fun deletePlaylist(playlistUid: String): String? = withContext(dispatcher) {
        if (handle == 0L) return@withContext "曲库还没打开"
        NativeBridge.nativePlaylistDelete(handle, playlistUid).ifEmpty { null }
    }

    /**
     * Appends paths to a playlist, returning how many were added.
     *
     * A negative return means the store refused the whole call; callers treat
     * that as a failure rather than as "nothing added", because the two have
     * different causes and only one of them is normal.
     */
    suspend fun addPlaylistPaths(playlistUid: String, paths: List<String>): Int =
        withContext(dispatcher) {
            if (handle == 0L) return@withContext -1
            NativeBridge.nativePlaylistAddPaths(handle, playlistUid, paths.toTypedArray())
        }

    suspend fun removePlaylistItem(itemUid: String): String? = withContext(dispatcher) {
        if (handle == 0L) return@withContext "曲库还没打开"
        NativeBridge.nativePlaylistRemoveItem(handle, itemUid).ifEmpty { null }
    }

    // --- Play queue -------------------------------------------------------

    suspend fun queueEntries(): List<QueueEntry> = withContext(dispatcher) {
        if (handle == 0L) return@withContext emptyList()
        val flat = NativeBridge.nativeQueueEntries(handle)
        val result = ArrayList<QueueEntry>(flat.size / QUEUE_STRIDE)
        var index = 0
        while (index + QUEUE_STRIDE <= flat.size) {
            result += QueueEntry(
                uid = flat[index],
                path = flat[index + 1],
                origin = flat[index + 2],
                trackId = flat[index + 3].toLongOrNull() ?: 0L,
                title = flat[index + 4],
                artist = flat[index + 5],
                album = flat[index + 6],
                durationMs = flat[index + 7].toLongOrNull() ?: 0L,
                fingerprint = flat[index + 8],
                workKey = flat[index + 9],
            )
            index += QUEUE_STRIDE
        }
        result
    }

    // --- Play stats -------------------------------------------------------

    suspend fun statsTotals(): PlayTotals = withContext(dispatcher) {
        if (handle == 0L) return@withContext PlayTotals(0L, 0L, 0L)
        val raw = NativeBridge.nativeStatsTotals(handle)
        if (raw.size < 3) return@withContext PlayTotals(0L, 0L, 0L)
        PlayTotals(playedMs = raw[0], playCount = raw[1], songCount = raw[2])
    }

    suspend fun statsTop(limit: Int): List<PlayTopEntry> = withContext(dispatcher) {
        if (handle == 0L) return@withContext emptyList()
        val flat = NativeBridge.nativeStatsTop(handle, limit)
        val result = ArrayList<PlayTopEntry>(flat.size / TOP_STRIDE)
        var index = 0
        while (index + TOP_STRIDE <= flat.size) {
            result += PlayTopEntry(
                statsKey = flat[index],
                title = flat[index + 1],
                artist = flat[index + 2],
                playCount = flat[index + 3].toLongOrNull() ?: 0L,
                lastPlayedAtMs = flat[index + 4].toLongOrNull() ?: 0L,
            )
            index += TOP_STRIDE
        }
        result
    }

    suspend fun statsHistory(offset: Int, limit: Int): List<PlayHistoryEntry> =
        withContext(dispatcher) {
            if (handle == 0L) return@withContext emptyList()
            val flat = NativeBridge.nativeStatsHistory(handle, offset, limit)
            val result = ArrayList<PlayHistoryEntry>(flat.size / HISTORY_STRIDE)
            var index = 0
            while (index + HISTORY_STRIDE <= flat.size) {
                result += PlayHistoryEntry(
                    uid = flat[index],
                    fingerprint = flat[index + 1],
                    workKey = flat[index + 2],
                    playedAtMs = flat[index + 3].toLongOrNull() ?: 0L,
                    playedMs = flat[index + 4].toLongOrNull() ?: 0L,
                    durationMs = flat[index + 5].toLongOrNull() ?: 0L,
                    endReason = flat[index + 6].toIntOrNull() ?: 0,
                    title = flat[index + 7],
                    artist = flat[index + 8],
                    source = flat[index + 9],
                    counted = flat[index + 10] == "1",
                )
                index += HISTORY_STRIDE
            }
            result
        }

    suspend fun statsHistoryCount(): Int = withContext(dispatcher) {
        if (handle == 0L) return@withContext 0
        NativeBridge.nativeStatsHistoryCount(handle)
    }

    /**
     * Records one finished play.
     *
     * Returns null on success and the reason on failure.  A failure here is not
     * worth interrupting playback for -- it is logged into the state's error
     * field only by the caller that cares (the settings screen), while the player
     * ignores it: a track that played but was not counted is a smaller problem
     * than a dialog over the music.
     */
    suspend fun recordPlay(
        fingerprint: String,
        workKey: String,
        title: String,
        artist: String,
        playedAtMs: Long,
        playedMs: Long,
        durationMs: Long,
        endReason: Int,
        thresholdPercent: Int = PLAY_COUNT_THRESHOLD_PERCENT,
    ): String? = withContext(dispatcher) {
        if (handle == 0L) return@withContext "曲库还没打开"
        NativeBridge.nativeStatsRecord(
            handle,
            fingerprint,
            workKey,
            title,
            artist,
            PLAY_SOURCE_QUEUE,
            playedAtMs,
            playedMs,
            durationMs,
            endReason,
            thresholdPercent,
        ).ifEmpty { null }
    }

    suspend fun deleteHistoryEntry(uid: String): String? = withContext(dispatcher) {
        if (handle == 0L) return@withContext "曲库还没打开"
        NativeBridge.nativeStatsDeleteHistory(handle, uid).ifEmpty { null }
    }

    // --- Playback service handle ------------------------------------------

    /**
     * Opens a second, smaller handle holding the settings, play-stats and play
     * queue stores.
     *
     * The playback service runs in a process that outlives every screen: it needs
     * to write play records and to keep the queue, and nothing else.  Opening the
     * full library handle there would mean seven `open()` calls and a second set
     * of SQLite connections for three stores, so this handle is the narrow one.
     * It is independent of [handle] and may be open at the same time.
     *
     * @return null on success, or the engine's error message.
     */
    suspend fun openStats(): String? = withContext(dispatcher) {
        if (closed.get()) return@withContext "library is closed"
        if (serviceHandle != 0L) return@withContext null
        serviceHandle = try {
            NativeBridge.nativeStatsOpen(databaseFile.absolutePath)
        } catch (failure: IllegalStateException) {
            return@withContext failure.message ?: "播放统计打不开"
        }
        if (serviceHandle == 0L) "播放统计打不开" else null
    }

    /**
     * Share of a track that has to play for it to count, 0-100.
     *
     * Read from the library's own setting so both ends agree on what "played"
     * means; falls back to the same default the desktop uses.
     */
    suspend fun playCountThreshold(): Int = withContext(dispatcher) {
        if (serviceHandle == 0L) return@withContext PLAY_COUNT_THRESHOLD_PERCENT
        NativeBridge.nativeStatsThreshold(serviceHandle)
    }

    /**
     * Writes one finished play without making the caller wait.
     *
     * Fire and forget by design: the player calls this from its teardown path and
     * must not block on a disk write there, and a lost row is a smaller problem
     * than a stutter at the end of every track.
     */
    fun recordPlayAsync(record: RecordedPlay) {
        if (serviceHandle == 0L) return
        if (closed.get()) return
        executor.execute {
            try {
                // Read the threshold now rather than closing over a constant: it
                // is a user setting (`library.play_count_threshold`, T-D03), and
                // the desktop reads it at write time too.  Hard-coding 50 here
                // would mean the two platforms disagree about what "played" means
                // the moment anyone changes the setting.
                val threshold = NativeBridge.nativeStatsThreshold(serviceHandle)
                NativeBridge.nativeStatsRecord(
                    serviceHandle,
                    record.fingerprint,
                    record.workKey,
                    record.title,
                    record.artist,
                    PLAY_SOURCE_QUEUE,
                    record.playedAtMs,
                    record.playedMs,
                    record.durationMs,
                    record.endReason,
                    threshold,
                )
            } catch (ignored: Exception) {
                // The handle may have been closed between the check and the call.
            }
        }
    }

    /**
     * Replaces the saved queue with what the player is holding.
     *
     * Fire and forget, like [recordPlayAsync]: the caller is the player's own
     * state-change path and must not wait on a disk write there.
     *
     * @param paths filesystem path per entry, in queue order.
     * @param trackIds library track id per entry, 0 when unknown.
     * @param currentIndex which entry is playing, -1 for none.
     */
    fun saveQueueAsync(paths: List<String>, trackIds: List<Long>, currentIndex: Int) {
        if (serviceHandle == 0L) return
        if (closed.get()) return
        // An empty list is not "nothing to do": it means the queue was cleared, and
        // skipping the write would leave the previous rows on the screen forever.
        executor.execute {
            try {
                val rows = ArrayList<String>(paths.size * QUEUE_SAVE_STRIDE)
                paths.forEachIndexed { index, path ->
                    rows.add(path)
                    rows.add(trackIds.getOrElse(index) { 0L }.toString())
                    rows.add(QUEUE_ORIGIN_USER)
                }
                NativeBridge.nativeQueueSave(
                    serviceHandle,
                    rows.toTypedArray(),
                    currentIndex,
                )
            } catch (ignored: Exception) {
                // The handle may have been closed between the check and the call.
            }
        }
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
            kotlinx.coroutines.runBlocking {
                closeLibrary()
                if (serviceHandle != 0L) {
                    val closing = serviceHandle
                    serviceHandle = 0L
                    NativeBridge.nativeStatsClose(closing)
                }
            }
        } catch (ignored: Exception) {
        }
        executor.shutdown()
    }

    private companion object {
        const val DATABASE_NAME = "playlists.db"
        const val TRACK_STRIDE = 18
        const val GROUP_STRIDE = 5
        const val FOLDER_STRIDE = 2
        const val FOLDER_ENTRY_STRIDE = 4
        const val PROGRESS_STRIDE = 8
        const val RESULT_STRIDE = 8
        const val PLAYLIST_STRIDE = 5
        const val PLAYLIST_ITEM_STRIDE = 8
        const val QUEUE_STRIDE = 10
        const val QUEUE_SAVE_STRIDE = 3

        /** Queue entries the user put there; the only origin this end writes. */
        const val QUEUE_ORIGIN_USER = "user"
        const val TOP_STRIDE = 5
        const val HISTORY_STRIDE = 11

        /** Where a play record came from; the desktop uses the same word. */
        const val PLAY_SOURCE_QUEUE = "queue"

        /**
         * Share of a track that has to play for it to count towards the totals.
         *
         * 50 % is the desktop's default (`kDefaultPlayCountThreshold`), and the
         * two ends read the same number so that a song counts the same on both.
         * The store decides what to do with it; this is only the value to ask
         * for.
         */
        const val PLAY_COUNT_THRESHOLD_PERCENT = 50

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
