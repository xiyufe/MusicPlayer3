// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui

/**
 * `m:ss`, the one place the app formats a duration.
 *
 * Kept here rather than in the screens that use it because three of them do --
 * the home screen's time row, the mini player's readout and the track rows -- and
 * three copies of `"%d:%02d"` is how the queue and the library end up disagreeing
 * about whether 3:05 is `3:05` or `3:5`.
 *
 * Zero means "not known yet", not "zero seconds": a track that has not been
 * opened has no duration, and `0:00` there would look like a fact.
 */
internal fun formatClock(seconds: Double): String {
    if (seconds <= 0.0) return "0:00"
    val total = seconds.toLong()
    return "%d:%02d".format(total / 60, total % 60)
}
