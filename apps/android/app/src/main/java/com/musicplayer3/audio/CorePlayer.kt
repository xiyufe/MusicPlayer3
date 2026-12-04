// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.audio

import android.content.Context
import android.net.Uri
import android.os.Looper
import android.os.SystemClock
import androidx.media3.common.C
import androidx.media3.common.MediaItem
import androidx.media3.common.PlaybackException
import androidx.media3.common.Player
import androidx.media3.common.SimpleBasePlayer
import com.google.common.util.concurrent.Futures
import com.google.common.util.concurrent.ListenableFuture
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

/**
 * The C++ engine, dressed as a Media3 [Player].
 *
 * [SimpleBasePlayer] is the extension point Media3 offers for an engine it did
 * not build: it owns the `Player` contract (timeline, listener dispatch,
 * commands) and asks for two things -- a [getState] snapshot, and overrides of
 * the `handle*` methods that correspond to commands.  Everything around the
 * playback -- the media notification, the lock screen scrubber, bluetooth
 * AVRCP, pausing when the headset is unplugged -- is then Media3's problem.
 *
 * ## Why the state is cached rather than read on demand
 *
 * `getState()` is synchronous and runs on the application thread, while
 * [NativePlayer] confines every call to its own thread and only exposes `suspend`
 * functions.  Calling into it from `getState()` is therefore impossible, and
 * blocking the application thread to wait for it would be worse.  So the player
 * keeps a snapshot that a 50 ms ticker refreshes, and `getState()` returns that.
 *
 * The ticker is not an optimisation, it is a requirement of the engine: the core
 * only notices the end of a track when `poll()` is called, so something has to
 * call it whether or not a screen is watching.  In the service that is exactly
 * what keeps playback advancing with the screen off.
 *
 * ## Position
 *
 * The snapshot holds an anchor (position at a known instant) and the state
 * reports a [SimpleBasePlayer.PositionSupplier] that extrapolates from it rather
 * than a fixed number.  Without that, the scrubber and the elapsed-time text
 * would only move when `invalidateState()` is called, which would mean
 * invalidating 20 times a second and making the notification rebuild itself just
 * as often.  The ticker re-anchors the position every tick, so the extrapolation
 * never drifts far from what the decoder is actually doing.
 */
class CorePlayer(context: Context) : SimpleBasePlayer(Looper.getMainLooper()) {

    private val appContext = context.applicationContext
    private val player = NativePlayer()

    /**
     * Media3 calls `handle*` on the application thread and expects state to be
     * invalidated there too, so the scope is the main dispatcher.  The suspend
     * calls it launches hop to the engine thread on their own; this scope only
     * decides where the *continuations* run.
     */
    private val scope = CoroutineScope(Dispatchers.Main.immediate + SupervisorJob())

    private var items: List<MediaItem> = emptyList()
    private var itemDurationsMs: List<Long> = emptyList()
    private var currentIndex = 0

    private var playWhenReady = false
    private var playbackState = Player.STATE_IDLE
    private var playerError: PlaybackException? = null
    private var volume = 1f

    /** Position at [anchorRealtimeMs], or -1 when nothing is open. */
    private var anchorPositionMs = -1L
    private var anchorRealtimeMs = 0L

    /** True while a prepare for the current item is in flight. */
    private var preparing = false

    private var ticker: Job? = null
    private var lastEnginePlaying = false
    private var released = false

    init {
        startTicker()
    }

    // --- Player contract ---------------------------------------------------

    override fun getState(): State {
        val builder = State.Builder()
            .setAvailableCommands(AVAILABLE_COMMANDS)
            .setPlayWhenReady(
                playWhenReady,
                Player.PLAY_WHEN_READY_CHANGE_REASON_USER_REQUEST,
            )
            .setPlaybackState(playbackState)
            .setPlaylist(buildPlaylist())
            .setCurrentMediaItemIndex(currentIndex)
            .setContentPositionMs(positionSupplier())
            .setVolume(volume)
            .setIsLoading(preparing)

        playerError?.let { builder.setPlayerError(it) }
        return builder.build()
    }

    override fun handlePrepare(): ListenableFuture<*> {
        if (items.isEmpty()) return Futures.immediateVoidFuture()
        if (playbackState == Player.STATE_READY || preparing) return Futures.immediateVoidFuture()

        preparing = true
        playerError = null
        playbackState = Player.STATE_BUFFERING
        invalidateState()

        scope.launch {
            openCurrentItem()
            preparing = false
            invalidateState()
            // playWhenReady may have been set while we were opening the file;
            // honour it now that there is something to play.
            if (playWhenReady && playbackState == Player.STATE_READY) {
                player.play()
                lastEnginePlaying = true
            }
        }
        return Futures.immediateVoidFuture()
    }

