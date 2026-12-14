// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.audio

/**
 * The minimum a row needs to become something the player can queue.
 *
 * The library has four kinds of row that can be played -- a track, a playlist
 * item, a queue entry and a history entry -- and they carry different amounts of
 * metadata.  Handing all four to the player as their own types would mean four
 * near-identical `mediaItemFor` functions, each of which is a place to forget the
 * fingerprint and silently stop recording play history.
 *
 * `trackId == 0` means the library has no row for this file.  Such an entry is
 * still playable: the path is what the decoder opens, and the id only matters for
 * ratings and play counts, both of which degrade to "not available" rather than
 * to a wrong number.
 */
data class PlayableEntry(
    val path: String,
    val trackId: Long = 0L,
    val title: String = "",
    val artist: String = "",
    val album: String = "",
    val durationMs: Long = 0L,
    val rating: Int = 0,
    val fingerprint: String = "",
    val workKey: String = "",
) {
    val playable: Boolean get() = path.isNotBlank()

    /** Title with the file name as fallback, for rows whose tags were missing. */
    val displayTitle: String
        get() = title.ifBlank { path.substringAfterLast('/').ifBlank { "（未知文件）" } }
}

fun LibraryTrack.asPlayable(): PlayableEntry = PlayableEntry(
    path = path,
    trackId = id,
    title = title,
    artist = artist,
    album = album,
    durationMs = durationMs,
    rating = rating,
    fingerprint = fingerprint,
    workKey = workKey,
)

fun PlaylistEntry.asPlayable(): PlayableEntry = PlayableEntry(
    path = path,
    trackId = trackId,
    title = title,
    artist = artist,
    album = album,
    durationMs = durationMs,
)

fun QueueEntry.asPlayable(): PlayableEntry = PlayableEntry(
    path = path,
    trackId = trackId,
    title = title,
    artist = artist,
    album = album,
    durationMs = durationMs,
    fingerprint = fingerprint,
    workKey = workKey,
)

fun PlayHistoryEntry.asPlayable(): PlayableEntry = PlayableEntry(
    path = "",
    trackId = 0L,
    title = title,
    artist = artist,
    fingerprint = fingerprint,
    workKey = workKey,
)

/**
 * Drops the rows that cannot be played and reports where the tapped row landed.
 *
 * A queue is a list of paths; a history row has no path at all, because the file
 * it names may be gone.  Playing "from here on" therefore has to compact the list
 * first, and the index has to be recomputed against the compacted list -- passing
 * the original index after dropping rows starts the queue on the wrong track.
 *
 * @return the playable entries, and the index of [startIndex] within them, or -1
 *   when that row is not playable.
 */
fun compactPlayable(
    entries: List<PlayableEntry>,
    startIndex: Int,
): Pair<List<PlayableEntry>, Int> {
    val kept = ArrayList<PlayableEntry>(entries.size)
    var start = -1
    entries.forEachIndexed { index, entry ->
        if (!entry.playable) return@forEachIndexed
        if (index == startIndex) start = kept.size
        kept += entry
    }
    return kept to start
}
