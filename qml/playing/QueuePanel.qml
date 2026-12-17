import QtQuick
import QtQuick.Controls
import SwizuPlayer

/*! 当前播放队列浮层。点击面板外部关闭。 */
Item {
    id: root

    property bool opened: false

    /*! 已经收起。外层据此把整个面板销毁 */
    signal closed()

    /*! 把整个队列收藏到歌单。面板自己不管歌单，交给外层唤起选择框 */
    signal collectRequested()
    /*! 打开音量均衡页。均衡是全局的，这里只是入口 */
    signal loudnessRequested()

    readonly property int rowHeight: 52

    anchors.fill: parent
    /* 跟随面板透明度收起，关闭动画才有机会播完 */
    visible: panel.opacity > 0.01
    z: 200

    /* 外部遮罩：点击关闭，同时接管 hover 与滚轮，避免波及下层 */
    MouseArea {
        anchors.fill: parent
        enabled: root.opened
        hoverEnabled: true
        onClicked: {
            root.opened = false;
            root.closed();
        }
        onWheel: function(event) { event.accepted = true }
    }

    GlassPanel {
        id: panel

        width: 460
        height: root.opened ? Math.min(680, header.height + list.contentHeight + 24) : 0
        opacity: root.opened ? 1 : 0
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.rightMargin: 20
        /* 让开常驻播放条，保持与改造前一致的位置 */
        anchors.bottomMargin: 10 + Constants.playerHeight
        radius: Constants.radiusL
        color: Constants.surface
        border.width: 1
        border.color: Constants.line
        clip: true

        Behavior on opacity { NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }
        Behavior on height { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }

        /* 面板本体也接管 hover，但不消费点击，让 ListView 正常响应 */
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.NoButton
        }

        Item {
            id: header
            width: parent.width
            height: 46

            Txt {
                anchors.left: parent.left
                anchors.leftMargin: 16
                anchors.verticalCenter: parent.verticalCenter
                text: "队列 · " + Playback.queueCount
                font.pixelSize: Constants.fsSmall
                font.weight: Font.DemiBold
                color: Constants.inkMuted
            }

            /* 队列级操作。队列空的时候不必出现 */
            Row {
                anchors.right: parent.right
                anchors.rightMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                spacing: 4
                visible: Playback.queueCount > 0

                /* 整个队列收藏到歌单 */
                Rectangle {
                    id: collectBtn
                    /* 仅音乐库来源的队列能收藏成库内歌单；独立歌单曲目不进库 */
                    visible: Playback.queueCollectible

                    width: collectRow.width + 16
                    height: 24
                    radius: Constants.radiusS
                    color: collectHover.hovered ? Constants.surfaceHover : "transparent"

                    Row {
                        id: collectRow
                        anchors.centerIn: parent
                        spacing: 4

                        IconGlyph {
                            name: "heart"
                            size: 12
                            anchors.verticalCenter: parent.verticalCenter
                            color: collectHover.hovered ? Constants.accent : Constants.inkMuted
                        }
                        Txt {
                            text: "收藏"
                            font.pixelSize: Constants.fsTiny
                            color: collectHover.hovered ? Constants.accent : Constants.inkMuted
                        }
                    }

                    HoverHandler { id: collectHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: root.collectRequested()
                    }
                }

                /* 音量均衡。它是全局设置，这里只是入口 */
                Rectangle {
                    id: loudnessBtn

                    width: loudnessRow.width + 16
                    height: 24
                    radius: Constants.radiusS
                    color: loudnessHover.hovered ? Constants.surfaceHover : "transparent"

                    Row {
                        id: loudnessRow
                        anchors.centerIn: parent
                        spacing: 4

                        IconGlyph {
                            name: "equalizer"
                            size: 12
                            anchors.verticalCenter: parent.verticalCenter
                            color: loudnessHover.hovered ? Constants.accent : Constants.inkMuted
                        }
                        Txt {
                            text: "均衡"
                            font.pixelSize: Constants.fsTiny
                            color: loudnessHover.hovered ? Constants.accent : Constants.inkMuted
                        }
                    }

                    HoverHandler { id: loudnessHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: root.loudnessRequested()
                    }
                }

                /* 一键清空 */
                Rectangle {
                    id: clearBtn

                    width: clearLabel.implicitWidth + 16
                    height: 24
                    radius: Constants.radiusS
                    color: clearHover.hovered ? Constants.surfaceHover : "transparent"

                    Txt {
                        id: clearLabel
                        anchors.centerIn: parent
                        text: "清空"
                        font.pixelSize: Constants.fsTiny
                        color: clearHover.hovered ? Constants.danger : Constants.inkMuted
                    }

                    HoverHandler { id: clearHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: Playback.clearQueue()
                    }
                }
            }

            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: Constants.lineSoft
            }
        }

        ListView {
            id: list
            anchors.top: header.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 8
            anchors.rightMargin: 14
            clip: true
            spacing: 2
            model: Playback.queue
            ScrollBar.vertical: AppScrollBar {}

            delegate: Rectangle {
                id: rowItem

                width: list.width
                height: root.rowHeight
                radius: Constants.radiusS + 2

                /* 以路径为准：队列重排、无缝切歌后索引可能滞后，路径始终可靠 */
                readonly property bool current: (model.path !== undefined)
                                                && model.path === Player.sourceFile

                color: current
                       ? Constants.accentSoft
                       : (rowHover.hovered ? Constants.surfaceHigh
                                           : Constants.transparentOf(Constants.surfaceHigh))

                Behavior on color {
                    enabled: !Constants.suppressColorAnimation
                    ColorAnimation { duration: 110 }
                }

                Row {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 38
                    spacing: 10

                    AlbumArt {
                        width: 34
                        height: 34
                        radius: Constants.radiusS
                        anchors.verticalCenter: parent.verticalCenter
                        source: model.coverPath || Constants.coverPlaceholder
                    }

                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - 54
                        spacing: 2

                        Txt {
                            text: model.title
                            width: parent.width
                            font.pixelSize: 13
                            color: rowItem.current ? Constants.accent : Constants.ink
                        }
                        Txt {
                            text: model.artist.length > 0 ? model.artist : model.container
                            width: parent.width
                            font.pixelSize: Constants.fsTiny
                            color: Constants.inkMuted
                        }
                    }
                }

                HoverHandler { id: rowHover; cursorShape: Qt.PointingHandCursor }
                MouseArea {
                    anchors.fill: parent
                    onClicked: Playback.playQueueAt(index)
                }

                Item {
                    id: removeBtn
                    width: 26
                    height: 26
                    anchors.right: parent.right
                    anchors.rightMargin: 6
                    anchors.verticalCenter: parent.verticalCenter

                    readonly property bool shown: rowHover.hovered || rowItem.current

                    opacity: shown ? 1 : 0
                    visible: opacity > 0.01

                    Behavior on opacity { NumberAnimation { duration: 110 } }

                    Rectangle {
                        anchors.fill: parent
                        radius: Constants.radiusS
                        color: removeHover.hovered ? Constants.surfaceHover : "transparent"
                    }

                    IconGlyph {
                        anchors.centerIn: parent
                        name: "close"
                        size: 13
                        color: removeHover.hovered ? Constants.danger : Constants.inkMuted
                    }

                    HoverHandler { id: removeHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: Playback.removeFromQueue(index)
                    }
                }
            }
        }

        /* 滚动条 */
        Item {
            id: scrollBar

            readonly property bool needed: list.contentHeight > list.height + 1
            readonly property real thumbHeight: Math.max(24, height * list.height
                                                             / Math.max(1, list.contentHeight))
            readonly property real maxScroll: Math.max(0, list.contentHeight - list.height)

            width: 6
            anchors.right: parent.right
            anchors.rightMargin: 4
            anchors.top: header.bottom
            anchors.bottom: parent.bottom
            anchors.topMargin: 8
            anchors.bottomMargin: 8

            opacity: needed && root.opened ? 1 : 0
            visible: opacity > 0.01

            Rectangle {
                anchors.fill: parent
                radius: width / 2
                color: Constants.lineSoft
            }

            Rectangle {
                width: parent.width
                radius: width / 2
                height: scrollBar.thumbHeight
                color: qsHover.hovered || qsArea.pressed ? Constants.inkMuted : Constants.inkFaint

                y: scrollBar.maxScroll > 0
                   ? (list.contentY / scrollBar.maxScroll) * (scrollBar.height - height)
                   : 0
            }

            HoverHandler { id: qsHover; cursorShape: Qt.PointingHandCursor }

            MouseArea {
                id: qsArea
                anchors.fill: parent
                property real pressY: 0
                property real startY: 0

                onPressed: function(mouse) {
                    if (scrollBar.maxScroll <= 0)
                        return;
                    var usable = scrollBar.height - scrollBar.thumbHeight;
                    if (usable <= 0)
                        return;
                    var ratio = Math.max(0, Math.min(1, (mouse.y - scrollBar.thumbHeight / 2) / usable));
                    list.contentY = ratio * scrollBar.maxScroll;
                    pressY = mouse.y;
                    startY = list.contentY;
                }

                onPositionChanged: function(mouse) {
                    if (!pressed || scrollBar.maxScroll <= 0)
                        return;
                    var usable = scrollBar.height - scrollBar.thumbHeight;
                    if (usable <= 0)
                        return;
                    list.contentY = Math.max(0, Math.min(scrollBar.maxScroll,
                                            startY + (mouse.y - pressY) / usable * scrollBar.maxScroll));
                }
            }
        }
    }
}
