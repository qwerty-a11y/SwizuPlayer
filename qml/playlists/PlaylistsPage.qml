import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import SwizuPlayer

/*! 歌单页：数据库中的歌单网格 */
Item {
    id: root

    readonly property real pad: Constants.pagePadding
    readonly property real contentWidth: width - pad * 2

    /*! 卡片最窄宽度。列数随可用宽度变化，不再固定三列；常规最小窗口下
        仍能排三列，三张歌单不会被迫让某一张单独落到第二行。 */
    readonly property real minCardWidth: 220
    readonly property int columns: Math.max(1, Math.floor(contentWidth / (minCardWidth + Constants.gap)))
    /*! GridView 的列步长（卡片 + 右侧间隙）。取整并保证 n 列总和不超过内容宽度。
        之前把「卡片宽 + 间隙」当步长，n 列会多算一个末尾间隙而放不下，
        于是按三列算宽度、实际永远只排两列。 */
    readonly property real gridStride: Math.floor(contentWidth / columns)
    readonly property real cardWidth: gridStride - Constants.gap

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
        ScrollBar.vertical: AppScrollBar {
            /* 轨道到播放条上沿前 6px 为止，不再伸到半透明播放条后面。 */
            trackBottomMargin: Constants.playerHeight + 6
        }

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
                        color: indepHover.hovered ? Constants.controlHover : Constants.controlHigh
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
                            onClicked: {
                                if (Qt.platform.os === "linux") {
                                    const u = NativeDialogs.openDirectory("选择独立歌单所在的文件夹");
                                    if (u && String(u).length > 0)
                                        root.independentCreateRequestedWith(u);
                                    return;
                                }
                                independentFolderDialog.open();
                            }
                        }
                    }

                    /* 从文件夹导入：选一个目录，里面的曲目进库并成为一张新歌单 */
                    Rectangle {
                        width: 148
                        height: 38
                        radius: Constants.radiusM
                        color: importHover.hovered ? Constants.controlHover : Constants.controlHigh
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
                            onClicked: {
                                if (Qt.platform.os === "linux") {
                                    const u = NativeDialogs.openDirectory("选择要导入的文件夹");
                                    if (u && String(u).length > 0)
                                        root.importFolderRequestedWith(u);
                                    return;
                                }
                                folderDialog.open();
                            }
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
                            color: Constants.accentInk
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        Txt {
                            text: "新建歌单"
                            font.pixelSize: 13
                            font.weight: Font.DemiBold
                            color: Constants.accentInk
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
                    cellWidth: root.gridStride
                    cellHeight: root.cardWidth + 66
                    interactive: false
                    clip: false
                    model: Playlists.all

                    delegate: GlassPanel {
                        width: root.cardWidth
                        height: root.cardWidth + 54
                        radius: Constants.radiusL
                        color: gridHover.hovered ? Constants.surfaceHover : Constants.surface

                        Behavior on color {
                            enabled: !Constants.suppressColorAnimation
                            ColorAnimation { duration: 130 }
                        }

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
