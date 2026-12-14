// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui

import android.app.Application
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.musicplayer3.audio.FolderRow
import com.musicplayer3.audio.LibraryFolder
import com.musicplayer3.audio.LibraryGroup
import com.musicplayer3.audio.LibraryRepository
import com.musicplayer3.audio.LibraryTrack
import com.musicplayer3.audio.PlayTopEntry
import com.musicplayer3.audio.PlayTotals
import com.musicplayer3.audio.PlaylistEntry
import com.musicplayer3.audio.PlaylistSummary
import com.musicplayer3.audio.QueueEntry
import com.musicplayer3.audio.ScanProgress
import com.musicplayer3.audio.ScanResult
import com.musicplayer3.audio.TrackQuery
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

/**
 * Everything the library screen shows, as one immutable value.
 *
 * Same reasoning as [PlaybackUiState]: a screen has one shape, and letting
 * `tracks`, `total` and `loading` change independently is how the list ends up
 * claiming to have more rows than it can scroll to.
 */
data class LibraryUiState(
    val folders: List<LibraryFolder> = emptyList(),
    val tracks: List<LibraryTrack> = emptyList(),
    val total: Int = 0,
    /** True until the first page has been read, so the empty state does not flash. */
    val loading: Boolean = true,
    /** True while another page is in flight; the footer spinner, not the whole screen. */
    val loadingMore: Boolean = false,
    val scan: ScanProgress? = null,
    val lastScan: ScanResult? = null,
    val error: String? = null,
    /**
     * What the search field currently holds.  The track list is filtered by it,
     * so this is state and not just widget text: the header's "12 / 34" and the
     * empty state both depend on it.
     */
    val searchText: String = "",
    /**
     * The category being listed: everything, one artist, one album, one genre,
     * one folder, and so on.  Kept apart from [searchText] because search is a
     * predicate on top of the category, not a category of its own.
     */
    val query: TrackQuery = TrackQuery.ALL,
    /** The artist / album / genre / year lists, loaded on demand. */
    val groups: List<LibraryGroup> = emptyList(),
    /** Which [GroupKind] [groups] holds, or -1 when no list is open. */
    val groupKind: Int = -1,
    val groupsLoading: Boolean = false,
    /** Saved playlists, read when the playlist row is opened. */
    val playlists: List<PlaylistSummary> = emptyList(),
    /** Contents of the playlist named by [openPlaylistUid]. */
    val playlistEntries: List<PlaylistEntry> = emptyList(),
    val openPlaylistUid: String = "",
    val openPlaylistName: String = "",
    /** The saved play queue, read when its row is opened. */
    val queue: List<QueueEntry> = emptyList(),
    /**
     * The folder the hierarchy screen is showing, or "" at the top.
     *
     * The top is the checked library folders that are not inside another checked
     * one, not the storage root: the whole screen is a reading of the library, and
     * the storage root is where the folders came from.
     */
    val folderPath: String = "",
    /** The top of the hierarchy, kept while drilled down so back knows the edge. */
    val folderRoots: List<FolderRow> = emptyList(),
    /** Subfolders of [folderPath], or the roots when it is empty. */
    val folderRows: List<FolderRow> = emptyList(),
    /**
     * Tracks whose file sits directly in [folderPath].
     *
     * What the screen lists and what tapping a file plays: a subfolder's music is
     * reached by opening it, so it is not part of this folder's own rows nor of
     * the queue tapping a row builds.
     */
    val folderFiles: List<LibraryTrack> = emptyList(),
    val folderLoading: Boolean = false,
    /** The newest plays, resolved against the library, in history order. */
    val historyRows: List<HistoryRow> = emptyList(),
    /** One of the side lists is being read. */
    val sideListLoading: Boolean = false,
    /**
     * Where the library is: the last element is the screen on show.
     *
     * A stack rather than a single value because back has to know what came
     * before -- from an artist's tracks it is that artist, from the artist list
     * it is the category list.
     */
    val routes: List<LibraryRoute> = listOf(LibraryRoute.Home),
    /** Library-wide listening totals, read when the stats screen opens. */
    val totals: PlayTotals? = null,
    /** The most played tracks, newest first by play count. */
    val topEntries: List<PlayTopEntry> = emptyList(),
    val statsLoading: Boolean = false,
) {
    /** No folders at all is a different screen from "folders but no tracks". */
    val hasFolders: Boolean get() = folders.any { it.checked }

    val scanning: Boolean get() = scan?.running == true
}

