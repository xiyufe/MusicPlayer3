// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Sidebar page: what is queued up to play.
//
// The list is only a view.  Every mutation goes through PlayerController
// (`player`), because the controller owns the queue and the play order -- a
// panel that reordered the queue itself would be a second source of truth and
// the two would disagree the first time a track ended.
//
// Missing files stay in the list, dimmed, and are not played.  Dropping them
// silently would be the wrong trade: the user can see what they queued and
// re-point it, whereas a queue that quietly forgets entries looks like data
// loss.

import QtQuick
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: panel

    required property color accentColor
    signal closeRequested()

    // Multi-selection is a mode, not a permanent state: outside it a click plays
    // a row, which is the whole point of a queue.  Ctrl and Shift still work
    // without the mode for the impatient, but the mode is what makes the
    // checkboxes appear so the selection is visible rather than implied.
    property bool selectionMode: false

    color: Theme.colorBgBase

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Same toolbar geometry as RecentPlays: 38 px, flush with the top of the
        // page, 12 px in from the sides.  The old version sat inside a 10 px
        // padded column, which pushed the title ten pixels lower than the page
        // beside it -- the row height was already right, the offset was not.
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 38
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            spacing: Theme.spacingMd

            Label {
                Layout.fillWidth: true
                text: panel.selectionMode
                      ? "已选 " + queueList.selectedRows.length + " 首"
                      : "播放队列"
                color: Theme.colorTextHeading
                font.pixelSize: Theme.fontSubtitle
                font.weight: Theme.fontWeightHeading
            }

            // The toolbar is 38 px from `Layout.preferredHeight`, but a
            // RowLayout cannot be shorter than the tallest thing in it, and a
            // Material ToolButton asks for about 44.  Measured against the same
            // window: this page's separator sat 44 px below the top while
            // RecentPlays' sat at 38.  These three are therefore pinned to the
            // same 26 px the mode buttons in RecentPlays use -- the height the
            // row was asking for all along.
            ToolButton {
                visible: panel.selectionMode
                text: "完成"
                implicitHeight: 26
                leftPadding: 6
                rightPadding: 6
                font.pixelSize: Theme.fontBodySmall
                Material.foreground: panel.accentColor
                ToolTip.visible: hovered
                ToolTip.text: "退出多选"
                onClicked: {
                    panel.selectionMode = false
                    queueList.clearSelection()
                }
            }

            ToolButton {
                text: "清空"
                implicitHeight: 26
                leftPadding: 6
                rightPadding: 6
                font.pixelSize: Theme.fontBodySmall
                enabled: player.queueSize > 0
                Material.foreground: enabled ? panel.accentColor
                                             : Theme.colorTextDisabled
                ToolTip.visible: hovered
                ToolTip.text: "清空播放队列"
                onClicked: player.clearQueue()
            }

            ToolButton {
                text: "\u00D7"
                implicitHeight: 26
                leftPadding: 6
                rightPadding: 6
                font.pixelSize: Theme.fontTitleLarge
                Material.foreground: Theme.colorTextTertiary
                ToolTip.visible: hovered
                ToolTip.text: "收起播放队列"
                onClicked: panel.closeRequested()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: Theme.colorBorder
        }

        ListView {
            id: queueList
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 4
            Layout.rightMargin: 4
            Layout.bottomMargin: 4
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: player.queueModel
            // Row recycling, and no off-screen row cache.  A ListView otherwise keeps
            // a buffer of delegates beyond both edges and destroys them as they leave,
            // so scrolling a 1482-row table builds and throws away hundreds of delegate
            // trees.  Measured on this machine, opening the track list: 167.5 MB working
            // set / 425.4 MB private by default, 144.2 / 320.1 with these two.
            cacheBuffer: 0
            reuseItems: true
            visible: player.queueSize > 0

            // Multi-selection, kept as a plain array replaced wholesale on every
            // change so bindings re-evaluate.  Rows are identified by index, and
            // the model is rebuilt from scratch on every queue mutation, which
            // drops the selection -- deliberately: rows that moved underneath a
            // stale index would make "add these three" add the wrong three.
            property var selectedRows: []
            property int lastClickedRow: -1

            function isSelected(row) {
                return selectedRows.indexOf(row) >= 0
            }
            function selectOnly(row) {
                selectedRows = [row]
            }
            function toggleSelected(row) {
                const kept = selectedRows.filter(function (value) {
                    return value !== row
                })
                if (kept.length === selectedRows.length)
                    kept.push(row)
                selectedRows = kept
            }
            function selectRange(from, to) {
                const low = Math.min(from, to)
                const high = Math.max(from, to)
                const rows = []
                for (let row = low; row <= high; ++row) rows.push(row)
                selectedRows = rows
            }
            /// Rows the next action applies to: the selection when the clicked
            /// row is part of it, otherwise just the clicked row.
            function rowsFor(row) {
                return isSelected(row) ? selectedRows : [row]
            }
            function clearSelection() {
                selectedRows = []
            }

            // Follow the queue as it plays.  Only when the user has not scrolled
            // away: yanking the view back on every track change makes browsing
            // the queue impossible while something is playing.
            Connections {
                target: player
                function onQueueChanged() {
                    queueList.clearSelection()
                    queueList.lastClickedRow = -1
                    if (queueList.currentIndex >= 0 && queueList.atYBeginning)
                        queueList.positionViewAtIndex(queueList.currentIndex,
                                                      ListView.Contain)
                }
            }

            delegate: Item {
                id: entry
                required property int index
                required property string title
                required property string subtitle
                required property string durationText
                required property string origin
                required property bool missing
                required property bool current

                // Only one of the four origins is shown: "play next" is the one
                // the user just asked for and expects to vanish.  Colouring all
                // four would mean remembering four rules for a distinction that
                // rarely matters.
                readonly property bool oneShot: origin === "play_next"

                width: queueList.width
                height: 44

                // The row that is playing right now.  A filled bar on the left
                // edge rather than a colour change on the whole row: the same
                // accent is used for selection elsewhere, and "where the playhead
                // is" is a different question from "what did I click".
                Rectangle {
                    visible: entry.current
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: 3
                    color: panel.accentColor
                }

                Rectangle {
                    anchors.fill: parent
                    radius: Theme.radiusBase
                    color: queueList.isSelected(entry.index)
                           ? Theme.colorRowSelected
                           : (entryMouse.containsMouse
                              ? Theme.colorBgElevated
                              : "transparent")
                }

                // The checkbox appears only in selection mode.  Keeping the slot
                // out of the way otherwise means the title keeps its full width
                // when the queue is just a queue.
                CheckBox {
                    id: entryCheck
                    visible: panel.selectionMode
                    anchors.left: parent.left
                    anchors.leftMargin: 2
                    anchors.verticalCenter: parent.verticalCenter
                    width: visible ? 28 : 0
                    height: 28
                    padding: 0
                    checked: queueList.isSelected(entry.index)
                    onClicked: queueList.toggleSelected(entry.index)
                }

                ColumnLayout {
                    anchors.fill: parent
                    anchors.leftMargin: panel.selectionMode ? 32 : 10
                    anchors.rightMargin: 8
                    spacing: 0

                    Item { Layout.fillHeight: true }

                    Label {
                        Layout.fillWidth: true
                        text: entry.title
                        // Dimmed, not hidden: the entry is still what the user
                        // asked for, the file is simply not where it was.
                        color: entry.missing
                               ? Theme.colorTextDisabled
                               : (entry.oneShot ? panel.accentColor
                                                : Theme.colorTextPrimary)
                        font.pixelSize: Theme.fontBody
                        elide: Text.ElideRight
                    }

                    Label {
                        Layout.fillWidth: true
                        visible: entry.subtitle.length > 0
                        text: entry.subtitle
                        color: entry.missing ? Theme.colorErrorText
                                             : Theme.colorTextQuaternary
                        font.pixelSize: Theme.fontSmall
                        elide: Text.ElideRight
                    }

                    Item { Layout.fillHeight: true }
                }

                Label {
                    anchors.right: parent.right
                    anchors.rightMargin: 10
                    anchors.verticalCenter: parent.verticalCenter
                    text: entry.durationText
                    color: Theme.colorTextDisabled
                    font.pixelSize: Theme.fontSmall
                }

                MouseArea {
                    id: entryMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton

                    onClicked: function (mouse) {
                        if (mouse.button === Qt.RightButton) {
                            // Right-clicking outside the selection acts on the
                            // clicked row only; clicking inside it keeps the
                            // selection so the menu can work on all of it.
                            if (!queueList.isSelected(entry.index))
                                queueList.selectOnly(entry.index)
                            queueList.lastClickedRow = entry.index
                            queueMenu.popup()
                            return
                        }
                        if (mouse.modifiers & Qt.ControlModifier) {
                            queueList.toggleSelected(entry.index)
                            queueList.lastClickedRow = entry.index
                            return
                        }
                        if ((mouse.modifiers & Qt.ShiftModifier)
                                && queueList.lastClickedRow >= 0) {
                            queueList.selectRange(queueList.lastClickedRow,
                                                  entry.index)
                            return
                        }
                        // In selection mode a click selects instead of playing;
                        // otherwise picking three rows would start three tracks
                        // on the way to picking the third.
                        if (panel.selectionMode) {
                            queueList.toggleSelected(entry.index)
                            queueList.lastClickedRow = entry.index
                            return
                        }
                        queueList.selectOnly(entry.index)
                        queueList.lastClickedRow = entry.index
                        // A missing file cannot be played, and pretending to
                        // start it would leave the transport bar lying about
                        // what is happening.
                        if (!entry.missing)
                            player.playQueueRow(entry.index)
                    }

                    // Right-clicking a queue row is about maintaining the queue,
                    // so "play" is not here: a plain click already plays.  The
                    // playlist entry is the child Menu below and nothing else --
                    // an outer MenuItem with the same title used to sit above it,
                    // which rendered as the same line twice.
                    Menu {
                        id: queueMenu

                        Menu {
                            id: addToPlaylistMenu
                            title: queueList.rowsFor(entry.index).length > 1
                                   ? "添加到播放列表（%1 首）".arg(queueList.rowsFor(entry.index).length)
                                   : "添加到播放列表"
                            enabled: playlists.currentIndex >= 0

                            // One item per playlist, rebuilt on open so a list
                            // created a moment ago is already there.
                            onAboutToShow: {
                                while (count > 0) removeItem(itemAt(0))
                                const rows = playlists.targets()
                                for (let i = 0; i < rows.length; ++i) {
                                    addItem(playlistEntry.createObject(null, {
                                        text: rows[i].name,
                                        targetUid: rows[i].uid
                                    }))
                                }
                                if (count === 0)
                                    addItem(emptyHint.createObject(null, {}))
                            }

                            Component {
                                id: playlistEntry
                                MenuItem {
                                    property string targetUid: ""
                                    onTriggered: playlists.addQueueRows(
                                                     targetUid,
                                                     queueList.rowsFor(entry.index))
                                }
                            }

                            Component {
                                id: emptyHint
                                MenuItem {
                                    text: "还没有播放列表"
                                    enabled: false
                                }
                            }
                        }

                        MenuItem {
                            text: panel.selectionMode ? "退出多选" : "多选"
                            checkable: true
                            checked: panel.selectionMode
                            onTriggered: {
                                panel.selectionMode = !panel.selectionMode
                                if (!panel.selectionMode)
                                    queueList.clearSelection()
                                else if (!queueList.isSelected(entry.index))
                                    queueList.selectOnly(entry.index)
                            }
                        }

                        MenuSeparator {}

                        MenuItem {
                            text: queueList.rowsFor(entry.index).length > 1
                                  ? "从队列移除（%1 首）".arg(queueList.rowsFor(entry.index).length)
                                  : "从队列移除"
                            onTriggered: player.removeQueueEntries(
                                             queueList.rowsFor(entry.index))
                        }
                    }
                }
            }
        }

        Label {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: player.queueSize === 0
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            wrapMode: Text.WordWrap
            text: "队列是空的。在左侧播放列表里双击一首歌开始播放，整张列表就会成为队列。"
            color: Theme.colorTextQuaternary
            font.pixelSize: Theme.fontSmall
        }
    }
}