    override fun handleSetPlayWhenReady(playWhenReady: Boolean): ListenableFuture<*> {
        this.playWhenReady = playWhenReady

        // Pressing play on a finished track means "play it again", and it has to
        // be handled here rather than left to the engine: the file is at its end,
        // so the engine has nothing left to emit and would just report EOF.  The
        // desktop front end has the same rule (seek to zero, then play); this is
        // that rule, and without it the play button is dead after every track.
        if (playWhenReady && playbackState == Player.STATE_ENDED) {
            playbackState = Player.STATE_READY
            playerError = null
            anchorPositionMs = 0L
            anchorRealtimeMs = SystemClock.elapsedRealtime()
            scope.launch {
                player.seekTo(0.0)
                player.play()
                lastEnginePlaying = true
                invalidateState()
            }
            return Futures.immediateVoidFuture()
        }

        // After the service was recreated (a reinstall, or the system reclaiming
        // the process) the player has an item but nothing open, so play has to
        // prepare first.  Without this the button does nothing until the user
        // picks the file again -- and the file is still right there on screen.
        if (playWhenReady && playbackState == Player.STATE_IDLE && items.isNotEmpty()) {
            handlePrepare()
            return Futures.immediateVoidFuture()
        }

        if (playbackState == Player.STATE_READY) {
            scope.launch {
                if (playWhenReady) {
                    player.play()
                    lastEnginePlaying = true
                } else {
                    player.pause()
                    lastEnginePlaying = false
                }
                // Re-anchor so the reported position stops advancing the moment
                // playback is paused, rather than at the next tick.
                anchorPositionMs = (player.positionSeconds() * 1000.0).toLong()
                anchorRealtimeMs = SystemClock.elapsedRealtime()
                invalidateState()
            }
        } else {
            invalidateState()
        }
        return Futures.immediateVoidFuture()
    }

    override fun handleStop(): ListenableFuture<*> {
        playWhenReady = false
        playbackState = Player.STATE_IDLE
        scope.launch {
            player.pause()
            lastEnginePlaying = false
            invalidateState()
        }
        return Futures.immediateVoidFuture()
    }

    override fun handleRelease(): ListenableFuture<*> {
        released = true
        ticker?.cancel()
        scope.launch {
            player.close()
            invalidateState()
        }
        return Futures.immediateVoidFuture()
    }

    override fun handleSetMediaItems(
        mediaItems: List<MediaItem>,
        startIndex: Int,
        startPositionMs: Long,
    ): ListenableFuture<*> {
        items = mediaItems
        itemDurationsMs = List(mediaItems.size) { C.TIME_UNSET }
        currentIndex = startIndex.coerceIn(0, maxOf(0, mediaItems.size - 1))
        playbackState = Player.STATE_IDLE
        playerError = null
        anchorPositionMs = if (startPositionMs > 0) startPositionMs else 0L
        anchorRealtimeMs = SystemClock.elapsedRealtime()
        scope.launch {
            // A new item means the old file goes; the engine cannot open the
            // next one while the previous one is still holding the output.
            player.closeFile()
            lastEnginePlaying = false
            invalidateState()
        }
        return Futures.immediateVoidFuture()
    }

    override fun handleSeek(
        mediaItemIndex: Int,
        positionMs: Long,
        seekCommand: Int,
    ): ListenableFuture<*> {
        val target = if (positionMs == C_TIME_UNSET) 0L else positionMs
        if (mediaItemIndex != currentIndex) {
            // Moving to another item goes through prepare, the same way the
            // first item did.
            currentIndex = mediaItemIndex.coerceIn(0, maxOf(0, items.size - 1))
            playbackState = Player.STATE_IDLE
            anchorPositionMs = target
            anchorRealtimeMs = SystemClock.elapsedRealtime()
            invalidateState()
            handlePrepare()
            return Futures.immediateVoidFuture()
        }
        anchorPositionMs = target
        anchorRealtimeMs = SystemClock.elapsedRealtime()
        invalidateState()
        scope.launch {
            player.seekTo(target / 1000.0)
        }
        return Futures.immediateVoidFuture()
    }

    override fun handleSetVolume(volume: Float): ListenableFuture<*> {
        this.volume = volume
        scope.launch { player.setVolume(volume) }
        invalidateState()
        return Futures.immediateVoidFuture()
    }

    // --- internals ---------------------------------------------------------

    private suspend fun openCurrentItem() {
        val item = items.getOrNull(currentIndex)
        if (item == null) {
            playbackState = Player.STATE_IDLE
            return
        }
        val uri: Uri? = item.localConfiguration?.uri
        if (uri == null) {
            fail("这一项没有可以打开的文件")
            return
        }

        // Opening through a descriptor rather than a path is what makes
        // content:// URIs work at all: the Storage Access Framework hands out a
        // document id, not a filesystem path.  openFd() duplicates the fd, so the
        // descriptor is closed here as soon as the call returns.
        //
        // The two nulls here mean opposite things and must not be merged: a null
        // descriptor is the system refusing the URI, while a null return from
        // openFd() is success (the engine reports failures as error strings).
        // Treating the latter as an error made every file look unopenable.
        val error = try {
            val descriptor = appContext.contentResolver.openFileDescriptor(uri, "r")
                ?: run {
                    fail("这个文件打不开")
                    return
                }
            descriptor.use { player.openFd(it.fd, uri.lastPathSegment ?: "音频文件") }
        } catch (failure: Exception) {
            failure.message ?: "这个文件打不开"
        }

        if (error != null) {
            fail(error)
            return
        }

        val durationMs = (player.durationSeconds() * 1000.0).toLong()
        itemDurationsMs = itemDurationsMs.toMutableList().also {
            it[currentIndex] = if (durationMs > 0) durationMs else C.TIME_UNSET
        }
        anchorPositionMs = 0L
        anchorRealtimeMs = SystemClock.elapsedRealtime()
        playbackState = Player.STATE_READY
    }

