// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui

import com.musicplayer3.audio.LibraryTrack
import com.musicplayer3.audio.PlayHistoryEntry
import com.musicplayer3.audio.TrackQuery

/**
 * Where the library is, one entry per screen.
 *
 * The library is one destination in the bottom bar but several screens deep:
 * a category list, then the artists in it, then the tracks of one artist.  A
 * back stack rather than a single "current view" value, because the interesting
 * question on the back gesture is not "which screen" but "which screen came
 * before it" -- and for the artist list that answer is the category list, while
 * for the tracks it is the artist list.
 *
 * The stack lives in [LibraryViewModel] rather than in the composable so that a
 * rotation lands on the screen the user was reading instead of throwing them
 * back to the top.
 */
sealed interface LibraryRoute {
    data object Home : LibraryRoute

    /** One flat track list, filtered and sorted by [query]. */
    data class Tracks(val title: String, val query: TrackQuery) : LibraryRoute

    /** One of the group lists: artists, albums, genres, years. */
    data class Groups(val title: String, val kind: Int) : LibraryRoute

    /**
     * One level of the folder hierarchy, at [path]; empty means the top.
     *
     * The hierarchy is a reading of the library's scanned folders, not of the
     * disk: [path] is a folder the scanner has walked, and empty is the list of
     * checked folders themselves.
     */
    data class Folders(val path: String = "") : LibraryRoute

    data object Playlists : LibraryRoute

    data class PlaylistItems(val uid: String, val name: String) : LibraryRoute

    data object Queue : LibraryRoute

    data object History : LibraryRoute
}

/**
 * One history row, with the library track it resolves to, if any.
 *
 * History is keyed by fingerprint and outlives the library: a track the user
 * deleted keeps its history row.  Keeping the pair rather than dropping the
 * unresolvable rows means the list still tells the user they listened to that
 * track -- it just cannot be tapped.
 *
 * Playable is `hasFile`, not "the lookup found a row".  Deleting a track from
 * the library is a delete of the *file* registration, not of the row: the
 * scanner sets `has_local_file = 0` and leaves the tags in place precisely so a
 * rename or a temporarily unplugged drive does not have to re-read them.  The
 * row therefore survives the delete and `tracksByFingerprint` still finds it, so
 * a null-check alone called every deleted track playable and the list never
 * greyed anything out.
 */
data class HistoryRow(
    val entry: PlayHistoryEntry,
    val track: LibraryTrack?,
) {
    val playable: Boolean get() = track != null && track.hasFile
}
