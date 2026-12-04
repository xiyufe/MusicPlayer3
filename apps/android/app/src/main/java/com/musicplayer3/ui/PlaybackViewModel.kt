// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui

import android.app.Application
import android.net.Uri
import android.provider.OpenableColumns
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import androidx.media3.common.MediaItem
import androidx.media3.common.MediaMetadata
import com.musicplayer3.audio.NativePlayer
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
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

    init {
        connection.connect()
        // Mirror the connection's state into this ViewModel's flow.  Two flows
        // would mean the screen has to collect both and decide which wins; one
        // owner of the state is simpler, and the connection is that owner.
        viewModelScope.launch {
            connection.state.collect { latest ->
                _state.value = latest.copy(
                    noDecoder = latest.noDecoder ||
                        NativePlayer.supportedExtensions.isEmpty(),
                )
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
    fun openUri(uri: Uri) {
        val name = displayName(uri)
        val item = MediaItem.Builder()
            .setUri(uri)
            .setMediaMetadata(
                MediaMetadata.Builder()
                    .setTitle(name)
                    .setIsPlayable(true)
                    .build(),
            )
            .build()
        connection.play(item)
    }

    fun togglePlayPause() = connection.togglePlayPause()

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
