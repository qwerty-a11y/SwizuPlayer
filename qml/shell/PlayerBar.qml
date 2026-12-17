import QtQuick
import QtQuick.Layouts
import SwizuPlayer

/*! 常驻底部播放条，直接绑定 C++ 播放器对象 */
Rectangle {
    id: root

    signal queueRequested()
    /*! 点击封面：请求打开正在播放页面 */
    signal coverRequested()
    /*! 右键歌单/歌词等按钮时请求打开全局上下文菜单 */
    signal menuRequested(var items, real sceneX, real sceneY)
    /*! 从桌面歌词右键菜单进入设置页的外观分区 */
    signal lyricsSettingsRequested()

    readonly property bool hasTrack: Player.sourceFile.length > 0

    /* 静音前的音量，用于取消静音时还原 */
    property real lastVolume: 0.8
    readonly property real progress: Player.duration > 0
                                     ? Math.min(1, Player.position / Player.duration) : 0

    color: Constants.surface

    Rectangle {
        height: 1
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        color: Constants.line
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 20
        anchors.rightMargin: 20
        spacing: 16

        /* 左：曲目信息 */
        Item {
            Layout.preferredWidth: 300
            Layout.fillHeight: true

            Row {
                anchors.verticalCenter: parent.verticalCenter
                width: parent.width
                spacing: 12

                AlbumArt {
                    id: barArt
                    width: 56
                    height: 56
                    radius: Constants.radiusM
                    anchors.verticalCenter: parent.verticalCenter
                    source: Player.coverPath && Player.coverPath.length > 0 ? Player.coverPath : Constants.coverPlaceholder

                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: root.coverRequested()
                    }
                }

                Column {
                    width: parent.width - barArt.width - 12
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 3

                    Txt {
                        text: root.hasTrack ? Player.title : "未在播放"
                        font.pixelSize: Constants.fsH3
                        font.weight: Font.DemiBold
                        width: parent.width
                    }
                    Txt {
                        text: root.hasTrack
                              ? (Player.artist.length > 0 ? Player.artist : Player.sourceFile.split("/").pop())
                              : ""
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkMuted
                        width: parent.width
                    }
                }
            }
        }

        /* 中：控制与进度 */
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            Column {
                anchors.centerIn: parent
                width: parent.width
                spacing: 8

                Row {
                    anchors.horizontalCenter: parent.horizontalCenter
                    spacing: 18

                    /* 桌面歌词开关：位于上一首左侧。锁定时先解锁，再点才收起歌词 */
                    Item {
                        width: 32
                        height: 32
                        anchors.verticalCenter: parent.verticalCenter

                        IconGlyph {
                            anchors.centerIn: parent
                            name: "subtitles"
                            size: 20
                            color: DesktopLyrics.enabled
                                   ? Constants.accent
                                   : (lyricsHover.hovered ? Constants.ink : Constants.inkMuted)
                        }
                        /* 锁定标记：提醒当前点击按钮是解锁而不是隐藏 */
                        Rectangle {
                            visible: DesktopLyrics.enabled && DesktopLyrics.locked
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            anchors.rightMargin: 0
                            anchors.bottomMargin: 0
                            width: 14
                            height: 14
                            radius: 7
                            color: Constants.surface

                            IconGlyph {
                                anchors.centerIn: parent
                                name: "lock"
                                size: 11
                                color: Constants.accent
                            }
                        }

                        HoverHandler { id: lyricsHover; cursorShape: Qt.PointingHandCursor }
                        MouseArea {
                            anchors.fill: parent
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            onClicked: function(mouse) {
                                if (mouse.button === Qt.RightButton) {
                                    var p = mapToItem(null, mouse.x, mouse.y);
                                    root.menuRequested(root.desktopLyricsMenu(), p.x, p.y);
                                } else {
                                    root.toggleDesktopLyrics();
                                }
                            }
                        }
                    }

                    Item {
                        width: 32
                        height: 32
                        anchors.verticalCenter: parent.verticalCenter

                        IconGlyph {
                            anchors.centerIn: parent
                            name: "prev"
                            size: 21
                            color: prevHover.hovered ? Constants.ink : Constants.inkMuted
                        }

                        HoverHandler { id: prevHover; cursorShape: Qt.PointingHandCursor }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: Playback.playPrevious()
                        }
                    }

                    Rectangle {
                        width: 46
                        height: 46
                        radius: 23
                        anchors.verticalCenter: parent.verticalCenter
                        color: playHover.hovered ? Constants.accentHover : Constants.accent
                        scale: playHover.hovered ? 1.06 : 1.0
                        enabled: root.hasTrack
                        opacity: root.hasTrack ? 1 : 0.4

                        Behavior on scale { NumberAnimation { duration: 130; easing.type: Easing.OutCubic } }

                        IconGlyph {
                            anchors.centerIn: parent
                            name: Player.playing ? "pause" : "play"
                            size: 20
                            color: "#FFFFFF"
                            anchors.horizontalCenterOffset: Player.playing ? 0 : 1.5
                        }

                        HoverHandler { id: playHover; cursorShape: Qt.PointingHandCursor }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: Player.toggle()
                        }
                    }

                    Item {
                        width: 32
                        height: 32
                        anchors.verticalCenter: parent.verticalCenter

                        IconGlyph {
                            anchors.centerIn: parent
                            name: "next"
                            size: 21
                            color: nextHover.hovered ? Constants.ink : Constants.inkMuted
                        }

                        HoverHandler { id: nextHover; cursorShape: Qt.PointingHandCursor }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: Playback.playNext()
                        }
                    }

                    /* 播放模式：顺序 / 列表循环 / 单曲循环 */
                    Item {
                        width: 30
                        height: 30
                        anchors.verticalCenter: parent.verticalCenter

                        IconGlyph {
                            anchors.centerIn: parent
                            name: Playback.repeatIcon
                            size: 18
                            color: repeatHover.hovered ? Constants.ink : Constants.inkMuted
                        }

                        HoverHandler { id: repeatHover; cursorShape: Qt.PointingHandCursor }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: Playback.cycleRepeatMode()
                        }
                    }
                }

                RowLayout {
                    width: parent.width
                    spacing: 10

                    Txt {
                        text: root.fmtTime(Player.position)
                        font.pixelSize: Constants.fsTiny
                        color: Constants.inkMuted
                        horizontalAlignment: Text.AlignRight
                        Layout.preferredWidth: 46
                    }

                    SeekBar {
                        Layout.fillWidth: true
                        value: root.progress
                        onScrubbed: function(ratio) {
                            Player.seek(Math.round(ratio * Player.duration))
                        }
                    }

                    Txt {
                        text: root.fmtTime(Player.duration)
                        font.pixelSize: Constants.fsTiny
                        color: Constants.inkMuted
                        Layout.preferredWidth: 46
                    }
                }
            }
        }

        /* 右：音量与格式 */
        Item {
            Layout.preferredWidth: 268
            Layout.fillHeight: true

            RowLayout {
                anchors.verticalCenter: parent.verticalCenter
                anchors.right: parent.right
                spacing: 8

                Item {
                    Layout.preferredWidth: 26
                    Layout.preferredHeight: 26

                    IconGlyph {
                        anchors.centerIn: parent
                        name: Player.volume > 0.001 ? "volume" : "volumeMute"
                        size: 19
                        color: muteHover.hovered ? Constants.ink : Constants.inkMuted
                    }

                    HoverHandler { id: muteHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            if (Player.volume > 0.001) {
                                root.lastVolume = Player.volume;
                                Player.volume = 0;
                            } else {
                                Player.volume = root.lastVolume > 0.001 ? root.lastVolume : 0.8;
                            }
                        }
                    }
                }

                SeekBar {
                    Layout.preferredWidth: 84
                    property real localVolume: Player.volume
                    value: localVolume
                    onScrubbed: function(ratio) {
                        localVolume = ratio;
                        Player.volume = ratio;
                    }
                }

                Rectangle {
                    Layout.preferredWidth: 1
                    Layout.preferredHeight: 20
                    color: Constants.line
                }

                Item {
                    Layout.preferredWidth: 26
                    Layout.preferredHeight: 26

                    IconGlyph {
                        anchors.centerIn: parent
                        name: "queue"
                        size: 19
                        color: queueHover.hovered ? Constants.ink : Constants.inkMuted
                    }

                    HoverHandler { id: queueHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: root.queueRequested()
                    }
                }

                Txt {
                    text: Player.outputSampleRate > 0
                          ? (Player.outputSampleRate / 1000).toFixed(1) + "k/" + Player.outputBitDepth + "bit"
                          : ""
                    font.pixelSize: Constants.fsTiny
                    color: Constants.inkFaint
                }
            }
        }
    }

    function fmtTime(ms) {
        if (!ms || ms < 0) ms = 0;
        var total = Math.floor(ms / 1000);
        var m = Math.floor(total / 60);
        var s = total % 60;
        return m + ":" + (s < 10 ? "0" : "") + s;
    }

    function desktopLyricsMenu() {
        var items = [];
        if (!DesktopLyrics.enabled) {
            items.push({ label: "开启桌面歌词", action: function() { DesktopLyrics.enabled = true; } });
            return items;
        }
        items.push({ label: DesktopLyrics.locked ? "解锁桌面歌词" : "锁定桌面歌词（鼠标穿透）",
                     action: function() { DesktopLyrics.locked = !DesktopLyrics.locked; } });
        items.push({ label: DesktopLyrics.verticalLayout ? "切换为横向排版" : "切换为纵向排版",
                     action: function() { DesktopLyrics.verticalLayout = !DesktopLyrics.verticalLayout; } });
        items.push({ label: "减小字号",
                     enabled: DesktopLyrics.fontSize > 24,
                     action: function() { DesktopLyrics.setFontSize(DesktopLyrics.fontSize - 2); } });
        items.push({ label: "增大字号",
                     enabled: DesktopLyrics.fontSize < 96,
                     action: function() { DesktopLyrics.setFontSize(DesktopLyrics.fontSize + 2); } });
        items.push({ label: "降低不透明度",
                     enabled: DesktopLyrics.opacity > 0.2001,
                     action: function() { DesktopLyrics.adjustOpacity(-0.1); } });
        items.push({ label: "提高不透明度",
                     enabled: DesktopLyrics.opacity < 0.9999,
                     action: function() { DesktopLyrics.adjustOpacity(0.1); } });
        items.push({ label: "桌面歌词设置…", action: function() { root.lyricsSettingsRequested(); } });
        items.push({ label: "关闭桌面歌词", danger: true, action: function() { DesktopLyrics.enabled = false; } });
        return items;
    }

    /*! 播放条歌词图标：关闭时开启；已显示但锁定时先解锁；解锁状态再点才隐藏。 */
    function toggleDesktopLyrics() {
        if (!DesktopLyrics.enabled) {
            DesktopLyrics.enabled = true;
            return;
        }
        if (DesktopLyrics.locked) {
            DesktopLyrics.locked = false;
            return;
        }
        DesktopLyrics.enabled = false;
    }
}