    private fun fail(message: String) {
        playerError = PlaybackException(
            message,
            null,
            PlaybackException.ERROR_CODE_IO_UNSPECIFIED,
        )
        playbackState = Player.STATE_IDLE
        playWhenReady = false
    }

    private fun buildPlaylist(): List<MediaItemData> = items.mapIndexed { index, item ->
        MediaItemData.Builder(index)
            .setMediaItem(item)
            .setDurationUs(
                itemDurationsMs.getOrElse(index) { C.TIME_UNSET } * 1000,
            )
            .setIsSeekable(true)
            .build()
    }

    /**
     * Extrapolates from the last anchor instead of reporting a fixed number, so
     * the scrubber moves smoothly between the 50 ms ticks without the player
     * invalidating its state at that rate.
     */
    private fun positionSupplier(): PositionSupplier = PositionSupplier {
        if (anchorPositionMs < 0L) return@PositionSupplier 0L
        val advancing = playWhenReady && playbackState == Player.STATE_READY
        val elapsed = if (advancing) SystemClock.elapsedRealtime() - anchorRealtimeMs else 0L
        val position = anchorPositionMs + elapsed
        val duration = itemDurationsMs.getOrNull(currentIndex) ?: C.TIME_UNSET
        if (duration > 0) minOf(position, duration) else position
    }

    private fun startTicker() {
        ticker?.cancel()
        ticker = scope.launch {
            while (isActive) {
                delay(TICK_INTERVAL_MS)
                if (released) continue
                tick()
            }
        }
    }

    /**
     * One engine poll plus the state reconciliation that goes with it.
     *
     * `poll()` is where the core notices the end of a track, so this runs even
     * when nothing is playing -- that is how a track that ended while the screen
     * was off turns into STATE_ENDED and, later, into a notification update.
     */
    private suspend fun tick() {
        player.poll()
        if (playbackState != Player.STATE_READY) {
            // Still poll (the engine needs it), but there is no position or end
            // of track to report for an item that is not open.
            return
        }

        val playing = player.isPlaying()
        val positionMs = (player.positionSeconds() * 1000.0).toLong()
        val durationMs = (player.durationSeconds() * 1000.0).toLong()
        if (durationMs > 0) {
            itemDurationsMs = itemDurationsMs.toMutableList().also {
                it[currentIndex] = durationMs
            }
        }

        anchorPositionMs = positionMs
        anchorRealtimeMs = SystemClock.elapsedRealtime()

        if (lastEnginePlaying && !playing) {
            // Same rule as the desktop front end: a track that stopped within a
            // quarter second of its duration ended, anything earlier was the
            // user pausing.  Reaching here with a pause already applied would
            // mean the ticker ran between the pause request and its effect, so
            // playWhenReady is part of the test.
            val ended = playWhenReady &&
                durationMs > 0 &&
                positionMs >= durationMs - END_OF_TRACK_SLACK_MS
            if (ended) {
                playWhenReady = false
                playbackState = Player.STATE_ENDED
                lastEnginePlaying = false
                invalidateState()
                return
            }
        }
        lastEnginePlaying = playing

        if (playWhenReady != playing) {
            // The engine stopped on its own without the user asking (a decode
            // error, a device that went away).  Report it rather than claiming
            // to be playing.
            playWhenReady = playing
            invalidateState()
        }
    }

    private companion object {
        const val TICK_INTERVAL_MS = 50L
        const val END_OF_TRACK_SLACK_MS = 250L

        /** `C.TIME_UNSET` without importing the whole `C` class. */
        const val C_TIME_UNSET = Long.MIN_VALUE + 1

        /**
         * What this player claims to support.
         *
         * Read-only commands are added wholesale; the rest are the ones with a
         * `handle*` override above.  Advertising a command that has no handler
         * would make Media3 dispatch into the default implementation, which
         * silently does nothing -- so the list is deliberately the handlers.
         */
        val AVAILABLE_COMMANDS: Player.Commands = Player.Commands.Builder()
            .addAllReadOnlyCommands()
            .add(Player.COMMAND_PLAY_PAUSE)
            .add(Player.COMMAND_PREPARE)
            .add(Player.COMMAND_STOP)
            .add(Player.COMMAND_RELEASE)
            .add(Player.COMMAND_SET_MEDIA_ITEM)
            .add(Player.COMMAND_CHANGE_MEDIA_ITEMS)
            .add(Player.COMMAND_SEEK_IN_CURRENT_MEDIA_ITEM)
            .add(Player.COMMAND_SET_VOLUME)
            .build()
    }
}