/**
 * The library screen's state holder.
 *
 * Holds a [LibraryRepository] rather than the native handle, because the handle
 * must only ever be touched from the repository's own thread -- see the comment
 * there.  This class is free to run on the main thread as long as it only awaits
 * the repository's suspend functions.
 */
class LibraryViewModel(application: Application) : AndroidViewModel(application) {

    private val repository = LibraryRepository(application)

    private val _state = MutableStateFlow(LibraryUiState())
    val state: StateFlow<LibraryUiState> = _state.asStateFlow()

    private var progressTicker: Job? = null
    private var searchJob: Job? = null

    init {
        viewModelScope.launch {
            val failure = repository.open()
            if (failure != null) {
                _state.update { it.copy(loading = false, error = failure) }
                return@launch
            }
            refreshFolders()
            loadFirstPage()
        }
    }

    /**
     * Re-reads the track list from the top.
     *
     * Every mutation (a scan finishing, a folder being checked) invalidates the
     * page boundaries: track ids shift, and a row that was on page two may now be
     * on page one.  Re-reading from zero is cheap -- one query for 200 rows -- and
     * is the only version that cannot show a duplicate.
     */
    fun reload() {
        viewModelScope.launch { loadFirstPage() }
    }

    /** Reads the next page.  No-op while one is already in flight or at the end. */
    fun loadMore() {
        val snapshot = _state.value
        if (snapshot.loading || snapshot.loadingMore) return
        if (snapshot.tracks.size >= snapshot.total) return
        viewModelScope.launch { loadPage(offset = snapshot.tracks.size) }
    }

    fun refreshFolders() {
        viewModelScope.launch {
            val folders = repository.folders()
            val roots = repository.folderRoots()
            _state.update {
                it.copy(
                    folders = folders,
                    folderRoots = roots,
                    // The top screen is showing the roots themselves, so a scan
                    // that just finished has to move its counts too.
                    folderRows = if (it.folderPath.isEmpty()) roots else it.folderRows,
                )
            }
        }
    }

    /**
     * Checks or unchecks a folder.
     *
     * Checking a folder unchecks every folder beneath it on the native side --
     * a rule the tree shows as a half-checked parent.  The list is re-read after
     * the write for that reason: the row the user tapped is not the only one that
     * changed.
     */
    fun setFolder(path: String, checked: Boolean) {
        viewModelScope.launch {
            val failure = repository.setFolder(path, checked)
            if (failure != null) {
                _state.update { it.copy(error = failure) }
                return@launch
            }
            refreshFolders()
        }
    }

    fun addFolder(path: String) {
        setFolder(path, checked = true)
    }

    /** Subdirectories of [path], for the folder picker. */
    suspend fun directories(path: String): List<String> = repository.directories(path)

    // --- Folder hierarchy -------------------------------------------------

    /**
     * Opens one level of the hierarchy; empty means the top.
     *
     * Clearing the rows before reading them is not just politeness to the eye:
     * the file list and the folder list answer different questions, and showing
     * the previous folder's files under the new folder's name for one frame is a
     * lie about which music is where.
     */
    fun openFolder(path: String = "") {
        _state.update {
            it.copy(
                folderPath = path,
                folderRows = emptyList(),
                folderFiles = emptyList(),
                folderLoading = true,
            )
        }
        viewModelScope.launch { loadFolder(path) }
    }

