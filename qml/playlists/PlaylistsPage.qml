import QtQuick
import QtQuick.Dialogs
import QtQuick.Layouts
import SwizuPlayer

/*! 歌单页：数据库中的歌单网格 */
Item {
    id: root

    readonly property real pad: Constants.pagePadding
    readonly property real contentWidth: width - pad * 2
    readonly property real cellWidth: Math.max(180, (contentWidth - 2 * Constants.gap) / 3)

    signal openPlaylist(int id)
    /*! 新建歌单。名字和封面由全局的编辑对话框问，页面不自己造 */
    signal createRequested()
    /*! 从文件夹导入：先选目录，再走同一个编辑框确认歌单名与封面 */
    signal importFolderRequestedWith(url folder)
    /*! 新建独立歌单：先选目录，再走同一个编辑框确认名字与封面 */
    signal independentCreateRequestedWith(url folder)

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
                    width: Math.max(120, parent.width - 460)
                    spacing: 6

                    Txt {
                        text: "我的歌单"
                        font.pixelSize: Constants.fsH1
                        font.weight: Font.DemiBold
                        font.letterSpacing: 0.5
                    }
                    Txt {
                        text: Playlists.all.count + " 个歌单"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkMuted
                    }
                }

                Row {
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 10

                    /* 独立歌单：只读所选目录的直接文件，不进入音乐库，使用目录内独立数据库 */
                    Rectangle {
                        width: 148
                        height: 38
                        radius: Constants.radiusM
                        color: indepHover.hovered ? Constants.surfaceHigh : Constants.transparentOf(Constants.surfaceHigh)
                        border.width: 1
                        border.color: Constants.line

                        Row {
                            anchors.centerIn: parent
                            spacing: 6

                            IconGlyph {
                                name: "playlist"
                                size: 16
                                anchors.verticalCenter: parent.verticalCenter
                                color: Constants.ink
                            }
                            Txt {
                                text: "导入独立歌单"
                                font.pixelSize: 13
                                font.weight: Font.DemiBold
                                color: Constants.ink
                            }
                        }

                        HoverHandler { id: indepHover; cursorShape: Qt.PointingHandCursor }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: independentFolderDialog.open()
                        }
                    }

                    /* 从文件夹导入：选一个目录，里面的曲目进库并成为一张新歌单 */
                    Rectangle {
                        width: 148
                        height: 38
                        radius: Constants.radiusM
                        color: importHover.hovered ? Constants.surfaceHigh : Constants.transparentOf(Constants.surfaceHigh)
                        border.width: 1
                        border.color: Constants.line

                        Row {
                            anchors.centerIn: parent
                            spacing: 6

                            IconGlyph {
                                name: "folder"
                                size: 16
                                anchors.verticalCenter: parent.verticalCenter
                                color: Constants.ink
                            }
                            Txt {
                                text: "从文件夹导入"
                                font.pixelSize: 13
                                font.weight: Font.DemiBold
                                color: Constants.ink
                            }
                        }

                        HoverHandler { id: importHover; cursorShape: Qt.PointingHandCursor }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: folderDialog.open()
                        }
                    }

                    Rectangle {
                        width: 130
                        height: 38
                        radius: Constants.radiusM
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
                            onClicked: root.createRequested()
                        }
                    }
                }
            }

            FolderDialog {
                id: folderDialog
                title: "选择要导入的文件夹"
                onAccepted: root.importFolderRequestedWith(selectedFolder)
            }

            FolderDialog {
                id: independentFolderDialog
                title: "选择独立歌单所在的文件夹"
                onAccepted: root.independentCreateRequestedWith(selectedFolder)
            }

            Item {
                width: body.width
                height: gridView.contentHeight

                GridView {
                    id: gridView
                    anchors.fill: parent
                    cellWidth: root.cellWidth + Constants.gap
                    cellHeight: root.cellWidth + 66
                    interactive: false
                    clip: false
                    model: Playlists.all

                    delegate: Rectangle {
                        width: root.cellWidth
                        height: root.cellWidth + 54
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

                            /* 封面按正方形显示：专辑与歌单的封面本身就是方的，
                               压成宽扁会把图裁掉大半 */
                            Item {
                                width: inner.width
                                height: inner.width

                                AlbumArt {
                                    anchors.fill: parent
                                    radius: Constants.radiusM
                                    source: model.coverPath || Constants.coverPlaceholder
                                }
                            }

                            Column {
                                width: inner.width
                                spacing: 3

                                Row {
                                    width: parent.width
                                    spacing: 5

                                    Txt {
                                        text: model.name
                                        width: parent.width - (folderMark.visible ? folderMark.width + parent.spacing : 0)
                                        font.pixelSize: 14
                                        font.weight: Font.DemiBold
                                        anchors.verticalCenter: parent.verticalCenter
                                    }

                                    /* 独立歌单：名字后只带一个文件夹图标 */
                                    IconGlyph {
                                        id: folderMark
                                        visible: model.independent
                                        name: "folder"
                                        size: 16
                                        color: Constants.accent
                                        anchors.verticalCenter: parent.verticalCenter
                                    }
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
