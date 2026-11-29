// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// The seek slider.  Three problems make a naive Slider wrong here:
//
//  1. Binding value to player.position AND letting the user drag creates a
//     feedback loop: the 20 Hz poll keeps overwriting the thumb mid-drag, so the
//     thumb fights the mouse.
//  2. Seeking on every pixel moved would flood the decoder with blocking seeks.
//  3. Slider is not an AbstractButton: it has no `released` signal, so the end of
//     a drag has to be observed through the `pressed` property instead.

import QtQuick
import QtQuick.Controls.Material

Slider {
    id: control

    // Seconds of the open file; 0 when nothing is loaded.
    property real durationSeconds: player ? player.duration : 0

    from: 0
    to: Math.max(durationSeconds, 1)
    enabled: durationSeconds > 0

    // Follow playback, but never while the user holds the handle.
    Binding {
        target: control
        property: "value"
        when: !control.pressed
        value: player ? Math.min(player.position, control.to) : 0
        restoreMode: Binding.RestoreNone
    }

    // Seek once, on release.  Pressed-then-released without movement is a plain
    // click on the groove, which Qt moves the handle for, so this also covers
    // "click somewhere on the bar to jump there".
    onPressedChanged: {
        if (!pressed && player && durationSeconds > 0)
            player.seekTo(value)
    }
}
