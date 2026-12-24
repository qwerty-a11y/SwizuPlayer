import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import SwizuPlayer

/*! 音乐库文件体检：两个选项卡——完全缺失 / 至少一个副本可用。

    缺失页：选择文件或文件夹自动扫描补齐；点选一首后单独更新条目；
            重置全部不可用曲目（二次确认）。
    可用页：逐条列出副本，失效路径标出并可移除。 */
Item {
    id: root

    property bool opened: false
    /*! 0 = 完全缺失（失效清单），1 = 至少一个副本可用 */
    property int tab: 0
    property real selectedInvalidId: -1

    readonly property bool busy: Health.checking || Health.working

    anchors.fill: parent
    visible: opened
    z: OverlayManager.layerOf(root)
    onOpenedChanged: OverlayManager.sync(root, opened)
    Component.onCompleted: OverlayManager.sync(root, opened)
    Component.onDestruction: OverlayManager.sync(root, false)

    function open() {
        opened = true;
        selectedInvalidId = -1;
        if (!Health.hasReport && !Health.checking)
            Health.check();
    }

    function close() {
        opened = false;
    }

    onOpened: tab = Health.hasReport && Health.invalidEntries.length === 0 ? 1 : 0

    ModalScrim { }

    GlassPanel {
        blursBehind: true
        anchors.centerIn: parent
        width: Math.min(920, root.width - 64)
        height: Math.min(780, root.height - 80)
        radius: Constants.radiusL
        color: Constants.surface
        border.width: 1
        border.color: Constants.line

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 22
            spacing: 12

            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                IconGlyph {
                    Layout.preferredWidth: 22
                    Layout.preferredHeight: 22
                    name: "search"
                    size: 22
                    color: Constants.accent
                }
                Column {
                    spacing: 3
                    Layout.fillWidth: true
                    Txt {
                        text: "音乐库文件检查"
                        font.pixelSize: Constants.fsH3
                        font.weight: Font.DemiBold
                        color: Constants.ink
                    }
                    Txt {
                        text: Health.hasReport ? Health.lastSummary : "逐个检查音乐库曲目登记的每一条存放路径"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkFaint
                    }
                }

                Rectangle {
                    Layout.preferredWidth: 74
                    Layout.preferredHeight: 32
                    radius: Constants.radiusS + 2
                    color: closeHover.hovered ? Constants.glassFillHover : Constants.glassFill
                    border.width: 1
                    border.color: Constants.line
                    Txt { anchors.centerIn: parent; text: "关闭"; font.pixelSize: Constants.fsSmall; color: Constants.ink }
                    HoverHandler { id: closeHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea { anchors.fill: parent; onClicked: root.close() }
                }
            }

            /* 选项卡 */
            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Rectangle {
                    Layout.preferredHeight: 36
                    Layout.preferredWidth: invTab.implicitWidth + 30
                    radius: Constants.radiusS + 2
                    color: root.tab === 0 ? Constants.accent : Constants.controlHigh
                    border.width: 1
                    border.color: root.tab === 0 ? Constants.accent : Constants.line
                    Txt {
                        id: invTab
                        anchors.centerIn: parent
                        text: "完全缺失（" + Health.invalidEntries.length + "）"
                        font.pixelSize: Constants.fsSmall
                        font.weight: Font.DemiBold
                        color: root.tab === 0 ? Constants.accentInk : Constants.ink
                    }
                    MouseArea { anchors.fill: parent; onClicked: root.tab = 0 }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                }

                Rectangle {
                    Layout.preferredHeight: 36
                    Layout.preferredWidth: validTab.implicitWidth + 30
                    radius: Constants.radiusS + 2
                    color: root.tab === 1 ? Constants.accent : Constants.controlHigh
                    border.width: 1
                    border.color: root.tab === 1 ? Constants.accent : Constants.line
                    Txt {
                        id: validTab
                        anchors.centerIn: parent
                        text: "至少一个副本可用（" + Health.validEntries.length + "）"
                        font.pixelSize: Constants.fsSmall
                        font.weight: Font.DemiBold
                        color: root.tab === 1 ? Constants.accentInk : Constants.ink
                    }
                    MouseArea { anchors.fill: parent; onClicked: root.tab = 1 }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                }

                Item { Layout.fillWidth: true }

                Txt {
                    visible: root.busy
                    text: Health.working ? "正在扫描并补齐…" : "正在检查…"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.accent
                }
            }

            /* 内容区 */
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                /* ── 完全缺失 ── */
                ColumnLayout {
                    anchors.fill: parent
                    visible: root.tab === 0
                    spacing: 10

                    Txt {
                        Layout.fillWidth: true
                        text: "下面这些曲目在音乐库登记的全部存放路径下都找不到文件。"
                            + "可以用「选择文件」或「选择文件夹」自动扫描，按内容哈希把匹配到的文件补为可用路径；"
                            + "也可以点选一行后单独更新条目。"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkMuted
                        wrapMode: Text.WordWrap
                        lineHeight: 1.35
                    }

                    RowLayout {
                        spacing: 8

                        Rectangle {
                            Layout.preferredHeight: 32
                            Layout.preferredWidth: 142
                            radius: Constants.radiusS + 2
                            color: pickFileHover.hovered && !root.busy ? Constants.glassFillHover : Constants.glassFill
                            border.width: 1
                            border.color: Constants.line
                            enabled: !root.busy
                            opacity: enabled ? 1.0 : 0.45
                            Txt { anchors.centerIn: parent; text: "选择文件补齐…"; font.pixelSize: Constants.fsSmall; color: Constants.ink }
                            HoverHandler { id: pickFileHover; cursorShape: Qt.PointingHandCursor }
                            MouseArea { anchors.fill: parent; onClicked: pickFilesDialog.open() }
                        }
                        Rectangle {
                            Layout.preferredHeight: 32
                            Layout.preferredWidth: 142
                            radius: Constants.radiusS + 2
                            color: pickFolderHover.hovered && !root.busy ? Constants.glassFillHover : Constants.glassFill
                            border.width: 1
                            border.color: Constants.line
                            enabled: !root.busy
                            opacity: enabled ? 1.0 : 0.45
                            Txt { anchors.centerIn: parent; text: "选择文件夹补齐…"; font.pixelSize: Constants.fsSmall; color: Constants.ink }
                            HoverHandler { id: pickFolderHover; cursorShape: Qt.PointingHandCursor }
                            MouseArea { anchors.fill: parent; onClicked: pickFolderDialog.open() }
                        }
                        Rectangle {
                            Layout.preferredHeight: 32
                            Layout.preferredWidth: 92
                            radius: Constants.radiusS + 2
                            color: recheck1Hover.hovered && !root.busy ? Constants.glassFillHover : Constants.glassFill
                            border.width: 1
                            border.color: Constants.line
                            opacity: root.busy ? 0.45 : 1.0
                            Txt { anchors.centerIn: parent; text: "重新检查"; font.pixelSize: Constants.fsSmall; color: Constants.ink }
                            HoverHandler { id: recheck1Hover; cursorShape: Qt.PointingHandCursor }
                            MouseArea { anchors.fill: parent; enabled: !root.busy; onClicked: Health.check() }
                        }
                        Item { Layout.fillWidth: true }
                    }

                    ListView {
                        id: invalidList
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 6
                        model: Health.invalidEntries
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: AppScrollBar {}

                        delegate: Rectangle {
                            readonly property var entry: modelData
                            readonly property bool picked: root.selectedInvalidId === entry.trackId

                            width: invalidList.width
                            height: 72
                            radius: Constants.radiusM
                            color: picked ? Constants.accentSoft : Constants.controlHigh
                            border.width: 1
                            border.color: picked ? Constants.accent : Constants.lineSoft

                            Row {
                                anchors.fill: parent
                                anchors.leftMargin: 12
                                anchors.rightMargin: 12
                                spacing: 10

                                AlbumArt {
                                    width: 42
                                    height: 42
                                    radius: Constants.radiusS + 2
                                    anchors.verticalCenter: parent.verticalCenter
                                    source: entry.coverPath && entry.coverPath.length > 0 ? entry.coverPath : Constants.coverPlaceholder
                                }

                                Column {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: parent.width - 64
                                    spacing: 4

                                    Txt {
                                        width: parent.width
                                        text: entry.title
                                        elide: Text.ElideRight
                                        font.pixelSize: 14
                                        font.weight: Font.DemiBold
                                        color: picked ? Constants.accent : Constants.ink
                                    }
                                    Txt {
                                        width: parent.width
                                        elide: Text.ElideRight
                                        text: {
                                            var parts = [];
                                            if (entry.artist && entry.artist.length > 0)
                                                parts.push(entry.artist);
                                            var n = entry.totalCount || 0;
                                            parts.push(n > 0 ? ("登记的 " + n + " 个路径都找不到") : "没有登记任何路径");
                                            return parts.join(" · ");
                                        }
                                        font.pixelSize: Constants.fsTiny
                                        color: Constants.inkFaint
                                    }
                                    Txt {
                                        width: parent.width
                                        elide: Text.ElideMiddle
                                        text: {
                                            var p = entry.paths;
                                            if (!p || p.length === 0)
                                                return "—";
                                            return p[0].path;
                                        }
                                        font.pixelSize: Constants.fsTiny
                                        color: Constants.inkMuted
                                    }
                                }
                            }

                            MouseArea {
                                anchors.fill: parent
                                onClicked: root.selectedInvalidId = entry.trackId
                            }
                        }
                    }

                    Rectangle {
                        visible: Health.hasReport && !Health.checking && Health.invalidEntries.length === 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: 70
                        radius: Constants.radiusM
                        color: Constants.controlHigh
                        Txt {
                            anchors.centerIn: parent
                            text: Health.checking ? "" : "没有完全缺失的曲目"
                            font.pixelSize: Constants.fsSmall
                            color: Constants.inkFaint
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10

                        Txt {
                            Layout.fillWidth: true
                            text: root.selectedInvalidId > 0
                                  ? "已选中 1 首，可为它单独指定新文件并更新条目"
                                  : "在上面的列表点选一首，可单独更新该条目"
                            font.pixelSize: Constants.fsSmall
                            color: Constants.inkMuted
                            elide: Text.ElideRight
                        }

                        Rectangle {
                            Layout.preferredHeight: 34
                            Layout.preferredWidth: 128
                            radius: Constants.radiusS + 2
                            color: updateOneHover.hovered && root.selectedInvalidId > 0 && !root.busy
                                   ? Constants.accentHover : Constants.accent
                            opacity: (root.selectedInvalidId > 0 && !root.busy) ? 1.0 : 0.4
                            Txt { anchors.centerIn: parent; text: "更新所选条目…"; font.pixelSize: Constants.fsSmall; font.weight: Font.DemiBold; color: Constants.accentInk }
                            HoverHandler { id: updateOneHover; cursorShape: Qt.PointingHandCursor }
                            MouseArea {
                                anchors.fill: parent
                                enabled: root.selectedInvalidId > 0 && !root.busy
                                onClicked: updateOneDialog.open()
                            }
                        }

                        Rectangle {
                            Layout.preferredHeight: 34
                            Layout.preferredWidth: 158
                            radius: Constants.radiusS + 2
                            color: removeAllHover.hovered ? Constants.dangerHover : Constants.danger
                            opacity: (Health.invalidEntries.length > 0 && !root.busy) ? 1.0 : 0.4
                            Txt { anchors.centerIn: parent; text: "移除所有不可用曲目…"; font.pixelSize: Constants.fsSmall; font.weight: Font.DemiBold; color: Constants.accentInk }
                            HoverHandler { id: removeAllHover; cursorShape: Qt.PointingHandCursor }
                            MouseArea {
                                anchors.fill: parent
                                enabled: Health.invalidEntries.length > 0 && !root.busy
                                onClicked: {
                                    removeAllConfirm.message = "将从音乐库移除 " + Health.invalidEntries.length
                                        + " 首一个可用副本都没有的曲目；它们在所有歌单里的引用也会一并删除。音频文件本身不会被删除。";
                                    removeAllConfirm.opened = true;
                                }
                            }
                        }
                    }
                }

                /* ── 至少一个副本可用 ── */
                ColumnLayout {
                    anchors.fill: parent
                    visible: root.tab === 1
                    spacing: 10

                    Txt {
                        Layout.fillWidth: true
                        text: "这些曲目至少还有一个副本可用。每行下方列出登记的全部路径，打不开的路径标为红色，可以单独移除；不会删除磁盘上的文件。"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkMuted
                        wrapMode: Text.WordWrap
                        lineHeight: 1.35
                    }

                    RowLayout {
                        spacing: 8

                        Rectangle {
                            Layout.preferredHeight: 32
                            Layout.preferredWidth: 150
                            radius: Constants.radiusS + 2
                            color: cleanAllHover.hovered && !root.busy ? Constants.glassFillHover : Constants.glassFill
                            border.width: 1
                            border.color: Constants.line
                            opacity: root.busy ? 0.45 : 1.0
                            Txt { anchors.centerIn: parent; text: "移除全部失效路径"; font.pixelSize: Constants.fsSmall; color: Constants.ink }
                            HoverHandler { id: cleanAllHover; cursorShape: Qt.PointingHandCursor }
                            MouseArea { anchors.fill: parent; enabled: !root.busy; onClicked: Health.removeAllInvalidPaths() }
                        }
                        Rectangle {
                            Layout.preferredHeight: 32
                            Layout.preferredWidth: 92
                            radius: Constants.radiusS + 2
                            color: recheck2Hover.hovered && !root.busy ? Constants.glassFillHover : Constants.glassFill
                            border.width: 1
                            border.color: Constants.line
                            opacity: root.busy ? 0.45 : 1.0
                            Txt { anchors.centerIn: parent; text: "重新检查"; font.pixelSize: Constants.fsSmall; color: Constants.ink }
                            HoverHandler { id: recheck2Hover; cursorShape: Qt.PointingHandCursor }
                            MouseArea { anchors.fill: parent; enabled: !root.busy; onClicked: Health.check() }
                        }
                        Item { Layout.fillWidth: true }
                    }

                    ListView {
                        id: validList
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 6
                        model: Health.validEntries
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: AppScrollBar {}

                        delegate: Rectangle {
                            readonly property var entry: modelData

                            width: validList.width
                            height: bodyColumn.height + 24
                            radius: Constants.radiusM
                            color: Constants.controlHigh
                            border.width: 1
                            border.color: Constants.lineSoft

                            Column {
                                id: bodyColumn
                                x: 14
                                y: 12
                                width: parent.width - 28
                                spacing: 6

                                Row {
                                    width: parent.width
                                    spacing: 10

                                    AlbumArt {
                                        width: 38
                                        height: 38
                                        radius: Constants.radiusS + 2
                                        source: entry.coverPath && entry.coverPath.length > 0 ? entry.coverPath : Constants.coverPlaceholder
                                    }

                                    Column {
                                        width: parent.width - 48
                                        anchors.verticalCenter: parent.verticalCenter
                                        spacing: 2

                                        Txt {
                                            width: parent.width
                                            text: entry.title
                                            elide: Text.ElideRight
                                            font.pixelSize: 14
                                            font.weight: Font.DemiBold
                                            color: Constants.ink
                                        }
                                        Txt {
                                            width: parent.width
                                            text: (entry.artist && entry.artist.length > 0 ? entry.artist + " · " : "")
                                                  + entry.validCount + " 个可用副本"
                                                  + (entry.invalidCount > 0 ? "，" + entry.invalidCount + " 条失效路径" : "")
                                            font.pixelSize: Constants.fsTiny
                                            color: Constants.inkFaint
                                            elide: Text.ElideRight
                                        }
                                    }
                                }

                                Repeater {
                                    model: entry.paths

                                    Row {
                                        width: parent.width
                                        spacing: 8

                                        IconGlyph {
                                            width: 14
                                            height: 14
                                            name: modelData.exists ? "check" : "close"
                                            size: 14
                                            color: modelData.exists ? Constants.inkMuted : Constants.danger
                                            anchors.verticalCenter: parent.verticalCenter
                                        }
                                        Txt {
                                            width: parent.width - 22
                                            text: modelData.path
                                            elide: Text.ElideMiddle
                                            font.pixelSize: Constants.fsTiny
                                            color: modelData.exists ? Constants.inkMuted : Constants.danger
                                            wrapMode: Text.NoWrap
                                        }
                                    }
                                }

                                Rectangle {
                                    visible: entry.invalidCount > 0 && !root.busy
                                    width: 128
                                    height: 28
                                    radius: Constants.radiusS
                                    color: fixPathHover.hovered ? Constants.glassFillHover : Constants.glassFill

                                    Txt {
                                        anchors.centerIn: parent
                                        text: "移除该曲目的失效路径"
                                        font.pixelSize: Constants.fsTiny
                                        color: Constants.ink
                                    }
                                    HoverHandler { id: fixPathHover; cursorShape: Qt.PointingHandCursor }
                                    MouseArea {
                                        anchors.fill: parent
                                        onClicked: Health.removeInvalidPathsForTrack(entry.trackId)
                                    }
                                }
                            }
                        }
                    }

                    Txt {
                        visible: Health.hasReport && Health.validEntries.length === 0
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignHCenter
                        text: "没有可用副本"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkFaint
                    }
                }
            }
        }
    }

    /* 多选文件：补齐缺失 */
    FileDialog {
        id: pickFilesDialog
        title: "选择音频文件以补齐缺失条目"
        fileMode: FileDialog.OpenFiles
        onAccepted: Health.scanAndRepair(selectedFiles)
    }

    /* 文件夹：补齐缺失 */
    FolderDialog {
        id: pickFolderDialog
        title: "选择要扫描的文件夹"
        onAccepted: Health.scanAndRepair([selectedFolder])
    }

    /* 单独更新选中的条目 */
    FileDialog {
        id: updateOneDialog
        title: "为选中的曲目选择新的音乐文件"
        fileMode: FileDialog.OpenFile
        onAccepted: {
            if (Health.updateEntry(root.selectedInvalidId, selectedFile))
                root.selectedInvalidId = -1;
        }
    }

    ConfirmDialog {
        id: removeAllConfirm
        title: "移除所有不可用曲目"
        confirmText: "确认移除"
        onConfirmed: Health.removeAllInvalidTracks()
    }
}
