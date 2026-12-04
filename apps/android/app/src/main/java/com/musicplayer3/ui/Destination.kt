// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui

import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.List
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material.icons.filled.Search
import androidx.compose.material.icons.filled.Settings
import androidx.compose.ui.graphics.vector.ImageVector

/**
 * The four destinations, in the order the spec fixes them.
 *
 * `docs/ARCHITECTURE.md` 9 puts 库 / 播放 / 搜索 / 设置 in a Material 3
 * NavigationBar on the phone and in a permanent left sidebar on the desktop.
 * The order matters and is not a design choice: the same four things must be in
 * the same places on both platforms, so that switching devices does not mean
 * relearning where anything is.
 *
 * The icons come from `material-icons-core`, the set that ships with the Compose
 * BOM.  [Library] uses [Icons.Filled.List] rather than an album or shelf glyph:
 * the extended icon set has better ones and costs several MB, which is a bad
 * trade for four icons.
 */
enum class Destination(
    val label: String,
    val icon: ImageVector,
) {
    Library("库", Icons.Filled.List),
    Player("播放", Icons.Filled.PlayArrow),
    Search("搜索", Icons.Filled.Search),
    Settings("设置", Icons.Filled.Settings),
}
