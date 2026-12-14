// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui

import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.graphics.vector.PathParser
import androidx.compose.ui.unit.dp

/**
 * The two transport glyphs, drawn here rather than pulled from a dependency.
 *
 * `material-icons-core` (the set that ships with the Compose BOM) has
 * [androidx.compose.material.icons.Icons.Filled.PlayArrow] but no pause, and
 * adding `material-icons-extended` for the one missing glyph costs several MB
 * in the APK.  Two paths are cheaper than that, and they are the same two paths
 * Material uses.
 *
 * These are `internal` because only this package draws them; a public vector
 * would invite a second copy elsewhere.
 */
internal val PlayGlyph: ImageVector
    get() = glyph("M8 5v14l11-7z")

internal val PauseGlyph: ImageVector
    get() = glyph("M6 5h4v14H6zM14 5h4v14h-4z")

/**
 * A play glyph with a line through the end, for "this track has finished".
 *
 * Shown instead of the plain play triangle when the engine has run off the end
 * of the file, because pressing play there restarts from zero and nothing else
 * on the screen says so.
 */
internal val ReplayGlyph: ImageVector
    get() = glyph("M12 5V1L7 6l5 5V7c3.31 0 6 2.69 6 6s-2.69 6-6 6-6-2.69-6-6H4c0 4.42 3.58 8 8 8s8-3.58 8-8-3.58-8-8-8z")

/**
 * Previous / next, for the transport row on the home screen.
 *
 * Material's `skip_next` and `skip_previous` are the same triangles plus a bar,
 * which is the one glyph pair a music player cannot do without and the core icon
 * set does not carry.
 */
internal val SkipPreviousGlyph: ImageVector
    get() = glyph("M6 6h2v12H6zm3.5 6l8.5 6V6z")

internal val SkipNextGlyph: ImageVector
    get() = glyph("M6 18l8.5-6L6 6v12zM16 6v12h2V6h-2z")

/** Shuffle: two crossing arrows, drawn as the four strokes Material uses. */
internal val ShuffleGlyph: ImageVector
    get() = glyph(
        "M10.59 9.17L5.41 4 4 5.41l5.17 5.17 1.42-1.41zM14.5 4l2.04 2.04L4 18.59 " +
            "5.41 20 17.96 7.46 20 9.5V4h-5.5zm.33 9.41l-1.41 1.41 3.13 3.13L14.5 20H20v-5.5" +
            "l-2.04 2.04-3.13-3.13z",
    )

/** A list with a plus, for "add to playlist". */
internal val PlaylistAddGlyph: ImageVector
    get() = glyph(
        "M14 10H2v2h12v-2zm0-4H2v2h12V6zm4 8v-4h-2v4h-4v2h4v4h2v-4h4v-2h-4zM2 16h8v-2H2v2z",
    )

/** Four sliders, for the equaliser destination. */
internal val EqualizerGlyph: ImageVector
    get() = glyph("M7 20h2V8H7v12zM3 20h2V4H3v16zm8 0h2v-8h-2v8zm4 0h2V6h-2v14z")

/** A note over list lines, for the playlists destination. */
internal val PlaylistGlyph: ImageVector
    get() = glyph(
        "M15 6H3v2h12V6zm0 4H3v2h12v-2zM3 16h8v-2H3v2zM17 6v8.18c-.31-.11-.65-.18-1-.18" +
            "-1.66 0-3 1.34-3 3s1.34 3 3 3 3-1.34 3-3V8h3V6h-5z",
    )

/** A clock with an arrow around it, for the history destination. */
internal val HistoryGlyph: ImageVector
    get() = glyph(
        "M13 3c-4.97 0-9 4.03-9 9H1l3.89 3.89.07.14L9 12H6c0-3.87 3.13-7 7-7s7 3.13 7 " +
            "7-3.13 7-7 7c-1.93 0-3.68-.79-4.94-2.06l-1.42 1.42C8.27 19.99 10.51 21 13 " +
            "21c4.97 0 9-4.03 9-9s-4.03-9-9-9zm-1 5v5l4.28 2.54.72-1.21-3.5-2.08V8H12z",
    )

/** A clock, for the sleep timer. */
internal val SleepTimerGlyph: ImageVector
    get() = glyph(
        "M15 1H9v2h6V1zm-4 13h2V8h-2v6zm8.03-6.61l1.42-1.42c-.43-.51-.9-.99-1.41-1.41" +
            "l-1.42 1.42C16.07 4.74 14.12 4 12 4c-4.97 0-9 4.03-9 9s4.02 9 9 9 9-4.03 " +
            "9-9c0-2.12-.74-4.07-1.97-5.61zM12 20c-3.87 0-7-3.13-7-7s3.13-7 7-7 7 3.13 7 " +
            "7-3.13 7-7 7z",
    )

