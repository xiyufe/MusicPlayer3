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
