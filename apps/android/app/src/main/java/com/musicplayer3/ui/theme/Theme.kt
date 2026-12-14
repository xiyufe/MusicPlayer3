// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui.theme

import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

/**
 * The app's Material 3 theme.
 *
 * Two things this deliberately does *not* do yet:
 *
 * 1. **Dynamic colour.**  The spec (docs/Architecture.md 9 item 3) says Material
 *    You is off by default and behind a `ui.dynamic_color` setting.  Wiring it
 *    now would mean every screenshot in the docs is only reproducible on phones
 *    whose wallpaper matches; it goes in with the settings screen, reading the
 *    same preference key the desktop writes.
 * 2. **A light theme the user can pick.**  `isSystemInDarkTheme()` is honoured,
 *    so a phone in light mode gets the light scheme, but there is no in-app
 *    switch: the desktop is dark-only today and adding an Android-only switch
 *    would be the first divergence between the two front ends.
 */
@Composable
fun MusicPlayerTheme(
    darkTheme: Boolean = isSystemInDarkTheme(),
    content: @Composable () -> Unit,
) {
    MaterialTheme(
        colorScheme = if (darkTheme) DarkColors else LightColors,
        typography = MusicPlayerTypography,
        content = content,
    )
}

// Material 3's own tones for this seed.  Kept private to this file: they are
// derivable from Seed by the tonal-palette algorithm, and nothing outside the
// colour scheme should reference them -- screens ask for
// MaterialTheme.colorScheme.primaryContainer.
private val PrimaryContainerDark = Color(0xFF4F378B)
private val OnPrimaryContainerDark = Color(0xFFEADDFF)
private val SecondaryDark = Color(0xFFCCC2DC)
private val SecondaryContainerDark = Color(0xFF4A4458)
private val OnSecondaryContainerDark = Color(0xFFE8DEF8)

private val PrimaryContainerLight = Color(0xFFEADDFF)
private val OnPrimaryContainerLight = Color(0xFF21005D)
private val SecondaryLight = Color(0xFF625B71)
private val SecondaryContainerLight = Color(0xFFE8DEF8)
private val OnSecondaryContainerLight = Color(0xFF1D192B)

private val DarkColors = darkColorScheme(
    // The seed.  primaryContainer is where Material 3 actually paints selected
    // and filled surfaces, so both come from the same value the desktop uses as
    // its accent.
    primary = Seed,
    onPrimary = OnAccent,
    primaryContainer = PrimaryContainerDark,
    onPrimaryContainer = OnPrimaryContainerDark,

    secondary = SecondaryDark,
    onSecondary = OnAccent,
    secondaryContainer = SecondaryContainerDark,
    onSecondaryContainer = OnSecondaryContainerDark,

    background = SurfaceDark,
    onBackground = OnSurfaceDark,
    surface = SurfaceDark,
    onSurface = OnSurfaceDark,

    surfaceVariant = SurfaceContainerHighDark,
    onSurfaceVariant = OnSurfaceVariantDark,

    surfaceContainerLowest = SurfaceDark,
    surfaceContainerLow = SurfaceContainerDark,
    surfaceContainer = SurfaceContainerDark,
    surfaceContainerHigh = SurfaceContainerHighDark,
    surfaceContainerHighest = SurfaceContainerHighestDark,

    outline = OutlineDark,
    outlineVariant = OutlineVariantDark,

    error = ErrorContainerDark,
    onError = OnAccent,
    errorContainer = ErrorContainerDark,
    onErrorContainer = OnErrorContainerDark,

    inverseSurface = OnSurfaceDark,
    inverseOnSurface = SurfaceDark,
)

private val LightColors = lightColorScheme(
    primary = Seed,
    onPrimary = OnAccent,
    primaryContainer = PrimaryContainerLight,
    onPrimaryContainer = OnPrimaryContainerLight,

    secondary = SecondaryLight,
    onSecondary = OnAccent,
    secondaryContainer = SecondaryContainerLight,
    onSecondaryContainer = OnSecondaryContainerLight,

    background = SurfaceLight,
    onBackground = OnSurfaceLight,
    surface = SurfaceLight,
    onSurface = OnSurfaceLight,

    surfaceVariant = SurfaceContainerHighLight,
    onSurfaceVariant = OnSurfaceVariantLight,

    surfaceContainerLowest = SurfaceLight,
    surfaceContainerLow = SurfaceContainerLight,
    surfaceContainer = SurfaceContainerLight,
    surfaceContainerHigh = SurfaceContainerHighLight,
    surfaceContainerHighest = SurfaceContainerHighestLight,

    outline = OutlineLight,
    outlineVariant = OutlineVariantLight,

    error = ErrorContainerLight,
    onError = OnAccent,
    errorContainer = ErrorContainerLight,
    onErrorContainer = OnErrorContainerLight,

    inverseSurface = OnSurfaceLight,
    inverseOnSurface = SurfaceLight,
)
