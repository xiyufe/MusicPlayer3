// Recent plays: the listening log, as a list or as a calendar.
//
// Two views over one table, not two tables.  The list answers "what did I just
// play"; the calendar answers "did I listen this week".  Both read the same
// rows through the same connection, and the day buckets come from SQLite's
// local_day() rather than from arithmetic here: a fixed UTC offset puts late
// night plays on the wrong date in any timezone that observes DST.
import QtQuick
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: page

    // 0 = list, 1 = calendar
    property int mode: 0

    readonly property int pageSize: 50
    property var rows: []
    property int total: 0
    property bool loading: false

    // Calendar state: the month on screen, held as a day number so the month
    // maths below never has to think about timezones again.
    property int monthYear: 0
    property int monthMonth: 0
    property var calendarDays: ({})
    property var calendarPlays: []

    color: Theme.colorBgBase

    function currentMonthStart() {
        const now = new Date()
        page.monthYear = now.getFullYear()
        page.monthMonth = now.getMonth() + 1
    }

    function monthFirstDay() {
        return Math.floor(Date.UTC(page.monthYear, page.monthMonth - 1, 1) / 86400000)
    }

    function monthLength() {
        return new Date(Date.UTC(page.monthYear, page.monthMonth, 0)).getUTCDate()
    }

    function monthFirstWeekday() {
        return new Date(Date.UTC(page.monthYear, page.monthMonth - 1, 1)).getUTCDay()
    }

    function monthLabel() {
        return page.monthYear + " 年 " + page.monthMonth + " 月"
    }

    function shiftMonth(delta) {
        let year = page.monthYear
        let month = page.monthMonth + delta
        if (month < 1) {
            month = 12
            year -= 1
        } else if (month > 12) {
            month = 1
            year += 1
        }
        page.monthYear = year
        page.monthMonth = month
        page.loadCalendar()
    }

    function loadCalendar() {
        const from = Date.UTC(page.monthYear, page.monthMonth - 1, 1)
        const to = Date.UTC(page.monthYear, page.monthMonth, 1)
        const days = player.playCalendar(from, to)
        const map = {}
        let plays = 0
        let playedMs = 0
        for (let i = 0; i < days.length; ++i) {
            map[days[i].day] = days[i]
            plays += days[i].plays
        }
        page.calendarDays = map
        page.calendarPlays = days
    }

    function reload() {
        if (!player) return
        if (page.mode === 0) {
            page.loading = true
            const pageResult = player.playHistory(0, page.pageSize)
            page.total = pageResult.total
            page.rows = pageResult.rows
            page.loading = false
        } else {
            page.loadCalendar()
        }
    }

    function loadMore() {
        if (!player || page.loading) return
        if (page.rows.length >= page.total) return
        const more = player.playHistory(page.rows.length, page.pageSize)
        page.total = more.total
        page.rows = page.rows.concat(more.rows)
    }

    Component.onCompleted: {
        page.currentMonthStart()
        page.reload()
    }

    onModeChanged: page.reload()
    onVisibleChanged: if (visible) page.reload()

    Connections {
        target: player
        function onPlayHistoryChanged() { if (page.visible) page.reload() }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // --- toolbar -------------------------------------------------------
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 38
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            spacing: Theme.spacingMd

            Text {
                text: "最近播放"
                color: Theme.colorTextHeading
                font.pixelSize: Theme.fontSubtitle
                font.weight: Theme.fontWeightHeading
            }

            Text {
                text: page.total > 0 ? page.total + " 条记录" : ""
                color: Theme.colorTextTertiary
                font.pixelSize: Theme.fontBodySmall
            }

            Item { Layout.fillWidth: true }

            RowLayout {
                spacing: 0
                Repeater {
                    model: [{ label: "列表", value: 0 }, { label: "日历", value: 1 }]
                    delegate: Button {
                        required property var model
                        flat: true
                        implicitHeight: 26
                        implicitWidth: 56
                        padding: 0
                        onClicked: page.mode = model.value
                        background: Rectangle {
                            radius: Theme.radiusBase
                            color: page.mode === model.value
                                   ? Theme.colorRowSelected
                                   : (parent.hovered ? Theme.colorBgElevated : "transparent")
                        }
                        contentItem: Text {
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            text: model.label
                            font.pixelSize: Theme.fontBodySmall
                            color: page.mode === model.value
                                   ? Theme.accent
                                   : Theme.colorTextSecondary
                        }
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.colorBorder
        }

        // --- list ----------------------------------------------------------
        ListView {
            id: historyList
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: page.mode === 0
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: page.rows
            // Row recycling, and no off-screen row cache.  A ListView otherwise keeps
            // a buffer of delegates beyond both edges and destroys them as they leave,
            // so scrolling a 1482-row table builds and throws away hundreds of delegate
            // trees.  Measured on this machine, opening the track list: 167.5 MB working
            // set / 425.4 MB private by default, 144.2 / 320.1 with these two.
            cacheBuffer: 0
            reuseItems: true
            ScrollBar.vertical: ScrollBar {}

            delegate: Rectangle {
                id: historyRow
                required property var modelData
                required property int index
                width: historyList.width
                height: 44

                color: rowMouse.containsMouse ? Theme.colorBgElevated : "transparent"

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: Theme.spacingMd

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0

                        Text {
                            Layout.fillWidth: true
                            text: historyRow.modelData.title.length > 0
                                  ? historyRow.modelData.title
                                  : "（无标题）"
                            color: Theme.colorTextPrimary
                            font.pixelSize: Theme.fontBody
                            elide: Text.ElideRight
                        }

                        Text {
                            Layout.fillWidth: true
                            text: historyRow.modelData.artist
                            color: Theme.colorTextTertiary
                            font.pixelSize: Theme.fontSmall
                            elide: Text.ElideRight
                            visible: text.length > 0
                        }
                    }

                    Text {
                        // The reason is what makes the number honest: a 30-second
                        // skip is a play record, but it is not a listen.
                        Layout.preferredWidth: 40
                        horizontalAlignment: Text.AlignRight
                        text: {
                            const reason = historyRow.modelData.endReason
                            if (reason === "completed") return "播完"
                            if (reason === "skipped") return "跳过"
                            if (reason === "error") return "出错"
                            return "停止"
                        }
                        color: Theme.colorTextQuaternary
                        font.pixelSize: Theme.fontSmall
                    }

                    Text {
                        Layout.preferredWidth: 72
                        horizontalAlignment: Text.AlignRight
                        text: historyRow.modelData.playedText
                        color: Theme.colorTextSecondary
                        font.pixelSize: Theme.fontBodySmall
                    }

                    Text {
                        Layout.preferredWidth: 48
                        horizontalAlignment: Text.AlignRight
                        text: historyRow.modelData.durationText
                        color: Theme.colorTextQuaternary
                        font.pixelSize: Theme.fontSmall
                    }
                }

                MouseArea {
                    id: rowMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onClicked: function(mouse) {
                        if (mouse.button === Qt.RightButton) {
                            historyMenu.uid = historyRow.modelData.uid
                            historyMenu.popup()
                        }
                    }
                }

                Menu {
                    id: historyMenu
                    property string uid: ""
                    MenuItem {
                        text: "从历史中删除这一条"
                        // Totals deliberately do not move: they were accumulated
                        // when the play happened.  The label says "这一条" so the
                        // difference from the statistics page is not a surprise.
                        onTriggered: player.deleteHistoryEntry(historyMenu.uid)
                    }
                }
            }

            footer: Item {
                width: historyList.width
                height: visible ? 40 : 0
                visible: page.rows.length < page.total
                Button {
                    anchors.centerIn: parent
                    flat: true
                    text: "加载更多"
                    font.pixelSize: Theme.fontBodySmall
                    onClicked: page.loadMore()
                }
            }

            onAtYEndChanged: if (atYEnd) page.loadMore()
        }

        // --- calendar ------------------------------------------------------
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: page.mode === 1
            spacing: Theme.spacingMd
            Layout.margins: 12

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingSm

                Button {
                    flat: true
                    implicitWidth: 28
                    implicitHeight: 28
                    padding: 0
                    text: "\u2039"
                    font.pixelSize: Theme.fontTitleLarge
                    onClicked: page.shiftMonth(-1)
                }
                Text {
                    text: page.monthLabel()
                    color: Theme.colorTextHeading
                    font.pixelSize: Theme.fontBody
                    font.weight: Theme.fontWeightMedium
                }
                Button {
                    flat: true
                    implicitWidth: 28
                    implicitHeight: 28
                    padding: 0
                    text: "\u203A"
                    font.pixelSize: Theme.fontTitleLarge
                    onClicked: page.shiftMonth(1)
                }

                Item { Layout.fillWidth: true }

                Text {
                    text: {
                        let plays = 0
                        let ms = 0
                        for (let i = 0; i < page.calendarPlays.length; ++i) {
                            plays += page.calendarPlays[i].plays
                        }
                        return plays > 0 ? "本月 " + plays + " 次" : "本月没有记录"
                    }
                    color: Theme.colorTextTertiary
                    font.pixelSize: Theme.fontBodySmall
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 0
                Repeater {
                    model: ["一", "二", "三", "四", "五", "六", "日"]
                    delegate: Text {
                        required property string modelData
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        text: modelData
                        color: Theme.colorTextQuaternary
                        font.pixelSize: Theme.fontSmall
                    }
                }
            }

            GridLayout {
                Layout.fillWidth: true
                columns: 7
                columnSpacing: 0
                rowSpacing: 0

                // Monday-first, so the leading blanks are (weekday + 6) % 7.
                Repeater {
                    model: (page.monthFirstWeekday() + 6) % 7
                    delegate: Item {
                        required property int index
                        Layout.fillWidth: true
                        Layout.preferredHeight: 46
                    }
                }

                Repeater {
                    model: page.monthLength()
                    delegate: Rectangle {
                        required property int index
                        readonly property int dayNumber: page.monthFirstDay() + index
                        readonly property var entry: page.calendarDays[dayNumber]

                        Layout.fillWidth: true
                        Layout.preferredHeight: 46
                        radius: Theme.radiusBase
                        // Darker with more plays, but capped: the point is "did
                        // I listen", and a four-step scale answers that faster
                        // than a continuous gradient nobody can read.
                        color: {
                            if (!entry) return "transparent"
                            const plays = entry.plays
                            if (plays >= 10) return Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.55)
                            if (plays >= 5) return Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.38)
                            if (plays >= 2) return Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.24)
                            return Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.12)
                        }

                        ColumnLayout {
                            anchors.centerIn: parent
                            spacing: 0
                            Text {
                                Layout.alignment: Qt.AlignHCenter
                                text: index + 1
                                color: entry ? Theme.colorTextPrimary : Theme.colorTextTertiary
                                font.pixelSize: Theme.fontBodySmall
                            }
                            Text {
                                Layout.alignment: Qt.AlignHCenter
                                visible: !!entry
                                text: entry ? entry.plays + " 次" : ""
                                color: Theme.colorTextSecondary
                                font.pixelSize: Theme.fontCaption
                            }
                        }
                    }
                }
            }

            Item { Layout.fillHeight: true }
        }

        // --- empty ---------------------------------------------------------
        ColumnLayout {
            Layout.alignment: Qt.AlignHCenter
            Layout.fillHeight: true
            visible: page.mode === 0 && page.total === 0 && !page.loading
            spacing: Theme.spacingSm

            Item { Layout.fillHeight: true }
            Text {
                Layout.alignment: Qt.AlignHCenter
                text: "还没有播放记录"
                color: Theme.colorTextSecondary
                font.pixelSize: Theme.fontBody
            }
            Text {
                Layout.alignment: Qt.AlignHCenter
                text: "听过的曲目会出现在这里，听满一半才算一次播放"
                color: Theme.colorTextTertiary
                font.pixelSize: Theme.fontSmall
            }
            Item { Layout.fillHeight: true }
        }
    }
}
