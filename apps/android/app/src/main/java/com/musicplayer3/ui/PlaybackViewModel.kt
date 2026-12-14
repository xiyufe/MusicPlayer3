// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui

import android.app.Application
import android.net.Uri
import android.os.Bundle
import android.provider.OpenableColumns
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import androidx.media3.common.MediaItem
import androidx.media3.common.MediaMetadata
import androidx.media3.common.Player
import com.musicplayer3.audio.EXTRA_FINGERPRINT
import com.musicplayer3.audio.EXTRA_RATING
import com.musicplayer3.audio.EXTRA_TRACK_ID
import com.musicplayer3.audio.EXTRA_WORK_KEY
import com.musicplayer3.audio.LibraryTrack
import com.musicplayer3.audio.NativePlayer
import com.musicplayer3.audio.PlayableEntry
import com.musicplayer3.audio.asPlayable
import com.musicplayer3.audio.compactPlayable
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

/**
 * Everything the playback screen shows, as one immutable value.
 *
 * A single state object rather than a dozen `mutableStateOf` fields: the screen
 * has exactly one shape, and letting each field update independently is how
 * "playing" and "position" end up disagreeing for a frame.
 */
data class PlaybackUiState(
    val title: String = "",
    val isOpen: Boolean = false,
    val isPlaying: Boolean = false,
    val positionSeconds: Double = 0.0,
    val durationSeconds: Double = 0.0,
    val error: String? = null,
    val busy: Boolean = false,
    /** True when the native engine was built without any decoder. */
    val noDecoder: Boolean = false,
    /**
     * True when playback ran off the end of the file.
     *
     * Worth carrying separately from [isPlaying]: both "paused" and "finished"
     * report `isPlaying == false`, but pressing play means two different things.
     * From finished it restarts the track from zero, so the button has to look
     * like "play again" rather than like "resume".
     */
    val ended: Boolean = false,
    /**
     * The queue position as "3 of 12".  Both come from the session rather than
     * from the screen, so they stay right when the service advances to the next
     * track while no screen is watching.
     */
    val queueIndex: Int = 0,
    val queueSize: Int = 0,
    /**
     * Which track is playing, so the screen can rate it.
     *
     * Carried through the media item's extras rather than kept in a field here:
     * the queue lives in the service and can advance on its own, and a screen
     * field would go stale the first time a track ended with the phone in a
     * pocket.
     */
    val trackId: Long = 0L,
    /** 0..5, 0 meaning unrated. */
    val rating: Int = 0,
    val repeatMode: Int = Player.REPEAT_MODE_OFF,
    val shuffle: Boolean = false,
    /**
     * Seconds left on the sleep timer, or 0 when it is off.
     *
     * Owned by this ViewModel rather than by the service: the timer is a promise
     * to the user about this listening session, and the screen that made the
     * promise is the one that shows the countdown.  It pauses playback when it
     * expires; it does not stop the service, because "stop playing in 30 minutes"
     * should leave the notification's play button working.
     */
    val sleepSeconds: Int = 0,
) {
    val progress: Float
        get() = if (durationSeconds > 0.0) {
            (positionSeconds / durationSeconds).coerceIn(0.0, 1.0).toFloat()
        } else {
            0f
        }
}

/**
 * The screen's side of playback.
 *
 * Note what is *not* here any more: the player.  It moved into
 * [com.musicplayer3.audio.PlaybackService] on purpose -- a ViewModel is destroyed
 * with its screen, and a music player that stops when you switch apps is not a
 * music player.  This class now only holds a [PlaybackConnection] to the service
 * and polls it for the position readout.
 *
 * The ticker survives for one reason: Media3 does not dispatch position changes,
 * so something has to ask.  20 Hz rather than per-frame 60 because the readout is
 * a whole-second text field; more frequent updates would only cost power.
 */
class PlaybackViewModel(application: Application) : AndroidViewModel(application) {

    private val connection = PlaybackConnection(application)

    private val _state = MutableStateFlow(
        PlaybackUiState(noDecoder = NativePlayer.supportedExtensions.isEmpty()),
    )
    val state: StateFlow<PlaybackUiState> = _state.asStateFlow()

    private var ticker: Job? = null
    private var sleepJob: Job? = null

    init {
        connection.connect()
        // Mirror the connection's state into this ViewModel's flow.  Two flows
        // would mean the screen has to collect both and decide which wins; one
        // owner of the state is simpler, and the connection is that owner.
        viewModelScope.launch {
            connection.state.collect { latest ->
                _state.update { current ->
                    latest.copy(
                        noDecoder = latest.noDecoder ||
                            NativePlayer.supportedExtensions.isEmpty(),
                        // Fields this ViewModel owns rather than the session are
                        // not in `latest`, so copying it wholesale would reset
                        // them on every position tick -- the heart the user just
                        // pressed would blink back to its old value 20 times a
                        // second.  Keep the local value while the track is the
                        // same, and take the session's when the track changes.
                        rating = if (latest.trackId == current.trackId) {
                            current.rating
                        } else {
                            latest.rating
                        },
                        sleepSeconds = current.sleepSeconds,
                    )
                }
            }
        }
        startTicker()
    }

