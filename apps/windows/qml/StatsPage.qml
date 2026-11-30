// Statistics: totals at the top, most-played works below.
//
// The numbers come from v_stats, which is the per-device rows summed by
// stats_key.  Nothing here recomputes "was this a play" -- that was decided when
// the play was written, against the threshold in force at the time, so the
// numbers do not move when the setting changes.
import QtQuick
import QtQuick.Controls.Material
import QtQuick.Layouts

Rectangle {
    id: page

    property var totals: ({ playedText: "0 分钟", playCount: 0, songCount: 0 })
    // Not `top`: Item already has a final `top` anchor property.
    property var topEntries: []
    readonly property int topLimit: 50

    color: Theme.colorBgBase

    function reload() {
        if (!player) return
        page.totals = player.playTotals()
        page.topEntries = player.topPlayed(page.topLimit)
    }

    Component.onCompleted: page.reload()
    onVisibleChanged: if (visible) page.reload()

    Connections {
        target: player
        function onPlayHistoryChanged() { if (page.visible) page.reload() }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 38
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            spacing: Theme.spacingMd

            Text {
                text: "统计"
                color: Theme.colorTextHeading
                font.pixelSize: Theme.fontSubtitle
                font.weight: Theme.fontWeightHeading
            }

            Item { Layout.fillWidth: true }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.colorBorder
        }

        // --- totals --------------------------------------------------------
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            Layout.topMargin: Theme.spacingXl
            Layout.bottomMargin: Theme.spacingXl
            spacing: Theme.spacingXl

            ColumnLayout {
                spacing: 0
                Text {
                    text: page.totals.playedText
                    color: Theme.colorTextPrimary
                    font.pixelSize: Theme.fontDisplay
                    font.weight: Theme.fontWeightHeading
                }
                Text {
                    text: "总收听时长"
                    color: Theme.colorTextTertiary
                    font.pixelSize: Theme.fontSmall
                }
            }

            ColumnLayout {
                spacing: 0
                Text {
                    text: String(page.totals.playCount)
                    color: Theme.colorTextPrimary
                    font.pixelSize: Theme.fontDisplay
                    font.weight: Theme.fontWeightHeading
                }
                Text {
                    text: "播放次数"
                    color: Theme.colorTextTertiary
                    font.pixelSize: Theme.fontSmall
                }
            }

            ColumnLayout {
                spacing: 0
                Text {
                    text: String(page.totals.songCount)
                    color: Theme.colorTextPrimary
                    font.pixelSize: Theme.fontDisplay
                    font.weight: Theme.fontWeightHeading
                }
                Text {
                    text: "曲目数"
                    color: Theme.colorTextTertiary
                    font.pixelSize: Theme.fontSmall
                }
            }

            Item { Layout.fillWidth: true }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.colorBorder
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 30
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            Text {
                text: "听得最多的曲目"
                color: Theme.colorTextSecondary
                font.pixelSize: Theme.fontBodySmall
            }
            Item { Layout.fillWidth: true }
        }

        // Between the two empty states: plays exist but none of them reached the
        // threshold, so the ranking is empty while the totals are not.  Sits right
        // under the heading rather than at the bottom of the page, so the reader
        // connects it to the list it explains.
        Text {
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            Layout.topMargin: Theme.spacingSm
            visible: page.topEntries.length === 0 && page.totals.songCount > 0
            text: "还没有听满一半的曲目。听够一半才算一次播放，跳过的只计入时长。"
            color: Theme.colorTextTertiary
            font.pixelSize: Theme.fontSmall
            wrapMode: Text.WordWrap
        }

        ListView {
            id: topList
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: page.topEntries
            ScrollBar.vertical: ScrollBar {}

            delegate: Rectangle {
                id: topRow
                required property var modelData
                required property int index
                width: topList.width
                height: 40

                color: topMouse.containsMouse ? Theme.colorBgElevated : "transparent"

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    spacing: Theme.spacingMd

                    Text {
                        Layout.preferredWidth: 28
                        horizontalAlignment: Text.AlignRight
                        text: (topRow.index + 1)
                        color: topRow.index < 3 ? Theme.accent : Theme.colorTextQuaternary
                        font.pixelSize: Theme.fontBody
                        font.weight: topRow.index < 3 ? Theme.fontWeightHeading : Theme.fontWeightRegular
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Text {
                            Layout.fillWidth: true
                            text: topRow.modelData.title.length > 0
                                  ? topRow.modelData.title
                                  : "（无标题）"
                            color: Theme.colorTextPrimary
                            font.pixelSize: Theme.fontBody
                            elide: Text.ElideRight
                        }
                        Text {
                            Layout.fillWidth: true
                            text: topRow.modelData.artist
                            color: Theme.colorTextTertiary
                            font.pixelSize: Theme.fontSmall
                            elide: Text.ElideRight
                            visible: text.length > 0
                        }
                    }

                    Text {
                        Layout.preferredWidth: 64
                        horizontalAlignment: Text.AlignRight
                        text: topRow.modelData.playCount + " 次"
                        color: Theme.colorTextSecondary
                        font.pixelSize: Theme.fontBodySmall
                    }
                }

                MouseArea {
                    id: topMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onClicked: function(mouse) {
                        if (mouse.button === Qt.RightButton) {
                            hideMenu.statsKey = topRow.modelData.statsKey
                            hideMenu.popup()
                        }
                    }
                }

                Menu {
                    id: hideMenu
                    property string statsKey: ""
                    MenuItem {
                        // Hiding, not deleting.  The counts stay in the table;
                        // playing the work again after this brings it back with
                        // only the plays that happen from now on.
                        text: "从统计中隐藏"
                        onTriggered: player.hideFromStats(hideMenu.statsKey)
                    }
                }
            }
        }

        ColumnLayout {
            Layout.alignment: Qt.AlignHCenter
            Layout.fillHeight: true
            // Only when nothing was ever played.  A library where everything was
            // skipped still has listening time, and the totals above say so --
            // claiming "no data" underneath them would contradict the numbers.
            visible: page.topEntries.length === 0 && page.totals.songCount === 0
            spacing: Theme.spacingSm

            Item { Layout.fillHeight: true }
            Text {
                Layout.alignment: Qt.AlignHCenter
                text: "还没有统计数据"
                color: Theme.colorTextSecondary
                font.pixelSize: Theme.fontBody
            }
            Text {
                Layout.alignment: Qt.AlignHCenter
                text: "没有标题标签的文件会计入总量，但不会出现在这个榜单里"
                color: Theme.colorTextTertiary
                font.pixelSize: Theme.fontSmall
            }
            Item { Layout.fillHeight: true }
        }
    }
}
