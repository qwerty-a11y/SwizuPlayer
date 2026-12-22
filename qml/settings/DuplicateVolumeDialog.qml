import QtQuick
import QtQuick.Layouts
import SwizuPlayer

/*! 无法保证系统回收站可用时，按介质逐个询问。未作选择直接关闭等同跳过本次清理。 */
Item {
    id: root

    property bool opened: false
    readonly property var info: Duplicate.pendingVolume

    anchors.fill: parent
    visible: opened
    z: OverlayManager.layerOf(root)
    onOpenedChanged: OverlayManager.sync(root, opened)
    Component.onCompleted: OverlayManager.sync(root, opened)
    Component.onDestruction: OverlayManager.sync(root, false)

    ModalScrim {
        onDismissed: Duplicate.cancelCleanupDecision()
    }

    GlassPanel {
        blursBehind: true
        anchors.centerIn: parent
        width: Math.min(560, root.width - 48)
        height: bodyColumn.height + 44
        radius: Constants.radiusL
        color: Constants.surface
        border.width: 1
        border.color: Constants.line
        InputShield { }

        ColumnLayout {
            id: bodyColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 22
            spacing: 12

            Txt {
                text: "该存储介质不能保证进入回收站"
                font.pixelSize: Constants.fsH3
                font.weight: Font.DemiBold
                color: Constants.ink
            }
            Txt {
                Layout.fillWidth: true
                text: "卷 " + root.info.label + "（第 " + root.info.index + " / " + root.info.total + " 个）"
                    + "有 " + root.info.count + " 个待处理文件，共 " + (root.info.bytes / 1048576).toFixed(2) + " MB。"
                font.pixelSize: Constants.fsBody
                color: Constants.ink
                wrapMode: Text.WordWrap
            }
            Txt {
                Layout.fillWidth: true
                text: "原因：" + root.info.reason + "。Windows 回收站被禁用时，即使执行普通删除也会直接变成彻底删除，所以这里绝不会替你选择永久删除。"
                font.pixelSize: Constants.fsSmall
                color: Constants.inkMuted
                wrapMode: Text.WordWrap
                lineHeight: 1.4
            }
            Txt {
                Layout.fillWidth: true
                text: "请选择这一卷的处理方式。选择只作用于当前卷；彻底删除不可恢复，只有你明确点击对应按钮才会执行。"
                font.pixelSize: Constants.fsSmall
                color: Constants.inkMuted
                wrapMode: Text.WordWrap
                lineHeight: 1.4
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 38
                radius: Constants.radiusS + 2
                color: safeHover.hovered ? Constants.accentHover : Constants.accent
                Txt {
                    anchors.centerIn: parent
                    text: "存入应用数据目录的回收站（推荐）"
                    font.pixelSize: Constants.fsSmall
                    font.weight: Font.DemiBold
                    color: Constants.accentInk
                }
                HoverHandler { id: safeHover; cursorShape: Qt.PointingHandCursor }
                MouseArea { anchors.fill: parent; onClicked: Duplicate.chooseCleanupMode(0) }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 36
                    radius: Constants.radiusS + 2
                    color: skipHover.hovered ? Constants.controlHover : Constants.controlHigh
                    border.width: 1
                    border.color: Constants.line
                    Txt { anchors.centerIn: parent; text: "跳过此介质"; font.pixelSize: Constants.fsSmall; color: Constants.ink }
                    HoverHandler { id: skipHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea { anchors.fill: parent; onClicked: Duplicate.chooseCleanupMode(2) }
                }

                Rectangle {
                    Layout.preferredWidth: 200
                    Layout.preferredHeight: 36
                    radius: Constants.radiusS + 2
                    color: permHover.hovered ? Constants.dangerHover : Constants.danger
                    Txt { anchors.centerIn: parent; text: "彻底删除此卷的待处理文件"; font.pixelSize: Constants.fsSmall; font.weight: Font.DemiBold; color: Constants.accentInk }
                    HoverHandler { id: permHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea { anchors.fill: parent; onClicked: Duplicate.chooseCleanupMode(1) }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Item { Layout.fillWidth: true }
                Rectangle {
                    Layout.preferredWidth: 106
                    Layout.preferredHeight: 30
                    radius: Constants.radiusS + 2
                    color: cancelHover.hovered ? Constants.controlHover : Constants.controlHigh
                    border.width: 1
                    border.color: Constants.line
                    Txt { anchors.centerIn: parent; text: "取消本次清理"; font.pixelSize: Constants.fsSmall; color: Constants.inkMuted }
                    HoverHandler { id: cancelHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea { anchors.fill: parent; onClicked: Duplicate.cancelCleanupDecision() }
                }
            }
        }
    }
}