    private suspend fun loadFolder(path: String) {
        val rows =
            if (path.isEmpty()) repository.folderRoots() else repository.subfolders(path)
        val files =
            if (path.isEmpty()) emptyList() else repository.allTracks(TrackQuery.folderOnly(path))
        _state.update { current ->
            // Same token check as the group list: a second tap while this was in
            // flight must not have its rows replaced by the answer to the first.
            if (current.folderPath != path) return@update current
            current.copy(folderRows = rows, folderFiles = files, folderLoading = false)
        }
    }

    /**
     * Goes up one level, never above the top of the hierarchy.
     *
     * The top is not a folder on disk, it is the list of roots: a folder whose
     * parent is not inside any checked folder is a root, and going up from it
     * means going back to that list.
     */
    fun folderUp() {
        val path = _state.value.folderPath
        if (path.isEmpty()) return
        val roots = _state.value.folderRoots.map { it.path }
        val parent = path.substringBeforeLast('/', "")
        val inside = roots.any { parent == it || parent.startsWith("$it/") }
        openFolder(if (parent.isEmpty() || !inside) "" else parent)
    }

    /**
     * Starts a scan and polls it until it finishes.
     *
     * Polling rather than a callback because the native progress function is
     * invoked on the scanning thread, and calling back into the JVM from there
     * would need `AttachCurrentThread` plus a way to keep the JVM object alive
     * across it.  A 200 ms snapshot read is a few microseconds and needs none of
     * that.
     */
    fun startScan() {
        if (_state.value.scanning) return
        viewModelScope.launch {
            val failure = repository.startScan()
            if (failure != null) {
                _state.update { it.copy(error = failure) }
                return@launch
            }
            _state.update { it.copy(scan = IDLE_SCAN, lastScan = null) }
            progressTicker?.cancel()
            progressTicker = viewModelScope.launch {
                while (isActive) {
                    val progress = repository.progress()
                    _state.update { it.copy(scan = progress) }
                    if (!progress.running) break
                    delay(PROGRESS_INTERVAL_MS)
                }
                // The scan stopped: read why, then the outcome.  A cancelled scan
                // reports `cancelled = true` and its counts are still worth
                // showing -- "0 new files" after a cancel is not a fact about the
                // library.
                val progress = repository.progress()
                val result = repository.result()
                val failure = repository.scanError()
                _state.update {
                    it.copy(
                        scan = progress.copy(running = false),
                        lastScan = result,
                        error = failure ?: it.error,
                    )
                }
                loadFirstPage()
                refreshFolders()
            }
        }
    }

    fun cancelScan() {
        viewModelScope.launch { repository.cancelScan() }
    }

    fun dismissError() {
        _state.update { it.copy(error = null) }
    }

    /**
     * Types into the search field.
     *
     * Debounced, because every keystroke is a SQL query over 1600 rows plus the
     * `tracks_search` join; at 150 ms a fast typist still gets one query per
     * word rather than one per letter.  The previous pending job is cancelled so
     * the list does not flicker through the prefixes of the word being typed.
     */
    fun setSearchText(text: String) {
        _state.update { it.copy(searchText = text) }
        searchJob?.cancel()
        searchJob = viewModelScope.launch {
            delay(SEARCH_DEBOUNCE_MS)
            loadFirstPage()
        }
    }

    fun clearSearch() {
        searchJob?.cancel()
        _state.update { it.copy(searchText = "") }
        viewModelScope.launch { loadFirstPage() }
    }

    /**
     * Switches the track list to another category: one artist, one album, one
     * genre, one folder, or everything.
     *
     * The search text survives the switch on purpose -- searching is a predicate
     * on top of the category, and clearing it here would make "type a name, then
     * open an artist" throw away half the question.
     */
    fun showCategory(query: TrackQuery) {
        if (_state.value.query == query) return
        _state.update { it.copy(query = query) }
        viewModelScope.launch { loadFirstPage() }
    }

