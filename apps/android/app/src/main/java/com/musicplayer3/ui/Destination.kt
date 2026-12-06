// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui

import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.List
import androidx.compose.material.icons.filled.Settings
import androidx.compose.ui.graphics.vector.ImageVector

/**
 * The five places the bottom bar can take you.
 *
 * The home screen is not on this list.  It is where the app opens and where the
 * back button returns to, so it is a place you *are* rather than a place you go;
 * listing it here would mean the bar has a selected item at launch and would
 * turn "back" into "go to the first tab", which is not what back means.
 *
 * The order matches the sketch in `docs/AndroidUI.md`: library, playlists,
 * equaliser, history, settings.  It also matches the desktop's left rail, which
 * is the point -- the two front ends are translations of one information
 * architecture.
 *
 * The icons are drawn in `Glyphs.kt` rather than taken from
 * `material-icons-core`: that set is the 49 glyphs the Compose BOM ships, and it
 * has no equaliser, no history and no playlist-with-a-note.  Adding
 * `material-icons-extended` for those three would cost several MB, which is the
 * same trade this app already refused for the pause button.  The two that the
 * core set does have (a plain list and a gear) are used as they are.
 */
enum class Destination(val label: String, val icon: ImageVector) {
    Library("曲库", Icons.Filled.List),
    Playlist("播放列表", PlaylistGlyph),
    Equalizer("均衡器", EqualizerGlyph),
    History("播放历史", HistoryGlyph),
    Settings("设置", Icons.Filled.Settings),
}
