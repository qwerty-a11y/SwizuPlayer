import QtQuick
import SwizuPlayer

/*! 曲目属性：只读的一张清单 + 全部存放路径。

    显示的项按「拿得到才显示」处理：MIDI 没有位深、部分格式没有码率，
    与其留一行空白或写「未知」，不如干脆不出现。
    路径列表每条后面跟一个浏览按钮，直接在文件管理器里定位。 */
Item {
    id: root

    property bool opened: false
    property var info: ({})

    signal closed()

    anchors.fill: parent
    visible: opened
    z: 440

    function open(trackId) {
        openInfo(Library.trackProperties(trackId));
    }

    /*! 直接打开外部已经组装好的属性清单（例如独立歌单曲目或已关联的音乐库曲目） */
    function openInfo(value) {
        info = value || ({});
        opened = true;
    }

    function close() {
        opened = false;
        closed();
    }

    function sizeText(bytes) {
        if (!bytes || bytes <= 0)
            return "";
        if (bytes >= 1024 * 1024 * 1024)
            return (bytes / (1024 * 1024 * 1024)).toFixed(2) + " GB";
        if (bytes >= 1024 * 1024)
            return (bytes / (1024 * 1024)).toFixed(1) + " MB";
        return Math.round(bytes / 1024) + " KB";
    }

    /*! 插件报上来的附加属性，原样交给 Repeater 铺开。
        哪一项该出现由格式自己决定——宿主不增删、不重排。 */
    readonly property var rows: root.info.rows || []

    /*! 宿主负责的四项里，大小这一项要转成可读文字 */
    readonly property string sizeLabel: root.sizeText(root.info.fileSize)

    Rectangle {
        anchors.fill: parent
        color: Constants.scrim

        MouseArea {
            anchors.fill: parent
            onClicked: root.close()
        }
    }

    GlassPanel {
        blursBehind: true
        anchors.centerIn: parent
        width: Math.min(520, root.width - 48)
        height: Math.min(root.height - 80, body.implicitHeight + 40)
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

            Row {
                width: parent.width
                spacing: 14

                AlbumArt {
                    width: 92
                    height: 92
                    radius: Constants.radiusM
                    source: root.info.coverPath || Constants.coverPlaceholder
                }

                Column {
                    width: parent.width - 106
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 4

                    Txt {
                        width: parent.width
                        text: root.info.title || ""
                        font.pixelSize: Constants.fsH3
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                }
            }

            /* 属性清单。

               宿主只保证「大小」这一项，其余全部来自插件——
               哪一项该出现、叫什么名字，由格式自己决定。
               插件不报的项这里就不会有，不会出现空行或「未知」。 */
            Column {
                width: parent.width
                spacing: 6

                Repeater {
                    model: {
                        const list = [];
                        if (root.sizeLabel.length > 0)
                            list.push({ label: "大小", value: root.sizeLabel });
                        return list.concat(root.rows);
                    }

                    delegate: Row {
                        width: parent.width
                        spacing: 12

                        Txt {
                            text: modelData.label
                            width: 76
                            font.pixelSize: Constants.fsSmall
                            color: Constants.inkFaint
                        }
                        Txt {
                            width: parent.width - 88
                            text: modelData.value
                            font.pixelSize: Constants.fsSmall
                            color: Constants.ink
                            elide: Text.ElideRight
                        }
                    }
                }
            }

            Rectangle {
                width: parent.width
                height: 1
                color: Constants.lineSoft
            }

            /* 存放路径：一个文件可能在多处，逐条列出并各给一个浏览入口 */
            Column {
                width: parent.width
                spacing: 6

                Txt {
                    text: "文件位置"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkFaint
                }

                Repeater {
                    model: root.info.paths || []
                    delegate: Row {
                        width: parent.width
                        spacing: 8

                        Txt {
                            width: parent.width - 60
                            anchors.verticalCenter: parent.verticalCenter
                            text: modelData.path
                            font.pixelSize: Constants.fsTiny
                            /* 文件已经不在了就压暗：光看文字很难分辨 */
                            color: modelData.exists ? Constants.ink : Constants.inkFaint
                            elide: Text.ElideMiddle
                        }

                        Rectangle {
                            width: 52
                            height: 24
                            anchors.verticalCenter: parent.verticalCenter
                            radius: Constants.radiusS
                            color: browseHover.hovered ? Constants.controlHover : Constants.controlHigh

                            Txt {
                                anchors.centerIn: parent
                                text: "浏览"
                                font.pixelSize: Constants.fsTiny
                                color: Constants.ink
                            }

                            HoverHandler { id: browseHover; cursorShape: Qt.PointingHandCursor }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: Library.revealPath(modelData.path)
                            }
                        }
                    }
                }
            }

            Row {
                width: parent.width
                layoutDirection: Qt.RightToLeft

                Rectangle {
                    width: 76
                    height: 34
                    radius: Constants.radiusS
                    color: closeHover.hovered ? Constants.controlHover : "transparent"
                    border.width: 1
                    border.color: Constants.line

                    Txt {
                        anchors.centerIn: parent
                        text: "关闭"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkMuted
                    }

                    HoverHandler { id: closeHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: root.close()
                    }
                }
            }
        }
    }
}
