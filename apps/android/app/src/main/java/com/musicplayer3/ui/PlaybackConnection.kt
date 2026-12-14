// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui

import android.content.ComponentName
import android.content.Context
import androidx.media3.common.MediaItem
import androidx.media3.common.PlaybackException
import androidx.media3.common.Player
import androidx.media3.session.MediaController
import androidx.media3.session.SessionToken
import com.google.common.util.concurrent.ListenableFuture
import com.google.common.util.concurrent.MoreExecutors
import com.musicplayer3.audio.EXTRA_RATING
import com.musicplayer3.audio.EXTRA_TRACK_ID
import com.musicplayer3.audio.PlaybackService
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update

/**
 * The screen's handle on the playback service.
 *
 * Connects a [MediaController] to [PlaybackService] and mirrors the session's
 * state into [PlaybackUiState] for Compose.
 *
 * Why a controller instead of the player itself: the engine lives in the service,
 * and the service outlives this object.  A screen holding the `Player` directly
 * would either pin the service to the screen's lifetime or lose its state on
 * rotation.  The controller can be created and destroyed per screen while the
 * session keeps playing -- which is exactly the behaviour a music player needs.
 */
class PlaybackConnection(context: Context) {

    private val appContext = context.applicationContext

    private val _state = MutableStateFlow(PlaybackUiState())
    val state: StateFlow<PlaybackUiState> = _state.asStateFlow()

    private var controller: MediaController? = null

    /** The track id of the last state push, to tell "new item" from "same item". */
    private var lastTrackId = 0L

    /**
     * Kept because `MediaController.releaseFuture` is the documented way to
     * release a controller built from a future -- it handles the "still
     * connecting" case that `controller?.release()` would miss.
     */
    private var pending: ListenableFuture<MediaController>? = null

    /**
     * Connects to the service, creating it if it is not running.
     *
     * `buildAsync()` returns a future because the connection is a bound-service
     * handshake, not a constructor.  The completion listener runs on the direct
     * executor: it only assigns a field and pushes one state value, so hopping to
     * the main thread there would add a frame of latency for nothing.
     */
    fun connect() {
        if (pending != null || controller != null) return

        val token = SessionToken(appContext, ComponentName(appContext, PlaybackService::class.java))
        val future = MediaController.Builder(appContext, token).buildAsync()
        pending = future
        future.addListener(
            {
                val built = try {
                    future.get()
                } catch (failure: Exception) {
                    pending = null
                    _state.update {
                        it.copy(error = failure.message ?: "连接播放服务失败")
                    }
                    return@addListener
                }
                controller = built
                built.addListener(listener)
                syncFromController()
            },
            MoreExecutors.directExecutor(),
        )
    }

    /** Releases the controller.  The service and any playback are untouched. */
    fun release() {
        controller = null
        pending?.let { future ->
            MediaController.releaseFuture(future)
        }
        pending = null
    }

    /** Opens [mediaItem] and starts playing it. */
    fun play(mediaItem: MediaItem) {
        val c = controller ?: return
        _state.update { it.copy(busy = true, error = null) }
        c.setMediaItem(mediaItem)
        c.prepare()
        c.play()
    }

    /**
     * Replaces the queue with [items] and starts at [startIndex].
     *
     * `setMediaItems` rather than `setMediaItem` because the point is the rest of
     * the list: the session keeps it, the notification's next button walks it, and
     * a track that ends advances into it without the screen being alive.
     */
    fun playQueue(items: List<MediaItem>, startIndex: Int) {
        val c = controller ?: return
        if (items.isEmpty()) return
        _state.update { it.copy(busy = true, error = null) }
        c.setMediaItems(items, startIndex.coerceIn(0, items.size - 1), 0L)
        c.prepare()
        c.play()
    }

    fun seekToNext() {
        val c = controller ?: return
        if (c.hasNextMediaItem()) c.seekToNextMediaItem()
    }

    fun seekToPrevious() {
        val c = controller ?: return
        if (c.hasPreviousMediaItem()) c.seekToPreviousMediaItem()
    }

