// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.audio

import android.content.Context
import android.os.SystemClock
import androidx.media3.common.MediaItem

/**
 * Writes play records for the track the player is on.
 *
 * ## Why this is not part of [CorePlayer]
 *
 * [CorePlayer] is a `SimpleBasePlayer` and Media3 calls it on the application
 * thread; a play record is a SQLite write.  Keeping the write on the library
 * thread (through [LibraryRepository]) rather than inline in the player keeps a
 * disk write out of the callback that must return within a frame.
 *
 * ## What counts as a play
 *
 * Same rule as the desktop (`apps/windows/player_controller.cpp`,
 * `startPlaySession` / `finishPlaySession`): a session opens when a track starts,
 * banks listening time while it plays, and closes when the track ends, is
 * skipped, or playback stops.  Only sessions at least [MIN_PLAYED_MS] long are
 * written at all, and only sessions past the library's threshold (default 50 %
 * of the track) are counted towards the totals -- the store decides the second
 * part, this class only reports how long it actually played.
 *
 * ## Why the clock is not the playhead
 *
 * Time is banked from the monotonic clock while the engine reports playing, not
 * from the position.  Dragging the scrubber past a verse does not mean it was
 * heard, and seeking backwards must not subtract time already spent listening.
 * Pausing keeps the session open: pausing for a phone call and coming back is
 * one listen, not two.
 */
class PlayRecorder(context: Context) {

    private val repository = LibraryRepository(context)

    private var opened = false

    /** True while a session is running; a pause does not end it. */
    private var active = false
    private var startedAtMs = 0L
    private var playedMs = 0L
    private var lastTickMs = 0L
    private var durationMs = 0L
    private var fingerprint = ""
    private var workKey = ""
    private var title = ""
    private var artist = ""

    /**
     * Opens the stats handle.
     *
     * Returns null on success.  A failure is not fatal: playback works without
     * statistics, so the caller logs it and carries on rather than refusing to
     * play music because a database would not open.
     */
    suspend fun open(): String? {
        if (opened) return null
        val failure = repository.openStats()
        if (failure == null) opened = true
        return failure
    }

    /**
     * Starts a session for a track that is about to play.
     *
     * A session already running is closed as [PlayEndReason.SKIPPED] first: the
     * user moved on before the track finished, which is exactly what a skip is.
     * The previous record must be written before the next track's clock starts,
     * or its play time is attributed to the wrong song.
     */
    fun start(
        trackFingerprint: String,
        trackWorkKey: String,
        trackTitle: String,
        trackArtist: String,
        trackDurationMs: Long,
    ) {
        finish(PlayEndReason.SKIPPED)
        if (trackFingerprint.isBlank()) return

        active = true
        startedAtMs = System.currentTimeMillis()
        playedMs = 0L
        lastTickMs = SystemClock.elapsedRealtime()
        // C.TIME_UNSET is a huge negative sentinel; a duration the player does
        // not know yet must read as "unknown", not as a negative number that
        // makes every ratio look infinite.
        durationMs = if (trackDurationMs > 0) trackDurationMs else 0L
        fingerprint = trackFingerprint
        workKey = trackWorkKey
        title = trackTitle
        artist = trackArtist
    }

    /**
     * Banks listening time.
     *
     * Called from the player's tick.  [playing] is what the engine reports, not
     * what the user asked for: a track that has stalled is not being heard.
     */
    fun tick(playing: Boolean) {
        if (!active) return
        val now = SystemClock.elapsedRealtime()
        if (playing) playedMs += now - lastTickMs
        lastTickMs = now
    }

    /**
     * Closes the session and writes it.
     *
     * Safe to call when no session is running, and safe to call twice: the first
     * call clears [active], so a stop followed by a release does not write the
     * same play twice.
     */
    fun finish(reason: Int) {
        if (!active) return
        active = false

        val played = playedMs
        if (played < MIN_PLAYED_MS) return

        val record = RecordedPlay(
            fingerprint = fingerprint,
            workKey = workKey,
            title = title,
            artist = artist,
            playedAtMs = startedAtMs,
            playedMs = played,
            durationMs = durationMs,
            endReason = reason,
        )
        if (!opened) return
        repository.recordPlayAsync(record)
    }

    /**
     * Mirrors the player's queue into the database.
     *
     * The queue lives in the service and the queue screen is a reader, so
     * something has to persist it: without this the screen always shows an empty
     * list, because the player keeps its items in memory only.
     *
     * Only `file://` URIs are saved.  A `content://` URI picked through SAF has no
     * filesystem path, and a queue row pointing at nothing would load back as a
     * permanently unplayable entry -- better to leave that item out of the saved
     * copy than to store a row that can never play.
     *
     * Fire and forget: this is called from Media3's callbacks, which must return
     * within a frame, and the write belongs on the library thread.
     */
    fun saveQueue(items: List<MediaItem>, currentIndex: Int) {
        if (!opened) return
        val paths = ArrayList<String>(items.size)
        val trackIds = ArrayList<Long>(items.size)
        for (item in items) {
            val uri = item.localConfiguration?.uri
            paths.add(if (uri != null && uri.scheme == "file") uri.path.orEmpty() else "")
            trackIds.add(item.mediaMetadata.extras?.getLong(EXTRA_TRACK_ID) ?: 0L)
        }
        repository.saveQueueAsync(paths, trackIds, currentIndex)
    }

    /** Stops the recorder without writing anything; used when the service dies. */
    fun close() {
        active = false
        repository.close()
    }

    private companion object {
        /**
         * Shortest session that becomes a history row at all.
         *
         * Matches the desktop's `kMinPlayedMsForHistory`.  Below one second the
         * row would mostly be noise from tracks the user tapped past by accident,
         * and the history list is something people scroll through.
         */
        const val MIN_PLAYED_MS = 1000L
    }
}
