// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui

import android.app.Application
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.musicplayer3.audio.LibraryFolder
import com.musicplayer3.audio.LibraryRepository
import com.musicplayer3.audio.LibraryTrack
import com.musicplayer3.audio.ScanProgress
import com.musicplayer3.audio.ScanResult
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
            _state.update { it.copy(folders = folders) }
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

    private suspend fun loadFirstPage() {
        _state.update { it.copy(loading = true) }
        loadPage(offset = 0)
    }

    private suspend fun loadPage(offset: Int) {
        // The search text is read once and carried through: if the user types
        // while a page is in flight, the answer that arrives belongs to a filter
        // that no longer exists, and appending it would mix two result sets.
        val search = _state.value.searchText
        if (offset > 0) {
            _state.update { it.copy(loadingMore = true) }
        }
        val page = repository.tracks(search = search, offset = offset, limit = PAGE_SIZE)
        val total = repository.trackCount(search = search)
        _state.update { current ->
            if (current.searchText != search) return@update current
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