    /**
     * Sends [uri] to the service and plays it.
     *
     * No copy, no descriptor juggling: the service opens the `content://` URI
     * through the resolver itself.  What this method still does is read the
     * display name, because only the app has the resolver permission to translate
     * a document id into a human title.
     */
    fun openUri(uri: Uri, title: String? = null, artist: String? = null) {
        // A library row already knows the real title and artist; only a file
        // picked through SAF needs the display name looked up.  Passing them in
        // rather than re-reading tags here keeps one reader for tags (the
        // scanner) and means the row and the player never disagree about what
        // is playing.
        val name = title?.takeIf { it.isNotBlank() } ?: displayName(uri)
        val metadata = MediaMetadata.Builder()
            .setTitle(name)
            .setIsPlayable(true)
        if (!artist.isNullOrBlank()) metadata.setArtist(artist)
        val item = MediaItem.Builder()
            .setUri(uri)
            .setMediaMetadata(metadata.build())
            .build()
        connection.play(item)
    }

    /**
     * Plays the whole [tracks] list starting at [startIndex].
     *
     * This is the difference between "play this song" and "play this album": the
     * library screen shows a list, so tapping a row has to mean "start here and
     * keep going".  Sending one item at a time would make the queue one track
     * Plays a list of [PlayableEntry] from [startIndex].
     *
     * The single entry point every list uses: a track table, a playlist, the saved
     * queue and the history all arrive here, so "what happens when I tap a row" has
     * one answer rather than four.  Rows without a path are dropped first, and the
     * index is recomputed against what is left -- see [compactPlayable].
     */
    fun playQueue(entries: List<PlayableEntry>, startIndex: Int) {
        val (playable, index) = compactPlayable(entries, startIndex)
        if (playable.isEmpty() || index < 0) return
        val items = playable.map { entry -> mediaItemFor(entry) }
        connection.playQueue(items, index)
    }

    fun playNext() = connection.seekToNext()

    fun playPrevious() = connection.seekToPrevious()

    fun cycleRepeatMode() {
        val next = when (state.value.repeatMode) {
            Player.REPEAT_MODE_OFF -> Player.REPEAT_MODE_ALL
            Player.REPEAT_MODE_ALL -> Player.REPEAT_MODE_ONE
            else -> Player.REPEAT_MODE_OFF
        }
        connection.setRepeatMode(next)
    }

    fun toggleShuffle() = connection.setShuffle(!state.value.shuffle)

    /**
     * Updates the heart count of the track now playing.
     *
     * The session's state carries the rating it started with, so this mirrors the
     * new value locally -- the write itself belongs to the library, which owns
     * the table (see `LibraryViewModel.setRatingById`).
     */
    fun setRating(rating: Int) {
        _state.value = _state.value.copy(rating = rating.coerceIn(0, 5))
    }

    private fun mediaItemFor(entry: PlayableEntry): MediaItem {
        val metadata = MediaMetadata.Builder()
            .setTitle(entry.displayTitle)
            .setIsPlayable(true)
            .setExtras(Bundle().apply {
                putLong(EXTRA_TRACK_ID, entry.trackId)
                putInt(EXTRA_RATING, entry.rating)
                putString(EXTRA_FINGERPRINT, entry.fingerprint)
                putString(EXTRA_WORK_KEY, entry.workKey)
            })
        if (entry.artist.isNotBlank()) metadata.setArtist(entry.artist)
        if (entry.album.isNotBlank()) metadata.setAlbumTitle(entry.album)
        return MediaItem.Builder()
            .setMediaId(entry.trackId.toString())
            .setUri(Uri.fromFile(java.io.File(entry.path)))
            .setMediaMetadata(metadata.build())
            .build()
    }

    fun togglePlayPause() = connection.togglePlayPause()

    /**
     * Starts or clears the sleep timer.
     *
     * [minutes] of 0 cancels.  Implemented as a coroutine that sleeps rather than
     * as a wall-clock deadline: the phone may doze, and a coroutine that resumes
     * late is late by seconds, whereas a deadline compared against
     * `System.currentTimeMillis()` after a doze fires the moment the phone wakes
     * up -- which is worse, because it pauses music the user is listening to.
     */
    fun setSleepTimer(minutes: Int) {
        sleepJob?.cancel()
        if (minutes <= 0) {
            _state.update { it.copy(sleepSeconds = 0) }
            return
        }
        _state.update { it.copy(sleepSeconds = minutes * 60) }
        sleepJob = viewModelScope.launch {
            var remaining = minutes * 60
            while (remaining > 0 && isActive) {
                delay(1000L)
                remaining -= 1
                _state.update { it.copy(sleepSeconds = remaining) }
            }
            if (remaining <= 0) {
                connection.pause()
            }
        }
    }

    fun seekToFraction(fraction: Float) = connection.seekToFraction(fraction)

    fun dismissError() = connection.dismissError()

    private fun startTicker() {
        ticker?.cancel()
        ticker = viewModelScope.launch {
            while (isActive) {
                delay(TICK_INTERVAL_MS)
                connection.refreshPosition()
            }
        }
    }

    private fun displayName(uri: Uri): String {
        val context = getApplication<Application>()
        val name = context.contentResolver.query(uri, null, null, null, null)?.use { cursor ->
            val index = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
            if (index >= 0 && cursor.moveToFirst()) cursor.getString(index) else null
        }
        return name ?: uri.lastPathSegment ?: "未知文件"
    }

    override fun onCleared() {
        super.onCleared()
        ticker?.cancel()
        // Release the controller, not the player: the service owns playback and
        // must keep running.  Closing it here is what made the old build stop
        // playing when the screen went away.
        connection.release()
    }

    private companion object {
        const val TICK_INTERVAL_MS = 50L
    }
}
