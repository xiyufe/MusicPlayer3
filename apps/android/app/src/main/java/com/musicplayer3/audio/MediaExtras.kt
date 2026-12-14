// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.audio

/**
 * Keys for the media item extras that carry library data through a session.
 *
 * Extras rather than a side channel because the queue lives in the service: the
 * screen may be gone, rotated, or recreated, and the only thing that survives all
 * three is the `MediaItem` itself.
 *
 * These live in `audio` rather than `ui` because both sides need them: the UI
 * writes them when it builds the queue, and [CorePlayer] reads them when it
 * writes a play record.  A constant that only one of the two could see would be
 * a string duplicated in two packages, which is the same bug as a typo but
 * harder to grep.
 */
internal const val EXTRA_TRACK_ID = "com.musicplayer3.TRACK_ID"
internal const val EXTRA_RATING = "com.musicplayer3.RATING"

/**
 * Identity the play recorder writes the history row under.
 *
 * The fingerprint is the only stable name for the song: a row id does not
 * survive a re-scan, and a path changes when the file is moved.
 */
internal const val EXTRA_FINGERPRINT = "com.musicplayer3.FINGERPRINT"
internal const val EXTRA_WORK_KEY = "com.musicplayer3.WORK_KEY"
