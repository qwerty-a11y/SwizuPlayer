import QtQuick
import SwizuPlayer

/*! 挑选歌单：决定把曲目加进哪一张。

    居中弹出，一行一张，给封面、名称和曲目数。原来是个纯文字菜单，
    歌单多了只能逐条读名字；加上封面之后扫一眼就能认出来。 */
Item {
    id: root

    property bool opened: false
    /*! 待加入的曲目 id */
    property var trackIds: []

    anchors.fill: parent
    visible: opened
    z: 420

    function open(ids) {
        trackIds = ids;
        opened = true;
    }

    function close() {
        opened = false;
    }

    Rectangle {
        anchors.fill: parent
        color: "#B3000000"

        MouseArea {
            anchors.fill: parent
            onClicked: root.close()
        }
    }

    Rectangle {
        anchors.centerIn: parent
        width: Math.min(420, root.width - 48)
        height: Math.min(root.height - 120, body.height + 40)
        radius: Constants.radiusL
        color: Constants.surface
        border.width: 1
        border.color: Constants.line

        /* 吃掉点击，别穿透到遮罩上把自己关掉 */
        MouseArea { anchors.fill: parent }

        Column {
            id: body
            x: 20
            y: 20
            width: parent.width - 40
            spacing: 10

            Txt {
                text: "加入歌单"
                font.pixelSize: Constants.fsH3
                font.weight: Font.DemiBold
            }

            Txt {
                text: root.trackIds.length > 1 ? root.trackIds.length + " 首曲目" : ""
                visible: text.length > 0
                font.pixelSize: Constants.fsSmall
                color: Constants.inkFaint
            }

            ListView {
                id: list
                width: parent.width
                height: Math.min(contentHeight, 360)
                clip: true
                spacing: 2
                model: App.playlists
                boundsBehavior: Flickable.StopAtBounds
                visible: App.playlists.count > 0

                delegate: Rectangle {
                    width: list.width
                    height: 52
                    radius: Constants.radiusS
                    color: rowHover.hovered ? Constants.surfaceHover : "transparent"

                    Row {
                        anchors.fill: parent
                        anchors.leftMargin: 8
                        anchors.rightMargin: 8
                        spacing: 10

                        AlbumArt {
                            width: 40
                            height: 40
                            radius: Constants.radiusS
                            anchors.verticalCenter: parent.verticalCenter
                            source: model.coverPath || "covers/cover_placeholder.png"
                        }

                        Column {
                            anchors.verticalCenter: parent.verticalCenter
                            width: parent.width - 58
                            spacing: 2

                            Txt {
                                text: model.name
                                width: parent.width
                                font.pixelSize: Constants.fsSmall
                                color: Constants.ink
                            }
                            Txt {
                                text: model.trackCount + " 首"
                                font.pixelSize: Constants.fsTiny
                                color: Constants.inkFaint
                            }
                        }
                    }

                    HoverHandler { id: rowHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            App.addTracksToPlaylist(model.playlistId, root.trackIds);
                            root.close();
                        }
                    }
                }
            }

            Txt {
                text: "还没有歌单"
                visible: App.playlists.count === 0
                font.pixelSize: Constants.fsSmall
                color: Constants.inkFaint
            }
        }
    }
}
