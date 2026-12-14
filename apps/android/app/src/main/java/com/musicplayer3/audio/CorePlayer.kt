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
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock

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

    /**
     * Repeat and shuffle, mirrored here because [SimpleBasePlayer] asks for them
     * in the state snapshot rather than owning them.
     *
     * Shuffle is implemented in [advanceToNextItem] rather than left to Media3's
     * `ShuffleOrder`: the timeline this player exposes is built from the playlist
     * in order, so a shuffle order would have nothing to shuffle.  Choosing the
     * next index by hand is three lines and keeps "next" and "what plays when the
     * track ends" answering the same way.
     */
    private var repeatMode = Player.REPEAT_MODE_OFF
    private var shuffleModeEnabled = false

    /** Position at [anchorRealtimeMs], or -1 when nothing is open. */
    private var anchorPositionMs = -1L
    private var anchorRealtimeMs = 0L

    /** True while a prepare for the current item is in flight. */
    private var preparing = false

    /**
     * Which engine request is the newest one.
     *
     * Opening a file takes tens of milliseconds, and the user can press "next"
     * again in the middle of it.  An open already under way cannot be cancelled,
     * so every request takes a ticket instead and a request that is no longer the
     * newest throws its result away.  Without this the abandoned open finishes
     * later and leaves the engine playing the *previous* item while the reported
     * state already points at the new one -- one song audible, another on screen.
     */
    private var engineTicket = 0

    /**
     * Serialises the requests that change which file the engine holds.
     *
     * The engine is confined to one thread, so two overlapping requests would
     * interleave their close/open pairs, and which file ended up loaded would
     * depend on scheduling.  Holding this across a whole open makes "close, open,
     * become ready" atomic with respect to the next request.
     */
    private val engineMutex = Mutex()

    private var ticker: Job? = null
    private var lastEnginePlaying = false
    private var released = false

    /**
     * Writes the play history.
     *
     * Owned here rather than by a screen because history is about what was
     * heard, not about what was on screen: playback continues with the display
     * off, and the service is what keeps running then.
     */
    private val recorder = PlayRecorder(context)

    init {
        // A failed stats handle is not fatal -- playback works without history --
        // so the message is only kept for the log.
        scope.launch { recorder.open() }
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
            .setRepeatMode(repeatMode)
            .setShuffleModeEnabled(shuffleModeEnabled)
            // Media3 refuses "loading" in IDLE and ENDED: there is nothing to
            // load, so the flag is a contradiction there, and State.build()
            // throws rather than dropping it.
            //
            // `preparing` can still be true at that moment and that is the whole
            // reason for the guard.  Moving to another item -- "next", "previous",
            // a track ending -- sets the state to IDLE and calls invalidateState()
            // *before* handlePrepare() starts, and the prepare for the item we
            // are leaving may still be in flight.  Reporting its flag unchanged
            // made a burst of "next" presses crash the app with
            // "isLoading only allowed when not in STATE_IDLE or STATE_ENDED".
            .setIsLoading(
                preparing &&
                    playbackState != Player.STATE_IDLE &&
                    playbackState != Player.STATE_ENDED,
            )

        playerError?.let { builder.setPlayerError(it) }
        return builder.build()
    }

    override fun handlePrepare(): ListenableFuture<*> {
        if (items.isEmpty()) return Futures.immediateVoidFuture()
        // Nothing to do when the current item is already open and nothing is in
        // flight.  A prepare *is* re-issued while one is running, though: the
        // caller may have moved to another item in the meantime (a "next" press
        // during an open), and swallowing that request left the engine on the old
        // song while the interface showed the new one.
        if (playbackState == Player.STATE_READY && !preparing) {
            return Futures.immediateVoidFuture()
        }
        beginOpen()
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
                engineMutex.withLock {
                    player.seekTo(0.0)
                    player.play()
                    lastEnginePlaying = true
                    invalidateState()
                }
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
                engineMutex.withLock {
                    if (playWhenReady) {
                        player.play()
                        lastEnginePlaying = true
                    } else {
                        player.pause()
                        lastEnginePlaying = false
                    }
                    // Re-anchor so the reported position stops advancing the
                    // moment playback is paused, rather than at the next tick.
                    anchorPositionMs = (player.positionSeconds() * 1000.0).toLong()
                    anchorRealtimeMs = SystemClock.elapsedRealtime()
                    invalidateState()
                }
            }
        } else {
            invalidateState()
        }
        return Futures.immediateVoidFuture()
    }

    override fun handleStop(): ListenableFuture<*> {
        playWhenReady = false
        playbackState = Player.STATE_IDLE
        // Stopping is the user saying "not now"; a track abandoned halfway is a
        // stop, not a skip, and the recorder writes it as such.
        recorder.finish(PlayEndReason.STOPPED)
        scope.launch {
            engineMutex.withLock {
                player.pause()
                lastEnginePlaying = false
                invalidateState()
            }
        }
        return Futures.immediateVoidFuture()
    }

    override fun handleRelease(): ListenableFuture<*> {
        released = true
        ticker?.cancel()
        // Cancel every request still queued behind the mutex: they would open a
        // file on a player that is about to be freed.  Bumping the ticket is what
        // marks them stale, since a coroutine already parked on the lock cannot be
        // told to stop any other way.
        ++engineTicket
        // One last write before the handle goes: a track that was playing when
        // the service died still counts as listened-to.
        recorder.finish(PlayEndReason.STOPPED)
        recorder.close()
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
        // Replacing the queue abandons whatever was playing; record it before
        // the index moves on, or its time lands on the next song.
        recorder.finish(PlayEndReason.SKIPPED)
        items = mediaItems
        itemDurationsMs = List(mediaItems.size) { C.TIME_UNSET }
        currentIndex = startIndex.coerceIn(0, maxOf(0, mediaItems.size - 1))
        playbackState = Player.STATE_IDLE
        playerError = null
        anchorPositionMs = if (startPositionMs > 0) startPositionMs else 0L
        anchorRealtimeMs = SystemClock.elapsedRealtime()
        // The queue screen reads the saved copy, not this in-memory list, so a new
        // queue is written as soon as it arrives -- otherwise the screen would show
        // the previous queue until the next track change.
        recorder.saveQueue(items, currentIndex)
        closeEngine()
        return Futures.immediateVoidFuture()
    }

    override fun handleSeek(
        mediaItemIndex: Int,
        positionMs: Long,
        seekCommand: Int,
    ): ListenableFuture<*> {
        val target = if (positionMs == C_TIME_UNSET) 0L else positionMs
        // "Next" and "previous" are seeks to an adjacent item, and Media3 computes
        // that index from the timeline -- which is the playlist in order.  That is
        // right for repeat, wrong for shuffle, so the index is recomputed here when
        // shuffle is on.  Everything else (the scrubber, jumping to a row) keeps
        // the index Media3 asked for.
        val index = when {
            !shuffleModeEnabled -> mediaItemIndex
            seekCommand == Player.COMMAND_SEEK_TO_NEXT_MEDIA_ITEM ||
                seekCommand == Player.COMMAND_SEEK_TO_NEXT -> nextIndex(forward = true)
                ?: mediaItemIndex
            seekCommand == Player.COMMAND_SEEK_TO_PREVIOUS_MEDIA_ITEM ||
                seekCommand == Player.COMMAND_SEEK_TO_PREVIOUS -> nextIndex(forward = false)
                ?: mediaItemIndex
            else -> mediaItemIndex
        }
        if (index != currentIndex) {
            // Moving to another item goes through prepare, the same way the
            // first item did.
            currentIndex = index.coerceIn(0, maxOf(0, items.size - 1))
            playbackState = Player.STATE_IDLE
            anchorPositionMs = target
            anchorRealtimeMs = SystemClock.elapsedRealtime()
            // Moving the cursor moves the "now playing" mark on the queue screen,
            // so the saved copy is refreshed here too.
            recorder.saveQueue(items, currentIndex)
            invalidateState()
            handlePrepare()
            return Futures.immediateVoidFuture()
        }
        anchorPositionMs = target
        anchorRealtimeMs = SystemClock.elapsedRealtime()
        invalidateState()
        // Queued behind any open in flight, but not allowed to cancel one: a seek
        // is not a request for a different file, so it must wait its turn rather
        // than supersede.  Without the queue, a seek issued just before a track
        // change lands on whichever file the open had reached by then and jumps
        // the new track to a position the user aimed at on the old one.
        scope.launch { engineMutex.withLock { player.seekTo(target / 1000.0) } }
        return Futures.immediateVoidFuture()
    }

    override fun handleSetRepeatMode(repeatMode: Int): ListenableFuture<*> {
        this.repeatMode = repeatMode
        invalidateState()
        return Futures.immediateVoidFuture()
    }

    override fun handleSetShuffleModeEnabled(shuffleModeEnabled: Boolean): ListenableFuture<*> {
        this.shuffleModeEnabled = shuffleModeEnabled
        invalidateState()
        return Futures.immediateVoidFuture()
    }

    override fun handleSetVolume(volume: Float): ListenableFuture<*> {
        this.volume = volume
        scope.launch { player.setVolume(volume) }
        invalidateState()
        return Futures.immediateVoidFuture()
    }

    // --- internals ---------------------------------------------------------

    /**
     * Runs [block] as the newest engine request, dropping it if a newer one has
     * arrived by the time it gets to run.
     *
     * Every request that opens or closes a file goes through here: the ticket
     * decides who owns the engine, the mutex keeps their close/open pairs from
     * interleaving.  A dropped request must leave no trace in the reported state
     * -- the request that superseded it is the one whose state is on screen.
     */
    private fun runEngineOperation(block: suspend () -> Unit) {
        val ticket = ++engineTicket
        scope.launch {
            engineMutex.withLock {
                // Superseded while waiting for the lock: the newer request opens
                // whatever this one would have opened, so this one has nothing
                // left to do.
                if (ticket != engineTicket) return@withLock
                block()
            }
        }
    }

    /**
     * Closes the file the engine holds, as the newest request.
     *
     * Used when the queue itself is replaced: the old item is gone, so the file
     * goes too, and any open still in flight for it is abandoned.
     */
    private fun closeEngine() {
        // The prepare this replaces may have been the one that set `preparing`,
        // and it will now never run its own cleanup; clearing the flag here is
        // what keeps the state from staying "loading" for a queue that is idle.
        preparing = false
        runEngineOperation {
            player.closeFile()
            lastEnginePlaying = false
            invalidateState()
        }
    }

    /**
     * Marks the current item as loading and opens it, as the newest request.
     *
     * The engine cannot open the next file while the previous one holds the
     * output, so the close belongs inside the same serialised operation -- not in
     * a separate coroutine that might run after the open it was meant to precede.
     */
    private fun beginOpen() {
        preparing = true
        playerError = null
        playbackState = Player.STATE_BUFFERING
        invalidateState()
        runEngineOperation {
            // A request superseded before it got the lock never runs at all, so
            // the close here is only ever paid once per file change: by the
            // request that actually owns the engine.
            player.closeFile()
            lastEnginePlaying = false
            openCurrentItem()
            // playWhenReady may have been set while we were opening the file;
            // honour it now that there is something to play.
            if (playWhenReady && playbackState == Player.STATE_READY) {
                player.play()
                lastEnginePlaying = true
            }
            // Cleared only now, after the play() call has returned.  Leaving it
            // set across that call is what stops the ticker from seeing "ready but
            // not yet playing" for a frame and reporting it as the engine having
            // stopped on its own -- which flipped playWhenReady off, so a burst of
            // "next" presses ended with the new track selected and paused.
            preparing = false
            invalidateState()
        }
    }

    /**
     * The index a "next" or "previous" command should land on, or null when
     * there is nowhere to go.
     *
     * Null is a real answer and the caller must respect it: at the last track
     * with repeat off, "next" does nothing, and pretending otherwise is how a
     * player ends up looping the first song when the user wanted silence.
     */
    private fun nextIndex(forward: Boolean): Int? {
        if (items.isEmpty()) return null
        if (items.size == 1) return if (repeatMode == Player.REPEAT_MODE_ALL) 0 else null
        if (shuffleModeEnabled) {
            // Uniform over the other items: a shuffle that can pick the current
            // one is a shuffle that sometimes does nothing when you press next.
            val pick = (0 until items.size).filter { it != currentIndex }
            return pick.random()
        }
        val candidate = if (forward) currentIndex + 1 else currentIndex - 1
        if (candidate in items.indices) return candidate
        return if (repeatMode == Player.REPEAT_MODE_ALL) {
            if (forward) 0 else items.size - 1
        } else {
            null
        }
    }

    /**
     * Moves to [index] and starts playing it.
     *
     * Used when a track ends on its own, which is different from a user seek:
     * there the user asked for a position, here the queue asked for the next
     * song.  The old file is closed first for the same reason
     * [handleSetMediaItems] does it -- the engine cannot open the next file while
     * the previous one holds the output.
     */
    private fun advanceTo(index: Int) {
        currentIndex = index.coerceIn(0, maxOf(0, items.size - 1))
        playbackState = Player.STATE_IDLE
        playerError = null
        anchorPositionMs = 0L
        anchorRealtimeMs = SystemClock.elapsedRealtime()
        playWhenReady = true
        invalidateState()
        // The cursor is part of what the queue screen shows ("which one is
        // playing"), and this path is not a seek: nothing else would write it.
        recorder.saveQueue(items, currentIndex)
        beginOpen()
    }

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

        // Two ways in, and which one is right depends on where the URI came from.
        //
        // A file:// URI comes from the library, which stores real paths because
        // that is what the scanner walks.  The resolver cannot open those -- there
        // is no document behind the path -- so the path goes straight to the
        // engine, which opens it with the same UTF-8 fopen the desktop build uses.
        //
        // Everything else is SAF: a content:// URI carries a document id, not a
        // filesystem path, and the only way to read it is a descriptor.
        // openFd() duplicates the fd, so the descriptor is closed here as soon as
        // the call returns.
        //
        // The two nulls in the SAF branch mean opposite things and must not be
        // merged: a null descriptor is the system refusing the URI, while a null
        // return from openFd() is success (the engine reports failures as error
        // strings).  Treating the latter as an error made every file look
        // unopenable.
        val error = if (uri.scheme == "file") {
            val path = uri.path
            if (path.isNullOrBlank()) {
                fail("这一项没有可以打开的文件")
                return
            }
            player.open(path)
        } else {
            try {
                val descriptor = appContext.contentResolver.openFileDescriptor(uri, "r")
                    ?: run {
                        fail("这个文件打不开")
                        return
                    }
                descriptor.use {
                    player.openFd(it.fd, uri.lastPathSegment ?: "音频文件")
                }
            } catch (failure: Exception) {
                failure.message ?: "这个文件打不开"
            }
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
        startRecording()
    }

    /**
     * Opens a play-history session for the item that just opened.
     *
     * The identity comes from the item's extras: the library put the fingerprint
     * there when it built the queue, and by the time the track ends the screen
     * that listed it may be gone.  A track without one is a file the user picked
     * through SAF -- there is no library row to attach a history entry to, so
     * nothing is recorded.
     */
    private fun startRecording() {
        val item = items.getOrNull(currentIndex) ?: return
        val extras = item.mediaMetadata.extras
        val fingerprint = extras?.getString(EXTRA_FINGERPRINT).orEmpty()
        if (fingerprint.isBlank()) return
        recorder.start(
            trackFingerprint = fingerprint,
            trackWorkKey = extras?.getString(EXTRA_WORK_KEY).orEmpty(),
            trackTitle = item.mediaMetadata.title?.toString().orEmpty(),
            trackArtist = item.mediaMetadata.artist?.toString().orEmpty(),
            trackDurationMs = itemDurationsMs.getOrElse(currentIndex) { C.TIME_UNSET },
        )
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
            // of track to report for an item that is not open.  The recorder's
            // clock is advanced without banking time, otherwise a long buffering
            // gap would be counted as listening when the track finally starts.
            recorder.tick(playing = false)
            return
        }

        val playing = player.isPlaying()
        // Bank listening time before anything else: the session is what the
        // history row is built from, and every branch below may end it.
        recorder.tick(playing)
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
                // A finished track is not the end of playback unless there is
                // nowhere to go.  Repeat-one restarts this item; otherwise the
                // queue decides, which is what makes the desktop's "play an album
                // and walk away" behaviour work here too.
                // A track that reached its end is a completed play, and it is
                // written before anything moves on: a song that finished must
                // never be recorded as a skip just because a queue had a
                // successor.  The desktop does the same
                // (`finishPlaySession(Completed)` before switching items).
                recorder.finish(PlayEndReason.COMPLETED)
                if (repeatMode == Player.REPEAT_MODE_ONE) {
                    anchorPositionMs = 0L
                    anchorRealtimeMs = SystemClock.elapsedRealtime()
                    // Same queue as a seek: restarting the current item must not
                    // run while an open is halfway through replacing the file.
                    scope.launch {
                        engineMutex.withLock {
                            player.seekTo(0.0)
                            player.play()
                            lastEnginePlaying = true
                            // Repeating is a new listen, not a continuation of
                            // the one just recorded.
                            startRecording()
                            invalidateState()
                        }
                    }
                    return
                }
                val next = nextIndex(forward = true)
                if (next != null) {
                    advanceTo(next)
                    return
                }
                playWhenReady = false
                playbackState = Player.STATE_ENDED
                lastEnginePlaying = false
                invalidateState()
                return
            }
        }
        lastEnginePlaying = playing

        if (playWhenReady != playing && !preparing) {
            // The engine stopped on its own without the user asking (a decode
            // error, a device that went away).  Report it rather than claiming
            // to be playing.
            //
            // Not while a prepare is finishing: opening sets STATE_READY a moment
            // before the play() that follows it returns, and a tick landing in
            // that window would see "wants to play, not playing yet" and conclude
            // the engine had died -- switching playWhenReady off, so the track
            // that had just been opened sat there paused.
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
            .add(Player.COMMAND_SEEK_TO_NEXT_MEDIA_ITEM)
            .add(Player.COMMAND_SEEK_TO_PREVIOUS_MEDIA_ITEM)
            .add(Player.COMMAND_SET_REPEAT_MODE)
            .add(Player.COMMAND_SET_SHUFFLE_MODE)
            .add(Player.COMMAND_SET_VOLUME)
            .build()
    }
}
