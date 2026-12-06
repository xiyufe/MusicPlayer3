// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe
//
// The track table: a toolbar, a fixed column header, and the rows.
//
// It is hand-built rather than a TableView because a TableView brings the whole
// QtQuick.Controls tree model API in and still needs a delegate per cell, and
// this table has one delegate per *row*: six columns of text that all fit in one
// RowLayout.  Rows are 26 px so a 420 px window still shows a dozen of them.
//
// Sorting lives in the header: clicking a column calls back into the controller,
// which owns the query.  The header never sorts by itself, because the rows are
// paged -- a client-side sort would only sort the page that happens to be
// loaded.
//
// Widths, visibility and selection all live here rather than in the controller:
// they are view state, they change on every drag and every click, and the
// controller only ever needs to know *which tracks* are meant, not how wide a
// column is.

import QtQuick
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: table

    /// Search text lives in the toolbar and is owned by the controller; the
    /// alias lets Main focus the field from a shortcut.
    property alias searchField: searchField
    /// Emitted when the user asks for the current row to play.
    signal rowActivated(int index)

    color: "transparent"

    readonly property int rowHeight: 26
    readonly property int headerHeight: 26

    // Column definitions.  `ratio` is the share of the *leftover* space, `min`
    // keeps a column legible, `essential` marks the ones the default rule always
    // keeps, and `drop` orders the rest out of a narrow window.  A user can
    // override both width and visibility; `min` still applies, because a column
    // dragged to 3 px is not a column.
    readonly property var columns: [
        {key: "title",  ratio: 0.36, label: "标题",   sort: 0,  min: 110, essential: true},
        {key: "artist", ratio: 0.20, label: "艺术家", sort: 1,  min: 90,  essential: true},
        {key: "album",  ratio: 0.20, label: "专辑",   sort: 2,  min: 90,  essential: true},
        {key: "year",   ratio: 0.06, label: "年份",   sort: 3,  min: 46,  drop: 2},
        {key: "rating", ratio: 0.07, label: "评分",   sort: 6,  min: 62,  drop: 1},
        {key: "codec",  ratio: 0.06, label: "格式",   sort: -1, min: 46,  drop: 3},
        {key: "dur",    ratio: 0.05, label: "时长",   sort: 5,  min: 46,  essential: true}
    ]

    // --- User overrides -----------------------------------------------------
    // Keyed by column key, not index, so a future column inserted in the middle
    // does not inherit somebody else's width.
    property var widthOverrides: ({})
    property var shownColumns: ({})
    property var hiddenColumns: ({})

    // --- Selection ----------------------------------------------------------
    // `selectionMode` is what the right-click menu's 多选 item toggles.  Off, a
    // row is only ever "the row under the cursor" and the menu acts on one
    // track; on, checkboxes appear and clicks build a set.  It defaults to off
    // because a plain double-click-to-play table must not need a second click
    // to clear a stray selection first.
    property bool selectionMode: false
    property var selectedRows: []
    property int lastClickedRow: -1
    /// Row the open context menu belongs to.
    property int contextRow: -1

    readonly property int checkWidth: selectionMode ? 28 : 0
    readonly property real contentWidth: Math.max(0, width - 24 - checkWidth)

    // Which columns are on screen.  Explicit choices win; everything untouched
    // falls back to the essential-then-drop rule so a narrow window still
    // degrades gracefully instead of overflowing.
    readonly property var columnMask: {
        var mask = []
        var used = 0
        var i
        for (i = 0; i < columns.length; ++i)
            mask.push(false)

        for (i = 0; i < columns.length; ++i) {
            var c = columns[i]
            if (hiddenColumns[c.key] === true) continue
            if (shownColumns[c.key] !== true) continue
            if (used + c.min <= contentWidth) {
                mask[i] = true
                used += c.min
            }
        }
        for (i = 0; i < columns.length; ++i) {
            var e = columns[i]
            if (mask[i] || hiddenColumns[e.key] === true) continue
            if (shownColumns[e.key] === true) continue
            if (e.essential === true) {
                mask[i] = true
                used += e.min
            }
        }
        // Cheapest to lose first: 格式, then 年份, then 评分.
        for (var drop = 1; drop <= 3; ++drop)
            for (i = 0; i < columns.length; ++i) {
                var d = columns[i]
                if (mask[i] || hiddenColumns[d.key] === true) continue
                if (shownColumns[d.key] === true) continue
                if (d.drop === drop && used + d.min <= contentWidth) {
                    mask[i] = true
                    used += d.min
                }
            }
        return mask
    }

    // Width of column `index`, honouring a dragged width first and otherwise
    // splitting the leftover space by ratio.  Dividing the *whole* width by
    // ratio would let a wide window give 标题 36% and starve 时长; distributing
    // only the slack keeps the proportions in large windows and the minimums in
    // small ones.  Header and rows both call this, so they cannot drift apart.
    function columnWidth(index) {
        if (columnMask[index] !== true) return 0
        var key = columns[index].key
        var override = widthOverrides[key]
        if (override !== undefined) return Math.max(columns[index].min, override)

        var used = 0
        var ratioSum = 0
        var i
        for (i = 0; i < columns.length; ++i) {
            if (columnMask[i] !== true) continue
            var c = columns[i]
            var o = widthOverrides[c.key]
            if (o !== undefined) {
                used += Math.max(c.min, o)
            } else {
                used += c.min
                ratioSum += c.ratio
            }
        }
        var slack = Math.max(0, contentWidth - used)
        if (ratioSum <= 0) return columns[index].min
        return columns[index].min + slack * columns[index].ratio / ratioSum
    }

    // Left edge of column `index`, for hit areas that span one column.  The
    // checkbox gutter is part of the offset: leaving it out is how the rating
    // hit area ended up one column to the right of the hearts.
    function columnX(index) {
        var x = 12 + checkWidth
        for (var i = 0; i < index; ++i)
            x += columnWidth(i)
        return x
    }

    function columnVisible(index) { return columnMask[index] === true }

    function setColumnWidth(key, px) {
        var next = {}
        for (var k in widthOverrides) next[k] = widthOverrides[k]
        next[key] = px
        widthOverrides = next
    }

    function resetColumnWidth(key) {
        var next = {}
        for (var k in widthOverrides) if (k !== key) next[k] = widthOverrides[k]
        widthOverrides = next
    }

    function setColumnVisible(key, on) {
        var shown = {}
        var hidden = {}
        for (var k in shownColumns) shown[k] = shownColumns[k]
        for (var h in hiddenColumns) hidden[h] = hiddenColumns[h]
        if (on) {
            shown[key] = true
            delete hidden[key]
        } else {
            delete shown[key]
            hidden[key] = true
        }
        shownColumns = shown
        hiddenColumns = hidden
    }

    function resetColumns() {
        widthOverrides = ({})
        shownColumns = ({})
        hiddenColumns = ({})
    }

    // --- Selection helpers --------------------------------------------------
    // Same shape as the queue panel's, deliberately: two lists that behave
    // differently under Ctrl and Shift are two things to learn.
    function isSelected(row) { return selectedRows.indexOf(row) >= 0 }

    function selectOnly(row) { selectedRows = [row] }

    function toggleSelected(row) {
        var next = []
        for (var i = 0; i < selectedRows.length; ++i)
            if (selectedRows[i] !== row) next.push(selectedRows[i])
        if (selectedRows.indexOf(row) < 0) next.push(row)
        selectedRows = next
    }

    function selectRange(from, to) {
        var lo = Math.min(from, to)
        var hi = Math.max(from, to)
        var next = []
        for (var i = lo; i <= hi; ++i) next.push(i)
        selectedRows = next
    }

    function clearSelection() { selectedRows = [] }

    /// Rows the context menu acts on: the whole selection when the clicked row
    /// is part of it, otherwise only the clicked row.
    function actionRows() {
        if (selectionMode && selectedRows.length > 1 && isSelected(contextRow))
            return selectedRows
        return contextRow >= 0 ? [contextRow] : []
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // --- Toolbar: what the table is showing, and how it is ordered -------
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 38
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            spacing: Theme.spacingMd

            Text {
                text: library.viewTitle
                color: Theme.colorTextHeading
                font.pixelSize: Theme.fontSubtitle
                font.weight: Font.DemiBold
                elide: Text.ElideRight
                Layout.maximumWidth: table.width * 0.32
                verticalAlignment: Text.AlignVCenter
            }

            Text {
                // "#1234" rather than "1234 首": the count is a property of the
                // query, not a sentence, and the short form stops the row from
                // reflowing when it crosses a digit boundary.
                text: library.trackTotal > 0 ? String(library.trackTotal) + " 首" : ""
                color: Theme.colorTextTertiary
                font.pixelSize: Theme.fontSmall
                verticalAlignment: Text.AlignVCenter
            }

            Item { Layout.fillWidth: true }

            // Selection readout.  Without it, checking five boxes and opening
            // the context menu gives no sign of how many rows a 删除 will take.
            RowLayout {
                visible: table.selectionMode
                spacing: Theme.spacingSm

                Text {
                    text: "已选 " + table.selectedRows.length + " 首"
                    color: Theme.colorTextSecondary
                    font.pixelSize: Theme.fontSmall
                    verticalAlignment: Text.AlignVCenter
                }

                Button {
                    flat: true
                    implicitHeight: 24
                    text: "清除"
                    font.pixelSize: Theme.fontSmall
                    onClicked: table.clearSelection()
                }

                Button {
                    flat: true
                    implicitHeight: 24
                    text: "完成"
                    font.pixelSize: Theme.fontSmall
                    onClicked: {
                        table.selectionMode = false
                        table.clearSelection()
                    }
                }
            }

            // Search.  The delay is deliberate: each keystroke is a query, and
            // typing "love" would otherwise run four.  150 ms is the shortest
            // delay that still feels instant (docs/DATA_MODEL.md 2.11).
            TextField {
                id: searchField
                Layout.preferredWidth: Math.max(120, Math.min(220, table.width * 0.22))
                implicitHeight: 28
                placeholderText: "搜索标题 / 艺术家 / 专辑"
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

                // Debounce: the timer restarts on every keystroke and the
                // controller is only told once typing pauses.
                Timer {
                    id: searchDebounce
                    interval: 150
                    repeat: false
                    onTriggered: library.setSearchText(searchField.text)
                }
                onTextChanged: searchDebounce.restart()

                // Escape clears rather than only unfocusing: a stale search that
                // silently keeps filtering is the classic way to lose a track.
                Keys.onEscapePressed: {
                    if (searchField.text.length > 0) {
                        searchField.text = ""
                        searchDebounce.stop()
                        library.setSearchText("")
                    } else {
                        searchField.focus = false
                    }
                }
            }

            // Shuffle and repeat used to live here as two text buttons.  They
            // were removed from the toolbar on purpose: both are transport
            // modes, and the transport bar is where every other player puts
            // them, so having them in two places invited a click on the wrong
            // one.  The S and R shortcuts remain.
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.colorBorder
        }

        // --- Column header --------------------------------------------------
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: table.headerHeight

            Row {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 0

                // Select-all box, only while the gutter exists.
                Item {
                    width: table.checkWidth
                    height: table.headerHeight
                    visible: table.checkWidth > 0

                    CheckBox {
                        anchors.centerIn: parent
                        tristate: true
                        checkState: table.selectedRows.length === 0
                                    ? Qt.Unchecked
                                    : (table.selectedRows.length >= library.trackCount
                                       ? Qt.Checked : Qt.PartiallyChecked)
                        onToggled: {
                            if (checkState === Qt.Checked) {
                                var all = []
                                for (var i = 0; i < library.trackCount; ++i) all.push(i)
                                table.selectedRows = all
                            } else {
                                table.clearSelection()
                            }
                        }
                    }
                }

                Repeater {
                    model: table.columns

                    delegate: Item {
                        required property var model
                        required property int index

                        width: table.columnWidth(index)
                        height: table.headerHeight
                        visible: width > 0

                        Rectangle {
                            anchors.fill: parent
                            color: headerMouse.containsMouse && model.sort >= 0
                                   ? Theme.colorBgElevated : "transparent"

                            Text {
                                anchors.fill: parent
                                anchors.leftMargin: Theme.spacingSm
                                anchors.rightMargin: Theme.spacingSm
                                text: model.label + (library.sortColumn === model.sort
                                                     ? (library.sortAscending ? " \u25B4" : " \u25BE")
                                                     : "")
                                color: model.sort < 0 ? Theme.colorTextQuaternary
                                                      : Theme.colorTextTertiary
                                font.pixelSize: Theme.fontSmall
                                elide: Text.ElideRight
                                verticalAlignment: Text.AlignVCenter
                            }

                            MouseArea {
                                id: headerMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                cursorShape: model.sort >= 0 ? Qt.PointingHandCursor
                                                             : Qt.ArrowCursor
                                onClicked: function (mouse) {
                                    if (mouse.button === Qt.RightButton) {
                                        headerMenu.columnIndex = index
                                        headerMenu.popup()
                                    } else if (model.sort >= 0) {
                                        library.toggleSort(model.sort)
                                    }
                                }
                            }
                        }

                        // Drag handle straddling the boundary to the next
                        // column.  Slop is measured in scene coordinates: the
                        // handle's own x depends on the width it is changing,
                        // so using mouse.x here feeds the drag back into itself
                        // and the divider runs away from the cursor.
                        Rectangle {
                            width: 7
                            height: parent.height
                            x: parent.width - width / 2
                            color: dividerMouse.pressed || dividerMouse.containsMouse
                                   ? Theme.accent : "transparent"

                            MouseArea {
                                id: dividerMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                acceptedButtons: Qt.LeftButton
                                cursorShape: Qt.SplitHCursor

                                property real startWidth: 0
                                property real pressSceneX: 0

                                onPressed: function (mouse) {
                                    startWidth = table.columnWidth(index)
                                    pressSceneX = mapToItem(null, mouse.x, mouse.y).x
                                }
                                onPositionChanged: function (mouse) {
                                    if (!pressed) return
                                    const sceneX = mapToItem(null, mouse.x, mouse.y).x
                                    table.setColumnWidth(
                                        table.columns[index].key,
                                        Math.max(table.columns[index].min,
                                                 startWidth + (sceneX - pressSceneX)))
                                }
                                // Double-click restores this column's share.
                                onDoubleClicked: table.resetColumnWidth(table.columns[index].key)
                            }
                        }
                    }
                }
            }

            // Right-clicking the header chooses which columns exist.  It lives
            // on the header rather than in the toolbar because the header is
            // where the columns already are, and a "列" button in the toolbar
            // would compete with the sort affordances for the few pixels a
            // 720 px window has.
            Menu {
                id: headerMenu
                property int columnIndex: 0

                Repeater {
                    model: table.columns

                    delegate: MenuItem {
                        required property var model

                        text: model.label
                        checkable: true
                        checked: table.columnVisible(model.index)
                        // Hiding the last visible column would leave a table
                        // with no columns at all and no obvious way back, so a
                        // visible column can only be switched off while
                        // something else is still on.
                        enabled: !table.columnVisible(model.index)
                                 || table.columnMask.indexOf(true) !== table.columnMask.lastIndexOf(true)

                        // Ask the table, not `checked`: a checkable MenuItem
                        // flips its own state before onTriggered runs, so
                        // `!checked` here would read the already-flipped value
                        // and re-show the column the user just hid.
                        onTriggered: table.setColumnVisible(model.key, !table.columnVisible(model.index))
                    }
                }

                MenuSeparator {}

                MenuItem {
                    text: "恢复默认列宽"
                    onTriggered: table.resetColumns()
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.colorBorder
        }

        // --- Rows -----------------------------------------------------------
        ListView {
            id: trackList
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: library.trackModel
            // Row recycling, and no off-screen row cache.  A ListView otherwise keeps
            // a buffer of delegates beyond both edges and destroys them as they leave,
            // so scrolling a 1482-row table builds and throws away hundreds of delegate
            // trees.  Measured on this machine, opening the track list: 167.5 MB working
            // set / 425.4 MB private by default, 144.2 / 320.1 with these two.
            cacheBuffer: 0
            reuseItems: true
            ScrollBar.vertical: ScrollBar {}

            // Paging: the controller hands over one page at a time.
            //
            // This used to fire only when `!moving && atYEnd`.  That guard was
            // wrong in exactly the way the wheel exposed: while the wheel is
            // spinning `moving` is true, so reaching the bottom loaded nothing;
            // once the wheel stopped, contentY stopped changing too, so
            // onContentYChanged never fired again and the list looked dead until
            // the scrollbar was dragged -- dragging did not set `moving`, so that
            // is the one path that worked.
            //
            // The fix is twofold: trigger on *approaching* the end rather than
            // the exact end (a strict atYEnd is never true mid-flick), and hook
            // every event that can leave the list parked near the bottom.
            //
            // `loadPending` is not a "loading" flag -- the load itself is
            // deferred, never run inside the signal that noticed it.  Appending
            // synchronously from onCountChanged re-enters the model from inside
            // its own insert notification, and QML reports a binding loop on
            // `model`; a callLater hop breaks that without changing what the
            // user sees.
            property bool loadPending: false

            function maybeLoadMore() {
                if (loadPending) return
                if (library.trackCount >= library.trackTotal) return
                // With fewer rows than fit there is nothing to scroll, so ask for
                // the next page immediately or the list never grows.
                var nearEnd = contentHeight <= height
                        || contentY + height >= contentHeight - table.rowHeight * 3
                if (!nearEnd) return
                loadPending = true
                Qt.callLater(loadMorePage)
            }

            function loadMorePage() {
                loadPending = false
                if (library.trackCount >= library.trackTotal) return
                library.loadMoreTracks()
            }

            onContentYChanged: maybeLoadMore()
            onCountChanged: maybeLoadMore()
            onHeightChanged: maybeLoadMore()
            onMovementEnded: maybeLoadMore()
            onAtYEndChanged: if (atYEnd) maybeLoadMore()

            delegate: Rectangle {
                id: trackRow
                required property var model
                required property int index

                width: trackList.width
                height: table.rowHeight

                // Copied out of `model` because the rating column nests a
                // Repeater inside this delegate, and inside that Repeater
                // `model` is the Repeater's (the number 5), not the track.
                readonly property int rowRating: model.trackRating
                readonly property bool picked: table.isSelected(index)

                color: {
                    if (picked) return Theme.colorRowSelected
                    if (library.currentTrackIndex === index) return Theme.colorRowSelected
                    if (rowMouse.containsMouse) return Theme.colorBgElevated
                    return "transparent"
                }

                Row {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: 0

                    Item {
                        width: table.checkWidth
                        height: parent.height
                        visible: table.checkWidth > 0

                        CheckBox {
                            anchors.centerIn: parent
                            checked: trackRow.picked
                            onClicked: table.toggleSelected(trackRow.index)
                        }
                    }

                    // Title
                    Item {
                        width: table.columnWidth(0)
                        height: parent.height
                        Text {
                            anchors.fill: parent
                            anchors.leftMargin: Theme.spacingSm
                            anchors.rightMargin: Theme.spacingSm
                            text: model.trackTitle
                            color: model.trackHasFile ? Theme.colorTextPrimary
                                                      : Theme.colorTextDisabled
                            font.pixelSize: Theme.fontBody
                            elide: Text.ElideRight
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                    // Artist
                    Item {
                        width: table.columnWidth(1)
                        height: parent.height
                        Text {
                            anchors.fill: parent
                            anchors.leftMargin: Theme.spacingSm
                            anchors.rightMargin: Theme.spacingSm
                            text: model.trackArtist
                            color: Theme.colorTextTertiary
                            font.pixelSize: Theme.fontBodySmall
                            elide: Text.ElideRight
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                    // Album
                    Item {
                        width: table.columnWidth(2)
                        height: parent.height
                        Text {
                            anchors.fill: parent
                            anchors.leftMargin: Theme.spacingSm
                            anchors.rightMargin: Theme.spacingSm
                            text: model.trackAlbum
                            color: Theme.colorTextTertiary
                            font.pixelSize: Theme.fontBodySmall
                            elide: Text.ElideRight
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                    // Year
                    Item {
                        width: table.columnWidth(3)
                        height: parent.height
                        Text {
                            anchors.fill: parent
                            anchors.leftMargin: Theme.spacingSm
                            anchors.rightMargin: Theme.spacingSm
                            text: model.trackYear > 0 ? String(model.trackYear) : ""
                            color: Theme.colorTextQuaternary
                            font.pixelSize: Theme.fontSmall
                            elide: Text.ElideRight
                            verticalAlignment: Text.AlignVCenter
                        }
                    }

                    // Rating: five single-glyph hearts rather than a slider or a
                    // 1-5 spinner, because rating a list is a bulk activity and
                    // a click on the fifth heart should mean "five", not "open a
                    // control and then pick five".
                    //
                    // U+2764 HEAVY BLACK HEART, not U+2665 BLACK HEART SUIT: at
                    // 11 px the suit glyph is 6.5 px wide and reads as a smudge,
                    // while the heavy heart is 11 px and still recognisable.
                    // Measured with QFontMetricsF against Microsoft YaHei UI --
                    // the family the window actually uses -- and both glyphs
                    // render monochrome, so `color` tints them.
                    //
                    // Drawn here, clicked further down: the row-wide MouseArea is
                    // a later sibling, so anything declared inside this Row is
                    // underneath it and never sees a click.  The hit area lives
                    // after rowMouse as `ratingMouse`.
                    Item {
                        width: table.columnWidth(4)
                        height: parent.height

                        Row {
                            anchors.fill: parent
                            anchors.leftMargin: Theme.spacingSm
                            anchors.rightMargin: Theme.spacingXs

                            Repeater {
                                model: 5

                                delegate: Item {
                                    required property int index

                                    width: (table.columnWidth(4) - Theme.spacingSm - Theme.spacingXs) / 5
                                    height: parent.height

                                    // Filled heart for a point awarded, hollow for
                                    // a point not: five filled grey hearts would
                                    // read as "rated five" at a glance, which is
                                    // the opposite of what an unrated row means.
                                    Text {
                                        anchors.centerIn: parent
                                        text: index < trackRow.rowRating ? "\u2764" : "\u2661"
                                        font.pixelSize: Theme.fontSmall
                                        color: index < trackRow.rowRating
                                               ? Theme.accent
                                               : (ratingMouse.containsMouse
                                                  && index === ratingMouse.hoveredStar
                                                  ? Theme.colorTextSecondary
                                                  : Theme.colorTextDisabled)
                                    }
                                }
                            }
                        }
                    }
                    // Codec
                    Item {
                        width: table.columnWidth(5)
                        height: parent.height
                        Text {
                            anchors.fill: parent
                            anchors.leftMargin: Theme.spacingSm
                            anchors.rightMargin: Theme.spacingSm
                            text: model.trackCodec
                            color: Theme.colorTextQuaternary
                            font.pixelSize: Theme.fontSmall
                            elide: Text.ElideRight
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                    // Duration
                    Item {
                        width: table.columnWidth(6)
                        height: parent.height
                        Text {
                            anchors.fill: parent
                            anchors.rightMargin: Theme.spacingSm
                            text: model.trackDurationText
                            color: Theme.colorTextQuaternary
                            font.pixelSize: Theme.fontSmall
                            horizontalAlignment: Text.AlignRight
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                }

                MouseArea {
                    id: rowMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton

                    onClicked: function (mouse) {
                        if (mouse.button === Qt.RightButton) {
                            // Right-clicking outside the selection acts on that
                            // row only; inside it, the menu keeps the set so a
                            // 删除 can take all of it.
                            if (!table.isSelected(trackRow.index))
                                table.selectOnly(trackRow.index)
                            table.lastClickedRow = trackRow.index
                            table.contextRow = trackRow.index
                            rowMenu.popup()
                            return
                        }
                        if (table.selectionMode) {
                            if ((mouse.modifiers & Qt.ShiftModifier)
                                    && table.lastClickedRow >= 0) {
                                table.selectRange(table.lastClickedRow, trackRow.index)
                            } else if (mouse.modifiers & Qt.ControlModifier) {
                                table.toggleSelected(trackRow.index)
                            } else {
                                table.toggleSelected(trackRow.index)
                            }
                            table.lastClickedRow = trackRow.index
                        }
                    }

                    // Double-click still plays, except in selection mode where
                    // the second click of a double-click would otherwise start
                    // playback while the user is ticking boxes.
                    onDoubleClicked: if (!table.selectionMode) table.rowActivated(trackRow.index)
                }

                // Click target for the rating column.  Declared after rowMouse
                // because QML stacks later siblings on top, and it is a sibling
                // of the column Row -- a `z` inside that Row would only reorder
                // it against its own siblings, which never helps.
                MouseArea {
                    id: ratingMouse
                    // Positioned through the same `columnX`/`columnWidth` pair
                    // that draws the cells, so the hit area cannot drift away
                    // from the hearts it is meant to catch.
                    readonly property real columnW: table.columnWidth(4)
                    x: table.columnX(4)
                    width: columnW
                    height: parent.height
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    cursorShape: Qt.PointingHandCursor

                    // The Row inside the cell carries leftMargin spacingSm and
                    // rightMargin spacingXs, so the hearts do not start at x=0
                    // and are not columnW/5 apart.  Doing the same arithmetic
                    // here keeps the hover highlight under the pointer instead
                    // of drifting a pixel further off with each heart.
                    readonly property int hoveredStar: {
                        const cell = (columnW - Theme.spacingSm - Theme.spacingXs) / 5
                        if (cell <= 0)
                            return 0
                        const local = mouseX - Theme.spacingSm
                        if (local < 0)
                            return 0
                        return Math.max(0, Math.min(4, Math.floor(local / cell)))
                    }

                    onClicked: function (mouse) {
                        if (mouse.button === Qt.RightButton) {
                            if (!table.isSelected(trackRow.index))
                                table.selectOnly(trackRow.index)
                            table.contextRow = trackRow.index
                            rowMenu.popup()
                            return
                        }
                        // Clicking the heart that is already the rating clears
                        // it, otherwise a mis-click costs a trip to another
                        // control.
                        library.setTrackRating(
                            trackRow.index,
                            trackRow.rowRating === hoveredStar + 1 ? 0 : hoveredStar + 1)
                    }
                }

                // --- Row context menu ---------------------------------------
                Menu {
                    id: rowMenu

                    MenuItem {
                        text: "播放"
                        // Playing a whole selection is 随机播放's job, not this
                        // item's: one menu entry that sometimes plays one track
                        // and sometimes twenty is a coin flip.
                        enabled: table.actionRows().length === 1 && !table.selectionMode
                        onTriggered: table.rowActivated(table.contextRow)
                    }

                    MenuItem {
                        text: table.actionRows().length > 1
                              ? "添加到播放队列（%1 首）".arg(table.actionRows().length)
                              : "添加到播放队列"
                        onTriggered: player.appendPaths(library.trackPaths(table.actionRows()))
                    }

                    Menu {
                        id: addToPlaylistFromTable
                        title: "添加到播放列表"

                        // Rebuilt on open so a list created a moment ago is
                        // already offered.
                        onAboutToShow: {
                            while (count > 0) removeItem(itemAt(0))
                            const targets = playlists.targets()
                            for (let i = 0; i < targets.length; ++i) {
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
                                onTriggered: playlists.addPaths(
                                                 targetUid,
                                                 library.trackPaths(table.actionRows()))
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
                        text: table.selectionMode ? "退出多选" : "多选"
                        checkable: true
                        checked: table.selectionMode
                        onTriggered: {
                            table.selectionMode = !table.selectionMode
                            if (table.selectionMode) {
                                if (!table.isSelected(table.contextRow))
                                    table.selectOnly(table.contextRow)
                            } else {
                                table.clearSelection()
                            }
                        }
                    }

                    MenuSeparator {}

                    MenuItem {
                        text: table.actionRows().length > 1
                              ? "从曲库删除（%1 首）".arg(table.actionRows().length)
                              : "从曲库删除"
                        onTriggered: deleteOverlay.ask(table.actionRows())
                    }
                }
            }


            // Empty state.  Saying which of the two reasons applies is the
            // difference between "no tracks matched" and "the library is empty",
            // and the second one needs to point at the settings page.
            Label {
                anchors.centerIn: parent
                width: parent.width - 48
                visible: library.trackCount === 0
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: library.searchText.length > 0
                      ? "没有匹配「" + library.searchText + "」的曲目"
                      : (library.hasFolders
                         ? "这个曲库里还没有曲目\n可在「设置」里扫描"
                         : "曲库是空的\n先到「设置」里添加音乐文件夹")
                color: Theme.colorTextTertiary
                font.pixelSize: Theme.fontBodySmall
            }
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

        property int count: 0
        property var rows: []

        function ask(rowsToDelete) {
            rows = rowsToDelete
            count = rowsToDelete.length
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
                    text: "从曲库删除 " + deleteOverlay.count + " 首？"
                    color: Theme.colorTextPrimary
                    font.pixelSize: Theme.fontSubtitle
                    font.weight: Font.DemiBold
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
                            const target = deleteOverlay.rows
                            deleteOverlay.visible = false
                            if (library.deleteTracks(target) > 0) {
                                table.selectionMode = false
                                table.clearSelection()
                            }
                        }
                    }
                }
            }
        }
    }

}
