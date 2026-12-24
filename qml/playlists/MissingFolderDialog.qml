import QtQuick
import QtQuick.Dialogs
import SwizuPlayer

/*! 独立歌单的源目录不存在：可改绑新目录，或删除这张歌单。 */
Item {
    id: root

    property bool opened: false
    property int playlistId: -1
    property string playlistName: ""
    property string folder: ""

    /*! 用户在弹窗里删除了这张歌单：外层把已打开的详情页一并退出 */
    signal playlistRemoved()

    anchors.fill: parent
    visible: opened
    z: OverlayManager.layerOf(root)
    onOpenedChanged: OverlayManager.sync(root, opened)
    Component.onCompleted: OverlayManager.sync(root, opened)
    Component.onDestruction: OverlayManager.sync(root, false)

    function open(id, name, folderPath) {
        playlistId = id;
        playlistName = name;
        folder = folderPath;
        opened = true;
    }

    function close() {
        opened = false;
    }

    ModalScrim { }

    GlassPanel {
        blursBehind: true
        anchors.centerIn: parent
        width: Math.min(520, root.width - 48)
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

            Txt {
                text: "独立歌单的目录不存在"
                font.pixelSize: Constants.fsH3
                font.weight: Font.DemiBold
                color: Constants.ink
            }

            Txt {
                width: parent.width
                text: "歌单《" + root.playlistName + "》绑定的目录已不存在："
                font.pixelSize: Constants.fsBody
                color: Constants.inkMuted
                wrapMode: Text.WordWrap
            }

            Rectangle {
                width: parent.width
                height: 44
                radius: Constants.radiusS
                color: Constants.controlHigh
                border.width: 1
                border.color: Constants.lineSoft

                Txt {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    verticalAlignment: Text.AlignVCenter
                    text: root.folder
                    elide: Text.ElideMiddle
                    font.pixelSize: Constants.fsSmall
                    color: Constants.ink
                }
            }

            Txt {
                width: parent.width
                text: "可以给它选择一个新的文件夹重新扫描；也可以删除这张独立歌单。删除只会把歌单从播放器列表移除，不删除音频文件，也不删除目录里的独立数据库。"
                font.pixelSize: Constants.fsSmall
                color: Constants.inkFaint
                wrapMode: Text.WordWrap
                lineHeight: 1.4
            }

            Row {
                spacing: 10
                layoutDirection: Qt.RightToLeft

                Rectangle {
                    width: 132
                    height: 36
                    radius: Constants.radiusS + 2
                    color: moveHover.hovered ? Constants.accentHover : Constants.accent

                    Txt {
                        anchors.centerIn: parent
                        text: "选择新目录…"
                        font.pixelSize: Constants.fsSmall
                        font.weight: Font.DemiBold
                        color: Constants.accentInk
                    }
                    HoverHandler { id: moveHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            if (Qt.platform.os === "linux") {
                                const u = NativeDialogs.openDirectory("选择独立歌单的新目录");
                                if (u && String(u).length > 0 && Playlists.relocate(root.playlistId, u))
                                    root.close();
                                return;
                            }
                            folderDialog.open();
                        }
                    }
                }

                Rectangle {
                    width: 92
                    height: 36
                    radius: Constants.radiusS + 2
                    color: delHover.hovered ? Constants.dangerHover : Constants.danger

                    Txt {
                        anchors.centerIn: parent
                        text: "删除歌单"
                        font.pixelSize: Constants.fsSmall
                        font.weight: Font.DemiBold
                        color: Constants.accentInk
                    }
                    HoverHandler { id: delHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            const id = root.playlistId;
                            root.close();
                            Playlists.remove(id);
                            root.playlistRemoved();
                        }
                    }
                }

                Rectangle {
                    width: 88
                    height: 36
                    radius: Constants.radiusS + 2
                    color: laterHover.hovered ? Constants.glassFillHover : Constants.glassFill
                    border.width: 1
                    border.color: Constants.line

                    Txt {
                        anchors.centerIn: parent
                        text: "暂不处理"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkMuted
                    }
                    HoverHandler { id: laterHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: root.close()
                    }
                }
            }
        }
    }

    FolderDialog {
        id: folderDialog
        title: "选择独立歌单的新目录"
        onAccepted: {
            if (Playlists.relocate(root.playlistId, selectedFolder))
                root.close();
        }
    }
}
