// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// GroupTree: the wide column's browser for artists and albums.
//
// These three categories used to be lists in the 200 px rail, which is a bad
// place to read a thousand albums.  Here the same data opens as a tree with the
// tracks as its last level.
//
// There are exactly two levels in every view: rows on top, tracks underneath.
// An earlier version nested albums under artists too, which meant an artist
// opened to a list of albums and only then to songs -- three clicks to reach
// one song, and the middle level was almost always a single row.  The album is
// now a column on the track row instead of a level, and the "artist albums"
// view is one flat list of `Artist · Album` rows rather than a tree, because
// the pairs are peers, not parents.
//
// The rows live in a ListModel rather than in a JavaScript array, and expanding
// a row inserts into it instead of replacing it.  A replaced array makes the
// ListView destroy every delegate and build them all again, which is visible as
// a flash even when the scroll position is restored in the same frame; an
// insert touches only the rows that actually appeared.  The cost of a ListModel
// is that every append must carry the same set of roles, which is why
// `rowObject()` builds them in one place.
//
// Album rows carry their artist in `detail` because that is how core groups
// them (GroupKind::ArtistAlbum is one row per album/artist pair).  `detailId` is
// the artist's id, and both are needed to expand a pair: an album id alone
// would merge every collaborator on a compilation into one set of tracks.

