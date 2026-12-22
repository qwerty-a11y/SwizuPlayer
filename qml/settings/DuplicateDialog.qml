import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import SwizuPlayer

/*! 音乐特征查重结果：重复组、目录优先级与受控清理入口。 */
Item {
    id: root

    property bool opened: false
    property bool showTrash: false

    readonly property var groups: Duplicate.groups
    readonly property int pendingGroups: {
        var n = 0;
        for (var i = 0; i < groups.length; ++i)
            if (!groups[i].needsChoice)
                ++n;
        return n;
    }

    anchors.fill: parent
    visible: opened
    z: OverlayManager.layerOf(root)
    onOpenedChanged: {
        OverlayManager.sync(root, opened);
        if (!opened)
            showTrash = false;
    }
    Component.onCompleted: OverlayManager.sync(root, opened)
    Component.onDestruction: OverlayManager.sync(root, false)

    function open() {
        opened = true;
        Duplicate.refreshAppTrash();
    }
    function close() {
        opened = false;
    }

    ModalScrim { onDismissed: root.close() }

    FolderDialog {
        id: priorityFolderDialog
        title: "选择具有更高保留优先级的目录"
        onAccepted: Duplicate.addPriorityDirectory(selectedFolder)
    }

    GlassPanel {
        blursBehind: true
        anchors.centerIn: parent
        width: Math.min(1060, root.width - 64)
        height: Math.min(840, root.height - 72)
        radius: Constants.radiusL
        color: Constants.surface
        border.width: 1
        border.color: Constants.line

        InputShield { }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 22
            spacing: 10

            /* 标题与主操作 */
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
                Txt {
                    text: "音乐特征查重"
                    font.pixelSize: Constants.fsH3
                    font.weight: Font.DemiBold
                }
                Txt {
                    Layout.fillWidth: true
                    text: Duplicate.scanning
                          ? (Duplicate.stage === "comparing"
                             ? "正在全库比对 " + Duplicate.compared + " / " + Duplicate.compareTotal
                             : "正在分析 " + Duplicate.analyzed + " / " + Duplicate.analyzeTotal)
                          : (root.showTrash ? "应用回收站" : "重复组 " + Duplicate.groups.length + " · 可自动处理 " + root.pendingGroups)
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkMuted
                    elide: Text.ElideRight
                }

                Rectangle {
                    Layout.preferredWidth: 120
                    Layout.preferredHeight: 32
                    radius: Constants.radiusS + 2
                    color: Constants.controlHigh
                    border.width: 1
                    border.color: Constants.line
                    Txt {
                        anchors.centerIn: parent
                        text: root.showTrash ? "返回重复列表" : "应用回收站 (" + Duplicate.appTrashEntries.length + ")"
                        font.pixelSize: Constants.fsSmall
                    }
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                    MouseArea { anchors.fill: parent; onClicked: root.showTrash = !root.showTrash }
                }

                Rectangle {
                    Layout.preferredWidth: 190
                    Layout.preferredHeight: 32
                    radius: Constants.radiusS + 2
                    color: cleanupHover.hovered && root.pendingGroups > 0 && !Duplicate.busy
                           ? Constants.accentHover : Constants.accent
                    opacity: (root.pendingGroups > 0 && !Duplicate.busy) ? 1.0 : 0.45
                    Txt {
                        anchors.centerIn: parent
                        text: Duplicate.cleanupRunning ? "正在清理…" : "一键移入回收站（其余）"
                        font.pixelSize: Constants.fsSmall
                        font.weight: Font.DemiBold
                        color: Constants.accentInk
                    }
                    HoverHandler { id: cleanupHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        enabled: root.pendingGroups > 0 && !Duplicate.busy
                        onClicked: Duplicate.requestCleanup()
                    }
                }

                Rectangle {
                    Layout.preferredWidth: 70
                    Layout.preferredHeight: 32
                    radius: Constants.radiusS + 2
                    color: closeHover.hovered ? Constants.controlHover : Constants.controlHigh
                    border.width: 1
                    border.color: Constants.line
                    Txt { anchors.centerIn: parent; text: "关闭"; font.pixelSize: Constants.fsSmall }
                    HoverHandler { id: closeHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea { anchors.fill: parent; onClicked: root.close() }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: Constants.line
            }

            Txt {
                Layout.fillWidth: true
                visible: !root.showTrash
                text: "开启特征查重时列出同一条目内已合并的不同存储位置，以及经完整解码且整曲严格通过阈值的跨条目重复；关闭时仅按文件字节/内容身份列出相同音乐。保留顺序：无损或更高音质规格 → 高优先级目录 → 其他；"
                    + "同档并列时标为“需确认”，不会自动清理。移除只通过系统回收站或应用回收站完成；系统回收站被禁用、介质不支持或容量不足时会先逐个卷询问。"
                font.pixelSize: Constants.fsSmall
                color: Constants.inkMuted
                wrapMode: Text.WordWrap
                lineHeight: 1.35
            }

            /* 目录优先级 */
            ColumnLayout {
                Layout.fillWidth: true
                visible: !root.showTrash
                spacing: 6

                RowLayout {
                    spacing: 8
                    Txt {
                        text: "目录优先级（越靠前越优先，仅在音质同档时生效）"
                        font.pixelSize: Constants.fsSmall
                        font.weight: Font.DemiBold
                    }
                    Item { Layout.fillWidth: true }
                    Rectangle {
                        Layout.preferredWidth: 96
                        Layout.preferredHeight: 28
                        radius: Constants.radiusS + 2
                        color: addDirHover.hovered ? Constants.controlHover : Constants.controlHigh
                        border.width: 1
                        border.color: Constants.line
                        Txt { anchors.centerIn: parent; text: "添加目录…"; font.pixelSize: Constants.fsSmall }
                        HoverHandler { id: addDirHover; cursorShape: Qt.PointingHandCursor }
                        MouseArea { anchors.fill: parent; onClicked: priorityFolderDialog.open() }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(132, Math.max(34, priorityColumn.height + 12))
                    radius: Constants.radiusS + 2
                    color: Constants.controlHigh
                    border.width: 1
                    border.color: Constants.line
                    clip: true

                    Flickable {
                        anchors.fill: parent
                        anchors.margins: 6
                        clip: true
                        contentWidth: width
                        contentHeight: priorityColumn.height
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: ScrollBar { }

                        Column {
                            id: priorityColumn
                            width: parent.width
                            spacing: 4

                            Txt {
                                visible: Duplicate.directoryPriority.length === 0
                                text: "尚未设置目录优先级。音质相同且目录并列时不会自动选择。"
                                font.pixelSize: Constants.fsSmall
                                color: Constants.inkFaint
                            }

                            Repeater {
                                model: Duplicate.directoryPriority
                                delegate: Row {
                                    id: priorityRow
                                    property int dirIndex: index
                                    width: priorityColumn.width
                                    height: 26
                                    spacing: 6
                                    Txt {
                                        width: 24
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: (parent.dirIndex + 1) + "."
                                        font.pixelSize: Constants.fsSmall
                                        color: Constants.accent
                                    }
                                    Txt {
                                        width: parent.width - 24 - 26 * 3 - 24
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: modelData
                                        elide: Text.ElideMiddle
                                        font.pixelSize: Constants.fsSmall
                                        color: Constants.ink
                                    }
                                    Rectangle {
                                        width: 26; height: 24; radius: 5
                                        color: Constants.surface
                                        opacity: priorityRow.dirIndex > 0 ? 1 : 0.35
                                        Txt { anchors.centerIn: parent; text: "↑"; font.pixelSize: Constants.fsSmall }
                                        MouseArea {
                                            anchors.fill: parent
                                            enabled: priorityRow.dirIndex > 0
                                            onClicked: Duplicate.movePriorityDirectory(priorityRow.dirIndex, -1)
                                        }
                                    }
                                    Rectangle {
                                        width: 26; height: 24; radius: 5
                                        color: Constants.surface
                                        opacity: priorityRow.dirIndex + 1 < Duplicate.directoryPriority.length ? 1 : 0.35
                                        Txt { anchors.centerIn: parent; text: "↓"; font.pixelSize: Constants.fsSmall }
                                        MouseArea {
                                            anchors.fill: parent
                                            enabled: priorityRow.dirIndex + 1 < Duplicate.directoryPriority.length
                                            onClicked: Duplicate.movePriorityDirectory(priorityRow.dirIndex, 1)
                                        }
                                    }
                                    Rectangle {
                                        width: 26; height: 24; radius: 5
                                        color: Constants.surface
                                        Txt { anchors.centerIn: parent; text: "×"; font.pixelSize: Constants.fsSmall; color: Constants.danger }
                                        MouseArea {
                                            anchors.fill: parent
                                            onClicked: Duplicate.removePriorityDirectory(priorityRow.dirIndex)
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            /* 重复组 / 应用回收站 */
            Flickable {
                id: contentFlick
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: width
                contentHeight: root.showTrash ? trashColumn.height : groupsColumn.height
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: AppScrollBar { }

                Column {
                    id: groupsColumn
                    visible: !root.showTrash
                    width: contentFlick.width
                    spacing: 10

                    /* 条目内部不一致：只提醒试听核实，可拆分为独立曲目，不参与自动选择或清理。 */
                    Column {
                        visible: Duplicate.mismatches.length > 0
                        width: groupsColumn.width
                        spacing: 8

                        Txt {
                            text: "待试听核实（" + Duplicate.mismatches.length + "）"
                            font.pixelSize: Constants.fsSmall
                            font.weight: Font.DemiBold
                            color: Constants.danger
                        }
                        Txt {
                            width: parent.width
                            text: "以下路径仍属于各自的曲目条目，但指纹与该条目的基准路径未达到严格相似阈值。它们不参与自动保留选择，也不会被一键清理。请逐条试听：若确认是不同音乐，可拆分为独立曲目；文件不会被删除。"
                            font.pixelSize: Constants.fsSmall
                            color: Constants.inkMuted
                            wrapMode: Text.WordWrap
                            lineHeight: 1.35
                        }

                        Repeater {
                            model: Duplicate.mismatches
                            delegate: Rectangle {
                                id: mismatchCard
                                property var mismatchData: modelData
                                width: groupsColumn.width
                                height: mismatchBody.height + 24
                                radius: Constants.radiusM
                                color: Constants.dangerSoft
                                border.width: 1
                                border.color: Constants.danger

                                Column {
                                    id: mismatchBody
                                    x: 14
                                    y: 12
                                    width: parent.width - 28
                                    spacing: 5

                                    Txt {
                                        width: parent.width
                                        text: (mismatchData.title.length > 0 ? mismatchData.title : "未命名")
                                              + (mismatchData.artist.length > 0 ? " — " + mismatchData.artist : "")
                                              + "  ·  " + mismatchData.reason
                                        font.pixelSize: Constants.fsSmall
                                        font.weight: Font.DemiBold
                                        color: Constants.ink
                                        wrapMode: Text.WordWrap
                                    }
                                    Txt {
                                        width: parent.width
                                        text: "疑似路径：" + mismatchData.path + "（" + mismatchData.qualityLabel + "）"
                                        font.pixelSize: Constants.fsSmall
                                        color: Constants.ink
                                        wrapMode: Text.WrapAnywhere
                                    }
                                    Txt {
                                        width: parent.width
                                        text: "条目基准：" + mismatchData.referencePath + "（" + mismatchData.referenceQualityLabel + "）"
                                        font.pixelSize: Constants.fsSmall
                                        color: Constants.inkMuted
                                        wrapMode: Text.WrapAnywhere
                                    }
                                    Row {
                                        spacing: 8
                                        Rectangle {
                                            width: 100; height: 28; radius: Constants.radiusS + 2
                                            color: Constants.controlHigh
                                            border.width: 1; border.color: Constants.line
                                            Txt { anchors.centerIn: parent; text: "试听此路径"; font.pixelSize: Constants.fsSmall }
                                            HoverHandler { cursorShape: Qt.PointingHandCursor }
                                            MouseArea { anchors.fill: parent; onClicked: Loudness.auditionPath(mismatchCard.mismatchData.path) }
                                        }
                                        Rectangle {
                                            width: 100; height: 28; radius: Constants.radiusS + 2
                                            color: Constants.controlHigh
                                            border.width: 1; border.color: Constants.line
                                            Txt { anchors.centerIn: parent; text: "试听基准"; font.pixelSize: Constants.fsSmall }
                                            HoverHandler { cursorShape: Qt.PointingHandCursor }
                                            MouseArea { anchors.fill: parent; onClicked: Loudness.auditionPath(mismatchCard.mismatchData.referencePath) }
                                        }
                                        Rectangle {
                                            width: 100; height: 28; radius: Constants.radiusS + 2
                                            color: Constants.accent
                                            Txt { anchors.centerIn: parent; text: "拆分"; font.pixelSize: Constants.fsSmall; font.weight: Font.DemiBold; color: Constants.accentInk }
                                            HoverHandler { cursorShape: Qt.PointingHandCursor }
                                            MouseArea {
                                                anchors.fill: parent
                                                onClicked: {
                                                    Library.splitTrackPath(mismatchCard.mismatchData.trackId,
                                                                           mismatchCard.mismatchData.path);
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }

                    /* 特征分析失败的路径明确列出，不静默吞错；只有用户点击重试才重新分析。 */
                    Column {
                        visible: Duplicate.fingerprintFailureCount > 0
                        width: groupsColumn.width
                        spacing: 6
                        RowLayout {
                            width: parent.width
                            Txt {
                                Layout.fillWidth: true
                                text: "以下音频未能建立特征（" + Duplicate.fingerprintFailureCount + "），已在查重中跳过"
                                font.pixelSize: Constants.fsSmall
                                font.weight: Font.DemiBold
                                color: Constants.danger
                                wrapMode: Text.WordWrap
                            }
                            Rectangle {
                                Layout.preferredWidth: 86
                                Layout.preferredHeight: 28
                                radius: Constants.radiusS + 2
                                color: Constants.controlHigh
                                border.width: 1
                                border.color: Constants.line
                                Txt { anchors.centerIn: parent; text: "重试分析"; font.pixelSize: Constants.fsSmall; color: Constants.ink }
                                HoverHandler { cursorShape: Qt.PointingHandCursor }
                                MouseArea { anchors.fill: parent; onClicked: Duplicate.retryFailedFingerprints() }
                            }
                        }
                        Repeater {
                            model: Duplicate.fingerprintFailures
                            delegate: Rectangle {
                                property var failureData: modelData
                                width: groupsColumn.width
                                height: 46
                                radius: Constants.radiusS + 2
                                color: Constants.controlHigh
                                border.width: 1
                                border.color: Constants.line
                                Column {
                                    anchors.fill: parent
                                    anchors.margins: 7
                                    spacing: 2
                                    Txt { width: parent.width; text: failureData.title; font.pixelSize: Constants.fsSmall; font.weight: Font.DemiBold; elide: Text.ElideRight }
                                    Txt { width: parent.width; text: failureData.path + "  ·  " + failureData.reason; font.pixelSize: Constants.fsSmall; color: Constants.inkMuted; elide: Text.ElideMiddle }
                                }
                            }
                        }
                    }

                    Txt {
                        visible: Duplicate.groups.length === 0
                        width: parent.width
                        text: Duplicate.scanning ? "全盘查重进行中，完成后会自动列出全部重复音乐。"
                                                 : (Duplicate.enabled
                                                    ? "当前没有重复组。请确认已完成全盘查重，或调整目录优先级后重新查看。"
                                                    : "当前没有字节级相同的重复文件。开启特征查重并完成全盘查重后，可识别不同编码的同一音乐。")
                        font.pixelSize: Constants.fsBody
                        color: Constants.inkMuted
                        wrapMode: Text.WordWrap
                    }

                    Repeater {
                        model: Duplicate.groups

                        delegate: Rectangle {
                            id: groupCard
                            property var groupData: modelData
                            width: groupsColumn.width
                            height: groupBody.height + 24
                            radius: Constants.radiusM
                            color: Constants.controlHigh
                            border.width: 1
                            border.color: groupData.needsChoice ? Constants.danger : Constants.line

                            Column {
                                id: groupBody
                                x: 14
                                y: 12
                                width: parent.width - 28
                                spacing: 8

                                RowLayout {
                                    width: parent.width
                                    spacing: 8
                                    Txt {
                                        text: "重复组 · " + groupCard.groupData.memberCount + " 首"
                                        font.pixelSize: Constants.fsSmall
                                        font.weight: Font.DemiBold
                                    }
                                    Txt {
                                        Layout.fillWidth: true
                                        text: groupCard.groupData.needsChoice
                                              ? groupCard.groupData.reason
                                              : "已自动选择保留项"
                                        font.pixelSize: Constants.fsSmall
                                        color: groupCard.groupData.needsChoice ? Constants.danger : Constants.inkMuted
                                        elide: Text.ElideRight
                                    }
                                    Rectangle {
                                        Layout.preferredWidth: 76
                                        Layout.preferredHeight: 26
                                        radius: Constants.radiusS + 2
                                        color: Constants.surface
                                        Txt { anchors.centerIn: parent; text: "忽略此组"; font.pixelSize: Constants.fsSmall; color: Constants.inkMuted }
                                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                                        MouseArea { anchors.fill: parent; onClicked: Duplicate.ignoreGroup(groupCard.groupData.id) }
                                    }
                                }

                                Repeater {
                                    model: groupCard.groupData.members

                                    delegate: Rectangle {
                                        id: memberRow
                                        property var memberData: modelData
                                        width: groupBody.width
                                        height: memberColumn.height + 18
                                        radius: Constants.radiusS + 2
                                        color: memberData.keeper ? Constants.surface : "transparent"
                                        border.width: 1
                                        border.color: memberData.keeper ? Constants.accent : Constants.line

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 10
                                            anchors.rightMargin: 10
                                            anchors.topMargin: 8
                                            anchors.bottomMargin: 8
                                            spacing: 10

                                            Rectangle {
                                                Layout.preferredWidth: 58
                                                Layout.preferredHeight: 26
                                                radius: 13
                                                color: memberRow.memberData.keeper ? Constants.accent : Constants.controlHigh
                                                border.width: memberRow.memberData.keeper ? 0 : 1
                                                border.color: Constants.line
                                                Txt {
                                                    anchors.centerIn: parent
                                                    text: memberRow.memberData.keeper ? "保留" : (groupCard.groupData.needsChoice ? "待确认" : "待处理")
                                                    font.pixelSize: Constants.fsSmall
                                                    font.weight: Font.DemiBold
                                                    color: memberRow.memberData.keeper ? Constants.accentInk : Constants.inkMuted
                                                }
                                            }

                                            Column {
                                                id: memberColumn
                                                Layout.fillWidth: true
                                                spacing: 3
                                                Txt {
                                                    width: parent.width
                                                    text: (memberRow.memberData.title.length > 0 ? memberRow.memberData.title : "（无标题）")
                                                          + (memberRow.memberData.artist.length > 0 ? " — " + memberRow.memberData.artist : "")
                                                          + "  ·  " + memberRow.memberData.durationText
                                                    font.pixelSize: Constants.fsSmall
                                                    font.weight: Font.DemiBold
                                                    color: Constants.ink
                                                    elide: Text.ElideRight
                                                }
                                                Txt {
                                                    width: parent.width
                                                    text: memberRow.memberData.qualityLabel + "  ·  " + memberRow.memberData.dirLabel
                                                          + (memberRow.memberData.available ? "" : "  ·  文件不可用")
                                                    font.pixelSize: Constants.fsSmall
                                                    color: memberRow.memberData.qualityLabel === "音质未知" ? Constants.inkFaint : Constants.accent
                                                    elide: Text.ElideRight
                                                }
                                                Txt {
                                                    width: parent.width
                                                    text: memberRow.memberData.paths.join("\n")
                                                    font.pixelSize: Constants.fsSmall
                                                    color: Constants.inkMuted
                                                    wrapMode: Text.WrapAnywhere
                                                    lineHeight: 1.25
                                                }
                                            }

                                            Rectangle {
                                                visible: !memberRow.memberData.keeper
                                                Layout.preferredWidth: 82
                                                Layout.preferredHeight: 28
                                                radius: Constants.radiusS + 2
                                                color: pickHover.hovered ? Constants.controlHover : Constants.surface
                                                border.width: 1
                                                border.color: Constants.line
                                                Txt { anchors.centerIn: parent; text: "设为保留"; font.pixelSize: Constants.fsSmall }
                                                HoverHandler { id: pickHover; cursorShape: Qt.PointingHandCursor }
                                                MouseArea {
                                                    anchors.fill: parent
                                                    onClicked: Duplicate.setKeeper(groupCard.groupData.id, memberRow.memberData.path)
                                                }
                                            }
                                        }
                                    }
                                }

                                Txt {
                                    visible: groupCard.groupData.needsChoice
                                    text: "此组在手动点选保留项之前不会参与一键清理。"
                                    font.pixelSize: Constants.fsSmall
                                    color: Constants.inkMuted
                                }
                            }
                        }
                    }

                    Txt {
                        visible: Duplicate.lastCleanupSummary.length > 0
                        width: parent.width
                        text: Duplicate.lastCleanupSummary
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkMuted
                        wrapMode: Text.WordWrap
                    }
                    Item { width: 1; height: 8 }
                }

                Column {
                    id: trashColumn
                    visible: root.showTrash
                    width: contentFlick.width
                    spacing: 8

                    RowLayout {
                        width: parent.width
                        Txt {
                            Layout.fillWidth: true
                            text: "位于应用数据目录的回收站。不会自动清空或过期删除；还原遇到同名文件时不会覆盖。"
                            font.pixelSize: Constants.fsSmall
                            color: Constants.inkMuted
                            wrapMode: Text.WordWrap
                        }
                        Rectangle {
                            Layout.preferredWidth: 118
                            Layout.preferredHeight: 30
                            radius: Constants.radiusS + 2
                            color: Constants.controlHigh
                            border.width: 1
                            border.color: Constants.line
                            Txt { anchors.centerIn: parent; text: "在资源管理器中打开"; font.pixelSize: Constants.fsSmall }
                            HoverHandler { cursorShape: Qt.PointingHandCursor }
                            MouseArea { anchors.fill: parent; onClicked: Duplicate.openAppTrashFolder() }
                        }
                    }

                    Txt {
                        visible: Duplicate.appTrashEntries.length === 0
                        text: "应用回收站为空。"
                        font.pixelSize: Constants.fsBody
                        color: Constants.inkMuted
                    }

                    Repeater {
                        model: Duplicate.appTrashEntries
                        delegate: Rectangle {
                            property var entryData: modelData
                            width: trashColumn.width
                            height: 72
                            radius: Constants.radiusS + 2
                            color: Constants.controlHigh
                            border.width: 1
                            border.color: Constants.line

                            RowLayout {
                                anchors.fill: parent
                                anchors.margins: 10
                                spacing: 10
                                Column {
                                    Layout.fillWidth: true
                                    spacing: 3
                                    Txt {
                                        width: parent.width
                                        text: entryData.originalName
                                        font.pixelSize: Constants.fsSmall
                                        font.weight: Font.DemiBold
                                        elide: Text.ElideRight
                                    }
                                    Txt {
                                        width: parent.width
                                        text: entryData.originalPath
                                        font.pixelSize: Constants.fsSmall
                                        color: Constants.inkMuted
                                        elide: Text.ElideMiddle
                                    }
                                    Txt {
                                        text: (entryData.size / 1048576).toFixed(2) + " MB · 移入时间 " + new Date(entryData.movedAtMs).toLocaleString()
                                        font.pixelSize: Constants.fsSmall
                                        color: Constants.inkFaint
                                    }
                                }
                                Rectangle {
                                    Layout.preferredWidth: 68
                                    Layout.preferredHeight: 30
                                    radius: Constants.radiusS + 2
                                    color: Constants.accent
                                    Txt { anchors.centerIn: parent; text: "还原"; font.pixelSize: Constants.fsSmall; font.weight: Font.DemiBold; color: Constants.accentInk }
                                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                                    MouseArea { anchors.fill: parent; onClicked: Duplicate.restoreAppTrashEntry(entryData.entryId) }
                                }
                            }
                        }
                    }
                    Item { width: 1; height: 8 }
                }
            }
        }
    }
}
