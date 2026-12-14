import QtQuick
import QtQuick.Controls.Material
import QtQuick.Layouts

// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// FolderHierarchy: the wide column's browser for the library by folder.
//
// Browsing the library by folder.
//
// One level at a time: the subfolders of where we are, then the files that sit
// directly in it.  A subfolder is opened, not flattened into its parent, so the
// music listed here is exactly the music that plays when a row is activated --
// flattening would make "play this folder" quietly mean "play everything below
// it", which the list itself would contradict.
//
// Everything comes from the library scan.  The disk is never enumerated: a
// folder the user has not added to the library is not in the database, and
// walking the filesystem here would show music that the rest of the app cannot
// play.
Rectangle {
    id: folders

    // Current level.  Empty means the top: the library roots themselves.
    property string folderPath: ""

    // The library roots, used for two things: deciding whether "up" is still
    // inside the library, and stating where a row sits relative to its root.
    property var roots: []

    // The direct files of the current level, in the order they are listed.
    // The play queue is built from this, not from the row model, so a row and
    // the queue cannot disagree about which file is which.
    property var files: []

    property var contextTrack: null

    readonly property int rowHeight: 26
    readonly property bool atTop: folderPath.length === 0

    color: Theme.colorBgBase

    // --- Rows ---------------------------------------------------------------
    //
    // A ListModel rather than a JS array: appending to an array reassigns the
    // whole model and rebuilds every delegate, which is visible as a flash on
    // a folder with a few hundred files.
    ListModel {
        id: rowModel
    }

    // Role names carry no `id` (that collides with QML's own id property).
    function rowObject(type, name, detail, count, durationMs, path, trackIndex,
                       durationText, missing, trackId) {
        return {
            type: type,
            name: name,
            detail: detail,
            count: count,
            durationMs: durationMs,
            path: path,
            trackIndex: trackIndex,
            durationText: durationText,
            missing: missing,
            trackId: trackId
        }
    }

    function folderRowObject(entry) {
        return rowObject(0, entry.name, "", entry.trackCount, entry.durationMs,
                         entry.path, -1, "", false, 0)
    }

    function fileRowObject(track, index) {
        // The album, not the artist: on a folder screen the artist is often the
        // same for every file in it (a rip of one album), while the album is
        // what tells two files with the same title apart.
        return rowObject(1, track.title, track.album, 0, 0, track.path, index,
                         track.durationText, track.missing === true, track.id)
    }

    function reload() {
        rowModel.clear()
        roots = library.folderRoots()

        var rows = atTop ? roots : library.subfolders(folderPath)
        for (var i = 0; i < rows.length; ++i)
            rowModel.append(folderRowObject(rows[i]))

        // The top level is the library roots, which have no files of their own:
        // every track in the library is inside one of them.
        files = atTop ? [] : library.folderFiles(folderPath)
        for (var j = 0; j < files.length; ++j)
            rowModel.append(fileRowObject(files[j], j))
    }

    function openFolder(path) {
        folderPath = path
        reload()
        folderList.contentY = 0
    }

    // Back means one level up, and at the top there is nowhere to go: the
    // library page itself is one click away in the rail.
    function folderUp() {
        if (atTop)
            return
        var parent = folderPath.substring(0, folderPath.lastIndexOf("/"))
        var inside = false
        for (var i = 0; i < roots.length; ++i) {
            var root = roots[i].path
            if (parent === root || parent.indexOf(root + "/") === 0) {
                inside = true
                break
            }
        }
        openFolder(inside && parent.length > 0 ? parent : "")
    }

    function playFile(index) {
        var paths = []
        var target = 0
        for (var i = 0; i < files.length; ++i) {
            var track = files[i]
            if (track.missing || track.path.length === 0)
                continue
            if (i === index)
                target = paths.length
            paths.push(track.path)
        }
        if (paths.length === 0)
            return
        player.playWithQueue(paths, target)
    }

    // --- Formatting ---------------------------------------------------------
    //
    // `202 首 | 13:05:00`.  One string rather than two labels so the two
    // numbers keep their order when the font grows: they are read as one fact
    // ("how much music"), not as two.  A folder with nothing below it drops the
    // clock instead of printing 0:00:00, which reads as an error rather than as
    // an empty folder.
    function folderTotals(count, durationMs) {
        if (count <= 0)
            return "0 首"
        return count + " 首 | " + totalClock(durationMs)
    }

    function totalClock(durationMs) {
        var total = Math.floor(durationMs / 1000)
        var hours = Math.floor(total / 3600)
        var minutes = Math.floor((total % 3600) / 60)
        var seconds = total % 60
        return hours + ":" + (minutes < 10 ? "0" : "") + minutes
                + ":" + (seconds < 10 ? "0" : "") + seconds
    }

    // Where a folder sits, relative to the library root it came in through.
    // The absolute path is the same prefix for every row on this screen, so the
    // part that answers "where am I" is what is left after it: `新` under
    // `Chinese_etc` under `Music` reads as "Music / Chinese_etc".  Stated on the
    // row rather than in a breadcrumb above the list because two folders one
    // level apart can share a name, and the row is where the ambiguity is
    // resolved.
    function folderLocation(path) {
        var root = ""
        for (var i = 0; i < roots.length; ++i) {
            var candidate = roots[i].path
            if ((path === candidate || path.indexOf(candidate + "/") === 0)
                    && candidate.length > root.length)
                root = candidate
        }
        if (root.length === 0)
            return ""
        var base = root.substring(0, root.lastIndexOf("/"))
        if (base.length === 0)
            return ""
        var parent = path.substring(0, path.lastIndexOf("/"))
        if (parent.length < base.length)
            return ""
        var rest = parent.substring(base.length).replace(/^\/+/, "").replace(/\/+$/, "")
        if (rest.length === 0)
            return ""
        return rest.split("/").filter(function (part) { return part.length > 0 }).join(" / ")
    }

    // --- Layout -------------------------------------------------------------
    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 38
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            spacing: Theme.spacingMd

            // Only shown once there is a level to go back to.
            ToolButton {
                visible: !folders.atTop
                implicitWidth: 24
                implicitHeight: 24
                text: "\u2039"
                font.pixelSize: Theme.fontTitle
                Material.foreground: Theme.colorTextSecondary
                ToolTip.visible: hovered
                ToolTip.text: "返回上一层"
                onClicked: folders.folderUp()
            }

            // One fixed title: the screen is "the folder hierarchy", and the
            // level being shown is what the rows say, not the title.  A title
            // that turns into the folder's name makes the screen look like a
            // different screen on every step down.
            Text {
                text: "文件层次结构"
                color: Theme.colorTextHeading
                font.pixelSize: Theme.fontSubtitle
                font.weight: Theme.fontWeightHeading
            }

            Item { Layout.fillWidth: true }

            Text {
                text: "单击进入，双击播放"
                color: Theme.colorTextQuaternary
                font.pixelSize: Theme.fontSmall
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.colorBorder
        }

        ListView {
            id: folderList
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: rowModel
            cacheBuffer: 0
            reuseItems: true
            ScrollBar.vertical: ScrollBar {}

            delegate: Rectangle {
                id: folderRow
                required property int index
                required property int type
                required property string name
                required property string detail
                required property int count
                required property var durationMs
                required property string path
                required property int trackIndex
                required property string durationText
                required property bool missing
                required property var trackId

                width: folderList.width
                height: folders.rowHeight
                color: rowMouse.containsMouse ? Theme.colorBgElevated : "transparent"

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: Theme.spacingSm

                    Text {
                        visible: folderRow.type === 0
                        Layout.preferredWidth: 12
                        text: "\u25B8"
                        color: Theme.colorTextTertiary
                        font.pixelSize: Theme.fontSmall
                    }

                    Text {
                        Layout.fillWidth: true
                        text: folderRow.name
                        color: folderRow.type === 1 && folderRow.missing
                               ? Theme.colorTextDisabled
                               : Theme.colorTextPrimary
                        font.pixelSize: Theme.fontBody
                        font.weight: folderRow.type === 0 ? Font.Medium : Font.Normal
                        elide: Text.ElideRight
                    }

                    Text {
                        // The location, not the album: this is the column that
                        // tells two same-named folders apart.
                        visible: folderRow.type === 0 && !folders.atTop
                        Layout.maximumWidth: folderList.width * 0.40
                        text: folderRow.type === 0 ? folders.folderLocation(folderRow.path) : ""
                        color: Theme.colorTextTertiary
                        font.pixelSize: Theme.fontBodySmall
                        elide: Text.ElideRight
                    }

                    Text {
                        visible: folderRow.type === 1 && folderRow.detail.length > 0
                        Layout.maximumWidth: folderList.width * 0.28
                        text: folderRow.type === 1 ? folderRow.detail : ""
                        color: Theme.colorTextTertiary
                        font.pixelSize: Theme.fontBodySmall
                        elide: Text.ElideRight
                    }

                    Text {
                        // Wide enough for "1642 首 | 103:48:26" at fontSmall, so
                        // folder totals and file durations share one right edge
                        // instead of each row sizing its own column.
                        Layout.preferredWidth: 130
                        horizontalAlignment: Text.AlignRight
                        text: folderRow.type === 0
                              ? folders.folderTotals(folderRow.count, folderRow.durationMs)
                              : folderRow.durationText
                        color: Theme.colorTextQuaternary
                        font.pixelSize: Theme.fontSmall
                    }
                }

                MouseArea {
                    id: rowMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton

                    onClicked: function (mouse) {
                        if (mouse.button === Qt.RightButton) {
                            if (folderRow.type === 1) {
                                folders.contextTrack = {
                                    id: folderRow.trackId,
                                    name: folderRow.name,
                                    path: folderRow.path,
                                    trackIndex: folderRow.trackIndex
                                }
                                trackMenu.popup()
                            }
                            return
                        }
                        if (folderRow.type === 0)
                            folders.openFolder(folderRow.path)
                    }

                    onDoubleClicked: function (mouse) {
                        if (mouse.button === Qt.LeftButton && folderRow.type === 1)
                            folders.playFile(folderRow.trackIndex)
                    }
                }
            }
        }

        Text {
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.bottomMargin: 12
            visible: rowModel.count === 0
            text: folders.atTop
                  ? "还没有勾选任何曲库文件夹。"
                  : "这个文件夹里没有音乐。"
            color: Theme.colorTextTertiary
            font.pixelSize: Theme.fontSmall
        }
    }

    // --- Track context menu -------------------------------------------------
    //
    // One instance at the root rather than one per delegate: a delegate is
    // recycled for every row on screen, and Menu is the most expensive subtree
    // in this file.
    Menu {
        id: trackMenu

        MenuItem {
            text: "播放"
            onTriggered: {
                var row = folders.contextTrack
                if (row)
                    folders.playFile(row.trackIndex)
            }
        }

        MenuItem {
            text: "添加到播放队列"
            onTriggered: {
                var row = folders.contextTrack
                if (row && row.path.length > 0)
                    player.appendPaths([row.path])
            }
        }

        Menu {
            id: addToPlaylistFromFolder
            title: "添加到播放列表"

            onAboutToShow: {
                while (count > 0)
                    removeItem(itemAt(0))
                var targets = playlists.targets()
                for (var i = 0; i < targets.length; ++i) {
                    addItem(playlistEntry.createObject(null, {
                        text: targets[i].name,
                        targetUid: targets[i].uid
                    }))
                }
                if (count === 0)
                    addItem(emptyHint.createObject(null, {}))
            }

            Component {
                id: playlistEntry
                MenuItem {
                    property string targetUid: ""
                    onTriggered: {
                        var row = folders.contextTrack
                        if (row && row.path.length > 0)
                            playlists.addPaths(targetUid, [row.path])
                    }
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

        MenuSeparator {}

        MenuItem {
            text: "从曲库删除"
            enabled: folders.contextTrack !== null && folders.contextTrack.id > 0
            onTriggered: deleteOverlay.ask(folders.contextTrack)
        }
    }

    // Confirmation for 从曲库删除, drawn as a plain overlay rather than a
    // Material Dialog: a Dialog derives implicitHeight from its content and a
    // wrapping label whose width is fed by that height sets the two to fight
    // ("Binding loop detected for property implicitHeight").
    Rectangle {
        id: deleteOverlay
        anchors.fill: parent
        z: 20
        visible: false
        color: Theme.colorScrim

        property var track: null

        function ask(trackRow) {
            if (!trackRow)
                return
            track = trackRow
            visible = true
        }

        MouseArea {
            anchors.fill: parent
        }

        Rectangle {
            anchors.centerIn: parent
            width: Math.min(380, deleteOverlay.width - 48)
            height: deleteColumn.implicitHeight + Theme.spacingLg * 2
            radius: Theme.radiusBase
            color: Theme.colorBgElevated
            border.color: Theme.colorBorder
            border.width: 1

            ColumnLayout {
                id: deleteColumn
                anchors.fill: parent
                anchors.margins: Theme.spacingLg
                spacing: Theme.spacingMd

                Text {
                    Layout.fillWidth: true
                    text: deleteOverlay.track ? "从曲库删除「" + deleteOverlay.track.name + "」？" : ""
                    color: Theme.colorTextPrimary
                    font.pixelSize: Theme.fontSubtitle
                    font.weight: Font.DemiBold
                    wrapMode: Text.Wrap
                }

                Text {
                    Layout.fillWidth: true
                    text: library.deleteFilesOnRemoval
                          ? "音频文件会一并删除，无法撤销。"
                          : "音频文件不会被删除。下次扫描时，它还会被重新加回曲库。"
                    color: library.deleteFilesOnRemoval ? Theme.colorErrorText : Theme.colorTextSecondary
                    font.pixelSize: Theme.fontBodySmall
                    wrapMode: Text.Wrap
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spacingMd
                    Item { Layout.fillWidth: true }

                    Button {
                        text: "取消"
                        onClicked: deleteOverlay.visible = false
                    }

                    Button {
                        text: library.deleteFilesOnRemoval ? "删除文件和记录" : "删除"
                        Material.foreground: Theme.colorErrorText
                        onClicked: {
                            var target = deleteOverlay.track
                            deleteOverlay.visible = false
                            if (target && library.deleteTrackIds([target.id]) > 0)
                                folders.reload()
                        }
                    }
                }
            }
        }
    }

    // Reloading on show, not on construction: this view lives in a StackLayout
    // next to the track table and the trees, so it is constructed once and
    // hidden most of the time.  Declarative initial values do not fire a change
    // handler, which is why Component.onCompleted is here as well.
    Component.onCompleted: reload()
    onVisibleChanged: if (visible) reload()

    Connections {
        target: library

        function onTrackModelChanged() {
            if (folders.visible)
                folders.reload()
        }

        function onScanFinished() {
            if (folders.visible)
                folders.reload()
        }
    }
}
