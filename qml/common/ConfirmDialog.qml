import QtQuick
import SwizuPlayer

/*! 通用确认框：模态遮罩，点击外部等同取消 */
Item {
    id: root

    property bool opened: false
    property string title: ""
    property string message: ""
    property string confirmText: "确定"
    property string cancelText: "取消"
    property bool danger: true

    signal confirmed()
    signal cancelled()

    anchors.fill: parent
    visible: opened
    z: OverlayManager.layerOf(root)
    onOpenedChanged: OverlayManager.sync(root, opened)
    Component.onCompleted: {
        OverlayManager.sync(root, opened);
        console.log("[perf] ConfirmDialog completed", Date.now());
    }
    Component.onDestruction: OverlayManager.sync(root, false)

    function close() {
        opened = false;
    }

    ModalScrim {
        onDismissed: {
            root.close();
            root.cancelled();
        }
    }

    GlassPanel {
        blursBehind: true
        anchors.centerIn: parent
        width: Math.min(420, root.width - 48)
        height: body.height + 40
        radius: Constants.radiusL
        color: Constants.surface
        border.width: 1
        border.color: Constants.line

        InputShield { }

        Column {
            id: body
            x: 20
            y: 20
            width: parent.width - 40
            spacing: 12

            Txt {
                text: root.title
                font.pixelSize: Constants.fsH3
                font.weight: Font.DemiBold
                width: parent.width
            }

            Txt {
                text: root.message
                font.pixelSize: Constants.fsBody
                color: Constants.inkMuted
                width: parent.width
                wrapMode: Text.WordWrap
                lineHeight: 1.4
            }

            Item { width: 1; height: 4 }

            Row {
                width: parent.width
                spacing: 10

                Item { width: parent.width - 92 * 2 - 10; height: 1 }

                Rectangle {
                    width: 92
                    height: 34
                    radius: Constants.radiusS + 2
                    color: cancelHover.hovered ? Constants.controlHover : Constants.controlHigh
                    border.width: 1
                    border.color: Constants.line

                    Txt {
                        anchors.centerIn: parent
                        text: root.cancelText
                        font.pixelSize: Constants.fsSmall
                        color: Constants.ink
                    }

                    HoverHandler { id: cancelHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            root.close();
                            root.cancelled();
                        }
                    }
                }

                Rectangle {
                    width: 92
                    height: 34
                    radius: Constants.radiusS + 2
                    color: root.danger
                           ? (confirmHover.hovered ? Constants.dangerHover : Constants.danger)
                           : (confirmHover.hovered ? Constants.accentHover : Constants.accent)

                    Txt {
                        anchors.centerIn: parent
                        text: root.confirmText
                        font.pixelSize: Constants.fsSmall
                        font.weight: Font.DemiBold
                        color: Constants.accentInk
                    }

                    HoverHandler { id: confirmHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            root.close();
                            root.confirmed();
                        }
                    }
                }
            }
        }
    }
}