    // --- Navigation -------------------------------------------------------

    /**
     * Pushes one screen and loads whatever it needs.
     *
     * Each route knows what it costs to show: a track list reads a page, a group
     * list reads its rows, the folders screen reads the checkboxes.  Doing that
     * here rather than in a `LaunchedEffect` in the composable keeps the loading
     * out of the layout pass, where it would run again on every recomposition
     * that touches the route.
     */
    fun navigate(route: LibraryRoute) {
        if (_state.value.routes.lastOrNull() == route) return
        _state.update { it.copy(routes = it.routes + route) }
        when (route) {
            is LibraryRoute.Tracks -> showCategory(route.query)
            is LibraryRoute.Groups -> loadGroups(route.kind)
            is LibraryRoute.Folders -> openFolder(route.path)
            LibraryRoute.Playlists -> loadPlaylists()
            is LibraryRoute.PlaylistItems -> openPlaylist(route.uid, route.name)
            LibraryRoute.Queue -> loadQueue()
            LibraryRoute.History -> loadRecent()
            LibraryRoute.Home -> Unit
        }
    }

    /**
     * Pops one screen.
     *
     * The state of the screen below is still there -- the track list is not
     * re-read -- because going back is supposed to be free and instant.  Only
     * the group list is dropped, since a stale list of artists would be the one
     * thing that outlived the query it came from.
     */
    fun goBack() {
        val routes = _state.value.routes
        if (routes.size <= 1) return
        _state.update { it.copy(routes = routes.dropLast(1)) }
        if (routes.last() is LibraryRoute.Groups) clearGroups()
        if (routes.last() is LibraryRoute.PlaylistItems) closePlaylist()
        // The browser's rows belong to the folder it is showing, so going back
        // inside it has to re-read the parent -- unlike the track list, whose
        // state is still valid because it was never replaced.
        val target = routes[routes.size - 2]
        if (target is LibraryRoute.Folders) openFolder(target.path)
    }

    /** Back to the category list in one step, for the library tab being re-tapped. */
    fun popToHome() {
        if (_state.value.routes.size <= 1) return
        _state.update { it.copy(routes = listOf(LibraryRoute.Home)) }
        clearGroups()
        closePlaylist()
    }

    /** Back to the whole library, by title. */
    fun showAll() {
        showCategory(TrackQuery.ALL)
    }

    /**
     * Reads one of the group lists (artists, albums, genres, years, ...).
     *
     * These come back whole rather than paged: a few hundred to a couple of
     * thousand rows, scrolled in one gesture, and paging a list nobody reaches
     * the bottom of costs more in round trips than it saves in memory.
     */
    fun loadGroups(kind: Int) {
        _state.update { it.copy(groupKind = kind, groupsLoading = true, groups = emptyList()) }
        viewModelScope.launch {
            val groups = repository.groups(kind)
            _state.update { current ->
                // A second tap on another category while this one was in flight
                // must not have its list replaced by the answer to the first.
                if (current.groupKind != kind) return@update current
                current.copy(groups = groups, groupsLoading = false)
            }
        }
    }

    /** Leaves the group list without touching the track list. */
    fun clearGroups() {
        _state.update { it.copy(groupKind = -1, groups = emptyList(), groupsLoading = false) }
    }

    /**
     * Rates one track in place.
     *
     * The row is patched optimistically rather than re-reading the page: the
     * query is sorted by title, so a re-read would be identical, and the user is
     * looking at the heart they just pressed.  A failure reverts the row.
     */
    fun setRating(track: LibraryTrack, rating: Int) {
        val clamped = rating.coerceIn(0, 5)
        if (clamped == track.rating) return
        _state.update { current ->
            current.copy(
                tracks = current.tracks.map {
                    if (it.id == track.id) it.copy(rating = clamped) else it
                },
            )
        }
        viewModelScope.launch {
            val failure = repository.setRating(track.id, clamped)
            if (failure != null) {
                _state.update { current ->
                    current.copy(
                        tracks = current.tracks.map {
                            if (it.id == track.id) it.copy(rating = track.rating) else it
                        },
                        error = failure,
                    )
                }
            }
        }
    }

