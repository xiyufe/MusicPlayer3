// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// Sidebar: the playlists the user built, and the entries of the selected one.
//
// Deliberately plain.  What this panel has to be is *usable* -- create, rename,
// delete, reorder, double click to play, and copy entries to another playlist
// -- and it is worth getting those right before it is worth making them pretty.
//
// Adding songs is done from a queue row or another playlist row ("add to
// playlist" in the context menu), not from a file picker: a picker can only
// take one file at a time, and songs already in the target list were being
// added a second time.
//
// Reordering is a two-step gesture: pressing and dragging only moves a marker,
// and the move is committed on release.  Committing on every crossing would
// reset the model mid-drag (the controller re-reads the whole list from SQLite
// after each change), which cancels the press and drops the drag.

import QtQuick
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: panel

    required property color accentColor
    /// Reported back so the window can drop the sidebar when it gets too narrow.
    signal closeRequested()

    // `playlists` is a context property, so QML is free to evaluate these
    // bindings before it exists (and again while the engine tears the scene
    // down, after it is gone).  Reading an attribute of a null object throws
    // "Cannot read property 'x' of null" -- eight times on every start, one per
    // binding below.  These mirrors treat a missing controller as "not loaded
    // yet", which is what it is: the list is simply empty for a frame.
    readonly property var listModel: playlists ? playlists.playlists : null
    readonly property var itemModel: playlists ? playlists.items : null
    readonly property bool listAvailable: playlists ? playlists.available : false
    readonly property string listError: playlists ? playlists.lastError : ""
    readonly property string listName: playlists ? playlists.currentName : ""

    color: Theme.colorBgBase

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 10
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            spacing: 4

            Label {
                Layout.fillWidth: true
                text: "播放列表"
                color: Theme.colorTextHeading
                font.pixelSize: Theme.fontSubtitle
                font.weight: Font.DemiBold
            }

            ToolButton {
                text: "+"
                font.pixelSize: Theme.fontTitleLarge
                Material.foreground: panel.accentColor
                ToolTip.visible: hovered
                ToolTip.text: "新建播放列表"
                onClicked: nameDialog.openFor("create", -1, "")
            }

            ToolButton {
                text: "\u00D7"
                font.pixelSize: Theme.fontTitleLarge
                Material.foreground: Theme.colorTextTertiary
                ToolTip.visible: hovered
                ToolTip.text: "收起播放列表"
                onClicked: panel.closeRequested()
            }
        }

        ListView {
            id: playlistList
            Layout.fillWidth: true
            Layout.preferredHeight: Math.max(90, Math.min(180, panel.height * 0.32))
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: panel.listModel

            delegate: Item {
                id: playlistRow
                required property int index
                required property string name
                required property int count

                width: playlistList.width
                height: 36

                Rectangle {
                    anchors.fill: parent
                    radius: Theme.radiusBase
                    color: playlistList.currentIndex === playlistRow.index
                           ? Theme.colorRowSelected
                           : (playlistMouse.containsMouse
                              ? Theme.colorBgElevated
                              : "transparent")
                }

                Label {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    verticalAlignment: Text.AlignVCenter
                    text: playlistRow.name + "  (" + playlistRow.count + ")"
                    color: Theme.colorTextPrimary
                    font.pixelSize: Theme.fontBody
                    elide: Text.ElideRight
                }

                MouseArea {
                    id: playlistMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onClicked: function (mouse) {
                        playlists.selectPlaylist(playlistRow.index)
                        if (mouse.button === Qt.RightButton)
                            playlistMenu.popup()
                    }
                }

                Menu {
                    id: playlistMenu
                    MenuItem {
                        text: "重命名"
                        onTriggered: nameDialog.openFor("rename", playlistRow.index,
                                                        playlistRow.name)
                    }
                    MenuItem {
                        text: "删除"
                        onTriggered: confirmDialog.openFor(playlistRow.index, playlistRow.name)
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: Theme.colorBgElevated
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 4

            Label {
                Layout.fillWidth: true
                text: panel.listName.length > 0
                      ? panel.listName
                      : "（未选择）"
                color: Theme.colorTextSecondary
                font.pixelSize: Theme.fontBody
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
        }

        ListView {
            id: itemList
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: panel.itemModel

            // Pending reorder.  -1 means no drag in progress.
            property int dragFrom: -1
            property int dropAt: -1

            // Multi-selection.  Reset whenever the model is rebuilt (switching
            // playlists, adding, removing): a row index kept across a reload
            // would point at a different song.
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
            function rowsFor(row) {
                return isSelected(row) ? selectedRows : [row]
            }
            function clearSelection() {
                selectedRows = []
            }

            Connections {
                target: playlists
                function onCurrentChanged() {
                    itemList.clearSelection()
                    itemList.lastClickedRow = -1
                }
            }

            // The model object itself is constant, so watch it for a rebuild
            // instead of a controller signal: after a reload the saved row
            // numbers mean different songs, and acting on them would hit the
            // wrong rows.
            Connections {
                target: panel.itemModel
                function onModelReset() {
                    itemList.clearSelection()
                    itemList.lastClickedRow = -1
                }
            }

            delegate: Item {
                id: entry
                required property int index
                required property string title
                required property string subtitle
                required property string durationText

                width: itemList.width
                height: 48

                Rectangle {
                    anchors.fill: parent
                    radius: Theme.radiusBase
                    color: itemList.isSelected(entry.index)
                           ? Theme.colorRowSelected
                           : (entryMouse.containsMouse
                              ? Theme.colorBgElevated
                              : "transparent")
                }

                // Where the entry will land if the drag is released now.
                Rectangle {
                    visible: itemList.dragFrom >= 0 && itemList.dropAt === entry.index
                             && itemList.dragFrom !== entry.index
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    height: 2
                    color: panel.accentColor
                }

                ColumnLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 8
                    spacing: 0

                    Item { Layout.fillHeight: true }

                    Label {
                        Layout.fillWidth: true
                        text: entry.title
                        color: Theme.colorTextPrimary
                        font.pixelSize: Theme.fontBody
                        elide: Text.ElideRight
                        opacity: (itemList.dragFrom === entry.index) ? 0.4 : 1.0
                    }

                    Label {
                        Layout.fillWidth: true
                        visible: entry.subtitle.length > 0
                        text: entry.subtitle
                        color: Theme.colorTextQuaternary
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

                    onPressed: {
                        itemList.dragFrom = entry.index
                        itemList.dropAt = entry.index
                    }

                    onPositionChanged: function (mouse) {
                        if (!pressed || itemList.dragFrom < 0)
                            return
                        const point = mapToItem(itemList, mouse.x, mouse.y)
                        const target = itemList.indexAt(point.x, point.y)
                        if (target >= 0)
                            itemList.dropAt = target
                    }

                    onReleased: {
                        if (itemList.dragFrom >= 0 && itemList.dropAt >= 0
                                && itemList.dropAt !== itemList.dragFrom)
                            playlists.moveItem(itemList.dragFrom, itemList.dropAt)
                        itemList.dragFrom = -1
                        itemList.dropAt = -1
                    }

                    onDoubleClicked: playlists.playItem(entry.index)

                    onClicked: function (mouse) {
                        if (mouse.button === Qt.RightButton) {
                            // Right-click inside an existing selection acts on
                            // the selection; outside it, on this row alone.
                            if (!itemList.isSelected(entry.index))
                                itemList.selectOnly(entry.index)
                            itemList.lastClickedRow = entry.index
                            itemMenu.popup()
                            return
                        }
                        if (mouse.modifiers & Qt.ControlModifier) {
                            itemList.toggleSelected(entry.index)
                        } else if (mouse.modifiers & Qt.ShiftModifier
                                   && itemList.lastClickedRow >= 0) {
                            itemList.selectRange(itemList.lastClickedRow, entry.index)
                        } else {
                            itemList.selectOnly(entry.index)
                            playlists.playItem(entry.index)
                        }
                        itemList.lastClickedRow = entry.index
                    }

                    Menu {
                        id: itemMenu
                        MenuItem {
                            text: "播放"
                            onTriggered: playlists.playItem(entry.index)
                        }
                        // "Play next" and "add to queue" are separate actions on
                        // purpose: one inserts right after the current track and
                        // is consumed once, the other appends and stays.  Folding
                        // them into one menu item would make "add to queue" jump
                        // the queue the moment the user used it twice.
                        MenuItem {
                            text: "下一首播放"
                            onTriggered: playlists.playNext(entry.index)
                        }
                        MenuItem {
                            text: "添加到播放队列"
                            onTriggered: playlists.appendToQueue(entry.index)
                        }
                        Menu {
                            id: addToPlaylistMenu
                            title: "添加到播放列表"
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
                                    onTriggered: playlists.addItemRows(
                                                     targetUid,
                                                     itemList.rowsFor(entry.index))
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
                            text: "从列表移除"
                            onTriggered: playlists.removeItem(entry.index)
                        }
                    }
                }
            }
        }

        // The database failing to open is not an empty playlist list: say so,
        // because an empty list invites the user to create a playlist that will
        // not survive a restart either.
        Label {
            Layout.fillWidth: true
            visible: !panel.listAvailable
            wrapMode: Text.WordWrap
            text: "播放列表功能不可用：" + panel.listError
            color: Theme.colorErrorText
            font.pixelSize: Theme.fontSmall
        }

        Label {
            Layout.fillWidth: true
            visible: panel.listAvailable && panel.listError.length > 0
            wrapMode: Text.WordWrap
            text: panel.listError
            color: Theme.colorErrorText
            font.pixelSize: Theme.fontSmall
        }
    }

    Dialog {
        id: nameDialog

        property string mode: "create"
        property int row: -1

        title: mode === "create" ? "新建播放列表" : "重命名播放列表"
        modal: true
        anchors.centerIn: parent
        standardButtons: Dialog.Ok | Dialog.Cancel

        function openFor(what, index, current) {
            mode = what
            row = index
            nameField.text = current
            open()
        }

        onAccepted: {
            if (mode === "create")
                playlists.createPlaylist(nameField.text)
            else
                playlists.renamePlaylist(row, nameField.text)
        }

        contentItem: TextField {
            id: nameField
            implicitWidth: 260
            placeholderText: "名称"
            selectByMouse: true
            onAccepted: nameDialog.accept()
        }
    }

    Dialog {
        id: confirmDialog

        property int row: -1
        property string name: ""

        title: "删除播放列表"
        modal: true
        anchors.centerIn: parent
        standardButtons: Dialog.Ok | Dialog.Cancel

        function openFor(index, label) {
            row = index
            name = label
            open()
        }

        onAccepted: playlists.deletePlaylist(row)

        contentItem: Item {
            implicitWidth: 300
            implicitHeight: messageLabel.implicitHeight

            Label {
                id: messageLabel
                width: parent.width
                wrapMode: Text.WordWrap
                text: "删除「" + confirmDialog.name + "」？列表里的条目会被一并移除。"
            }
        }
    }

    // Adding songs happens through the "add to playlist" menu item on a queue
    // row or another playlist row, so there is no file dialog here.  A file
    // dialog could only add one file at a time, and it duplicated whatever the
    // same song already in the list.
}
