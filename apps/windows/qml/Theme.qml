// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Design tokens for the Windows front end.
//
// The visual spec (docs/Architecture.md 9) says both front ends translate one
// shared spec rather than inventing their own: Android uses Material 3, Windows
// uses Qt Material in the Dense variant.  This file is the Windows half of that
// translation -- a single place to name the colours, the spacing ladder, the
// type ladder, the radii and the durations, so a QML file asks for "the
// secondary text colour" instead of "Grey Shade400" and the two cannot drift.
//
// What belongs here:
//
// 1. Colour values are either Material palette steps or Material 3 role
//    colours.  Palette steps are used where a tone has to match a surface the
//    Material style also paints (backgrounds, borders, the text ladder).
//    Role colours are used where a contrast pair is guaranteed by the spec
//    (error/onError, onAccent): those are fixed values by definition, not
//    omissions, and are the only literal hex below.  Success, warning and info
//    have no Material 3 role, so they are palette steps.
// 2. Only tokens that something uses, or that the next screen (the settings
//    page's tree and table) is specified to use.  A token set that guesses at future needs
//    becomes a second, unenforced spec.
//
// Two further points are recorded here because they are memory/behaviour bugs,
// not taste:
//
// - Glyphs and digits outside the basic Latin repertoire pull in a fallback font
//   chain if no family is stated.  Measured cost for one such glyph was 48 MB
//   resident.  fontFamilySymbol and fontFamilyMono exist so any text showing a
//   transport glyph or a timecode has the right family one property away.
// - The dark theme is currently the only one: isDark is a constant and no
//   surface reads a light branch.  It used to be an accident of writing
//   Material.color(Grey, Shade900) everywhere -- the Grey palette does not flip
//   with Material.theme.  The ternary below is the switch point for a real
//   theme, kept so a light theme is a value change rather than a rewrite.

pragma Singleton

import QtQuick
import QtQuick.Controls.Material

