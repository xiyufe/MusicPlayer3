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

/**
 * `h:mm:ss`, for a total that is a sum of many tracks rather than one.
 *
 * A folder holding "202 首" runs for hours, and `13:05` next to a play control
 * would read as thirteen minutes -- the trailing hours column is what says this
 * is a total, not a position.
 */
internal fun formatTotalClock(durationMs: Long): String {
    val total = durationMs / 1000L
    return "%d:%02d:%02d".format(total / 3600, (total % 3600) / 60, total % 60)
}

/**
 * How much has been listened to, in words rather than in a clock.
 *
 * Deliberately the same wording as `formatPlayed()` in
 * `apps/windows/player_controller.cpp`: the statistics screen is the one place
 * the two platforms can be compared side by side, and "2 小时 5 分钟" next to
 * "125 分钟" reads like a bug in one of them.
 *
 * Minutes rather than seconds because the total is cumulative listening time:
 * a library played for a year is not made more precise by counting its seconds.
 */
internal fun formatPlayed(playedMs: Long): String {
    val totalMinutes = playedMs / 60_000L
    if (totalMinutes < 1L) return "不到 1 分钟"
    val hours = totalMinutes / 60L
    val minutes = totalMinutes % 60L
    return when {
        hours == 0L -> "$minutes 分钟"
        minutes == 0L -> "$hours 小时"
        else -> "$hours 小时 $minutes 分钟"
    }
}

/**
 * When a history row was played, in the smallest form that is still unambiguous.
 *
 * "14:32" alone is wrong for anything older than today, and a full timestamp on
 * every row is noise -- history is read top-down, so only the first row or two
 * are usually from today.
 */
internal fun formatHistoryTime(playedAtMs: Long): String {
    if (playedAtMs <= 0L) return ""
    val played = java.time.Instant.ofEpochMilli(playedAtMs)
        .atZone(java.time.ZoneId.systemDefault())
    val now = java.time.ZonedDateTime.now()
    val clock = "%02d:%02d".format(played.hour, played.minute)
    val day = played.toLocalDate()
    return when {
        day == now.toLocalDate() -> "今天 $clock"
        day == now.toLocalDate().minusDays(1) -> "昨天 $clock"
        day.year == now.year -> "%02d-%02d $clock".format(day.monthValue, day.dayOfMonth)
        else -> "%d-%02d-%02d".format(day.year, day.monthValue, day.dayOfMonth)
    }
}
