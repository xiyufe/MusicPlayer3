// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Main window.  v0.1 deliberately has no library browser: the point of this
// milestone is that a file can be opened and heard, so the whole UI is one
// player surface plus the ways to get audio into it (button, drag and drop,
// command line).

import QtQuick
import QtQuick.Controls.Material
import QtCore
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQuick.Window

Window {
    id: window
    width: 900
    height: 560
    minimumWidth: 620
    minimumHeight: 420
    visible: true
    title: "MusicPlayer3"
    color: Material.color(Material.Grey, Material.Shade900)

    // The seed colour of the shared design language.  Kept here as one constant
    // so the two front ends can be kept in step.
    readonly property color seedColor: "#6750A4"

    // Window placement is remembered per user, not per track: the point is that
    // the next launch does not start as a 900x560 rectangle in the middle of the
    // screen every time.
    //
    // Stored through the same QSettings file the controller uses (organisation
    // and application name are set in main.cpp), so there is one config file for
    // the whole program rather than two.
    Settings {
        id: windowSettings
        category: "window"
    }

    // A saved position is only meaningful if that screen still exists.  Saving
    // (-2000, 300) on a monitor that has since been unplugged would otherwise
    // open the window off screen with no way to drag it back.
    //
    // Note: a QML Screen object has no availableGeometry property (the desktop
    // area comes as desktopAvailableWidth/Height beside the screen's origin in
    // virtualX/virtualY); reading availableGeometry returns undefined and used
    // to throw on every start.
    function positionIsOnSomeScreen(x, y) {
        const screens = Qt.application.screens
        for (let i = 0; i < screens.length; ++i) {
            const s = screens[i]
            if (s.virtualX === undefined || s.desktopAvailableWidth === undefined)
                continue
            if (x + 80 >= s.virtualX
                    && x <= s.virtualX + s.desktopAvailableWidth - 80
                    && y >= s.virtualY
                    && y <= s.virtualY + s.desktopAvailableHeight - 40)
                return true
        }
        return false
    }

    Component.onCompleted: {
        const savedWidth = windowSettings.value("width", 0)
        const savedHeight = windowSettings.value("height", 0)
        if (savedWidth >= minimumWidth && savedHeight >= minimumHeight) {
            width = savedWidth
            height = savedHeight
        }
        const savedX = windowSettings.value("x", NaN)
        const savedY = windowSettings.value("y", NaN)
        if (isFinite(savedX) && isFinite(savedY) && positionIsOnSomeScreen(savedX, savedY)) {
            x = savedX
            y = savedY
        }
        if (windowSettings.value("maximized", false))
            visibility = Window.Maximized
    }

    // Save on close rather than continuously: dragging a window would otherwise
    // write the config file dozens of times a second.
    onClosing: function(close) {
        // Maximized geometry is the screen's, not the user's choice; saving it
        // would make the window un-maximize into a full-screen-sized rectangle.
        if (visibility !== Window.Maximized) {
            windowSettings.setValue("width", width)
            windowSettings.setValue("height", height)
            windowSettings.setValue("x", x)
            windowSettings.setValue("y", y)
        }
        windowSettings.setValue("maximized", visibility === Window.Maximized)
    }

    // Audio gets in through the sidebar: add files to a playlist, then double
    // click a row.  There is deliberately no "open file" button and no drop
    // target any more -- a single file opened that way became its own folder
    // queue, which is a second, invisible notion of "what am I listening to".
    // The command line still takes a file, because that is how the app is driven
    // from a script during development.

    // Sidebar visibility.  On a narrow window the player needs the width more
    // than the user needs the list visible; the toggle is in the toolbar and a
    // shortcut, so hiding it never means losing access to it.
    property bool sidebarVisible: true

    // Which sidebar page is showing: 0 = playlists, 1 = the play queue.  Two
    // fixed pages rather than a tab bar because the toolbar already carries the
    // switches, and a tab bar inside a 250 px column wastes a row on labels the
    // user just read.
    property int sidebarPage: 0

    // One-shot: collapse the panel the first time the window turns narrow.  It
    // cannot be done in Component.onCompleted, because the window is still at its
    // declared size then -- the geometry restore and the user's own resize both
    // land later.  Deliberately not a binding: after this fires once the toggle
    // is the user's alone, and reopening at a narrow width is allowed.
    property bool sidebarAutoCollapsed: false
    onWidthChanged: {
        if (!sidebarAutoCollapsed && width < 760) {
            sidebarAutoCollapsed = true
            sidebarVisible = false
        }
    }

    // Two modes, because the transport bar has a hard floor of about 470 px
    // (three buttons, the play button, both time labels, a 90 px seek slider,
    // margins and the tightest spacing) and that floor has to fit beside the
    // sidebar: 250 + 470 = 720, so below 760 the sidebar stops taking part in
    // the layout and floats over the player instead, like a drawer.
    //
    // Squeezing the bar instead would push the seek slider and the total time off
    // the right edge -- controls that are simply unreachable, which is worse than
    // a panel drawn on top of the artwork.
    readonly property bool sidebarOverlay: width < 760

    PlaylistPanel {
        id: playlistPanel
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        z: window.sidebarOverlay ? 2 : 0
        width: window.sidebarVisible ? 250 : 0
        visible: window.sidebarVisible && window.sidebarPage === 0
        accentColor: window.seedColor
        // Its own opaque background (the panel is a Rectangle) means overlaying
        // needs nothing extra; adding a border in that mode is what makes it
        // read as a layer instead of a clipped column.
        border.width: window.sidebarOverlay ? 1 : 0
        border.color: Material.color(Material.Grey, Material.Shade800)
        onCloseRequested: window.sidebarVisible = false
    }

    QueuePanel {
        id: queuePanel
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        z: window.sidebarOverlay ? 2 : 0
        width: window.sidebarVisible ? 250 : 0
        visible: window.sidebarVisible && window.sidebarPage === 1
        accentColor: window.seedColor
        border.width: window.sidebarOverlay ? 1 : 0
        border.color: Material.color(Material.Grey, Material.Shade800)
        onCloseRequested: window.sidebarVisible = false
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: (window.sidebarVisible && !window.sidebarOverlay)
                            ? playlistPanel.width : 0
        spacing: 0

        // Header: the app name and the one action that gets audio in.
        ToolBar {
            Layout.fillWidth: true
            Material.background: Material.color(Material.Grey, Material.Shade900)

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 20
                anchors.rightMargin: 20

                Label {
                    text: "MusicPlayer3"
                    color: Material.color(Material.Grey, Material.Shade100)
                    font.pixelSize: 17
                    font.weight: Font.DemiBold
                    Layout.fillWidth: true
                }

                Button {
                    text: window.sidebarVisible ? "隐藏列表" : "显示列表"
                    flat: true
                    Material.foreground: Material.color(Material.Grey, Material.Shade300)
                    onClicked: window.sidebarVisible = !window.sidebarVisible
                }

                Button {
                    text: "播放列表"
                    flat: true
                    checkable: false
                    Material.foreground: (window.sidebarVisible && window.sidebarPage === 0)
                                         ? window.seedColor
                                         : Material.color(Material.Grey, Material.Shade400)
                    onClicked: {
                        window.sidebarPage = 0
                        window.sidebarVisible = true
                    }
                }

                Button {
                    text: "队列" + (player.queueSize > 0 ? "  " + player.queueSize : "")
                    flat: true
                    Material.foreground: (window.sidebarVisible && window.sidebarPage === 1)
                                         ? window.seedColor
                                         : Material.color(Material.Grey, Material.Shade400)
                    onClicked: {
                        window.sidebarPage = 1
                        window.sidebarVisible = true
                    }
                }
            }
        }

        // Middle: artwork.  The cover comes from the audio file's own PICTURE
        // block, served through the `cover` image provider; when the file has
        // none the Image never becomes Ready and we fall back to a generated
        // placeholder, which is more honest than a blank rectangle that looks
        // like a bug.
        Item {
            id: artworkArea
            Layout.fillWidth: true
            Layout.fillHeight: true

            // The artwork is the one flexible element here.  With a fixed
            // 220 px square plus two text rows and their spacings, the column
            // is taller than the middle region as soon as the window is
            // shortened, and the artist line gets clipped by the transport
            // bar.  Clamp instead of fixing: 220 px is the comfortable size,
            // 120 px the smallest that still reads as artwork, and the 110 px
            // left over covers both labels, the two spacings and some air.
            readonly property int coverSize: Math.max(120,
                Math.min(220, height - 110, width - 80))

            ColumnLayout {
                anchors.centerIn: parent
                spacing: 18

                Item {
                    Layout.alignment: Qt.AlignHCenter
                    implicitWidth: artworkArea.coverSize
                    implicitHeight: artworkArea.coverSize

                    Rectangle {
                        anchors.fill: parent
                        radius: 18
                        color: Qt.lighter(window.seedColor, 1.25)

                        Text {
                            anchors.centerIn: parent
                            text: "\u266B"
                            // 显式指定字体族，理由见下：不写这一行，Qt 会发现基本
                            // 拉丁字体（Arial）没有这个字形，去走字体回退链，把
                            // 一个很大的回退字体拉进内存 —— 实测多占 48 MB。
                            font.family: "Segoe UI Symbol"
                            color: "#FFFFFF"
                            font.pixelSize: 96
                        }
                    }

                    Image {
                        id: coverImage
                        anchors.fill: parent
                        // Empty source when there is no artwork: requesting a
                        // missing image makes Qt log a provider failure every
                        // time the binding is re-evaluated, and "file has no
                        // cover" is a normal case, not a fault.  coverRevision is
                        // bumped on every track change so that two consecutive
                        // songs with same-size covers do not make QML reuse the
                        // cached pixmap of the previous track.
                        source: (player && player.hasCover)
                                ? "image://cover/current?" + player.coverRevision
                                : ""
                        // Crop instead of letterbox: cover art is square in practice, and
                        // a filled square behind a rounded mask reads better than a
                        // floating letterboxed image.
                        fillMode: Image.PreserveAspectCrop
                        visible: status === Image.Ready
                        // Not asynchronous: the provider decodes from an in-memory buffer
                        // (already capped at 512 px), so there is no I/O to hide.
                        asynchronous: false
                        cache: false
                    }

                    // Hairline border: keeps artwork from bleeding into the background on
                    // light and dark covers alike, and makes the placeholder and the real
                    // cover look like the same surface.
                    Rectangle {
                        anchors.fill: parent
                        radius: 18
                        color: "transparent"
                        border.color: Material.color(Material.Grey, Material.Shade800)
                        border.width: 1
                    }
                }

                Label {
                    Layout.alignment: Qt.AlignHCenter
                    text: (player && player.title.length > 0) ? player.title : "尚未打开文件"
                    color: Material.color(Material.Grey, Material.Shade100)
                    font.pixelSize: 22
                    font.weight: Font.DemiBold
                    elide: Text.ElideMiddle
                    Layout.maximumWidth: window.width - 120
                }

                // Second line: artist / album.  Only shown when the file really carried
                // those tags -- an empty line under the title reads as a rendering bug
                // rather than as "this file has no tags".
                Label {
                    Layout.alignment: Qt.AlignHCenter
                    visible: text.length > 0
                    text: {
                        if (!player)
                            return ""
                        const parts = []
                        if (player.artist.length > 0)
                            parts.push(player.artist)
                        if (player.album.length > 0)
                            parts.push(player.album)
                        return parts.join(" \u00B7 ")
                    }
                    color: Material.color(Material.Grey, Material.Shade400)
                    font.pixelSize: 13
                    elide: Text.ElideRight
                    Layout.maximumWidth: window.width - 120
                }
            }
        }

        // Errors live in a banner, not a toast: a toast disappears after three
        // seconds and the user may be looking away, which would leave them
        // believing the file played.  Same reasoning as the sync banner.
        Rectangle {
            Layout.fillWidth: true
            visible: player ? player.errorText.length > 0 : false
            implicitHeight: visible ? 44 : 0
            color: "#B3261E"

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 20
                anchors.rightMargin: 8

                Label {
                    Layout.fillWidth: true
                    text: player ? player.errorText : ""
                    color: "#FFFFFF"
                    font.pixelSize: 13
                    elide: Text.ElideRight
                }

                Button {
                    text: "关闭"
                    flat: true
                    Material.foreground: "#FFFFFF"
                    onClicked: player.clearError()
                }
            }
        }

        NowPlayingBar {
            Layout.fillWidth: true
            accentColor: window.seedColor
        }
    }

    // Keyboard: space toggles playback, left/right seek by five seconds.  These
    // are the only shortcuts a one-file player needs.
    Shortcut {
        sequence: "Space"
        onActivated: if (player) player.togglePlayPause()
    }

    Shortcut {
        sequence: "Left"
        onActivated: if (player) player.seekTo(Math.max(0, player.position - 5))
    }

    Shortcut {
        sequence: "Right"
        onActivated: if (player) player.seekTo(player.position + 5)
    }

    // Transport keys are the familiar ones, not invented ones: Ctrl+Left/Right
    // for track skip (plain arrows already seek), S for shuffle, R for repeat.
    Shortcut {
        sequence: "Ctrl+Left"
        onActivated: if (player) player.previousTrack()
    }

    Shortcut {
        sequence: "Ctrl+Right"
        onActivated: if (player) player.nextTrack()
    }

    Shortcut {
        sequence: "S"
        onActivated: if (player) player.toggleShuffle()
    }

    Shortcut {
        sequence: "R"
        onActivated: if (player) player.cycleRepeat()
    }

    Shortcut {
        sequence: "Up"
        onActivated: if (player) player.setVolume(Math.min(1, player.volume + 0.05))
    }

    Shortcut {
        sequence: "Down"
        onActivated: if (player) player.setVolume(Math.max(0, player.volume - 0.05))
    }

    Shortcut {
        sequence: "Ctrl+B"
        onActivated: window.sidebarVisible = !window.sidebarVisible
    }
}
