// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Main window.
//
// Two columns and a transport bar.  The left column navigates (categories and
// pages), the right column shows whatever that navigation selected, and the
// transport bar sits under the right column only -- deliberately not aligned
// with the navigation column, because a full-width bar would put the volume and
// seek controls under a list of folder names, far from the content they act on.
//
// The window owns nothing but geometry and which page is showing.  Everything
// about the library is the controller's, everything about the queue is the
// player's, so there is exactly one place each fact can be changed.

import QtQuick
import QtQuick.Controls.Material
import QtCore
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQuick.Window

Window {
    id: window
    width: 1080
    height: 640
    minimumWidth: 720
    minimumHeight: 420
    visible: true
    title: "MusicPlayer3"
    color: Theme.colorBgBase

    // The seed colour of the shared design language.  It lives in Theme.qml now,
    // which is the Windows half of the one spec both front ends translate.
    readonly property color seedColor: Theme.seed

    // Window placement is remembered per user, not per track: the point is that
    // the next launch does not start as a 1080x640 rectangle in the middle of
    // the screen every time.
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
        // QSettings on Windows stores a bool as the *string* "true"/"false",
        // and reading it back gives a QString, not a bool -- "false" is truthy.
        // Without the explicit comparison the window would come back maximized
        // on every launch after the first clean exit, and a maximized window
        // does not save its geometry (see onClosing), so the remembered size
        // would be lost too.
        const savedMaximized = windowSettings.value("maximized", false)
        if (savedMaximized === true || savedMaximized === "true")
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

    // Which page the right column shows: 0 = library, 1 = playlists,
    // 2 = play queue, 3 = recently played, 4 = statistics.  Only 0, 1 and 2 have
    // content today; 3 and 4 say so rather than showing an empty rectangle.
    property int currentPage: 0
    property bool settingsVisible: false

    // What the library page itself shows: 0 = the track table, 1 = artists,
    // 2 = albums, 3 = artist albums.  The rail picks this and the wide column
    // swaps; the page number stays 0 the whole time, so switching between
    // "artists" and "albums" never leaves the library.
    property int libraryView: 0

    LibraryNav {
        id: nav

        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom

        currentPage: window.currentPage

        onPageSelected: function(page) {
            window.currentPage = page
            // Going to a page is also how the user leaves "artist X" behind, so
            // the category column collapses back to its list.  Without this the
            // column would keep showing an artist list while the queue is open.
            if (page !== 0) nav.category = -1
        }
        onSettingsRequested: window.settingsVisible = true
        onBrowseRequested: function(kind) {
            // Artists and albums open in the wide column, not in the rail.  The
            // page stays 0 so the library is still the place the user is in;
            // only the kind of library view changes.
            window.currentPage = 0
            window.libraryView = kind + 1
        }
    }

    ColumnLayout {
        anchors.left: nav.right
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        spacing: 0

        // --- Content -------------------------------------------------------
        StackLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            currentIndex: window.currentPage

            // 0: the library.  Four views share the page: the track table and
            // three trees (artists, albums, artist albums).  Swapping inside
            // this page instead of adding pages is what keeps "artists" a
            // library view rather than somewhere else to come back from.
            StackLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: window.libraryView

                TrackTable {
                    id: trackTable
                    onRowActivated: function(index) {
                        library.playRow(index, player && player.shuffle)
                    }
                }

                GroupTree { kind: 0 }
                GroupTree { kind: 1 }
                GroupTree { kind: 2 }
            }

            // 1: playlists.  The panel was a sidebar page; it is a full page now,
            // so its close button returns to the library instead of hiding a
            // column that no longer exists.
            PlaylistPanel {
                accentColor: window.seedColor
                onCloseRequested: window.currentPage = 0
            }

            // 2: play queue.
            QueuePanel {
                accentColor: window.seedColor
                onCloseRequested: window.currentPage = 0
            }

            // 3, 4: not built yet.  Saying so beats an empty page that looks
            // like a failed query.
            Item {
                ColumnLayout {
                    anchors.centerIn: parent
                    spacing: Theme.spacingSm
                    Label {
                        Layout.alignment: Qt.AlignHCenter
                        text: "最近播放"
                        color: Theme.colorTextHeading
                        font.pixelSize: Theme.fontSubtitle
                    }
                    Label {
                        Layout.alignment: Qt.AlignHCenter
                        text: "尚未实现（v0.4）"
                        color: Theme.colorTextTertiary
                        font.pixelSize: Theme.fontBodySmall
                    }
                }
            }

            Item {
                ColumnLayout {
                    anchors.centerIn: parent
                    spacing: Theme.spacingSm
                    Label {
                        Layout.alignment: Qt.AlignHCenter
                        text: "统计"
                        color: Theme.colorTextHeading
                        font.pixelSize: Theme.fontSubtitle
                    }
                    Label {
                        Layout.alignment: Qt.AlignHCenter
                        text: "尚未实现（v0.4）"
                        color: Theme.colorTextTertiary
                        font.pixelSize: Theme.fontBodySmall
                    }
                }
            }
        }

        // Errors live in a banner, not a toast: a toast disappears after three
        // seconds and the user may be looking away, which would leave them
        // believing the file played.  Above the transport bar so the bar never
        // shifts when one appears.
        Rectangle {
            Layout.fillWidth: true
            visible: player ? player.errorText.length > 0 : false
            implicitHeight: visible ? 40 : 0
            color: Theme.colorError

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 8

                Label {
                    Layout.fillWidth: true
                    text: player ? player.errorText : ""
                    color: Theme.colorOnAccent
                    font.pixelSize: Theme.fontBodySmall
                    elide: Text.ElideRight
                }

                Button {
                    text: "关闭"
                    flat: true
                    Material.foreground: Theme.colorOnAccent
                    onClicked: player.clearError()
                }
            }
        }

        // The transport bar spans the right column only: the left column's
        // bottom row is "设置", and stacking a seek bar under it would imply the
        // two are one table.
        NowPlayingBar {
            Layout.fillWidth: true
            accentColor: window.seedColor
        }
    }

    // Settings sits above the whole layout, navigation included.  Loading it
    // lazily keeps the folder tree from being built (and the settings database
    // from being touched by the page) until someone opens it.
    Loader {
        id: settingsLoader
        anchors.fill: parent
        z: 10
        active: window.settingsVisible
        visible: active
        source: "SettingsPage.qml"
        onLoaded: item.closeRequested.connect(function() {
            window.settingsVisible = false
        })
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

    // Ctrl+F rather than Ctrl+S: S is already shuffle, and a search box is what
    // every other player puts behind find.
    Shortcut {
        sequence: "Ctrl+F"
        onActivated: {
            window.currentPage = 0
            trackTable.searchField.focus = true
            trackTable.searchField.selectAll()
        }
    }

    Shortcut {
        sequence: "Ctrl+," 
        onActivated: window.settingsVisible = !window.settingsVisible
    }

    Shortcut {
        sequence: "Escape"
        enabled: window.settingsVisible
        onActivated: window.settingsVisible = false
    }
}
