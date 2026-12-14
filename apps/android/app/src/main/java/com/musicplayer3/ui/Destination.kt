// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui

import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.List
import androidx.compose.material.icons.filled.Settings
import androidx.compose.ui.graphics.vector.ImageVector

/**
 * The four doors in the bottom bar.
 *
 * The home screen is not one of them: it is where you are, not somewhere you go.
 * Listing it would give the bar a selected item the moment the app opens, and
 * turn the back gesture into "return to the first tab".
 *
 * Four, not five: the playlists moved into the library (they are a way of
 * looking at the library, not a separate place) and the play history moved into
 * the library too (same reason).  The bottom bar is a set of tools, and a tool
 * you visit once a week does not earn a permanent slot.
 *
 * Icons only, no labels: four Chinese labels at this width either truncate or
 * force the icon size down, and the icons are unambiguous at 26 dp.
 */
enum class Destination(val label: String, val icon: ImageVector) {
    Library("曲库", Icons.Filled.List),
    Equalizer("均衡器与混响", EqualizerGlyph),
    Stats("统计", StatsGlyph),
    Settings("设置", Icons.Filled.Settings),
}
