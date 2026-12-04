// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui.theme

import androidx.compose.material3.Typography
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.sp

/**
 * Type ladder for the Android front end.
 *
 * Material 3 already defines a type scale, and the honest thing is to use it
 * rather than invent a second one: [Typography] below starts from the M3
 * defaults and only overrides the sizes where the shared spec disagrees.
 *
 * The spec's ladder (from `apps/windows/qml/Theme.qml`) is in logical pixels:
 * caption 9, small 11, body-small 12, body 13, subtitle 15, title 17,
 * title-large 18, display 20, display-large 22.  Compose uses sp, and the two
 * are not the same unit -- sp scales with the user's font-size setting, which is
 * the point of using it.  So the mapping is by *role*, not by number:
 *
 *   caption 9     -> labelSmall 11sp      (M3 has no smaller label role)
 *   small 11      -> labelMedium 12sp
 *   body-small 12 -> bodySmall 12sp
 *   body 13       -> bodyMedium 14sp
 *   subtitle 15   -> titleMedium 16sp
 *   title 17      -> titleLarge 22sp ... too big; see below
 *
 * The Qt ladder tops out at 22 px for a *display* size, while M3's headline and
 * display roles start at 24sp and go to 57sp.  A phone screen uses those for
 * screen titles that a desktop would render at 18-22 px.  Overriding M3 down to
 * the desktop numbers would make every Compose component that reads
 * `MaterialTheme.typography.titleLarge` render smaller than the platform
 * expects, so the M3 defaults are kept for the roles Compose components use
 * internally (buttons, dialogs, navigation), and the shared ladder is expressed
 * through the roles that map naturally:
 *
 *   body text        -> bodyMedium (14sp)
 *   list row primary -> bodyLarge (16sp)
 *   row secondary    -> bodySmall (12sp)
 *   section heading  -> titleMedium (16sp, medium weight)
 *   screen title     -> headlineSmall (24sp)
 *   big number       -> headlineMedium (28sp)
 *
 * That is a translation, not a copy: the spec says "these are the rungs, keep
 * their relationships", and the relationships are kept.
 */
val MusicPlayerTypography = Typography()

/**
 * Weights, named once.
 *
 * The Qt side has regular/medium/demi-bold (`fontWeightRegular/Medium/Heading`).
 * Compose's [FontWeight] has the same three under Material's names, so this
 * exists only to keep call sites from spelling `FontWeight.SemiBold` and
 * `FontWeight.Medium` inconsistently for the same job.
 */
object Weights {
    val Regular = FontWeight.Normal
    val Medium = FontWeight.Medium
    val Heading = FontWeight.SemiBold
}

/**
 * A single-row text style used by every list in the app, so a track row looks
 * the same on the library screen, the queue and the search results.
 *
 * Defined here rather than repeated per screen because the three screens were
 * written a week apart and had already drifted by one sp before this existed.
 */
object RowText {
    val Primary = TextStyle(
        fontFamily = FontFamily.Default,
        fontWeight = Weights.Regular,
        fontSize = 16.sp,
    )
    val Secondary = TextStyle(
        fontFamily = FontFamily.Default,
        fontWeight = Weights.Regular,
        fontSize = 12.sp,
    )
    val Duration = TextStyle(
        fontFamily = FontFamily.Default,
        fontWeight = Weights.Regular,
        fontSize = 12.sp,
    )
}
