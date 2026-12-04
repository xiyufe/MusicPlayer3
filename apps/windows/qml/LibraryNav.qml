// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// The left column: how the library is organised.
//
// It is one column whose *top* section changes content.  Normally that is the
// category list (folder tree, title, artists, ...); picking a category that has
// rows under it replaces that section with those rows and a back arrow.  The
// page section underneath never moves, because "播放列表" and "队列" are places
// to go rather than ways to filter the library, and hiding them while browsing
// artists would make the column feel like a different screen.
//
// The two sections are separated by rules precisely because they do different
// things: one filters the track table, the other swaps the whole right side.

import QtQuick
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: nav

    /// Which category the top section is showing when drilled in; -1 means the
    /// category list itself.  Values are indices into `categories` below, and
    /// the group-carrying ones also decide what the group list loads.
    property int category: -1
    /// Which page the right side is showing; the page rows paint themselves
    /// current from this rather than being told row by row.
    property int currentPage: 0

    signal pageSelected(int page)
    signal settingsRequested()
    /// "New playlist" lives on the rail now, but the prompt that asks for a name
    /// is defined in PlaylistPanel (renaming reuses it).  The window forwards.
    signal createPlaylistRequested()
    /// Renaming and deleting belong to the prompt that owns the name field, and
    /// that prompt lives in PlaylistPanel next to the entries view.  The rail
    /// owns the rows, so it reports the intent and the window forwards it.
    signal renamePlaylistRequested(int index, string name)
    signal deletePlaylistRequested(int index, string name)
    /// Artists, albums and artist albums do not open a list in this rail: they
    /// open a tree in the wide column.  The argument is the GroupKind to show,
    /// or -1 to go back to the plain track table (title, rating, folders).
    signal browseRequested(int kind)

    /// Fallback only: Main.qml binds this to the user's saved width, which the
    /// splitter at the right edge changes.  200 fits the longest category label
    /// plus the indent of a drilled-in group without leaving a gap.
    width: 200
    color: Theme.colorBgBase
    border.color: Theme.colorBorder
    border.width: 1

    // Category rows are 30 px.  Material's default 32 px row plus eight
    // categories plus four pages plus settings does not fit the 420 px minimum
    // window height, and a list that scrolls at its minimum size is worse than
    // one that is 2 px tighter per row.
    readonly property int rowHeight: 30

    /// Pseudo-category for the playlist drill-in.  The playlist list is shown in
    /// the same greedy top region as genres and years rather than as a section
    /// that grows the rail from the bottom: a section that grows changes the
    /// position of everything below it, so the rows the hand learned move while
    /// the user is reaching for them.  Eight is one past `categories` (0-7), so
    /// it can never collide with a real category index.
    readonly property int playlistCategory: 8

    /// What the drill-in header says.  Real categories carry their own name;
    /// the playlist drill-in is not in `categories`, so it names itself.
    function categoryTitle() {
        if (nav.category < 0) return ""
        if (nav.category === nav.playlistCategory) return "播放列表"
        return nav.categories[nav.category].name
    }

    /// The group kind a category index lists in this rail, or -1 when the
    /// category does not list here at all.  Only genres and years drill into a
    /// group list: artists and albums have too many rows to read in a 200 px
    /// rail and open as a tree in the wide column instead (see `browseRequested`).
    function groupKindOf(index) {
        if (index === 5) return 3  // genres
        if (index === 6) return 4  // years
        return -1
    }

    /// The tree kind a category index opens in the wide column, or -1 when the
    /// category is not an artist/album browse.  Indices line up with `categories`.
    function browseKindOf(index) {
        if (index === 2) return 0  // artists
        if (index === 3) return 1  // albums
        if (index === 4) return 2  // artist albums
        return -1
    }

    /// A row that behaves like a checklist: flat, no Material wash, one accent
    /// colour for the current item.  Material's built-in highlight on this dark
    /// background is a grey that competes with `colorRowSelected`.
    component NavRow: Button {
        id: row
        property bool current: false
        property string glyph
        flat: true
        implicitHeight: nav.rowHeight
        implicitWidth: nav.width
        leftPadding: 12
        rightPadding: 8
        topPadding: 0
        bottomPadding: 0
        background: Rectangle {
            color: row.current ? Theme.colorRowSelected
                               : (row.hovered ? Theme.colorBgElevated : "transparent")
        }
        contentItem: RowLayout {
            spacing: Theme.spacingMd
            Text {
                // A symbol per entry makes the column scannable without reading
                // it.  The transport bar already loads this font, so the glyph
                // adds no font family.
                visible: row.glyph.length > 0
                Layout.preferredWidth: 14
                text: row.glyph
                font.family: Theme.fontFamilySymbol
                font.pixelSize: Theme.fontSmall
                color: row.current ? Theme.accent : Theme.colorTextTertiary
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
            Text {
                Layout.fillWidth: true
                text: row.text
                color: row.current ? Theme.colorTextPrimary : Theme.colorTextSecondary
                font.pixelSize: Theme.fontBody
                font.weight: row.current ? Font.Medium : Font.Normal
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // --- Back header, only while drilled in ------------------------------
        Rectangle {
            // The header is 34 px so the back arrow and the title share one line
            // at the same height as a row; putting it above the rule keeps the
            // back arrow reachable without stealing a category slot.
            Layout.fillWidth: true
            Layout.preferredHeight: nav.category >= 0 ? 34 : 0
            visible: nav.category >= 0
            color: "transparent"

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 4
                anchors.rightMargin: 8
                spacing: Theme.spacingXs

                Button {
                    flat: true
                    implicitWidth: 26
                    implicitHeight: 26
                    padding: 0
                    onClicked: nav.category = -1
                    background: Rectangle {
                        radius: Theme.radiusBase
                        color: parent.hovered ? Theme.colorBgElevated : "transparent"
                    }
                    contentItem: Text {
                        text: "\u2039"
                        font.pixelSize: Theme.fontTitleLarge
                        color: Theme.colorTextSecondary
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }

                Text {
                    Layout.fillWidth: true
                    text: nav.categoryTitle()
                    color: Theme.colorTextHeading
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.Medium
                    elide: Text.ElideRight
                    verticalAlignment: Text.AlignVCenter
                }
            }
        }

        // --- Top section: categories, or the drilled-in list -----------------
        // One greedy region, because this is the part that must scroll on a
        // short window; the page section below must never need to.
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 96

            ListView {
                id: categoryList
                anchors.fill: parent
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                visible: nav.category < 0
                model: nav.categories

                delegate: NavRow {
                    required property var model
                    width: nav.width
                    text: model.name
                    glyph: model.glyph
                    // "全部曲目" is what the table shows before anything is
                    // picked, so no category starts out current.
                    current: false
                    onClicked: nav.categoryPicked(model.index)
                }
            }

            // Genres and years use this list: the controller swaps the model
            // behind it, so the delegate does not need to know which one it is
            // showing.  Artists and albums do not come here -- they open as a
            // tree in the wide column (see `browseRequested`).
            ListView {
                id: groupList
                anchors.fill: parent
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                visible: nav.groupKindOf(nav.category) >= 0
                model: nav.groupKindOf(nav.category) >= 0 ? library.groupModel : null

                delegate: Item {
                    id: groupRow
                    required property var model
                    width: groupList.width
                    height: nav.rowHeight

                    Rectangle {
                        anchors.fill: parent
                        color: groupMouse.containsMouse ? Theme.colorBgElevated : "transparent"
                    }

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        spacing: Theme.spacingSm

                        Text {
                            Layout.fillWidth: true
                            text: model.groupDetail.length > 0
                                  ? model.groupName + "  \u00B7  " + model.groupDetail
                                  : model.groupName
                            color: Theme.colorTextSecondary
                            font.pixelSize: Theme.fontBody
                            elide: Text.ElideRight
                            verticalAlignment: Text.AlignVCenter
                        }

                        Text {
                            text: model.groupCount
                            color: Theme.colorTextQuaternary
                            font.pixelSize: Theme.fontSmall
                            verticalAlignment: Text.AlignVCenter
                        }
                    }

                    MouseArea {
                        id: groupMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: nav.groupPicked(nav.category,
                                                   model.groupId,
                                                   model.groupName)
                    }
                }
            }

            // The folder tree.  Children are fetched lazily by the model, so a
            // node is only walked when it is expanded: pointing at a drive root
            // would otherwise stat the whole drive before the first paint.
            TreeView {
                id: folderTree
                anchors.fill: parent
                clip: true
                visible: nav.category === 0
                boundsBehavior: Flickable.StopAtBounds
                model: nav.category === 0 ? library.folders : null
                // TreeView is a TableView underneath, which reuses rows from a
                // pool rather than rebuilding a delegate per node; without this
                // every expand/collapse throws its subtree away and allocates a
                // new one.  TableView has no `cacheBuffer`, only `reuseItems`.
                reuseItems: true
                ScrollBar.vertical: ScrollBar {}

                delegate: TreeViewDelegate {
                    id: folderRow
                    indentation: 14
                    leftMargin: 4
                    rightMargin: 8

                    background: Rectangle {
                        implicitHeight: nav.rowHeight
                        color: folderRow.highlighted ? Theme.colorRowSelected : "transparent"
                    }

                    // Read-only view of the same tree the settings page edits.
                    //
                    // There is no checkbox here on purpose.  Which folders are
                    // library folders is a configuration question, answered once
                    // in 设置 → 曲库; offering the same tri-state control in the
                    // browsing column would mean two places that write
                    // library_folders, and a click meant as "show me this folder"
                    // could silently drop the folder out of the library.  The
                    // column only reads: expanding comes from the model, browsing
                    // from a single click.
                    contentItem: Text {
                        Layout.fillWidth: true
                        text: folderRow.model.display
                        color: folderRow.model.checkState === 0
                               ? Theme.colorTextTertiary
                               : Theme.colorTextPrimary
                        font.pixelSize: Theme.fontBody
                        elide: Text.ElideRight
                        verticalAlignment: Text.AlignVCenter
                    }

                    onClicked: library.showFolder(folderRow.model.path)
                }

                Label {
                    anchors.centerIn: parent
                    width: parent.width - 24
                    visible: nav.category === 0 && !library.hasFolders
                    text: "还没有添加曲库文件夹\n可在「设置」里添加"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    color: Theme.colorTextTertiary
                    font.pixelSize: Theme.fontSmall
                }
            }

            // The playlists the user built, shown as a drill-in exactly like
            // genres and years: the categories stay put, the back arrow returns
            // to them, and the list scrolls inside the region that already
            // scrolls.  It used to hang above the "播放列表" row and grow
            // upward, which kept the page rows fixed but put a second scrolling
            // area in the rail and made that row mean two things at once.
            ListView {
                id: playlistList
                anchors.fill: parent
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                visible: nav.category === nav.playlistCategory
                model: visible ? playlists.playlists : null

                delegate: Item {
                    id: playlistRow
                    required property int index
                    required property string name
                    required property int count

                    width: playlistList.width
                    height: nav.rowHeight

                    Rectangle {
                        anchors.fill: parent
                        color: playlists.currentIndex === playlistRow.index
                               ? Theme.colorRowSelected
                               : (playlistMouse.containsMouse
                                  ? Theme.colorBgElevated
                                  : "transparent")
                    }

                    Text {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 10
                        verticalAlignment: Text.AlignVCenter
                        text: playlistRow.name + "  (" + playlistRow.count + ")"
                        color: playlists.currentIndex === playlistRow.index
                               ? Theme.colorTextPrimary
                               : Theme.colorTextSecondary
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
                                playlistRowMenu.popup()
                        }
                    }

                    // Renaming and deleting live here rather than on the page to
                    // the right: that page no longer lists the playlists, and a
                    // menu has to hang on the row that names the thing it acts
                    // on.  The prompt itself stays in PlaylistPanel, which owns
                    // the name field and reuses it for both actions.
                    Menu {
                        id: playlistRowMenu

                        MenuItem {
                            text: "重命名"
                            onTriggered: nav.renamePlaylistRequested(playlistRow.index,
                                                                     playlistRow.name)
                        }

                        MenuItem {
                            text: "删除"
                            onTriggered: nav.deletePlaylistRequested(playlistRow.index,
                                                                     playlistRow.name)
                        }
                    }
                }

                Label {
                    anchors.centerIn: parent
                    width: parent.width - 24
                    visible: nav.category === nav.playlistCategory
                             && playlists.playlists
                             && playlists.playlists.count === 0
                    text: "还没有播放列表
点右栏的「+」新建一个"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    color: Theme.colorTextTertiary
                    font.pixelSize: Theme.fontSmall
                }
            }

            // The rating entry opens a single ordered view, so it has no list of
            // its own; this hint is what makes the empty section look intended
            // rather than broken.
            Label {
                anchors.centerIn: parent
                width: parent.width - 24
                visible: nav.category === 7
                text: "按星级从高到低"
                horizontalAlignment: Text.AlignHCenter
                color: Theme.colorTextTertiary
                font.pixelSize: Theme.fontSmall
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            Layout.topMargin: Theme.spacingSm
            Layout.bottomMargin: Theme.spacingSm
            color: Theme.colorBorder
        }

        // --- Pages: fixed, never scrolled, always reachable ------------------
        // The playlist row is the one page row that also opens a list: it
        // drills in like a category so the playlists can be picked without
        // leaving the rail, then shows its panel on the right.  The other three
        // are single views with nothing to pick from.
        //
        // The playlist row carries the "new playlist" button on its right.  The
        // page these rows open has no title bar of its own any more, so the one
        // button that used to live there -- and which the page cannot do without
        // -- moved here, next to the list it adds to.  The other three pages have
        // nothing to create and get no button, which is also why this is a row
        // per page rather than one shared delegate.
        Repeater {
            model: nav.pages
            delegate: RowLayout {
                required property var model
                Layout.fillWidth: true
                spacing: 0

                NavRow {
                    Layout.fillWidth: true
                    text: model.name
                    glyph: model.glyph
                    current: nav.currentPage === model.page
                    onClicked: nav.pagePicked(model.page)
                }

                ToolButton {
                    visible: model.page === 1
                    implicitWidth: visible ? 28 : 0
                    implicitHeight: nav.rowHeight
                    padding: 0
                    text: "+"
                    font.pixelSize: Theme.fontSubtitle
                    Material.foreground: hovered ? Theme.accent
                                                 : Theme.colorTextTertiary
                    ToolTip.visible: hovered
                    ToolTip.text: "新建播放列表"
                    onClicked: {
                        // Drill in first: the new list is selected by the
                        // controller, and seeing it appear is the confirmation
                        // that it was created at all.
                        nav.pagePicked(1)
                        nav.createPlaylistRequested()
                    }
                }
            }
        }

        Item { Layout.fillHeight: false; Layout.preferredHeight: Theme.spacingSm }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.colorBorder
        }

        NavRow {
            Layout.fillWidth: true
            text: "设置"
            glyph: "\u2699"
            onClicked: nav.settingsRequested()
        }
    }

    readonly property var categories: [
        {name: "文件夹层次结构", glyph: "\u25A6"},
        {name: "标题", glyph: "T"},
        {name: "艺术家", glyph: "\u266A"},
        {name: "专辑", glyph: "\u25A3"},
        {name: "艺术家专辑", glyph: "\u25A4"},
        {name: "流派", glyph: "\u25C7"},
        {name: "年代", glyph: "\u25F4"},
        {name: "星级", glyph: "\u2605"}
    ]

    readonly property var pages: [
        {name: "播放列表", glyph: "\u2261", page: 1},
        {name: "播放队列", glyph: "\u2263", page: 2},
        {name: "最近播放", glyph: "\u25F7", page: 3},
        {name: "统计", glyph: "\u25A6", page: 4}
    ]

    function pagePicked(page) {
        if (page === 1) nav.category = nav.playlistCategory
        nav.pageSelected(page)
    }

    function categoryPicked(index) {
        // Title and rating are sortings of the whole library rather than lists
        // to pick from, so neither drills in: they retitle the wide column and
        // the category list stays where it is.
        if (index === 1) {
            nav.browseRequested(-1)
            library.showAllTracks()
            library.setSort(0, true)
            nav.pageSelected(0)
            return
        }
        if (index === 7) {
            nav.browseRequested(-1)
            library.showAllTracks()
            library.setSort(6, false)
            nav.pageSelected(0)
            return
        }
        // Artists, albums and artist albums open a tree in the wide column.  The
        // rail deliberately does not drill in for them either: there is no list
        // to show here, and leaving the categories visible is what lets the user
        // go straight from "artists" to "albums" without backing out first.
        const tree_kind = nav.browseKindOf(index)
        if (tree_kind >= 0) {
            nav.browseRequested(tree_kind)
            return
        }
        nav.category = index
        const group_kind = nav.groupKindOf(index)
        if (group_kind >= 0) library.loadGroups(group_kind)
        if (index === 0) {
            nav.browseRequested(-1)
            nav.pageSelected(0)
        }
    }

    function groupPicked(index, groupId, name) {
        // Only genres and years reach this list now; artists and albums are a
        // tree in the wide column and never call it.
        if (index === 5) library.showGenre(name)
        else if (index === 6) library.showYear(name)
        else return
        nav.browseRequested(-1)
        nav.pageSelected(0)
    }

}