import QtQuick
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: tree

    /// GroupKind: 0 = artist, 1 = album, 2 = artist + album.  Set by the rail.
    property int kind: 0

    /// Level-one rows, unfiltered: artists for kind 0, album (or album/artist)
    /// rows for kinds 1 and 2.
    property var topRows: []
    /// The subset of `topRows` the search box admits.  Searching filters these
    /// rows only: a track is shown because its artist or album was asked for,
    /// never on its own title, which is why typing a song name finds nothing.
    property var visibleTopRows: []

    property var expandedRows: ({})
    /// cache key -> track rows, filled the first time a row is opened.
    property var trackCache: ({})
    /// The track the context menu applies to, or null.
    property var contextTrack: null

    property string searchText: ""

    readonly property int rowHeight: 26

    color: Theme.colorBgBase

    // --- Rows ---------------------------------------------------------------

    // Every role present on every row, in one place: a ListModel infers its
    // roles from the first append and a later row with a different shape is an
    // error, not a default.
    //
    // `trackId` rather than `id`: a role named `id` collides with QML's own id
    // attribute in the delegate's required-property list.
    ListModel { id: rowModel }

    function rowObject(type, trackId, name, detail, count, depth, key,
                       trackIndex, durationText, missing, path) {
        return {
            type: type,
            trackId: trackId,
            name: name,
            detail: detail,
            count: count,
            depth: depth,
            key: key,
            trackIndex: trackIndex,
            durationText: durationText,
            missing: missing,
            path: path
        }
    }

    function topRowObject(top) {
        const key = tree.rowKey(top)
        return tree.rowObject(0, top.id, tree.topLabel(top), "", top.count, 0, key, -1, "",
                              false, "")
    }

    function trackRowObject(top, track, index) {
        const key = tree.rowKey(top)
        return tree.rowObject(2, track.id, track.title,
                              tree.kind === 0 ? track.album : "", 0, 1, key, index,
                              track.durationText, track.missing === true, track.path)
    }

    // --- Data ---------------------------------------------------------------

    /// Re-read everything and repaint.  Called when the rail picks a category,
    /// after a scan, and after a deletion.
    function reload() {
        tree.expandedRows = ({})
        tree.trackCache = ({})
        tree.topRows = library.browseGroups(tree.kind)
        tree.visibleTopRows = tree.filterRows(tree.topRows)
        tree.rebuildAll()
    }

    /// Rows the search admits.  A row matches on its name, and for an
    /// `Artist · Album` row also on the artist half, since that is the part the
    /// eye scans first in that view.
    function filterRows(rows) {
        if (tree.searchText.length === 0) return rows
        const needle = tree.searchText.toLowerCase()
        const out = []
        for (let i = 0; i < rows.length; ++i) {
            const row = rows[i]
            const name = String(row.name).toLowerCase()
            const detail = row.detail === undefined || row.detail === null
                         ? "" : String(row.detail).toLowerCase()
            if (name.indexOf(needle) >= 0 || (detail.length > 0 && detail.indexOf(needle) >= 0))
                out.push(row)
        }
        return out
    }

    /// Stable key for a top row: artist id in the artist view, album id plus
    /// artist id in the artist/album view (an album alone is not unique there),
    /// album id in the album view.
    function rowKey(top) {
        if (tree.kind === 0) return "a" + top.id
        if (tree.kind === 2) return "p" + top.id + ":" + (top.detailId === undefined ? 0 : top.detailId)
        return "b" + top.id
    }

    /// The label an `Artist · Album` row shows.  The two halves are peers in
    /// that view, so the separator carries the meaning: this is one artist's
    /// copy of one album, not an album that happens to have an artist.
    function topLabel(top) {
        if (tree.kind !== 2) return top.name
        return (top.detail === undefined || top.detail.length === 0)
             ? top.name : top.detail + " · " + top.name
    }

    /// Throw the model away and rebuild it from the expanded state.  Only for
    /// whole-list changes -- a different category, a scan, a search that changes
    /// which rows exist.  Expanding a row goes through toggleRow() instead, so
    /// that the delegates already on screen survive.
    function rebuildAll() {
        const savedY = treeList ? treeList.contentY : 0
        rowModel.clear()
        for (let i = 0; i < tree.visibleTopRows.length; ++i) {
            const top = tree.visibleTopRows[i]
            rowModel.append(tree.topRowObject(top))
            if (!tree.expandedRows[tree.rowKey(top)]) continue
            const tracks = tree.tracksOf(top)
            for (let k = 0; k < tracks.length; ++k)
                rowModel.append(tree.trackRowObject(top, tracks[k], k))
        }
        if (treeList) treeList.contentY = savedY
        Qt.callLater(function () { if (treeList) treeList.contentY = savedY })
    }

    /// Tracks of one top row, read once and kept.  The cache is dropped by
    /// reload(), which is exactly when the underlying rows may have changed.
    function tracksOf(top) {
        const key = tree.rowKey(top)
        let tracks = tree.trackCache[key]
        if (tracks === undefined) {
            if (tree.kind === 0) tracks = library.artistTracks(top.id)
            else if (tree.kind === 2) tracks = library.albumTracks(top.id, top.detailId)
            else tracks = library.albumTracks(top.id, 0)
            tree.trackCache[key] = tracks
        }
        return tracks
    }

    function indexOfKey(key) {
        for (let i = 0; i < rowModel.count; ++i) {
            if (rowModel.get(i).key === key) return i
        }
        return -1
    }

    /// Toggle one row by inserting or removing exactly the rows underneath it.
    ///
    /// The expanded map is still replaced rather than mutated: a property
    /// holding a var only notifies on assignment, and the delegate reads it to
    /// pick its arrow glyph.
    function toggleRow(top) {
        if (top === null || top === undefined) return
        const key = tree.rowKey(top)
        const wasExpanded = !!tree.expandedRows[key]
        const next = Object.assign({}, tree.expandedRows)
        if (wasExpanded) delete next[key]
        else next[key] = true
        tree.expandedRows = next

        const idx = tree.indexOfKey(key)
        if (idx < 0) { tree.rebuildAll(); return }

        if (wasExpanded) {
            // Everything between this row and the next top row is its tracks.
            while (idx + 1 < rowModel.count && rowModel.get(idx + 1).type === 2)
                rowModel.remove(idx + 1)
            return
        }

        const tracks = tree.tracksOf(top)
        for (let k = 0; k < tracks.length; ++k)
            rowModel.insert(idx + 1 + k, tree.trackRowObject(top, tracks[k], k))
    }

    /// Play one track with the open row as the queue, the way double-clicking a
    /// row in the table plays it with the visible list as the queue.
    function playTrack(top, trackIndex) {
        if (top === null || top === undefined) return
        const tracks = tree.tracksOf(top)
        const paths = []
        let target = 0
        for (let i = 0; i < tracks.length; ++i) {
            const track = tracks[i]
            if (track.missing || track.path.length === 0) continue
            if (i === trackIndex) target = paths.length
            paths.push(track.path)
        }
        if (paths.length === 0) return
        player.playWithQueue(paths, target)
    }

    function kindName(kind) {
        if (kind === 1) return "专辑"
        if (kind === 2) return "艺术家专辑"
        return "艺术家"
    }

    /// The top row a row key came from.  Track rows carry the key of their
    /// parent rather than the row itself, so this walks the visible rows to find
    /// it again -- there are at most a few hundred of them.
    function topForKey(key) {
        for (let i = 0; i < tree.visibleTopRows.length; ++i) {
            if (tree.rowKey(tree.visibleTopRows[i]) === key) return tree.visibleTopRows[i]
        }
        return null
    }

    onKindChanged: reload()

    // A tree that is built by its declaration never sees a change: `kind: 0`
    // in Main.qml assigns the initial value, which does not emit the handler
    // above.  Without this the first artist view comes up empty.
    Component.onCompleted: reload()

    // All the tree views are declared at once but StackLayout only shows one,
    // so re-read when this one becomes the visible one.  That is also what picks
    // up a scan that finished while the user was on another view.
    onVisibleChanged: if (visible) reload()

    onSearchTextChanged: {
        tree.visibleTopRows = tree.filterRows(tree.topRows)
        tree.rebuildAll()
        treeList.contentY = 0
    }

    // A scan or a deletion can change this tree from underneath the view.
    Connections {
        target: library
        function onTrackModelChanged() { if (tree.visible) tree.reload() }
        function onScanFinished() { if (tree.visible) tree.reload() }
    }

    // --- Layout -------------------------------------------------------------

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Toolbar: what the tree is showing, how much of it, and the search box.
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 38
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            spacing: Theme.spacingMd

            Text {
                text: tree.kindName(tree.kind)
                color: Theme.colorTextHeading
                font.pixelSize: Theme.fontSubtitle
                font.weight: Theme.fontWeightHeading
            }
            Text {
                text: tree.visibleTopRows.length > 0 ? tree.visibleTopRows.length + " 项" : ""
                color: Theme.colorTextTertiary
                font.pixelSize: Theme.fontSmall
            }
            Item { Layout.fillWidth: true }
            TextField {
                id: searchField
                Layout.preferredWidth: Math.max(120, Math.min(220, tree.width * 0.22))
                implicitHeight: 28
                placeholderText: tree.kind === 2 ? "搜索艺术家 / 专辑" : "搜索"
                selectByMouse: true
                color: Theme.colorTextPrimary
                placeholderTextColor: Theme.colorTextQuaternary
                font.pixelSize: Theme.fontBodySmall
                background: Rectangle {
                    color: Theme.colorBgElevated
                    radius: Theme.radiusBase
                    border.color: searchField.activeFocus ? Theme.accent : Theme.colorBorder
                    border.width: searchField.activeFocus ? Theme.focusRingWidth : 1
                }
                // No debounce: this filters rows already in memory, so the only
                // cost is a rebuild of a few hundred entries.
                onTextChanged: tree.searchText = text
            }
            Text {
                text: "单击展开，双击播放"
                color: Theme.colorTextQuaternary
                font.pixelSize: Theme.fontSmall
            }
        }

        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.colorBorder }

        ListView {
            id: treeList
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: rowModel
            // Row recycling, and no off-screen row cache.  A ListView otherwise keeps
            // a buffer of delegates beyond both edges and destroys them as they leave,
            // so scrolling a long list builds and throws away hundreds of delegate
            // trees.  Measured on this machine, opening the track list: 167.5 MB working
            // set / 425.4 MB private by default, 144.2 / 320.1 with these two.
            cacheBuffer: 0
            reuseItems: true
            ScrollBar.vertical: ScrollBar {}

            // Roles are declared required rather than read through `modelData`:
            // a ListModel delegate has no `modelData`, and required properties
            // are also the fastest path -- no model indirection per binding.
            delegate: Rectangle {
                id: treeRow
                required property int index
                required property int type
                required property string key
                required property string name
                required property string detail
                required property int depth
                required property int count
                required property int trackIndex
                required property string durationText
                required property bool missing
                required property string path
                required property var trackId

                width: treeList.width
                // Top rows are headings and get one line of air; tracks are
                // rows in a list and get none.
                height: treeRow.depth === 0 ? tree.rowHeight + 6 : tree.rowHeight
                color: rowMouse.containsMouse ? Theme.colorBgElevated : "transparent"

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12 + (treeRow.depth === 0 ? 0 : 16)
                    anchors.rightMargin: 12
                    spacing: Theme.spacingSm

                    // Expand marker.  Tracks have none, so the indent of a track
                    // stays at its row's label rather than one glyph deeper.
                    Text {
                        Layout.preferredWidth: 12
                        visible: treeRow.type !== 2
                        text: tree.expandedRows[treeRow.key] ? "\u25BE" : "\u25B8"
                        color: Theme.colorTextTertiary
                        font.pixelSize: Theme.fontSmall
                    }

                    Text {
                        Layout.fillWidth: true
                        text: treeRow.name
                        color: treeRow.type === 2
                               ? (treeRow.missing ? Theme.colorTextDisabled
                                                  : Theme.colorTextPrimary)
                               : Theme.colorTextPrimary
                        font.pixelSize: Theme.fontBody
                        font.weight: treeRow.type !== 2 ? Font.Medium : Font.Normal
                        elide: Text.ElideRight
                    }

                    // Album name as a column on a track row in the artist view.
                    // This is what replaced the album level: the information is
                    // still on screen, it just does not cost a click.
                    Text {
                        visible: treeRow.type === 2 && treeRow.detail.length > 0
                        Layout.maximumWidth: treeList.width * 0.34
                        text: treeRow.detail
                        color: Theme.colorTextTertiary
                        font.pixelSize: Theme.fontBodySmall
                        elide: Text.ElideRight
                    }

                    Text {
                        text: treeRow.type === 2
                              ? treeRow.durationText
                              : (treeRow.count > 0 ? treeRow.count : "")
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
                            // Only tracks have a context menu.  A heading's
                            // operations are "expand" and "collapse", which the
                            // left button already does.
                            if (treeRow.type !== 2) return
                            tree.contextTrack = {
                                id: treeRow.trackId,
                                name: treeRow.name,
                                path: treeRow.path,
                                key: treeRow.key,
                                trackIndex: treeRow.trackIndex
                            }
                            trackMenu.popup()
                            return
                        }
                        if (treeRow.type !== 2) tree.toggleRow(tree.topForKey(treeRow.key))
                    }
                    onDoubleClicked: {
                        if (treeRow.type === 2)
                            tree.playTrack(tree.topForKey(treeRow.key), treeRow.trackIndex)
                    }
                }
            }
        }

        Text {
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.bottomMargin: 12
            visible: rowModel.count === 0
            text: tree.searchText.length > 0
                  ? "没有名字匹配「" + tree.searchText + "」的艺术家或专辑"
                  : "这里还没有内容，先在「设置」里扫描曲库"
            color: Theme.colorTextTertiary
            font.pixelSize: Theme.fontSmall
        }
    }

    // --- Track context menu -------------------------------------------------
    //
    // One instance at the root rather than one per delegate: a delegate is
    // recycled for every row on screen, and Menu is the most expensive subtree
    // in this file.  popup() with no arguments opens at the cursor.
    Menu {
        id: trackMenu

        MenuItem {
            text: "播放"
            onTriggered: {
                const row = tree.contextTrack
                if (!row) return
                tree.playTrack(tree.topForKey(row.key), row.trackIndex)
            }
        }

        MenuItem {
            text: "添加到播放队列"
            onTriggered: {
                const row = tree.contextTrack
                if (row && row.path.length > 0) player.appendPaths([row.path])
            }
        }

        Menu {
            id: addToPlaylistFromTree
            title: "添加到播放列表"

            // Rebuilt on open so a list created a moment ago is already offered.
            onAboutToShow: {
                while (count > 0) removeItem(itemAt(0))
                const targets = playlists.targets()
                for (let i = 0; i < targets.length; ++i) {
                    addItem(playlistEntry.createObject(null, {
                        text: targets[i].name,
                        targetUid: targets[i].uid
                    }))
                }
                if (count === 0) addItem(emptyHint.createObject(null, {}))
            }

            Component {
                id: playlistEntry
                MenuItem {
                    property string targetUid: ""
                    onTriggered: {
                        const row = tree.contextTrack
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
            enabled: tree.contextTrack !== null && tree.contextTrack.id > 0
            onTriggered: deleteOverlay.ask(tree.contextTrack)
        }
    }

    // Confirmation for 从曲库删除, drawn as a plain overlay rather than a
    // Material Dialog.  A Dialog derives implicitHeight from its content, and a
    // wrapping label whose width is fed by that height sets the two to fight:
    // QML reports "Binding loop detected for property implicitHeight" and the
    // dialog never settles on a size.  Nothing here is self-referential --
    // the panel's height comes from the column's implicit height, and the
    // column's width comes from the panel's fixed width -- so it converges.
    Rectangle {
        id: deleteOverlay
        anchors.fill: parent
        z: 20
        visible: false
        color: Theme.colorScrim

        property var track: null

        function ask(trackRow) {
            track = trackRow
            visible = true
        }

        // Swallow clicks that would otherwise reach the rows underneath.
        MouseArea { anchors.fill: parent }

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
                    text: deleteOverlay.track
                          ? "从曲库删除「" + deleteOverlay.track.name + "」？"
                          : "从曲库删除？"
                    color: Theme.colorTextPrimary
                    font.pixelSize: Theme.fontSubtitle
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }

                Text {
                    Layout.fillWidth: true
                    // The two branches are not variations on a theme, they are the
                    // two different outcomes, and the setting is what decides
                    // which one happens.  The no-delete branch cannot promise that
                    // a later scan will skip the song: the library keeps no record
                    // of a deletion (docs/DATA_MODEL.md 2.4), so a file left on
                    // disk is registered again by the next scan.
                    text: library.deleteFilesOnRemoval
                        ? "音频文件会一并删除，无法撤销。"
                        : "音频文件不会被删除。下次扫描时，它还会被重新加回曲库。"
                    color: library.deleteFilesOnRemoval
                        ? Theme.colorErrorText
                        : Theme.colorTextSecondary
                    font.pixelSize: Theme.fontBodySmall
                    wrapMode: Text.WordWrap
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spacingSm

                    Item { Layout.fillWidth: true }

                    Button {
                        text: "取消"
                        flat: true
                        implicitHeight: 30
                        onClicked: deleteOverlay.visible = false
                    }

                    Button {
                        text: library.deleteFilesOnRemoval ? "删除文件和记录" : "删除"
                        flat: true
                        implicitHeight: 30
                        Material.foreground: Theme.colorErrorText
                        onClicked: {
                            const target = deleteOverlay.track
                            deleteOverlay.visible = false
                            if (target && library.deleteTrackIds([target.id]) > 0)
                                tree.reload()
                        }
                    }
                }
            }
        }
    }
}
