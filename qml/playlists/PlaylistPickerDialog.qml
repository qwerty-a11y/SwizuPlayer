import QtQuick
import QtQuick.Controls
import SwizuPlayer

/*! 挑选歌单：决定把曲目加进哪一张。

    居中弹出，一行一张，给封面、名称和曲目数。原来是个纯文字菜单，
    歌单多了只能逐条读名字；加上封面之后扫一眼就能认出来。 */
Item {
    id: root

    property bool opened: false
    /*! 待加入的曲目 id */
    property var trackIds: []

    /*! 请求新建歌单。带上待加入的曲目，建完就能直接放进去。
        这个弹窗只管挑歌单，新建交给外层的编辑器。 */
    signal createRequested(var trackIds)

    anchors.fill: parent
    visible: opened
    z: OverlayManager.layerOf(root)
    onOpenedChanged: OverlayManager.sync(root, opened)
    Component.onCompleted: OverlayManager.sync(root, opened)
    Component.onDestruction: OverlayManager.sync(root, false)

    function open(ids) {
        trackIds = ids;
        opened = true;
    }

    function close() {
        opened = false;
    }

    ModalScrim {
        onDismissed: root.close()
    }

    GlassPanel {
        blursBehind: true
        anchors.centerIn: parent
        width: Math.min(420, root.width - 48)
        height: Math.min(root.height - 120, body.height + 40)
        radius: Constants.radiusL
        color: Constants.surface
        border.width: 1
        border.color: Constants.line

        /* 吃掉点击，别穿透到遮罩上把自己关掉 */
        InputShield { }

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
                model: Playlists.all
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: AppScrollBar {}

                delegate: Rectangle {
                    /* 独立歌单的曲目不进入音乐库，不能接收库内曲目引用 */
                    visible: !model.independent
                    width: list.width
                    height: visible ? 52 : 0
                    radius: Constants.radiusS
                    color: rowHover.hovered ? Constants.controlHover : "transparent"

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
                            source: model.coverPath || Constants.coverPlaceholder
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
                            Playlists.addTracks(model.playlistId, root.trackIds);
                            root.close();
                        }
                    }
                }
            }

            /* 新建歌单：建完直接把待加入的曲目放进去。
               没有这一项时，第一次用的人必须先退出去建歌单再回来。 */
            Rectangle {
                width: parent.width
                height: 44
                radius: Constants.radiusS
                color: newHover.hovered ? Constants.controlHover : "transparent"

                Row {
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    anchors.rightMargin: 8
                    spacing: 10

                    Rectangle {
                        width: 40
                        height: 40
                        radius: Constants.radiusS
                        anchors.verticalCenter: parent.verticalCenter
                        color: newHover.hovered ? Constants.accentSoft : Constants.controlHigh

                        IconGlyph {
                            anchors.centerIn: parent
                            name: "add"
                            size: 16
                            color: newHover.hovered ? Constants.accent : Constants.inkMuted
                        }
                    }

                    Txt {
                        anchors.verticalCenter: parent.verticalCenter
                        text: "新建歌单"
                        font.pixelSize: Constants.fsSmall
                        color: newHover.hovered ? Constants.accent : Constants.ink
                    }
                }

                HoverHandler { id: newHover; cursorShape: Qt.PointingHandCursor }
                MouseArea {
                    anchors.fill: parent
                    onClicked: root.createRequested(root.trackIds)
                }
            }
        }
    }
}
