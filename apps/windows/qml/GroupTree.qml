// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// GroupTree: the wide column's browser for artists and albums.
//
// These three categories used to be lists in the 232 px rail, which is a bad
// place to read a thousand albums.  Here the same data opens as a tree with the
// tracks as its last level, so "artist -> album -> song" is one continuous
// gesture instead of three page switches.
//
// The rows are plain maps rather than an QAbstractItemModel: the tree is
// rebuilt on every expand, has at most three levels, and a model would need a
// role name per level plus a proxy to keep the levels in sync for no gain.
//
// Album rows carry their artist in `detail` because that is how core groups
// them (GroupKind::ArtistAlbum is one row per album/artist pair).  Grouping by
// `detail` here is what puts an artist heading above their albums, and it means
// "artist" and "artist albums" only differ in where the top level comes from:
// the artist list, or the pairs themselves.

import QtQuick
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: tree

    /// GroupKind: 0 = artist, 1 = album, 2 = artist + album.  Set by the rail.
    property int kind: 0

    /// Flat rows the ListView paints.  type: 0 = artist, 1 = album, 2 = track.
    property var entries: []
    /// Level-one rows: artists for kind 0 and 2, albums for kind 1.
    property var topRows: []
    /// Artist name -> [album rows], built from the artist/album pairs.
    property var albumsByArtist: ({})
    property var expandedArtists: ({})
    property var expandedAlbums: ({})
    /// album id -> track rows, filled the first time an album is opened.
    property var albumCache: ({})

    readonly property int rowHeight: 26

    color: Theme.colorBgBase

    // --- Data ---------------------------------------------------------------

    /// Re-read everything and repaint.  Called when the rail picks a category,
    /// after a scan, and after a deletion.
    function reload() {
        tree.expandedArtists = ({})
        tree.expandedAlbums = ({})
        tree.albumCache = ({})

        if (tree.kind === 1 || tree.kind === 2) {
            // Both flat views are album rows that open onto their own tracks.
            // They differ in what the list is keyed on: "albums" is one row per
            // album (two artists sharing an album share a row, and the artist
            // column shows the album artist), while "artist albums" is one row
            // per (album, performing artist) pair, so the same album can appear
            // under two artists with the two halves of a compilation on each.
            tree.topRows = library.browseGroups(tree.kind)
            tree.albumsByArtist = ({})
            tree.rebuild()
            return
        }

        // Both artist views need the pairs: they are the albums under each
        // artist.  Grouping here rather than in core keeps the "one row per
        // (album, artist) pair" query reusable for both views.
        const pairs = library.browseGroups(2)
        const byArtist = ({})
        const order = []
        for (let i = 0; i < pairs.length; ++i) {
            const pair = pairs[i]
            const key = pair.detail
            if (!byArtist[key]) {
                byArtist[key] = {name: key, count: 0, albums: []}
                order.push(key)
            }
            byArtist[key].albums.push({id: pair.id, name: pair.name, detail: "", count: pair.count})
            byArtist[key].count += pair.count
        }
        tree.albumsByArtist = byArtist

        const rows = []
        if (tree.kind === 2) {
            // The pairs already are the top level; their order is artist then
            // album, so walking `order` gives the artist order for free.
            for (let i = 0; i < order.length; ++i) {
                const key = order[i]
                rows.push({id: 0, name: key, detail: "", count: byArtist[key].count})
            }
        } else {
            // The artist list is authoritative: it includes artists whose tracks
            // have no album, and its order is the pinyin order core documents.
            const artists = library.browseGroups(0)
            for (let i = 0; i < artists.length; ++i) {
                rows.push({id: artists[i].id, name: artists[i].name, detail: "",
                           count: artists[i].count})
            }
        }
        tree.topRows = rows
        tree.rebuild()
    }

    /// Flatten the expanded state into the row list the view paints.
    function rebuild() {
        const out = []
        for (let i = 0; i < tree.topRows.length; ++i) {
            const top = tree.topRows[i]
            if (tree.kind === 1 || tree.kind === 2) {
                // `detail` is the performing artist for the pair list and the
                // album artist for the album list, so the delegate can put it
                // beside the album name in the one view and leave it out in the
                // other without another query.
                out.push({type: 1, id: top.id, name: top.name, detail: top.detail,
                          count: top.count, depth: 0, albumId: top.id})
                if (tree.expandedAlbums[top.id]) {
                    tree.appendTracks(out, top.id, 1)
                }
                continue
            }
            out.push({type: 0, id: top.id, name: top.name, detail: "",
                      count: top.count, depth: 0, key: top.name})
            if (!tree.expandedArtists[top.name]) continue
            const entry = tree.albumsByArtist[top.name]
            if (!entry) continue
            for (let j = 0; j < entry.albums.length; ++j) {
                const album = entry.albums[j]
                out.push({type: 1, id: album.id, name: album.name, detail: "",
                          count: album.count, depth: 1, albumId: album.id})
                if (tree.expandedAlbums[album.id]) {
                    tree.appendTracks(out, album.id, 2)
                }
            }
        }
        tree.entries = out
    }

    function appendTracks(out, albumId, depth) {
        const tracks = tree.tracksOf(albumId)
        for (let k = 0; k < tracks.length; ++k) {
            const track = tracks[k]
            out.push({type: 2, id: track.id, name: track.title, detail: "",
                      count: 0, depth: depth, albumId: albumId, trackIndex: k,
                      durationText: track.durationText, missing: track.missing})
        }
    }

    /// Tracks of one album, read once and kept.  The cache is dropped by
    /// reload(), which is exactly when the underlying rows may have changed.
    function tracksOf(albumId) {
        let tracks = tree.albumCache[albumId]
        if (tracks === undefined) {
            tracks = library.albumTracks(albumId)
            tree.albumCache[albumId] = tracks
        }
        return tracks
    }

    /// Toggle one branch.  The maps are replaced rather than mutated: a property
    /// holding a var only notifies on assignment, so mutating in place would
    /// change the data without anything repainting.
    function toggleArtist(name) {
        const next = Object.assign({}, tree.expandedArtists)
        if (next[name]) delete next[name]
        else next[name] = true
        tree.expandedArtists = next
        tree.rebuild()
    }

    function toggleAlbum(albumId) {
        const next = Object.assign({}, tree.expandedAlbums)
        if (next[albumId]) delete next[albumId]
        else next[albumId] = true
        tree.expandedAlbums = next
        tree.rebuild()
    }

    /// Play one track with its album as the queue, the way double-clicking a
    /// row in the table plays it with the visible list as the queue.
    function playTrack(albumId, trackIndex) {
        const tracks = tree.tracksOf(albumId)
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

    onKindChanged: reload()

    // A tree that is built by its declaration never sees a change: `kind: 0`
    // in Main.qml assigns the initial value, which does not emit the handler
    // above.  Without this the first artist view comes up empty.
    Component.onCompleted: reload()

    // All three trees are declared at once but StackLayout only shows one, so
    // re-read when this one becomes the visible one.  That is also what picks up
    // a scan that finished while the user was on another view.
    onVisibleChanged: if (visible) reload()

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

        // Toolbar: what the tree is showing, and how much of it.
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
                font.weight: Font.Medium
            }
            Text {
                text: tree.topRows.length > 0 ? tree.topRows.length + " 项" : ""
                color: Theme.colorTextTertiary
                font.pixelSize: Theme.fontSmall
            }
            Item { Layout.fillWidth: true }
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
            model: tree.entries
            ScrollBar.vertical: ScrollBar {}

            delegate: Rectangle {
                id: treeRow
                required property var modelData
                required property int index

                width: treeList.width
                height: treeRow.modelData.type === 1 && treeRow.modelData.depth === 0
                        && tree.kind !== 0 ? tree.rowHeight + 6 : tree.rowHeight
                color: rowMouse.containsMouse ? Theme.colorBgElevated : "transparent"

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12 + treeRow.modelData.depth * 16
                    anchors.rightMargin: 12
                    spacing: Theme.spacingSm

                    // Expand marker.  Tracks have none, so the indent of a track
                    // stays at its album's label rather than one glyph deeper.
                    Text {
                        Layout.preferredWidth: 12
                        visible: treeRow.modelData.type !== 2
                        text: treeRow.modelData.type === 0
                              ? (tree.expandedArtists[treeRow.modelData.name] ? "\u25BE" : "\u25B8")
                              : (tree.expandedAlbums[treeRow.modelData.albumId] ? "\u25BE" : "\u25B8")
                        color: Theme.colorTextTertiary
                        font.pixelSize: Theme.fontSmall
                    }

                    Text {
                        Layout.fillWidth: true
                        text: treeRow.modelData.name
                        color: treeRow.modelData.type === 2
                               ? (treeRow.modelData.missing ? Theme.colorTextDisabled
                                                            : Theme.colorTextPrimary)
                               : Theme.colorTextPrimary
                        font.pixelSize: Theme.fontBody
                        font.weight: treeRow.modelData.type === 1 && treeRow.modelData.depth === 0
                                     && tree.kind !== 0 ? Font.Medium : Font.Normal
                        elide: Text.ElideRight
                    }

                    // The artist a flat album row belongs to.  Album rows in the
                    // two flat views are the only place this is shown; in the
                    // artist tree the heading above already says it.
                    Text {
                        visible: treeRow.modelData.type === 1 && treeRow.modelData.depth === 0
                                 && treeRow.modelData.detail.length > 0
                        Layout.maximumWidth: treeList.width * 0.34
                        text: treeRow.modelData.detail
                        color: Theme.colorTextTertiary
                        font.pixelSize: Theme.fontBodySmall
                        elide: Text.ElideRight
                    }

                    Text {
                        text: treeRow.modelData.type === 2
                              ? treeRow.modelData.durationText
                              : (treeRow.modelData.count > 0 ? treeRow.modelData.count : "")
                        color: Theme.colorTextQuaternary
                        font.pixelSize: Theme.fontSmall
                    }
                }

                MouseArea {
                    id: rowMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton
                    onClicked: {
                        const row = treeRow.modelData
                        if (row.type === 0) tree.toggleArtist(row.name)
                        else if (row.type === 1) tree.toggleAlbum(row.albumId)
                    }
                    onDoubleClicked: {
                        const row = treeRow.modelData
                        if (row.type === 2) tree.playTrack(row.albumId, row.trackIndex)
                    }
                }
            }
        }

        Text {
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.bottomMargin: 12
            visible: tree.entries.length === 0
            text: "这里还没有内容，先在「设置」里扫描曲库"
            color: Theme.colorTextTertiary
            font.pixelSize: Theme.fontSmall
        }
    }
}
