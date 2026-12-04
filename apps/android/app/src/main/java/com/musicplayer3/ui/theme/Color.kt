// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui.theme

import androidx.compose.ui.graphics.Color

/**
 * Colour tokens for the Android front end.
 *
 * The counterpart of `apps/windows/qml/Theme.qml`: both files translate one
 * shared spec (docs/ARCHITECTURE.md 9), so the two front ends show the same app
 * rather than two apps that happen to play the same files.  The names are
 * deliberately the same as the QML ones -- `colorTextTertiary` here,
 * `Theme.colorTextTertiary` there -- so a change to one is obviously missing
 * from the other.
 *
 * What differs, and why:
 *
 * - Material 3 has real role colours here (surface, onSurface, primary and so
 *   on), and a Compose screen should express intent through those roles rather
 *   than through raw tones.  The [MusicPlayerColors] class below therefore
 *   carries the Qt-side ladder as *named roles*, and the theme maps the Qt
 *   palette steps onto M3 roles where one exists.
 * - The Qt side is dark-only today (`isDark` is a constant).  This side keeps
 *   the light values as well, because Compose gives them to us nearly free and
 *   the M3 dynamic-colour path will need both.
 *
 * Where a value is a literal hex it is because it is fixed by spec (the error
 * pair, white on accent) or because it is the seed.  Everything else derives.
 */

/** The shared brand seed.  Matches `Theme.seed` on the desktop exactly. */
val Seed = Color(0xFF6750A4)

// --- dark surfaces ---------------------------------------------------------
//
// These are Material 3's neutral tones for a dark theme seeded from [Seed], not
// the Qt side's Grey Shade900.  The two differ by a few units of luminance
// because Material 3 derives surfaces by tonality from the seed while the Qt
// side picks palette steps; the visible result is the same near-black.
val SurfaceDark = Color(0xFF141218)
val SurfaceContainerDark = Color(0xFF211F26)
val SurfaceContainerHighDark = Color(0xFF2B2930)
val SurfaceContainerHighestDark = Color(0xFF36343B)

// --- dark text ladder ------------------------------------------------------
//
// Five steps, the same semantic order as the Qt side's six (Primary, Heading,
// Secondary, Tertiary, Quaternary, Disabled).  Material 3 collapses Primary and
// Heading into onSurface plus a weight, which is why the Compose ladder starts
// at onSurface and the heading tone is a role of its own.
val OnSurfaceDark = Color(0xFFE6E0E9)
val OnSurfaceVariantDark = Color(0xFFCAC4D0)
val TextTertiaryDark = Color(0xFF938F99)
val TextQuaternaryDark = Color(0xFF79747E)
val TextDisabledDark = Color(0xFF4A4458)

// --- dark borders ----------------------------------------------------------
val OutlineDark = Color(0xFF49454F)
val OutlineVariantDark = Color(0xFF2B2930)

// --- light surfaces --------------------------------------------------------
val SurfaceLight = Color(0xFFFEF7FF)
val SurfaceContainerLight = Color(0xFFF3EDF7)
val SurfaceContainerHighLight = Color(0xFFECE6F0)
val SurfaceContainerHighestLight = Color(0xFFE6E0E9)

// --- light text ladder -----------------------------------------------------
val OnSurfaceLight = Color(0xFF1D1B20)
val OnSurfaceVariantLight = Color(0xFF49454F)
val TextTertiaryLight = Color(0xFF79747E)
val TextQuaternaryLight = Color(0xFF938F99)
val TextDisabledLight = Color(0xFFCAC4D0)

// --- light borders ---------------------------------------------------------
val OutlineLight = Color(0xFF79747E)
val OutlineVariantLight = Color(0xFFCAC4D0)

// --- semantic --------------------------------------------------------------
//
// The error pair is fixed by Material 3 spec: the contrast between container and
// on-container is what makes the pair legible, so deriving either from the
// palette would break it.  Same values as the Qt side, intentionally.
val ErrorContainerDark = Color(0xFFB3261E)
val OnErrorContainerDark = Color(0xFFF2B8B5)
val ErrorContainerLight = Color(0xFFB3261E)
val OnErrorContainerLight = Color(0xFFF2B8B5)

// Success, warning and info have no Material 3 role, so they are chosen for
// legibility on the dark surface (>= 4.5:1).  The Qt side picks the same hues
// from the Material palette.
val Success = Color(0xFF66BB6A)
val Warning = Color(0xFFFFCA28)
val Info = Color(0xFF64B5F6)

// White on accent is a contrast requirement, not a taste choice.
val OnAccent = Color(0xFFFFFFFF)
