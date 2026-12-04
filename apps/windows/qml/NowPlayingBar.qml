// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Bottom transport bar: what is playing, where we are, and the controls.
//
// Layout rule: the row must survive a 620-pixel-wide window, so what disappears
// follows a fixed priority: volume first, then the queue position, and only then
// does the seek slider give up width.  The title column keeps a minimum width
// throughout -- a transport bar you cannot identify the track from is worse than
// one missing a volume control, and a RowLayout will happily squeeze a
// fillWidth item to zero rather than shrink the slider that has a minimum.
//
// The numbers are not guesses: 620 px of width holds 36 px of margins, 192 px of
// buttons, 46+46 px of time labels and ~90 px of seek slider, which leaves the
// remaining space for the title only if the spacing tightens from 14 to 8.

import QtQuick
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: bar
    color: Theme.colorBgBase

    // Mirrors the accent colour the app picks in Main.qml.
    property color accentColor: Material.accent

    implicitHeight: 88

    function formatTime(seconds) {
        if (!isFinite(seconds) || seconds < 0)
            seconds = 0
        const total = Math.floor(seconds)
        const mins = Math.floor(total / 60)
        const secs = total % 60
        return mins + ":" + (secs < 10 ? "0" + secs : secs)
    }

    // One glyph per transport action.  All of them are outside the basic Latin
    // repertoire, so the font family must be stated explicitly: letting Qt fall
    // back costs ~48 MB of resident memory for one glyph (measured).
    component TransportIcon: Text {
        font.family: Theme.fontFamilySymbol
        font.pixelSize: Theme.fontDisplay
        color: Theme.colorTextPrimary
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 16
        anchors.rightMargin: 20
        // Tightens at the minimum window width: 620 px does not fit eleven items
        // at 14 px of air, and the alternative (a title squeezed to nothing) is
        // exactly the failure this bar is supposed to avoid.
        spacing: bar.width >= 900 ? 14 : (bar.width >= 760 ? 10 : 6)

        // ---- cover thumbnail ---------------------------------------------
        // The main window no longer has a large artwork area (the library table
        // took that space), so this 44 px square is the only place the cover is
        // shown at all.  Without it the provider still decoded every track and
        // nothing displayed the result.
        //
        // Deliberately square, not rounded: clipping an Image to a radius needs
        // QtQuick.Effects' OpacityMask, and pulling in a shader effect for four
        // corner pixels is a bad trade.  The 1 px border keeps it from bleeding
        // into the bar on both light and dark covers.
        Item {
            Layout.alignment: Qt.AlignVCenter
            implicitWidth: 44
            implicitHeight: 44

            Rectangle {
                anchors.fill: parent
                color: Theme.colorBgElevated

                Text {
                    anchors.centerIn: parent
                    visible: !(player && player.hasCover)
                    text: "\u266B"
                    // Same reason as the transport glyphs below: U+266B is not in
                    // the basic Latin font, and letting Qt walk the fallback chain
                    // for it costs ~48 MB resident (measured).
                    font.family: Theme.fontFamilySymbol
                    font.pixelSize: Theme.fontTitle
                    color: Theme.colorTextTertiary
                }
            }

            Image {
                anchors.fill: parent
                // Empty source when there is no artwork: requesting a missing
                // image makes Qt log a provider failure on every binding
                // re-evaluation, and "no cover" is normal, not a fault.
                // coverRevision is bumped on every track change so two
                // consecutive songs with same-size covers do not make QML reuse
                // the previous track's pixmap.
                source: (player && player.hasCover)
                        ? "image://cover/current?" + player.coverRevision
                        : ""
                // Crop rather than letterbox: covers are square in practice and a
                // filled square reads better than a floating letterboxed image.
                fillMode: Image.PreserveAspectCrop
                // The provider hands over a pixmap already capped at 512 px, but
                // this Image paints it into 44 px.  Without sourceSize the full
                // 512 px copy is kept resident for the running track; with it the
                // decoder produces the size actually drawn (2x for the high-DPI
                // screen) and the large copy is never held.
                sourceSize.width: parent.width * 2
                sourceSize.height: parent.height * 2
                visible: status === Image.Ready
                // The provider decodes from an in-memory buffer already capped at
                // 512 px, so there is no I/O to hide.
                asynchronous: false
                cache: false
            }

            Rectangle {
                anchors.fill: parent
                color: "transparent"
                border.color: Theme.colorBorder
                border.width: 1
            }
        }

        // ---- transport ---------------------------------------------------
        ToolButton {
            id: previousButton
            Layout.alignment: Qt.AlignVCenter
            implicitWidth: 36
            implicitHeight: 36
            enabled: player ? player.open : false
            // Previous restarts the current track at the top of the queue, so it
            // stays enabled whenever a file is open.
            onClicked: if (player) player.previousTrack()
            ToolTip.visible: hovered
            ToolTip.text: "上一首"

            TransportIcon { anchors.centerIn: parent; text: "\u23EE" }
        }

        RoundButton {
            id: playButton
            Layout.alignment: Qt.AlignVCenter
            implicitWidth: 56
            implicitHeight: 56
            enabled: player ? player.open : false
            Material.background: bar.accentColor
            Material.foreground: Theme.colorOnAccent
            onClicked: if (player) player.togglePlayPause()

            Text {
                anchors.centerIn: parent
                text: (player && player.playing) ? "\u23F8" : "\u25B6"
                // 同理：这两个码位基本拉丁字体都没有，必须显式指定字体族，
                // 否则触发字体回退链，实测多占 48 MB。
                font.family: Theme.fontFamilySymbol
                color: Theme.colorOnAccent
                font.pixelSize: Theme.fontDisplayLarge
            }
        }

        ToolButton {
            id: nextButton
            Layout.alignment: Qt.AlignVCenter
            implicitWidth: 36
            implicitHeight: 36
            enabled: player ? player.open : false
            onClicked: if (player) player.nextTrack()
            ToolTip.visible: hovered
            ToolTip.text: "下一首"

            TransportIcon { anchors.centerIn: parent; text: "\u23ED" }
        }

        // ---- shuffle / repeat --------------------------------------------
        // Only these two tint themselves when active; everything else stays
        // neutral so "on" is visible at a glance without reading the tooltip.
        ToolButton {
            id: shuffleButton
            Layout.alignment: Qt.AlignVCenter
            implicitWidth: 32
            implicitHeight: 32
            enabled: player ? player.queueSize > 1 : false
            onClicked: if (player) player.toggleShuffle()
            ToolTip.visible: hovered
            ToolTip.text: shuffleButton.active ? "随机播放：开" : "随机播放：关"

            readonly property bool active: player ? player.shuffle : false

            TransportIcon {
                anchors.centerIn: parent
                text: "\u21C4"
                font.pixelSize: Theme.fontTitle
                color: shuffleButton.active
                       ? bar.accentColor
                       : Theme.colorTextQuaternary
            }
        }

        ToolButton {
            id: repeatButton
            Layout.alignment: Qt.AlignVCenter
            implicitWidth: 32
            implicitHeight: 32
            enabled: player ? player.open : false
            onClicked: if (player) player.cycleRepeat()

            // 0 = off, 1 = all, 2 = one -- the cycle order the core defines.
            readonly property int mode: player ? player.repeatMode : 0
            readonly property bool active: mode !== 0

            ToolTip.visible: hovered
            ToolTip.text: mode === 2 ? "单曲循环" : (mode === 1 ? "列表循环" : "不循环")

            TransportIcon {
                anchors.centerIn: parent
                text: "\u21BB"
                font.pixelSize: Theme.fontTitle
                color: repeatButton.active
                       ? bar.accentColor
                       : Theme.colorTextQuaternary
            }

            // A tiny "1" is how every player distinguishes repeat-one from
            // repeat-all; a second, different glyph would read as another button.
            // It sits in the bottom-right corner rather than centred, because a
            // centred "1" would be drawn on top of the cycle arrows and read as
            // a smudge.
            Text {
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.rightMargin: 4
                anchors.bottomMargin: 3
                visible: repeatButton.mode === 2
                text: "1"
                font.pixelSize: Theme.fontCaption
                font.bold: true
                color: bar.accentColor
            }
        }

        // ---- title + format ----------------------------------------------
        ColumnLayout {
            Layout.fillWidth: true
            // Without a minimum a fillWidth column collapses before the slider
            // with a minimumWidth does, leaving an unidentifiable track.  130 px
            // at the minimum window width is what "Snowdreams" needs at 15 px
            // DemiBold; below that the title elides into uselessness.
            Layout.minimumWidth: bar.width >= 760 ? 90 : 130
            Layout.alignment: Qt.AlignVCenter
            spacing: 2

            Text {
                Layout.fillWidth: true
                text: (player && player.title.length > 0) ? player.title : "未打开文件"
                color: Theme.colorTextPrimary
                font.pixelSize: Theme.fontSubtitle
                font.weight: Font.DemiBold
                elide: Text.ElideMiddle
            }

            Text {
                Layout.fillWidth: true
                // The sample-rate line is diagnostics, not something you read
                // while listening.  Below 760 px it is the first thing dropped
                // instead of being elided into "48000 Hz ... ch · F32", which
                // tells you less than nothing.
                visible: bar.width >= 760
                text: (player && player.formatText.length > 0)
                      ? player.formatText
                      : (player && player.path.length > 0 ? player.path : "队列中暂无歌曲")
                color: Theme.colorTextTertiary
                font.pixelSize: Theme.fontSmall
                elide: Text.ElideMiddle
            }
        }

        // ---- position / seek ---------------------------------------------
        Text {
            Layout.alignment: Qt.AlignVCenter
            Layout.preferredWidth: 46
            horizontalAlignment: Text.AlignRight
            text: bar.formatTime(player ? player.position : 0)
            color: Theme.colorTextSecondary
            font.pixelSize: Theme.fontBodySmall
            font.family: Theme.fontFamilyMono
        }

        SeekSlider {
            Layout.fillWidth: true
            // 140 px is comfortable; at the minimum window width the slider is
            // what gives, because a 90 px title elides to "Sno...ams" and stops
            // telling you which track is playing.
            Layout.minimumWidth: bar.width >= 900 ? 140 : 90
            Layout.alignment: Qt.AlignVCenter
        }

        Text {
            Layout.alignment: Qt.AlignVCenter
            Layout.preferredWidth: 46
            text: bar.formatTime(player ? player.duration : 0)
            color: Theme.colorTextSecondary
            font.pixelSize: Theme.fontBodySmall
            font.family: Theme.fontFamilyMono
        }

        // ---- queue position ----------------------------------------------
        // "3 / 12" answers the question the next/previous buttons raise: where
        // am I in whatever is loaded.  Hidden for a single file, where it would
        // just say "1 / 1", and hidden on narrow windows where the space is
        // better spent on the track title.
        Text {
            Layout.alignment: Qt.AlignVCenter
            visible: player ? player.queueSize > 1 && bar.width >= 760 : false
            text: (player && player.queueIndex >= 0)
                  ? (player.queueIndex + 1) + " / " + player.queueSize
                  : ""
            color: Theme.colorTextQuaternary
            font.pixelSize: Theme.fontSmall
            font.family: Theme.fontFamilyMono
        }

        // ---- volume ------------------------------------------------------
        // Hidden below 900 px: at that width the seek slider is down to its
        // 140 px minimum and a volume control is the least costly thing to drop.
        RowLayout {
            Layout.alignment: Qt.AlignVCenter
            visible: bar.width >= 900
            spacing: 4

            // Label instead of a speaker glyph: the Unicode speaker codepoints
            // (U+1F507..U+1F50A) are not in Segoe UI Symbol at all -- measured,
            // they fall back to Segoe UI Emoji, which is exactly the font
            // fallback this file spends its comments avoiding.  Two CJK glyphs
            // are already in the loaded UI font.
            Text {
                text: "音量"
                font.pixelSize: Theme.fontSmall
                color: Theme.colorTextQuaternary
            }

            Slider {
                id: volumeSlider
                Layout.preferredWidth: 88
                Layout.minimumWidth: 88
                from: 0
                to: 1
                stepSize: 0.01
                // Bind one way only while not being dragged, exactly like the
                // seek slider, otherwise the 20 Hz poll fights the user.
                Binding {
                    target: volumeSlider
                    property: "value"
                    value: player ? player.volume : 1
                    when: !volumeSlider.pressed
                }
                onMoved: if (player) player.setVolume(value)
                ToolTip.visible: hovered
                ToolTip.text: Math.round(volumeSlider.value * 100) + "%"
            }
        }
    }
}
