import QtQuick
import SwizuPlayer

/*! 单行输入对话框 */
Item {
    id: root

    property bool opened: false
    property string title: ""
    property string value: ""
    property string confirmText: "确定"

    signal accepted(string text)
    signal cancelled()

    anchors.fill: parent
    visible: opened
    z: 400

    function open() {
        opened = true;
        input.text = value;
        input.forceActiveFocus();
    }

    Rectangle {
        anchors.fill: parent
        color: "#B3000000"

        MouseArea {
            anchors.fill: parent
            onClicked: {
                root.opened = false;
                root.cancelled();
            }
        }
    }

    Rectangle {
        anchors.centerIn: parent
        width: Math.min(400, root.width - 48)
        height: body.height + 40
        radius: Constants.radiusL
        color: Constants.surface
        border.width: 1
        border.color: Constants.line

        MouseArea { anchors.fill: parent }

        Column {
            id: body
            x: 20
            y: 20
            width: parent.width - 40
            spacing: 14

            Txt {
                text: root.title
                font.pixelSize: Constants.fsH3
                font.weight: Font.DemiBold
                width: parent.width
            }

            Rectangle {
                width: parent.width
                height: 34
                radius: Constants.radiusS + 2
                color: Constants.surfaceHigh
                border.width: 1
                border.color: input.activeFocus ? Constants.accent : Constants.line

                TextInput {
                    id: input
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    verticalAlignment: TextInput.AlignVCenter
                    color: Constants.ink
                    font.family: Constants.fontFamily
                    font.pixelSize: 13
                    selectByMouse: true
                    clip: true
                    onAccepted: {
                        root.accepted(text);
                        root.opened = false;
                    }
                }
            }

            Row {
                width: parent.width
                spacing: 10

                Item { width: parent.width - 88 * 2 - 10; height: 1 }

                Rectangle {
                    width: 88
                    height: 34
                    radius: Constants.radiusS + 2
                    color: cancelHover.hovered ? Constants.surfaceHover : Constants.surfaceHigh
                    border.width: 1
                    border.color: Constants.line

                    Txt {
                        anchors.centerIn: parent
                        text: "取消"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.ink
                    }

                    HoverHandler { id: cancelHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            root.opened = false;
                            root.cancelled();
                        }
                    }
                }

                Rectangle {
                    width: 88
                    height: 34
                    radius: Constants.radiusS + 2
                    color: okHover.hovered ? Constants.accentHover : Constants.accent

                    Txt {
                        anchors.centerIn: parent
                        text: root.confirmText
                        font.pixelSize: Constants.fsSmall
                        font.weight: Font.DemiBold
                        color: "#FFFFFF"
                    }

                    HoverHandler { id: okHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            root.accepted(input.text);
                            root.opened = false;
                        }
                    }
                }
            }
        }
    }
}
