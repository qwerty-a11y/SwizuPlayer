import QtQuick
import QtQuick.Dialogs
import SwizuPlayer

/*! 曲目信息编辑：模态遮罩 + 自适应高度卡片，点击外部或取消可关闭 */
Item {
    id: root

    property bool opened: false
    property var meta: ({})
    property string coverSource: ""

    /*! 曲目 id 由 meta 带进来，与其余字段同源 */
    readonly property int trackId: meta.id ? meta.id : -1
    /*! 弹文件对话框那一刻锁住目标，避免选文件途中界面切到别的曲目 */
    property int lyricsTrackId: -1
    property bool hasLyrics: false

    signal saved(string title, string artist, string album)
    signal deleteRequested()
    signal coverChanged(url image)

    anchors.fill: parent
    visible: opened
    z: OverlayManager.layerOf(root)
    Component.onCompleted: {
        OverlayManager.sync(root, opened);
        console.log("[perf] EditTrackDialog completed", Date.now());
    }
    Component.onDestruction: OverlayManager.sync(root, false)

    function refreshLyrics() {
        hasLyrics = trackId > 0 && Lyrics.has(trackId);
    }

    onOpenedChanged: {
        OverlayManager.sync(root, opened);
        if (opened)
            refreshLyrics();
    }

    Connections {
        target: Lyrics
        function onLyricsChanged() { if (root.opened) root.refreshLyrics(); }
    }

    ModalScrim {
        onDismissed: root.opened = false
    }

    GlassPanel {
        blursBehind: true
        id: card

        anchors.centerIn: parent
        width: Math.min(460, root.width - 48)
        height: content.height + 40
        radius: Constants.radiusL
        color: Constants.surface
        border.width: 1
        border.color: Constants.line

        InputShield { }

        Column {
            id: content
            x: 20
            y: 20
            width: parent.width - 40
            spacing: 14

            Txt {
                text: "编辑曲目信息"
                font.pixelSize: Constants.fsH3
                font.weight: Font.DemiBold
            }

            Row {
                spacing: 14

                AlbumArt {
                    width: 88
                    height: 88
                    radius: Constants.radiusM
                    source: root.coverSource.length > 0
                            ? root.coverSource : Constants.coverPlaceholder
                }

                Column {
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 8

                    Rectangle {
                        width: 108
                        height: 32
                        radius: Constants.radiusS + 2
                        color: pickHover.hovered ? Constants.controlHover : Constants.controlHigh
                        border.width: 1
                        border.color: Constants.line

                        Txt {
                            anchors.centerIn: parent
                            text: "更换封面"
                            font.pixelSize: Constants.fsSmall
                            color: Constants.ink
                        }

                        HoverHandler { id: pickHover; cursorShape: Qt.PointingHandCursor }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: {
                                if (Qt.platform.os === "linux") {
                                    const u = NativeDialogs.openImage("选择封面图片");
                                    if (u && String(u).length > 0)
                                        root.coverChanged(u);
                                    return;
                                }
                                coverDialog.open();
                            }
                        }
                    }

                    Txt {
                        text: root.meta.container ? root.meta.container : ""
                        font.pixelSize: Constants.fsTiny
                        color: Constants.inkFaint
                    }
                }
            }

            Repeater {
                model: [
                    { key: "title", label: "标题" },
                    { key: "artist", label: "艺人" },
                    { key: "album", label: "专辑" }
                ]

                delegate: Column {
                    width: content.width
                    spacing: 5

                    Txt {
                        text: modelData.label
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkMuted
                    }

                    Rectangle {
                        width: parent.width
                        height: 34
                        radius: Constants.radiusS + 2
                        color: Constants.controlHigh
                        border.width: 1
                        border.color: field.activeFocus ? Constants.accent : Constants.line

                        TextInput {
                            id: field
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 10
                            verticalAlignment: TextInput.AlignVCenter
                            color: Constants.ink
                            font.family: Constants.fontFamily
                            font.pixelSize: 13
                            selectByMouse: true
                            clip: true
                            text: root.meta[modelData.key] ? root.meta[modelData.key] : ""
                            onTextChanged: {
                                var m = root.meta;
                                m[modelData.key] = text;
                                root.meta = m;
                            }
                        }
                    }
                }
            }

            /* 歌词不属于元数据字段：导入即生效，不需要点保存 */
            Column {
                width: content.width
                spacing: 6

                Txt {
                    text: "歌词"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkMuted
                }

                Row {
                    spacing: 10

                    SmallButton {
                        text: "从文件导入…"
                        onClicked: {
                            root.lyricsTrackId = root.trackId;
                            if (Qt.platform.os === "linux") {
                                const u = NativeDialogs.openFile("选择歌词文件", "歌词文件 (*.lrc *.txt);;所有文件 (*)");
                                if (u && String(u).length > 0)
                                    Lyrics.importFromFile(root.lyricsTrackId, u);
                                return;
                            }
                            lyricsDialog.open();
                        }
                    }

                    SmallButton {
                        text: "从元数据导入"
                        onClicked: Lyrics.importEmbedded(root.trackId)
                    }

                    SmallButton {
                        text: "清除"
                        visible: root.hasLyrics
                        onClicked: Lyrics.clear(root.trackId)
                    }
                }

                Txt {
                    text: root.hasLyrics ? "已有歌词" : "尚无歌词"
                    font.pixelSize: Constants.fsTiny
                    color: Constants.inkFaint
                }
            }

            Row {
                width: content.width
                spacing: 10

                Rectangle {
                    width: 88
                    height: 34
                    radius: Constants.radiusS + 2
                    color: saveHover.hovered ? Constants.accentHover : Constants.accent

                    Txt {
                        anchors.centerIn: parent
                        text: "保存"
                        font.pixelSize: Constants.fsSmall
                        font.weight: Font.DemiBold
                        color: Constants.accentInk
                    }

                    HoverHandler { id: saveHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            root.saved(root.meta.title ? root.meta.title : "",
                                       root.meta.artist ? root.meta.artist : "",
                                       root.meta.album ? root.meta.album : "");
                            root.opened = false;
                        }
                    }
                }

                Rectangle {
                    width: 88
                    height: 34
                    radius: Constants.radiusS + 2
                    color: cancelHover.hovered ? Constants.controlHover : Constants.controlHigh
                    border.width: 1
                    border.color: Constants.line

                    Txt {
                        anchors.centerIn: parent
                        text: "取消"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.ink
                    }

                    HoverHandler { id: cancelHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: root.opened = false
                    }
                }

                Item { width: content.width - 88 * 2 - 20 - 100; height: 1 }

                Rectangle {
                    width: 100
                    height: 34
                    radius: Constants.radiusS + 2
                    color: deleteHover.hovered ? Constants.dangerSoft : Constants.controlHigh
                    border.width: 1
                    border.color: deleteHover.hovered ? Constants.danger : Constants.line

                    Txt {
                        anchors.centerIn: parent
                        text: "从库中删除"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.danger
                    }

                    HoverHandler { id: deleteHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            root.deleteRequested();
                            root.opened = false;
                        }
                    }
                }
            }
        }
    }

    FileDialog {
        id: coverDialog
        title: "选择封面图片"
        fileMode: FileDialog.OpenFile
        nameFilters: ["图片 (*.jpg *.jpeg *.png *.bmp *.webp)"]
        onAccepted: root.coverChanged(selectedFile)
    }

    FileDialog {
        id: lyricsDialog
        title: "选择歌词文件"
        fileMode: FileDialog.OpenFile
        modality: Qt.ApplicationModal
        nameFilters: ["歌词文件 (*.lrc *.txt)", "所有文件 (*)"]
        onAccepted: Lyrics.importFromFile(root.lyricsTrackId, selectedFile)
    }

    /* 编辑框里的一组同形小按钮 */
    component SmallButton: Rectangle {
        id: btn

        property alias text: btnLabel.text
        signal clicked()

        width: btnLabel.implicitWidth + 28
        height: 32
        radius: Constants.radiusS + 2
        color: btnHover.hovered ? Constants.controlHover : Constants.controlHigh
        border.width: 1
        border.color: Constants.line

        Txt {
            id: btnLabel
            anchors.centerIn: parent
            font.pixelSize: Constants.fsSmall
        }

        HoverHandler { id: btnHover; cursorShape: Qt.PointingHandCursor }

        MouseArea {
            anchors.fill: parent
            onClicked: btn.clicked()
        }
    }
}
