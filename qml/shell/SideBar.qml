import QtQuick
import SwizuPlayer

/*! 左侧固定栏：品牌 / 主导航 / 歌单列表 / 底部设置入口（无账号体系） */
Rectangle {
    id: root

    property int currentPage: 0
    property int openPlaylistId: -1

    signal navigate(int page)
    signal openPlaylist(int id)
    /*! 新建歌单：名字和封面由全局的编辑对话框问 */
    signal createRequested()
    /*! 从文件夹导入进音乐库并新建库内歌单 */
    signal importFolderRequested()
    /*! 导入独立歌单：目录内直接文件 + 独立数据库，不进音乐库 */
    signal importIndependentRequested()
    /*! 加号菜单请求：items 交给外层全局菜单按场景坐标展开 */
    signal menuRequested(var items, real sceneX, real sceneY)

    color: Constants.sidebar

    /* 品牌 56 + 间隙 18 + 导航 96 + 间隙 22 + 标题 26 + 间隙 8
       + 底部 间隙 12 + 分隔线 1 + 间隙 6 + 设置入口 46 */
    readonly property real chromeHeight: 291

    Rectangle {
        width: 1
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        color: Constants.lineSoft
    }

    Column {
        id: shell
        anchors.fill: parent
        anchors.topMargin: 22
        anchors.bottomMargin: 16 + Constants.playerHeight
        anchors.leftMargin: 16
        anchors.rightMargin: 16
        spacing: 0

        /* ── 品牌 ───────────────────────────── */
        Item {
            id: brand
            width: shell.width
            height: 56

            Rectangle {
                id: brandMark
                width: 36
                height: 36
                radius: 12
                anchors.verticalCenter: parent.verticalCenter
                color: Constants.accent

                IconGlyph {
                    anchors.centerIn: parent
                    name: "note"
                    size: 20
                    color: Constants.bgBase
                }
            }

            Column {
                anchors.verticalCenter: parent.verticalCenter
                anchors.left: brandMark.right
                anchors.leftMargin: 12
                spacing: 1

                Txt {
                    text: "Swizu"
                    font.pixelSize: 17
                    font.weight: Font.DemiBold
                    font.letterSpacing: 0.4
                }
            }
        }

        Item { width: 1; height: 18 }

        /* ── 主导航 ─────────────────────────── */
        Column {
            id: navColumn
            width: shell.width
            spacing: 4

            Repeater {
                model: [
                    { icon: "playlist", label: "我的歌单" },
                    { icon: "library", label: "音乐库" }
                ]

                delegate: Rectangle {
                    id: navItem
                    width: navColumn.width
                    height: 46
                    radius: Constants.radiusM

                    readonly property bool active: root.currentPage === index
                    readonly property bool hovered: navHover.hovered

                    color: active
                           ? Constants.surfaceHigh
                           : (hovered ? Constants.surface
                                      : Constants.transparentOf(Constants.surface))

                    Behavior on color {
                        enabled: !Constants.suppressColorAnimation
                        ColorAnimation { duration: 120 }
                    }


                    Rectangle {
                        width: 3
                        height: 18
                        radius: 1.5
                        color: Constants.accent
                        anchors.left: parent.left
                        anchors.leftMargin: 1
                        anchors.verticalCenter: parent.verticalCenter
                        opacity: navItem.active ? 1 : 0
                        Behavior on opacity { NumberAnimation { duration: 130 } }
                    }

                    Row {
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.left: parent.left
                        anchors.leftMargin: 16
                        spacing: 13

                        IconGlyph {
                            name: modelData.icon
                            size: 20
                            color: navItem.active ? Constants.accent
                                                  : (navItem.hovered ? Constants.ink : Constants.inkMuted)
                        }

                        Txt {
                            text: modelData.label
                            font.pixelSize: Constants.fsH3
                            font.weight: navItem.active ? Font.DemiBold : Font.Normal
                            color: navItem.active ? Constants.ink
                                                  : (navItem.hovered ? Constants.ink : Constants.inkMuted)
                        }
                    }

                    HoverHandler { id: navHover; cursorShape: Qt.PointingHandCursor }

                    MouseArea {
                        anchors.fill: parent
                        onClicked: root.navigate(index)
                    }
                }
            }
        }

        Item { width: 1; height: 22 }

        /* ── 歌单标题行 ─────────────────────── */
        Item {
            width: shell.width
            height: 26

            Txt {
                anchors.verticalCenter: parent.verticalCenter
                text: "我的歌单"
                font.pixelSize: Constants.fsSmall
                font.letterSpacing: 1.0
                color: Constants.inkFaint
                font.weight: Font.DemiBold
            }

            Rectangle {
                id: addBtn
                width: 24
                height: 24
                radius: 8
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                color: addHover.hovered ? Constants.surfaceHover : Constants.transparentOf(Constants.surfaceHover)

                IconGlyph {
                    anchors.centerIn: parent
                    name: "add"
                    size: 16
                    color: addHover.hovered ? Constants.ink : Constants.inkMuted
                }

                HoverHandler { id: addHover; cursorShape: Qt.PointingHandCursor }

                MouseArea {
                    anchors.fill: parent
                    onClicked: function(mouse) {
                        var p = mapToItem(null, mouse.x, mouse.y);
                        root.menuRequested([
                            { label: "新建歌单", action: function() { root.createRequested(); } },
                            { label: "从文件夹导入歌单", action: function() { root.importFolderRequested(); } },
                            { label: "导入独立歌单", action: function() { root.importIndependentRequested(); } }
                        ], p.x, p.y);
                    }
                }
            }
        }

        Item { width: 1; height: 8 }

        /* ── 歌单列表 ───────────────────────── */
        ListView {
            id: playlistView
            width: shell.width
            height: Math.max(0, shell.height - root.chromeHeight)
            clip: true
            spacing: 2
            boundsBehavior: Flickable.StopAtBounds
            model: Playlists.all

            delegate: Rectangle {
                id: plRow
                width: playlistView.width
                height: 44
                radius: Constants.radiusM

                readonly property bool active: root.openPlaylistId === model.playlistId
                readonly property bool hovered: plHover.hovered

                color: active
                       ? Constants.surfaceHigh
                       : (hovered ? Constants.surface
                                  : Constants.transparentOf(Constants.surface))

                Behavior on color {
                    enabled: !Constants.suppressColorAnimation
                    ColorAnimation { duration: 120 }
                }

                Row {
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.left: parent.left
                    anchors.leftMargin: 8
                    spacing: 10

                    AlbumArt {
                        width: 30
                        height: 30
                        radius: 8
                        source: model.coverPath || Constants.coverPlaceholder
                        anchors.verticalCenter: parent.verticalCenter
                    }

                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 1

                        Row {
                            spacing: 5

                            Txt {
                                text: model.name
                                font.pixelSize: 13
                                color: plRow.active ? Constants.accent : Constants.ink
                                width: 118
                                anchors.verticalCenter: parent.verticalCenter
                            }
                            /* 独立歌单：名字后只带一个文件夹图标，和常规歌单区分 */
                            IconGlyph {
                                visible: model.independent
                                name: "folder"
                                size: 16
                                color: Constants.accent
                                anchors.verticalCenter: parent.verticalCenter
                            }
                        }
                        Txt {
                            text: model.trackCount + " 首"
                            font.pixelSize: Constants.fsTiny
                            color: Constants.inkFaint
                        }
                    }
                }

                HoverHandler { id: plHover; cursorShape: Qt.PointingHandCursor }

                MouseArea {
                    anchors.fill: parent
                    onClicked: root.openPlaylist(model.playlistId)
                }
            }
        }

        /* ── 底部：设置入口 ─────────────────── */
        Item { width: 1; height: 12 }

        Rectangle {
            width: shell.width
            height: 1
            color: Constants.lineSoft
        }

        Item { width: 1; height: 6 }

        Rectangle {
            id: settingsEntry
            width: shell.width
            height: 46
            radius: Constants.radiusM

            readonly property bool active: root.currentPage === 2
            readonly property bool hovered: settingsHover.hovered

            color: active
                   ? Constants.surfaceHigh
                   : (hovered ? Constants.surface
                              : Constants.transparentOf(Constants.surface))

            Behavior on color {
                enabled: !Constants.suppressColorAnimation
                ColorAnimation { duration: 120 }
            }


            Rectangle {
                width: 3
                height: 18
                radius: 1.5
                color: Constants.accent
                anchors.left: parent.left
                anchors.leftMargin: 1
                anchors.verticalCenter: parent.verticalCenter
                opacity: settingsEntry.active ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: 130 } }
            }

            Row {
                anchors.verticalCenter: parent.verticalCenter
                anchors.left: parent.left
                anchors.leftMargin: 16
                spacing: 13

                IconGlyph {
                    name: "settings"
                    size: 20
                    color: settingsEntry.active ? Constants.accent
                                                : (settingsEntry.hovered ? Constants.ink : Constants.inkMuted)
                }

                Txt {
                    text: "设置"
                    font.pixelSize: Constants.fsH3
                    font.weight: settingsEntry.active ? Font.DemiBold : Font.Normal
                    color: settingsEntry.active ? Constants.ink
                                                : (settingsEntry.hovered ? Constants.ink : Constants.inkMuted)
                }
            }

            HoverHandler { id: settingsHover; cursorShape: Qt.PointingHandCursor }

            MouseArea {
                anchors.fill: parent
                onClicked: root.navigate(2)
            }
        }
    }
}