    /**
     * Rates one track by id, without needing the row.
     *
     * The home screen knows which track is playing (the session carries its id)
     * but not the `LibraryTrack` value the list holds, so it cannot go through
     * [setRating].  This is the same write with the row lookup done by id, and it
     * patches the list when the track happens to be on it.
     */
    fun setRatingById(trackId: Long, rating: Int) {
        if (trackId == 0L) return
        val clamped = rating.coerceIn(0, 5)
        _state.update { current ->
            current.copy(
                tracks = current.tracks.map {
                    if (it.id == trackId) it.copy(rating = clamped) else it
                },
            )
        }
        viewModelScope.launch {
            val failure = repository.setRating(trackId, clamped)
            if (failure != null) {
                _state.update { it.copy(error = failure) }
            }
        }
    }

    /**
     * Reads the saved playlists.
     *
     * Whole list, not paged: a user with two hundred playlists is already an
     * outlier, and the row is one tap deep.
     */
    fun loadPlaylists() {
        _state.update { it.copy(sideListLoading = true) }
        viewModelScope.launch {
            val playlists = repository.playlists()
            _state.update { it.copy(playlists = playlists, sideListLoading = false) }
        }
    }

    /** Reads the contents of one playlist and remembers which one is open. */
    fun openPlaylist(uid: String, name: String) {
        _state.update {
            it.copy(openPlaylistUid = uid, openPlaylistName = name, sideListLoading = true)
        }
        viewModelScope.launch {
            val entries = repository.playlistItems(uid)
            _state.update { current ->
                // A second tap on another playlist while this one was in flight
                // must not show the answer to the first.
                if (current.openPlaylistUid != uid) return@update current
                current.copy(playlistEntries = entries, sideListLoading = false)
            }
        }
    }

    /** Forgets the open playlist without touching the track list. */
    fun closePlaylist() {
        _state.update {
            it.copy(openPlaylistUid = "", openPlaylistName = "", playlistEntries = emptyList())
        }
    }

    /**
     * Creates an empty playlist.
     *
     * Adding tracks to it is a later round: the track row has no context menu
     * yet, and a playlist you can create but not fill is still more useful than
     * one you cannot create at all.
     */
    fun createPlaylist(name: String) {
        val trimmed = name.trim()
        if (trimmed.isEmpty()) return
        viewModelScope.launch {
            val failure = repository.createPlaylist(trimmed)
            if (failure != null) {
                _state.update { it.copy(error = failure) }
                return@launch
            }
            loadPlaylists()
        }
    }

    fun deletePlaylist(uid: String) {
        viewModelScope.launch {
            val failure = repository.deletePlaylist(uid)
            if (failure != null) {
                _state.update { it.copy(error = failure) }
                return@launch
            }
            _state.update { it.copy(playlists = it.playlists.filterNot { p -> p.uid == uid }) }
            if (_state.value.openPlaylistUid == uid) closePlaylist()
        }
    }

    /** Reads the saved play queue. */
    fun loadQueue() {
        _state.update { it.copy(sideListLoading = true) }
        viewModelScope.launch {
            val queue = repository.queueEntries()
            _state.update { it.copy(queue = queue, sideListLoading = false) }
        }
    }

