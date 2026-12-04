// Settings page (T-C15).
//
// One page, tabs across the top for the first level, and no deeper nesting: a
// tab shows its settings directly, each row titled with a small description
// underneath.  That is the Windows shape of the shared information
// architecture; Android gets stacked pages instead (ARCHITECTURE 9).
//
// Only the 曲库 section is wired to real behaviour so far.  Everything else is
// a row with a TODO badge and, where the eventual control is a switch or a
// combo box, a disabled copy of it so the shape is reviewable without
// pretending it works.

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Dialogs
import QtQuick.Layouts

Rectangle {
    id: page

    signal closeRequested()

    color: Theme.colorBgBase

    // Material's own accent is a stock pink; every control on this page that
    // draws an accent (the tab underline, a checked switch, a checkbox border)
    // would otherwise ignore the brand colour the rest of the window uses.
    // `background` matters too: TreeViewDelegate paints its row from it, and the
    // stock value is the light theme's white, which turns a row of the tree into
    // a bright band on a dark page.
    Material.accent: Theme.seed
    Material.foreground: Theme.colorTextPrimary
    Material.background: Theme.colorBgBase

    // The small line under the tab bar: what this section currently is.  Two of
    // them are intentionally empty (the user asked for placeholders there)
    // rather than invented copy.
    readonly property var sectionHints: [
        "当前的主题：暗色",
        "",
        library.folderCount > 0
            ? "已添加 " + library.folderCount + " 个文件夹"
            : "还没有添加曲库文件夹",
        "当前的输出模式：共享",
        "上次备份成功的时间：从未备份",
        "语言、评分图标、播放历史",
        ""
    ]

    // Result of the last scan, kept on the page rather than in the controller
    // because it is a message, not state: it must survive until the next scan
    // and no longer.
    property string lastScanSummary: ""

    readonly property int tabCount: 7

    Connections {
        target: library

        function onScanFinished(newFiles, renamedFiles, updatedFiles, missingFiles, cancelled) {
            if (cancelled) {
                page.lastScanSummary = "扫描已终止";
                return;
            }
            page.lastScanSummary = "新增 " + newFiles + " 首，改名 " + renamedFiles
                + " 首，更新 " + updatedFiles + " 首，失效 " + missingFiles + " 首";
        }
    }

    // -- header ---------------------------------------------------------------

    RowLayout {
        id: header
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: Theme.spacingLg
        spacing: Theme.spacingSm

        Button {
            text: "\u2190"
            flat: true
            font.pixelSize: Theme.fontTitleLarge
            Material.foreground: Theme.colorTextSecondary
            onClicked: page.closeRequested()
        }

        Label {
            Layout.fillWidth: true
            text: "设置"
            color: Theme.colorTextPrimary
            font.pixelSize: Theme.fontTitle
            font.weight: Font.DemiBold
        }
    }

    TabBar {
        id: tabs
        anchors.top: header.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: Theme.spacingLg
        anchors.rightMargin: Theme.spacingLg

        // Drop the elevation layer; the underline comes from TabBar's own
        // highlight, so the bar still reads as a tab bar without a shadow.
        background: Item {}

        TabButton { text: "外观" }
        TabButton { text: "播放模式" }
        TabButton { text: "曲库" }
        TabButton { text: "输出" }
        TabButton { text: "备份" }
        TabButton { text: "其他" }
        TabButton { text: "关于" }
    }

    Label {
        id: sectionHint
        anchors.top: tabs.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: Theme.spacingLg
        anchors.rightMargin: Theme.spacingLg
        // Height is reserved even when empty so switching tabs does not shift
        // the content up and down by one line.
        height: Theme.fontSmall + Theme.spacingSm * 2
        verticalAlignment: Text.AlignVCenter
        visible: text.length > 0
        text: page.sectionHints[tabs.currentIndex]
        color: Theme.colorTextTertiary
        font.pixelSize: Theme.fontSmall
        elide: Text.ElideRight
    }

    StackLayout {
        id: stack
        anchors.top: sectionHint.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.leftMargin: Theme.spacingLg
        anchors.rightMargin: Theme.spacingLg
        anchors.bottomMargin: Theme.spacingLg
        currentIndex: tabs.currentIndex

        // -- 外观 -------------------------------------------------------------

        Loader {
            id: tabLoader0
            active: tabs.currentIndex === 0
            sourceComponent: Component {
            ScrollView {
                id: appearanceScroll
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                contentWidth: availableWidth

                ColumnLayout {
                    width: appearanceScroll.availableWidth
                    spacing: 0

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "亮暗切换"
                        description: "跟随系统 / 亮 / 暗"
                        todo: true
                        ComboBox {
                            Layout.preferredWidth: 132
                            enabled: false
                            model: ["跟随系统", "亮", "暗"]
                            currentIndex: 0
                        }
                    }

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "从设备取色"
                        description: "用系统壁纸的主色作为种子色"
                        todo: true
                        Switch { enabled: false; checked: true }
                    }

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "预设"
                        description: "从一组固定配色里选"
                        todo: true
                        Button {
                            text: "选择…"
                            flat: true
                            enabled: false
                            Material.foreground: Theme.colorTextSecondary
                        }
                    }

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "从当前专辑取色"
                        description: "没有播放中的歌曲或封面时，退回亮暗设置的黑或白"
                        todo: true
                        Switch { enabled: false; checked: false }
                    }

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "自定义种子色"
                        description: "从一个颜色生成整套配色"
                        todo: true
                        Rectangle {
                            Layout.preferredWidth: 24
                            Layout.preferredHeight: 24
                            radius: Theme.radiusBase / 2
                            color: Theme.seed
                            border.color: Theme.colorBorder
                            border.width: 1
                        }
                    }

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "自定义图片"
                        description: "选取图片、压暗背景、蒙版、从图片取色"
                        todo: true
                        Button {
                            text: "选择图片…"
                            flat: true
                            enabled: false
                            Material.foreground: Theme.colorTextSecondary
                        }
                    }

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "任务栏"
                        description: "仅限 Windows"
                        todo: true
                        Switch { enabled: false; checked: false }
                    }

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "通知"
                        description: "仅限 Android"
                        todo: true
                    }

                    Label {
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.spacingMd
                        Layout.rightMargin: Theme.spacingMd
                        Layout.topMargin: Theme.spacingSm
                        Layout.bottomMargin: Theme.spacingMd
                        text: "从设备、预设、从当前专辑取色、自定义种子色和从图片取色互斥：一个为开，其余全为关。"
                        color: Theme.colorTextTertiary
                        font.pixelSize: Theme.fontSmall
                        wrapMode: Text.WordWrap
                        Layout.preferredWidth: 0
                    }
                }
            }
            }
        }

        // -- 播放模式 ---------------------------------------------------------

        Loader {
            id: tabLoader1
            active: tabs.currentIndex === 1
            sourceComponent: Component {
            ScrollView {
                id: playbackScroll
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                contentWidth: availableWidth

                ColumnLayout {
                    width: playbackScroll.availableWidth
                    spacing: 0

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "播完暂停"
                        todo: true
                        Switch { enabled: false; checked: false }
                    }

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "随机播放每下一首均随机"
                        description: "否则按照乱序列表的顺序"
                        todo: true
                        Switch { enabled: false; checked: false }
                    }

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "随机模式程度"
                        todo: true
                        Slider {
                            Layout.preferredWidth: 140
                            enabled: false
                            from: 0
                            to: 1
                            value: 0.5
                        }
                    }
                }
            }
            }
        }

        // -- 曲库 -------------------------------------------------------------

        Loader {
            id: tabLoader2
            active: tabs.currentIndex === 2
            sourceComponent: Component {
            ScrollView {
                id: libraryScroll
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                contentWidth: availableWidth

                ColumnLayout {
                    width: libraryScroll.availableWidth
                    spacing: 0

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "曲库文件夹"
                        description: "只扫描勾选的文件夹；子文件夹可以单独取消"
                        Button {
                            text: "添加文件夹"
                            flat: true
                            Material.foreground: Theme.accent
                            enabled: library.available
                            onClicked: folderDialog.open()
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.spacingMd
                        Layout.rightMargin: Theme.spacingMd
                        Layout.bottomMargin: Theme.spacingMd
                        Layout.preferredHeight: 240
                        color: Theme.colorBgElevated
                        radius: Theme.radiusBase
                        border.color: Theme.colorBorder
                        border.width: 1
                        clip: true

                        TreeView {
                            id: folderTree
                            anchors.fill: parent
                            anchors.margins: Theme.spacingSm
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds
                            model: library.folders
                            // See LibraryNav.qml: TreeView wraps a TableView,
                            // which has `reuseItems` but no `cacheBuffer`.
                            reuseItems: true
                            ScrollBar.vertical: ScrollBar {}

                            delegate: TreeViewDelegate {
                                id: folderDelegate
                                indentation: 16
                                leftMargin: 6
                                rightMargin: 8

                                // Material derives the row colour with shade(),
                                // which walks a light-theme palette: on our dark
                                // background it lands on near-black (2,2,2) rather
                                // than on the container colour behind it.  Painting
                                // the row ourselves keeps the tree flat inside its
                                // frame and leaves selection as the only fill.
                                background: Rectangle {
                                    implicitHeight: 34
                                    color: folderDelegate.highlighted
                                        ? Theme.colorRowSelected
                                        : "transparent"
                                }

                                contentItem: RowLayout {
                                    spacing: Theme.spacingXs

                                    Item {
                                        Layout.preferredWidth: 34
                                        Layout.preferredHeight: 34
                                        Layout.alignment: Qt.AlignVCenter

                                        // tristate only selects the three-way
                                        // *visual*; the click is handled below so
                                        // the model, not the control, owns the
                                        // state.  A partially checked row reads as
                                        // "checked" to the user, matching
                                        // DATA_MODEL 2.8.1.2.
                                        CheckBox {
                                            anchors.centerIn: parent
                                            tristate: true
                                            checkState: folderDelegate.model.checkState
                                        }

                                        MouseArea {
                                            anchors.fill: parent
                                            onClicked: library.setFolderChecked(
                                                folderDelegate.model.path,
                                                folderDelegate.model.checkState !== Qt.Checked)
                                        }
                                    }

                                    Label {
                                        Layout.fillWidth: true
                                        Layout.alignment: Qt.AlignVCenter
                                        text: folderDelegate.model.display
                                        color: Theme.colorTextPrimary
                                        font.pixelSize: Theme.fontBody
                                        elide: Text.ElideRight
                                    }
                                }
                            }
                        }

                        Label {
                            anchors.centerIn: parent
                            visible: !library.hasFolders
                            text: "还没有添加曲库文件夹"
                            color: Theme.colorTextTertiary
                            font.pixelSize: Theme.fontBody
                        }
                    }

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "立即扫描曲库变更"
                        description: "检查已勾选文件夹里的新增、改名和删除"
                        Button {
                            text: library.scanning ? "终止" : "立即扫描"
                            flat: true
                            Material.foreground: library.scanning ? Theme.colorErrorText : Theme.accent
                            enabled: library.hasFolders
                            onClicked: library.scanning ? library.cancelScan() : library.startScan()
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.spacingMd
                        Layout.rightMargin: Theme.spacingMd
                        Layout.bottomMargin: Theme.spacingMd
                        spacing: Theme.spacingMd
                        visible: library.scanning || page.lastScanSummary.length > 0

                        ProgressBar {
                            Layout.fillWidth: true
                            visible: library.scanning
                            from: 0
                            to: 100
                            // A negative percent means the walk has not finished
                            // counting files yet; an indeterminate bar says that
                            // honestly instead of showing a fake number.
                            value: Math.max(0, library.scanPercent)
                            indeterminate: library.scanPercent < 0
                        }

                        Label {
                            Layout.fillWidth: true
                            text: library.scanning
                                ? (library.scanStatus.length > 0 ? library.scanStatus : "正在扫描…")
                                : page.lastScanSummary
                            color: Theme.colorTextTertiary
                            font.pixelSize: Theme.fontSmall
                            elide: Text.ElideMiddle
                        }
                    }

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "启动时扫描曲库变更"
                        description: "在后台检查音乐库有没有新增或移动的文件"
                        Switch {
                            checked: library.scanOnStart
                            enabled: library.available
                            onToggled: library.setScanOnStart(checked)
                        }
                    }

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "可从磁盘中删除"
                        description: "从曲库删除曲目时连同源文件删除"
                        Switch {
                            checked: library.deleteFilesOnRemoval
                            enabled: library.available
                            onToggled: library.setDeleteFilesOnRemoval(checked)
                        }
                    }

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "清空曲库"
                        description: "删除曲库里的曲目与文件记录，保留文件夹选择、播放列表和队列"
                        Button {
                            text: "清空…"
                            flat: true
                            enabled: library.available && library.trackTotal > 0
                            Material.foreground: Theme.colorErrorText
                            onClicked: clearOverlay.open()
                        }
                    }

                    Label {
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.spacingMd
                        Layout.rightMargin: Theme.spacingMd
                        Layout.topMargin: Theme.spacingSm
                        Layout.bottomMargin: Theme.spacingMd
                        text: library.lastError.length > 0 ? library.lastError : ""
                        visible: text.length > 0
                        color: Theme.colorErrorText
                        font.pixelSize: Theme.fontSmall
                        wrapMode: Text.WordWrap
                        Layout.preferredWidth: 0
                    }
                }
            }
            }
        }

        // -- 输出 -------------------------------------------------------------

        Loader {
            id: tabLoader3
            active: tabs.currentIndex === 3
            sourceComponent: Component {
            ScrollView {
                id: outputScroll
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                contentWidth: availableWidth

                ColumnLayout {
                    width: outputScroll.availableWidth
                    spacing: 0

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "淡出淡入"
                        todo: true
                        Switch { enabled: false; checked: false }
                    }

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "无间隙"
                        description: "同采样率、同格式的相邻曲目之间不插入静音"
                        todo: true
                        Switch { enabled: false; checked: false }
                    }

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "音频焦点"
                        description: "其他应用开始播放时暂停"
                        todo: true
                        Switch { enabled: false; checked: true }
                    }

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "输出方式"
                        description: "Windows 与 Android 的选项不同"
                        todo: true
                        ComboBox {
                            Layout.preferredWidth: 132
                            enabled: false
                            model: ["共享", "独占", "位精确"]
                            currentIndex: 0
                        }
                    }
                }
            }
            }
        }

        // -- 备份 -------------------------------------------------------------

        Loader {
            id: tabLoader4
            active: tabs.currentIndex === 4
            sourceComponent: Component {
            ScrollView {
                id: backupScroll
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                contentWidth: availableWidth

                ColumnLayout {
                    width: backupScroll.availableWidth
                    spacing: 0

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "备份"
                        description: "导出与导入曲库、播放列表和设置"
                        todo: true
                        Button {
                            text: "导出…"
                            flat: true
                            enabled: false
                            Material.foreground: Theme.colorTextSecondary
                        }
                    }

                    Label {
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.spacingMd
                        Layout.rightMargin: Theme.spacingMd
                        Layout.topMargin: Theme.spacingSm
                        Layout.bottomMargin: Theme.spacingMd
                        text: "\u26A0 备份按系统时间融合，备份和恢复时，请确保系统时间正确"
                        color: Theme.colorWarning
                        font.pixelSize: Theme.fontSmall
                        wrapMode: Text.WordWrap
                        Layout.preferredWidth: 0
                    }
                }
            }
            }
        }

        // -- 其他 -------------------------------------------------------------

        Loader {
            id: tabLoader5
            active: tabs.currentIndex === 5
            sourceComponent: Component {
            ScrollView {
                id: otherScroll
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                contentWidth: availableWidth

                ColumnLayout {
                    width: otherScroll.availableWidth
                    spacing: 0

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "Language"
                        todo: true
                        ComboBox {
                            Layout.preferredWidth: 132
                            enabled: false
                            model: ["简体中文", "English"]
                            currentIndex: 0
                        }
                    }

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "评分图标"
                        description: "预设或自定义图标"
                        todo: true
                        Button {
                            text: "预设…"
                            flat: true
                            enabled: false
                            Material.foreground: Theme.colorTextSecondary
                        }
                    }

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "播放历史保存时间"
                        description: "默认永久"
                        note: "更改后，超出的播放历史即时截断！"
                        todo: true
                        ComboBox {
                            Layout.preferredWidth: 132
                            enabled: false
                            model: ["永久", "1 年", "6 个月", "3 个月", "1 个月"]
                            currentIndex: 0
                        }
                    }

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "清除所有播放列表的墓碑"
                        note: "歌曲从播放列表删除，或同步时取消勾选，会留下墓碑。墓碑在记录的各设备中都存在 >90 天，将被删除。"
                        todo: true
                        Button {
                            text: "清除…"
                            flat: true
                            enabled: false
                            Material.foreground: Theme.colorErrorText
                        }
                    }
                }
            }
            }
        }

        // -- 关于 -------------------------------------------------------------

        Loader {
            id: tabLoader6
            active: tabs.currentIndex === 6
            sourceComponent: Component {
            ScrollView {
                id: aboutScroll
                clip: true
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                contentWidth: availableWidth

                ColumnLayout {
                    width: aboutScroll.availableWidth
                    spacing: 0

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "MusicPlayer3"
                        description: "0.1.0"
                    }

                    SettingsRow {
                        Layout.fillWidth: true
                        title: "开源许可"
                        description: "GPL-3.0-or-later"
                        todo: true
                    }
                }
            }
            }
        }
    }

    // Hand-written rather than Material Dialog: the dialog's implicitHeight
    // comes from its content while a wrapping Text's width comes from that
    // height, and the two feed each other into a binding loop that never
    // converges.  A panel sized by its column has no such self-reference.
    Rectangle {
        id: clearOverlay
        anchors.fill: parent
        z: 20
        visible: false
        color: Theme.colorScrim

        function open() { visible = true }

        // Swallow clicks that would otherwise reach the rows underneath.
        MouseArea { anchors.fill: parent }

        Rectangle {
            anchors.centerIn: parent
            width: Math.min(420, clearOverlay.width - 48)
            height: clearColumn.implicitHeight + Theme.spacingLg * 2
            radius: Theme.radiusBase
            color: Theme.colorBgElevated
            border.color: Theme.colorBorder
            border.width: 1

            ColumnLayout {
                id: clearColumn
                anchors.fill: parent
                anchors.margins: Theme.spacingLg
                spacing: Theme.spacingMd

                Text {
                    Layout.fillWidth: true
                    text: "清空曲库？"
                    color: Theme.colorTextPrimary
                    font.pixelSize: Theme.fontSubtitle
                    font.weight: Font.DemiBold
                }

                Text {
                    Layout.fillWidth: true
                    // The second sentence is the one that matters: an empty
                    // library with the folders still configured refills itself on
                    // the next scan, and re-fingerprinting takes time.
                    text: "会删除已登记到曲库的 " + library.trackTotal + " 首曲目，不删除源文件。"
                          + "文件夹选择、播放列表、队列、评分和播放历史都会保留。"
                          + "下次扫描会重新登记，指纹要重算，十万首大约需要一分钟。"
                    color: Theme.colorTextSecondary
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
                        onClicked: clearOverlay.visible = false
                    }

                    Button {
                        text: "清空"
                        flat: true
                        implicitHeight: 30
                        Material.foreground: Theme.colorErrorText
                        onClicked: {
                            clearOverlay.visible = false
                            const removed = library.clearLibrary()
                            page.lastScanSummary = removed >= 0
                                ? "已清空曲库，删除了 " + removed + " 首曲目"
                                : ""
                        }
                    }
                }
            }
        }
    }

    FolderDialog {
        id: folderDialog
        title: "选择音乐文件夹"
        onAccepted: library.addFolder(selectedFolder)
    }
}
