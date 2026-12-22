import QtQuick
import QtQuick.Dialogs
import SwizuPlayer

/*! 打开音乐文件时确认文件不在：给出暂停、跳过、选择新路径三条路。

    选择新文件后由曲目所属来源核对哈希并更新库内条目；只有修复成功才关闭弹窗，
    失败（选了非音频、读不了）时留在原地可以重选。 */
Item {
    id: root

    property bool opened: false
    property string trackTitle: ""
    property bool canRepair: true

    anchors.fill: parent
    visible: opened
    z: OverlayManager.layerOf(root)
    onOpenedChanged: OverlayManager.sync(root, opened)
    Component.onCompleted: OverlayManager.sync(root, opened)
    Component.onDestruction: OverlayManager.sync(root, false)

    function open(title, canRepair) {
        trackTitle = title;
        root.canRepair = canRepair;
        opened = true;
    }

    function close() {
        opened = false;
    }

    ModalScrim { }

    GlassPanel {
        blursBehind: true
        anchors.centerIn: parent
        width: Math.min(480, root.width - 48)
        height: body.height + 44
        radius: Constants.radiusL
        color: Constants.surface
        border.width: 1
        border.color: Constants.line

        Column {
            id: body
            x: 22
            y: 22
            width: parent.width - 44
            spacing: 14

            Row {
                spacing: 10
                IconGlyph {
                    size: 20
                    anchors.verticalCenter: parent.verticalCenter
                    name: "info"
                    color: Constants.danger
                }
                Txt {
                    id: titleText
                    anchors.verticalCenter: parent.verticalCenter
                    text: "找不到音乐文件"
                    font.pixelSize: Constants.fsH3
                    font.weight: Font.DemiBold
                    color: Constants.ink
                }
            }

            Txt {
                width: parent.width
                text: "无法打开《" + root.trackTitle + "》，音乐库记录的全部文件位置都找不到这个文件。"
                font.pixelSize: Constants.fsBody
                color: Constants.inkMuted
                wrapMode: Text.WordWrap
                lineHeight: 1.45
            }

            Txt {
                width: parent.width
                visible: !root.canRepair
                text: "这个来源不支持改换单曲文件：可以暂停，或跳过本首。"
                font.pixelSize: Constants.fsSmall
                color: Constants.inkFaint
                wrapMode: Text.WordWrap
            }

            Row {
                spacing: 10
                layoutDirection: Qt.RightToLeft

                Rectangle {
                    id: repairBtn
                    width: 124
                    height: 36
                    radius: Constants.radiusS + 2
                    visible: root.canRepair
                    color: restoreHover.hovered ? Constants.accentHover : Constants.accent

                    Txt {
                        anchors.centerIn: parent
                        text: "选择新路径…"
                        font.pixelSize: Constants.fsSmall
                        font.weight: Font.DemiBold
                        color: Constants.accentInk
                    }
                    HoverHandler { id: restoreHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            if (Qt.platform.os === "linux") {
                                const u = NativeDialogs.openFile("选择新的音乐文件", "所有文件 (*)");
                                if (u && String(u).length > 0 && Playback.chooseNewPathForMissing(u))
                                    root.close();
                                return;
                            }
                            fileDialog.open();
                        }
                    }
                }

                Rectangle {
                    width: 88
                    height: 36
                    radius: Constants.radiusS + 2
                    color: skipHover.hovered ? Constants.controlHover : Constants.controlHigh
                    border.width: 1
                    border.color: Constants.line

                    Txt {
                        anchors.centerIn: parent
                        text: "跳过本首"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.ink
                    }
                    HoverHandler { id: skipHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            root.close();
                            Playback.skipMissing();
                        }
                    }
                }

                Rectangle {
                    width: 88
                    height: 36
                    radius: Constants.radiusS + 2
                    color: pauseHover.hovered ? Constants.controlHover : Constants.controlHigh
                    border.width: 1
                    border.color: Constants.line

                    Txt {
                        anchors.centerIn: parent
                        text: "暂停播放"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.ink
                    }
                    HoverHandler { id: pauseHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            root.close();
                            Playback.pauseOnMissing();
                        }
                    }
                }
            }
        }
    }

    FileDialog {
        id: fileDialog
        title: "选择新的音乐文件"
        fileMode: FileDialog.OpenFile

        onAccepted: {
            if (Playback.chooseNewPathForMissing(selectedFile))
                root.close();
        }
    }
}