    /**
     * Reads the newest plays.
     *
     * One page of history, not the whole table: "recently played" is a shortcut
     * back into what was on, and a shortcut that needs scrolling is a list.
     */
    fun loadRecent() {
        _state.update { it.copy(sideListLoading = true) }
        viewModelScope.launch {
            val recent = repository.statsHistory(offset = 0, limit = RECENT_LIMIT)
            // History is keyed by fingerprint and outlives the library: a track
            // the user deleted keeps its history row.  Resolving the page here
            // rather than at tap time means the list can show which rows are no
            // longer playable instead of failing when one is tapped.
            val fingerprints = recent.map { it.fingerprint }.filter { it.isNotBlank() }
            val resolved = repository.tracksByFingerprint(fingerprints)
            val byFingerprint = resolved.associateBy { it.fingerprint }
            val rows = recent.map { entry -> HistoryRow(entry, byFingerprint[entry.fingerprint]) }
            _state.update { it.copy(historyRows = rows, sideListLoading = false) }
        }
    }

    /**
     * Reads the listening totals and the most played list.
     *
     * Both come from the play statistics tables, which are written as plays
     * finish, so this is re-read every time the screen is shown rather than
     * cached: a stats screen that lies about the song you just finished is worse
     * than one that spends a few milliseconds reading two small tables.
     */
    fun loadStats() {
        _state.update { it.copy(statsLoading = true) }
        viewModelScope.launch {
            val totals = repository.statsTotals()
            val top = repository.statsTop(limit = TOP_LIMIT)
            _state.update { it.copy(totals = totals, topEntries = top, statsLoading = false) }
        }
    }

    /**
     * Every row of the list currently on screen, not just the pages read so far.
     *
     * Paging is a scrolling concern, not a playback one.  A header that says
     * "1642 首" and then plays 200 of them is a list lying about what it holds:
     * the queue built from a tap has to be the whole category, or the album runs
     * out halfway through.  So the full set is read in one query, against the same
     * filter and search text the list is showing.
     *
     * One query for a whole category is what the desktop does for an album or an
     * artist, and a few thousand rows is a fraction of a second on the library
     * thread.  A category large enough to make this hurt (a hundred thousand
     * tracks) would be paged for memory reasons anyway.
     */
    suspend fun allTracks(): List<LibraryTrack> {
        val snapshot = _state.value
        val query = snapshot.query.copy(search = snapshot.searchText)
        val total = repository.trackCount(query = query)
        if (total <= 0) return emptyList()
        return repository.tracks(query = query, offset = 0, limit = total)
    }

    private suspend fun loadFirstPage() {
        _state.update { it.copy(loading = true) }
        loadPage(offset = 0)
    }

    private suspend fun loadPage(offset: Int) {
        // The query is read once and carried through: if the user types or picks
        // another category while a page is in flight, the answer that arrives
        // belongs to a filter that no longer exists, and appending it would mix
        // two result sets.
        val query = _state.value.query.copy(search = _state.value.searchText)
        if (offset > 0) {
            _state.update { it.copy(loadingMore = true) }
        }
        val page = repository.tracks(query = query, offset = offset, limit = PAGE_SIZE)
        val total = repository.trackCount(query = query)
        _state.update { current ->
            if (current.searchText != query.search || current.query != query) return@update current
            current.copy(
                tracks = if (offset == 0) page else current.tracks + page,
                total = total,
                loading = false,
                loadingMore = false,
            )
        }
    }

    override fun onCleared() {
        super.onCleared()
        progressTicker?.cancel()
        // Blocks briefly: the native close cancels a running scan first rather
        // than waiting for it to finish, so this is a join of an idle thread.
        repository.close()
    }

    private companion object {
        const val PAGE_SIZE = 200
        const val PROGRESS_INTERVAL_MS = 200L
        const val SEARCH_DEBOUNCE_MS = 150L

        /** How many history rows the "recently played" row shows. */
        const val RECENT_LIMIT = 50

        /** How many rows the "most played" list shows, same as the desktop app. */
        const val TOP_LIMIT = 50

        val IDLE_SCAN = ScanProgress(
            phase = ScanProgress.PHASE_ENUMERATING,
            running = true,
            filesSeen = 0,
            filesDone = 0,
            newFiles = 0,
            renamedFiles = 0,
            updatedFiles = 0,
            missingFiles = 0,
        )
    }
}
