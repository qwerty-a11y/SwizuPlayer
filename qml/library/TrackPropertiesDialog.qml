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
        info = Library.trackProperties(trackId);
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

    function durationText(ms) {
        if (!ms || ms <= 0)
            return "";
        const total = Math.round(ms / 1000);
        const m = Math.floor(total / 60);
        const s = total % 60;
        return m + ":" + (s < 10 ? "0" + s : s);
    }

    /* 只把拿得到的项拼进来，顺序固定 */
    readonly property var rows: {
        const out = [];
        const d = root.info;
        if (!d || d.trackId === undefined)
            return out;

        if (d.artist)  out.push({ k: "作者", v: d.artist });
        if (d.album)   out.push({ k: "专辑", v: d.album });
        out.push({ k: "时长", v: root.durationText(d.durationMs) });
        const size = root.sizeText(d.fileSize);
        if (size.length > 0)
            out.push({ k: "大小", v: size });

        if (d.codec)         out.push({ k: "编码", v: d.codec });
        if (d.container)     out.push({ k: "容器", v: d.container });
        if (d.bitrateKbps > 0)
            out.push({ k: "码率", v: Math.round(d.bitrateKbps) + " kbps" });
        if (d.bitDepth > 0)  out.push({ k: "位深", v: d.bitDepth + " bit" });
        if (d.sampleRate > 0)
            out.push({ k: "采样率", v: (d.sampleRate / 1000).toFixed(1) + " kHz" });
        if (d.channels > 0)
            out.push({ k: "声道", v: d.channels === 1 ? "单声道"
                                          : (d.channels === 2 ? "立体声"
                                                              : d.channels + " 声道") });

        return out.filter(function(r) { return r.v !== undefined && r.v !== null && String(r.v).length > 0; });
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
                    Txt {
                        width: parent.width
                        text: root.info.artist || ""
                        visible: text.length > 0
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkMuted
                        elide: Text.ElideRight
                    }
                }
            }

            /* 属性清单 */
            Column {
                width: parent.width
                spacing: 6

                Repeater {
                    model: root.rows
                    delegate: Row {
                        width: parent.width
                        spacing: 12

                        Txt {
                            text: modelData.k
                            width: 64
                            font.pixelSize: Constants.fsSmall
                            color: Constants.inkFaint
                        }
                        Txt {
                            text: modelData.v
                            width: parent.width - 76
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
                            color: browseHover.hovered ? Constants.surfaceHover : Constants.surfaceHigh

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
                    color: closeHover.hovered ? Constants.surfaceHover : "transparent"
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
