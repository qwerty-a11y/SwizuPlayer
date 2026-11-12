import QtQuick
import QtQuick.Layouts
import SwizuPlayer

/*! 歌单页：数据库中的歌单网格 */
Item {
    id: root

    readonly property real pad: Constants.pagePadding
    readonly property real contentWidth: width - pad * 2
    readonly property real cellWidth: Math.max(180, (contentWidth - 2 * Constants.gap) / 3)

    signal openPlaylist(int id)

    Flickable {
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: body.height + root.pad * 2 + Constants.playerHeight
        boundsBehavior: Flickable.StopAtBounds

        Column {
            id: body
            x: root.pad
            y: root.pad
            width: root.contentWidth
            spacing: 24

            Item {
                width: body.width
                height: 62

                Column {
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - 150
                    spacing: 6

                    Txt {
                        text: "我的歌单"
                        font.pixelSize: Constants.fsH1
                        font.weight: Font.DemiBold
                        font.letterSpacing: 0.5
                    }
                    Txt {
                        text: App.playlists.count + " 个歌单"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkMuted
                    }
                }

                Rectangle {
                    width: 130
                    height: 38
                    radius: Constants.radiusM
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    color: newHover.hovered ? Constants.accentHover : Constants.accent

                    Row {
                        anchors.centerIn: parent
                        spacing: 6

                        IconGlyph {
                            name: "add"
                            size: 16
                            color: "#FFFFFF"
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        Txt {
                            text: "新建歌单"
                            font.pixelSize: 13
                            font.weight: Font.DemiBold
                            color: "#FFFFFF"
                        }
                    }

                    HoverHandler { id: newHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: App.createPlaylist("新建歌单")
                    }
                }
            }

            Item {
                width: body.width
                height: gridView.contentHeight

                GridView {
                    id: gridView
                    anchors.fill: parent
                    cellWidth: root.cellWidth + Constants.gap
                    cellHeight: root.cellWidth * 0.86 + 66
                    interactive: false
                    clip: false
                    model: App.playlists

                    delegate: Rectangle {
                        width: root.cellWidth
                        height: root.cellWidth * 0.86 + 54
                        radius: Constants.radiusL
                        color: gridHover.hovered ? Constants.surfaceHigh : Constants.surface

                        Behavior on color {
                            enabled: !Constants.suppressColorAnimation
                            ColorAnimation { duration: 130 }
                        }
                        border.width: 1
                        border.color: gridHover.hovered ? Constants.line : Constants.lineSoft

                        MouseArea {
                            anchors.fill: parent
                            onClicked: root.openPlaylist(model.playlistId)
                        }

                        Column {
                            id: inner
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: 14
                            spacing: 11

                            Item {
                                width: inner.width
                                height: inner.width * 0.74

                                AlbumArt {
                                    anchors.fill: parent
                                    radius: Constants.radiusM
                                    source: model.coverPath || "covers/cover_placeholder.png"
                                }

                                Rectangle {
                                    anchors.left: parent.left
                                    anchors.top: parent.top
                                    anchors.margins: 10
                                    width: countTxt.width + 16
                                    height: 22
                                    radius: 11
                                    color: Constants.badgeBg

                                    Txt {
                                        id: countTxt
                                        anchors.centerIn: parent
                                        text: model.trackCount + " 首"
                                        font.pixelSize: Constants.fsTiny
                                        color: "#FFFFFF"
                                    }
                                }
                            }

                            Column {
                                width: inner.width
                                spacing: 3

                                Txt {
                                    text: model.name
                                    width: parent.width
                                    font.pixelSize: 14
                                    font.weight: Font.DemiBold
                                }
                                Txt {
                                    text: model.trackCount + " 首曲目"
                                    width: parent.width
                                    font.pixelSize: Constants.fsSmall
                                    color: Constants.inkFaint
                                }
                            }
                        }

                        HoverHandler { id: gridHover; cursorShape: Qt.PointingHandCursor }
                    }
                }
            }

            Item { width: 1; height: 8 }
        }
    }
}