    fun setRepeatMode(mode: Int) {
        val c = controller ?: return
        c.repeatMode = mode
        syncFromController()
    }

    fun setShuffle(enabled: Boolean) {
        val c = controller ?: return
        c.shuffleModeEnabled = enabled
        syncFromController()
    }

    fun togglePlayPause() {
        val c = controller ?: return
        if (c.isPlaying) c.pause() else c.play()
    }

    /** Pauses without the toggle: what a sleep timer that expires should do. */
    fun pause() {
        controller?.pause()
    }

    fun seekToFraction(fraction: Float) {
        val c = controller ?: return
        val duration = c.duration
        if (duration <= 0) return
        c.seekTo((fraction.coerceIn(0f, 1f) * duration).toLong())
    }

    fun dismissError() {
        _state.update { it.copy(error = null) }
    }

    /**
     * Re-reads the position.
     *
     * Media3 deliberately does not dispatch position changes as events -- a
     * 20 Hz stream of them would wake every listener for a number that is already
     * derivable from `currentPosition`.  The screen's ticker calls this instead.
     *
     * The update is only published when the whole second changes.  Everything the
     * screen shows is a whole second ("0:13"), so publishing twenty times a second
     * only re-ran the whole composition twenty times a second for values that
     * rendered identically -- that was the stutter.  The scrubber stays smooth
     * because it animates across the second in between (see `Scrubber`).
     */
    fun refreshPosition() {
        val c = controller ?: return
        if (c.mediaItemCount == 0) return
        val position = c.currentPosition / 1000.0
        val duration = if (c.duration > 0) c.duration / 1000.0 else 0.0
        _state.update { current ->
            if (current.positionSeconds.toInt() == position.toInt() &&
                current.durationSeconds == duration
            ) {
                current
            } else {
                current.copy(positionSeconds = position, durationSeconds = duration)
            }
        }
    }

    private val listener = object : Player.Listener {
        override fun onEvents(player: Player, events: Player.Events) {
            syncFromController()
        }

        override fun onPlayerError(error: PlaybackException) {
            _state.update { it.copy(error = error.message ?: "播放出错") }
        }
    }

    private fun syncFromController() {
        val c = controller ?: return
        val hasItem = c.mediaItemCount > 0
        val extras = c.mediaMetadata.extras
        val trackId = extras?.getLong(EXTRA_TRACK_ID) ?: 0L
        // The item's rating is only authoritative when the item is new: after the
        // user presses a heart, the rating in the item is the old one, and
        // adopting it on every listener callback would undo the press.
        val itemChanged = trackId != 0L && trackId != lastTrackId
        if (itemChanged) lastTrackId = trackId
        _state.update {
            it.copy(
                title = c.mediaMetadata.title?.toString() ?: it.title,
                isOpen = hasItem && c.playbackState != Player.STATE_IDLE,
                isPlaying = c.isPlaying,
                positionSeconds = c.currentPosition / 1000.0,
                durationSeconds = if (c.duration > 0) c.duration / 1000.0 else 0.0,
                busy = c.playbackState == Player.STATE_BUFFERING,
                // STATE_READY covers both "playing" and "paused": the distinction
                // the UI needs is not those two, it is whether pressing play would
                // resume or restart.
                ended = c.playbackState == Player.STATE_ENDED,
                // The engine reports "no decoder" as an empty extension list, not
                // as a missing command; the command check catches a service that
                // failed to come up at all.
                noDecoder = it.noDecoder || !c.isCommandAvailable(Player.COMMAND_PREPARE),
                queueIndex = if (hasItem) c.currentMediaItemIndex else 0,
                queueSize = c.mediaItemCount,
                trackId = trackId,
                rating = if (itemChanged) extras?.getInt(EXTRA_RATING) ?: 0 else it.rating,
                repeatMode = c.repeatMode,
                shuffle = c.shuffleModeEnabled,
            )
        }
    }
}