/** Filled heart, the rating unit. */
internal val HeartGlyph: ImageVector
    get() = glyph(
        "M12 21.35l-1.45-1.32C5.4 15.36 2 12.28 2 8.5 2 5.42 4.42 3 7.5 3c1.74 0 " +
            "3.41.81 4.5 2.09C13.09 3.81 14.76 3 16.5 3 19.58 3 22 5.42 22 8.5c0 " +
            "3.78-3.4 6.86-8.55 11.54L12 21.35z",
    )

/** Hollow heart, for the slots past the current rating. */
internal val HeartOutlineGlyph: ImageVector
    get() = glyph(
        "M16.5 3c-1.74 0-3.41.81-4.5 2.09C10.91 3.81 9.24 3 7.5 3 4.42 3 2 5.42 2 " +
            "8.5c0 3.78 3.4 6.86 8.55 11.54L12 21.35l1.45-1.32C18.6 15.36 22 12.28 22 " +
            "8.5 22 5.42 19.58 3 16.5 3zm-4.4 15.55l-.1.1-.1-.1C7.14 14.24 4 11.39 4 " +
            "8.5 4 6.5 5.5 5 7.5 5c1.54 0 3.04.99 3.57 2.36h1.87C13.46 5.99 14.96 5 " +
            "16.5 5c2 0 3.5 1.5 3.5 3.5 0 2.89-3.14 5.74-7.9 10.05z",
    )

/**
 * The library categories that the core icon set cannot express.
 *
 * `material-icons-core` has a person, a date and a gear, which covers artist,
 * year and settings, but nothing for a folder, a disc, a tag or the plain "T"
 * that marks a title list.  Drawing four paths is cheaper than the several MB
 * that `material-icons-extended` would add for them, which is the same trade
 * already made for the transport glyphs above.
 */
internal val FolderGlyph: ImageVector
    get() = glyph(
        "M10 4H4c-1.1 0-1.99.9-1.99 2L2 18c0 1.1.9 2 2 2h16c1.1 0 2-.9 2-2V8c0-1.1-.9-2-2-2h-8" +
            "l-2-2z",
    )

internal val TitleGlyph: ImageVector
    get() = glyph("M5 4v3h5.5v12h3V7H19V4z")

internal val AlbumGlyph: ImageVector
    get() = glyph(
        "M12 2C6.48 2 2 6.48 2 12s4.48 10 10 10 10-4.48 10-10S17.52 2 12 2zm0 14.5c-2.49 " +
            "0-4.5-2.01-4.5-4.5S9.51 7.5 12 7.5s4.5 2.01 4.5 4.5-2.01 4.5-4.5 4.5zm0-5.5c-.55 " +
            "0-1 .45-1 1s.45 1 1 1 1-.45 1-1-.45-1-1-1z",
    )

/** A disc in front of a shelf, for "this album, by this artist". */
internal val ArtistAlbumGlyph: ImageVector
    get() = glyph(
        "M20 2H8c-1.1 0-2 .9-2 2v12c0 1.1.9 2 2 2h12c1.1 0 2-.9 2-2V4c0-1.1-.9-2-2-2zm-2 " +
            "5h-3v5.5c0 1.38-1.12 2.5-2.5 2.5S10 13.88 10 12.5s1.12-2.5 2.5-2.5c.57 0 " +
            "1.08.19 1.5.51V5h4v2zM4 6H2v14c0 1.1.9 2 2 2h14v-2H4V6z",
    )

/** A price tag, for genre: a genre is a label applied to tracks, nothing more. */
internal val GenreGlyph: ImageVector
    get() = glyph(
        "M17.63 5.84C17.27 5.33 16.67 5 16 5L5 5.01C3.9 5.01 3 5.9 3 7v10c0 1.1.9 1.99 2 " +
            "1.99L16 19c.67 0 1.27-.33 1.63-.84L22 12l-4.37-6.16z",
    )

/** Three lines with a play triangle, for the play queue. */
internal val QueueGlyph: ImageVector
    get() = glyph("M4 6h16v2H4zm0 5h10v2H4zm0 5h6v2H4zm9 0l5 3-5 3z")

/** Bars of increasing height, for the statistics destination. */
internal val StatsGlyph: ImageVector
    get() = glyph("M5 9.2h3V19H5zM10.6 5h2.8v14h-2.8zm5.6 8H19v6h-2.8z")

/** A left arrow, for the drill-down header. */
internal val BackGlyph: ImageVector
    get() = glyph("M20 11H7.83l5.59-5.59L12 4l-8 8 8 8 1.41-1.41L7.83 13H20v-2z")

private fun glyph(pathData: String): ImageVector =
    ImageVector.Builder(
        defaultWidth = 24.dp,
        defaultHeight = 24.dp,
        viewportWidth = 24f,
        viewportHeight = 24f,
    ).apply {
        addPath(
            pathData = PathParser().parsePathString(pathData).toNodes(),
            // White because every call site tints the vector through `Icon`'s
            // contentColor; baking a theme colour in here would be overridden
            // anyway and would make the constant wrong for the other theme.
            fill = SolidColor(Color.White),
        )
    }.build()