QtObject {
    // ---- accent ---------------------------------------------------------
    // The seed of the shared design language.  Writable: Android derives it
    // from the wallpaper when ui.dynamic_color is on (docs/Architecture.md 9
    // item 3, off by default), and this side would receive it the same way.
    // Every accent-derived token below is a binding, so assigning seed moves
    // all of them at once.
    property color seed: "#6750A4"

    readonly property color accent: seed

    // Selected row fill.  Mixed by hand rather than through Material.accent
    // because the wash sits on the near-black panel background: Qt's accent
    // handling assumes a light surface and comes out at the wrong weight.
    //
    // One value, not two.  This used to be 0.24 for a selected playlist and
    // 0.22 for a selected track, which is the same semantic state at two
    // alphas -- about 2/255 apart, below what the eye resolves, so the
    // difference carried no meaning and only invited the question of why.
    readonly property color colorRowSelected: Qt.rgba(seed.r, seed.g, seed.b, 0.24)

    // ---- surfaces -------------------------------------------------------
    // One background tone for the window, the toolbar, both side panels and
    // the transport bar.  Separate tones would draw seams where the layout is
    // meant to read as one surface; the borders below do the separating.
    readonly property bool isDark: true
    readonly property color colorBgBase: isDark
                                        ? Material.color(Material.Grey, Material.Shade900)
                                        : Material.color(Material.Grey, Material.Shade100)

    // Hover fill and floating edges.
    readonly property color colorBgElevated: isDark
                                             ? Material.color(Material.Grey, Material.Shade800)
                                             : Material.color(Material.Grey, Material.Shade50)

    // Modal scrim.  Qt Material already dims overlays through
    // Material.backgroundDimColor; this token is for overlays drawn by hand
    // (the tree/table popups of the settings page).
    readonly property color colorScrim: Qt.rgba(0, 0, 0, 0.45)

    // ---- borders --------------------------------------------------------
    // Hairlines, dividers and panel edges.  Same value as colorBgElevated
    // because on this palette a border and a hover fill are the same weight;
    // two names because they are two decisions.
    readonly property color colorBorder: isDark
                                         ? Material.color(Material.Grey, Material.Shade800)
                                         : Material.color(Material.Grey, Material.Shade300)

    // ---- text ladder ----------------------------------------------------
    // Six steps in the order the current screens use them.  Rungs are not
    // evenly spaced: 100/200 are near-identical by design (body text and a
    // DemiBold heading must read as the same tone) and the real separation
    // starts at 300.  The light branch mirrors the order rather than the
    // shade numbers, which is why it counts down from Shade900.
    readonly property color colorTextPrimary: isDark
                                              ? Material.color(Material.Grey, Material.Shade100)
                                              : Material.color(Material.Grey, Material.Shade900)
    readonly property color colorTextHeading: isDark
                                              ? Material.color(Material.Grey, Material.Shade200)
                                              : Material.color(Material.Grey, Material.Shade800)
    readonly property color colorTextSecondary: isDark
                                                ? Material.color(Material.Grey, Material.Shade300)
                                                : Material.color(Material.Grey, Material.Shade700)
    readonly property color colorTextTertiary: isDark
                                               ? Material.color(Material.Grey, Material.Shade400)
                                               : Material.color(Material.Grey, Material.Shade600)
    readonly property color colorTextQuaternary: isDark
                                                 ? Material.color(Material.Grey, Material.Shade500)
                                                 : Material.color(Material.Grey, Material.Shade500)
    readonly property color colorTextDisabled: isDark
                                               ? Material.color(Material.Grey, Material.Shade600)
                                               : Material.color(Material.Grey, Material.Shade400)

    // ---- semantic -------------------------------------------------------
    // Error is a Material 3 role pair (#B3261E container, #F2B8B5 on it).
    // The pair is fixed by the spec because the contrast is guaranteed;
    // deriving either from the palette would break the pair.
    readonly property color colorError: "#B3261E"
    readonly property color colorErrorText: "#F2B8B5"

    // White-on-accent is a contrast requirement, not a taste choice.
    readonly property color colorOnAccent: "#FFFFFF"

    // No Material 3 role exists for these three, so they are palette steps
    // chosen for legibility on colorBgBase (Shade300-400 keeps >= 4.5:1 on
    // #212121).  The *Bg variants are the same hue at fill weight.
    readonly property color colorSuccess: Material.color(Material.Green, Material.Shade400)
    readonly property color colorWarning: Material.color(Material.Amber, Material.Shade400)
    readonly property color colorInfo: Material.color(Material.Blue, Material.Shade300)

    // Focus ring for keyboard navigation.  The accent at full strength: on the
    // dark surfaces the ring has to survive the selected-row wash behind it.
    readonly property color colorFocusRing: accent
    readonly property int focusRingWidth: 2

    // ---- elevation ------------------------------------------------------
    // Layer indices for Material.elevation.  Qt already fixes these values
    // (button 2/8, menu 4, dialog 6, drawer 1); naming them keeps the settings
    // page popups on the same scale.  The shadow geometry itself (blur, spread) is
    // not exposed by the style, so it cannot be tokenised.
    readonly property int elevationFlat: 0
    readonly property int elevationRaised: 2
    readonly property int elevationOverlay: 4
    readonly property int elevationDialog: 6
    readonly property int elevationPressed: 8

    // ---- radii ----------------------------------------------------------
    // radiusBase is what a row highlight uses; radiusArtwork is the cover
    // square.  Rounding artwork like a list row makes it read as a card;
    // rounding a 36 px row like artwork makes it a pill.
    readonly property int radiusBase: 8
    readonly property int radiusArtwork: 18

    // ---- spacing ladder -------------------------------------------------
    // 2/4/8/10/18, not a linear scale: 2 and 4 separate controls that belong
    // together, 8 and 10 are the two panel gutters in use, 18 is the artwork
    // column's breathing room.
    readonly property int spacingXs: 2
    readonly property int spacingSm: 4
    readonly property int spacingMd: 8
    readonly property int spacingLg: 10
    readonly property int spacingXl: 18

    // ---- type ladder ----------------------------------------------------
    // Pixel sizes in use, smallest first.  fontCaption is the repeat-one "1"
    // badge, fontArtwork the placeholder note glyph.
    readonly property int fontCaption: 9
    readonly property int fontSmall: 11
    readonly property int fontBodySmall: 12
    readonly property int fontBody: 13
    readonly property int fontSubtitle: 15
    readonly property int fontTitle: 17
    readonly property int fontTitleLarge: 18
    readonly property int fontDisplay: 20
    readonly property int fontDisplayLarge: 22
    readonly property int fontArtwork: 96

    // Weights.  DemiBold is what every heading currently states inline.
    readonly property int fontWeightRegular: Font.Normal
    readonly property int fontWeightMedium: Font.Medium
    readonly property int fontWeightHeading: Font.DemiBold

    // Line height as a multiplier, not a pixel value: Qt's Text.lineHeight is a
    // multiplier and the same tone is used at several sizes.  Formula taken
    // from the token source we borrowed the ladder from -- (size + 8) / size --
    // which gives 1.62 at 13 px and 1.53 at 15 px.  Nothing applies it yet:
    // the current screens have no multi-line body text outside the two dialogs,
    // and changing those would move pixels.  The settings page's descriptions use it.
    function lineHeightFor(pixelSize) {
        return pixelSize > 0 ? (pixelSize + 8) / pixelSize : 1;
    }

    // ---- families -------------------------------------------------------
    // Body text.  Qt's implicit default on Windows already resolves to this
    // family, so stating it changes nothing today; it is stated because the
    // implicit default is a platform decision that could move.
    readonly property string fontFamilyBody: "Segoe UI"

    // Both must be stated explicitly on the Text that uses them; see the
    // header comment for the measured cost of letting Qt fall back.
    readonly property string fontFamilySymbol: "Segoe UI Symbol"
    readonly property string fontFamilyMono: "Consolas"

    // ---- motion ---------------------------------------------------------
    // Three durations, three curves.  The curves are Material 3's easing set,
    // because the Android half of the spec uses it and the Windows half has to
    // translate the same spec rather than pick its own curves.
    //
    // The curves are named Qt curves, not the M3 cubic-bezier control points,
    // because Qt 6.12.1 cannot apply bezierCurve from QML: assigning
    // easing.bezierCurve reads back as an empty list and the animation runs
    // exactly like Linear.  Measured, 4- and 8-value arrays, at 0.3 progress:
    // bezier x = 303.0 px, Linear x = 303.0 px, InQuad 92 px, OutQuad 514 px.
    // The same curve built in C++ with QEasingCurve::addCubicBezierSegment
    // gives 0.688 at 0.3, so the defect is in the QML value-type wrapper
    // (QQmlEasingValueType::setBezierCurve), not in QEasingCurve.
    //
    // So each token names the Qt curve closest to its M3 target, and the target
    // is recorded beside it.  Max |error| over 0..1 against the M3 curve:
    //   standard   (0.2, 0.0, 0.0, 1.0)     -> OutCubic, 0.132
    //   decelerate (0.05, 0.7, 0.1, 1.0)    -> OutExpo,  0.155
    //   accelerate (0.3, 0.0, 0.8, 0.15)    -> InCubic,  0.046
    // When the Qt defect is fixed, these three become the bezier arrays and
    // nothing else changes.
    //
    // Used as:  easing.type: Theme.easingStandard
    readonly property int durationFast: 100
    readonly property int durationMid: 200
    readonly property int durationSlow: 300

    readonly property int easingStandard: Easing.OutCubic
    readonly property int easingDecelerate: Easing.OutExpo
    readonly property int easingAccelerate: Easing.InCubic
}
