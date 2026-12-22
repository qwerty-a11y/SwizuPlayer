import QtQuick
import QtQuick.Dialogs
import SwizuPlayer

/*! 歌单编辑：名称 + 封面。

    新建和编辑共用同一个对话框——两边问的是同一件事，分成两个框只是让
    用户多认一套控件。编辑模式额外给出「恢复默认」：把指定封面清掉，
    退回用歌单首曲的封面。 */
Item {
    id: root

    property bool opened: false
    /*! -1 表示新建；否则是正在编辑的歌单 id */
    property int playlistId: -1
    /*! 选中的封面文件。空表示这次不改封面 */
    property url coverPath: ""

    /*! 新建后要放进这张歌单的曲目。从「加入歌单」弹窗转过来时带着 */
    property var pendingTrackIds: []

    /*! 非空时这个歌单由该文件夹导入建成：曲目从目录里扫，
        不必先导库再一张张挑。 */
    property url importFolder: ""
    /*! true 时 importFolder 是独立歌单的源目录：不导入音乐库，只在目录里建独立数据库 */
    property bool independent: false

    readonly property bool editing: playlistId > 0

    signal finished()

    anchors.fill: parent
    visible: opened
    z: OverlayManager.layerOf(root)
    onOpenedChanged: OverlayManager.sync(root, opened)
    Component.onCompleted: OverlayManager.sync(root, opened)
    Component.onDestruction: OverlayManager.sync(root, false)

    function openCreate(trackIds) {
        playlistId = -1;
        coverPath = "";
        pendingTrackIds = trackIds || [];
        importFolder = "";
        independent = false;
        nameInput.text = "";
        opened = true;
        nameInput.forceActiveFocus();
    }

    /*! 从一个目录建歌单。名字先按目录名预填，用户可以直接改。 */
    function openImportFolder(folder) {
        playlistId = -1;
        coverPath = "";
        pendingTrackIds = [];
        importFolder = folder;
        independent = false;
        nameInput.text = folder.toString().split("/").pop();
        opened = true;
        nameInput.forceActiveFocus();
    }

    /*! 新建独立歌单：目录已选好，这里只问名字与封面。 */
    function openCreateIndependent(folder) {
        playlistId = -1;
        coverPath = "";
        pendingTrackIds = [];
        importFolder = folder;
        independent = true;
        nameInput.text = folder.toString().split("/").pop();
        opened = true;
        nameInput.forceActiveFocus();
    }

    function openEdit(id, name) {
        independent = false;
        importFolder = "";
        playlistId = id;
        coverPath = "";
        nameInput.text = name;
        opened = true;
        nameInput.forceActiveFocus();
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
        width: Math.min(440, root.width - 48)
        height: body.height + 40
        radius: Constants.radiusL
        color: Constants.surface
        border.width: 1
        border.color: Constants.line

        InputShield { }

        Column {
            id: body
            x: 20
            y: 20
            width: parent.width - 40
            spacing: 14

            Txt {
                text: root.editing ? "编辑歌单"
                                   : (root.independent ? "导入独立歌单"
                                      : (root.importFolder.toString().length > 0
                                         ? "从文件夹导入歌单" : "新建歌单"))
                font.pixelSize: Constants.fsH3
                font.weight: Font.DemiBold
            }

            Txt {
                text: root.independent && !root.editing
                      ? "独立歌单只读取这个文件夹下的直接文件（不递归子目录），不进入音乐库。"
                        + "它会在该文件夹内建立独立数据库来缓存元数据，并用文件名访问文件；音量均衡也与音乐库分开。"
                      : (root.importFolder.toString().length > 0 && !root.editing
                         ? "这个文件夹里的曲目会先加入音乐库，再放进这张歌单。"
                           + "库里已有的不会重复入库，只会补一条新的文件位置。"
                         : "")
                visible: text.length > 0
                width: parent.width
                wrapMode: Text.WordWrap
                font.pixelSize: Constants.fsTiny
                color: Constants.inkFaint
                lineHeight: 1.3
            }

            Row {
                width: parent.width
                spacing: 14

                /* 封面预览。没有选图时显示歌单当前实际用的封面，
                   让用户看得见「保持现状」是什么样子 */
                Item {
                    width: 88
                    height: 88

                    AlbumArt {
                        anchors.fill: parent
                        radius: Constants.radiusM
                        source: root.coverPath.toString().length > 0
                                ? root.coverPath
                                : (root.editing ? Playlists.currentCover : "")
                    }

                    Rectangle {
                        anchors.fill: parent
                        radius: Constants.radiusM
                        color: coverHover.hovered ? Constants.scrimLight : "transparent"

                        IconGlyph {
                            anchors.centerIn: parent
                            name: "palette"
                            size: 20
                            color: Constants.accentInk
                            visible: coverHover.hovered
                        }

                        HoverHandler { id: coverHover; cursorShape: Qt.PointingHandCursor }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: {
                                if (Qt.platform.os === "linux") {
                                    const u = NativeDialogs.openImage("选择歌单封面");
                                    if (u && String(u).length > 0)
                                        root.coverPath = u;
                                    return;
                                }
                                coverDialog.open();
                            }
                        }
                    }
                }

                Column {
                    width: parent.width - 102
                    spacing: 8
                    anchors.verticalCenter: parent.verticalCenter

                    Txt {
                        text: "封面"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkMuted
                    }

                    Row {
                        spacing: 8

                        Rectangle {
                            width: pickLabel.width + 20
                            height: 30
                            radius: Constants.radiusS
                            color: pickHover.hovered ? Constants.controlHover : Constants.controlHigh

                            Txt {
                                id: pickLabel
                                anchors.centerIn: parent
                                text: "选择图片"
                                font.pixelSize: Constants.fsTiny
                                color: Constants.ink
                            }

                            HoverHandler { id: pickHover; cursorShape: Qt.PointingHandCursor }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: {
                                    if (Qt.platform.os === "linux") {
                                        const u = NativeDialogs.openImage("选择歌单封面");
                                        if (u && String(u).length > 0)
                                            root.coverPath = u;
                                        return;
                                    }
                                    coverDialog.open();
                                }
                            }
                        }

                        /* 只有编辑模式下、且当前确实指定了封面才给这个入口：
                           新建时没有「默认」可言，一上来就是默认 */
                        Rectangle {
                            width: resetLabel.width + 20
                            height: 30
                            radius: Constants.radiusS
                            color: resetHover.hovered ? Constants.controlHover : Constants.controlHigh
                            visible: root.editing

                            Txt {
                                id: resetLabel
                                anchors.centerIn: parent
                                text: "恢复默认"
                                font.pixelSize: Constants.fsTiny
                                color: Constants.inkMuted
                            }

                            HoverHandler { id: resetHover; cursorShape: Qt.PointingHandCursor }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: {
                                    /* 只还原封面，不连名字一起提交：
                                       用户可能正在改名字，还没点保存 */
                                    root.coverPath = "";
                                    Playlists.update(root.playlistId, Playlists.currentName,
                                                     "", true);
                                    root.close();
                                    root.finished();
                                }
                            }
                        }
                    }
                }
            }

            Rectangle {
                width: parent.width
                height: 38
                radius: Constants.radiusS
                color: Constants.controlHigh
                border.width: 1
                border.color: nameInput.activeFocus ? Constants.accent : Constants.lineSoft

                TextInput {
                    id: nameInput
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    verticalAlignment: TextInput.AlignVCenter
                    font.pixelSize: Constants.fsBody
                    color: Constants.ink
                    selectByMouse: true
                    selectionColor: Constants.accent
                    selectedTextColor: Constants.accentInk

                    Text {
                        anchors.fill: parent
                        verticalAlignment: Text.AlignVCenter
                        text: "歌单名称"
                        font: nameInput.font
                        color: Constants.inkFaint
                        visible: nameInput.text.length === 0
                    }

                    Keys.onReturnPressed: confirmBtn.commit()
                    Keys.onEscapePressed: root.close()
                }
            }

            Row {
                width: parent.width
                spacing: 10
                layoutDirection: Qt.RightToLeft

                Rectangle {
                    id: confirmBtn
                    width: 76
                    height: 34
                    radius: Constants.radiusS
                    color: okHover.hovered ? Constants.accentHover : Constants.accent

                    function commit() {
                        const name = nameInput.text.trim();
                        if (name.length === 0)
                            return;

                        if (root.editing) {
                            Playlists.update(root.playlistId, name, root.coverPath, false);
                        } else if (root.independent) {
                            const id = Playlists.createIndependent(name, root.importFolder, root.coverPath);
                            if (id > 0) {
                                root.close();
                                root.finished();
                            }
                            return;
                        } else if (root.importFolder.toString().length > 0) {
                            Playlists.createFromFolder(name, root.importFolder);
                        } else {
                            const id = Playlists.create(name, root.coverPath);
                            if (id > 0 && root.pendingTrackIds.length > 0)
                                Playlists.addTracks(id, root.pendingTrackIds);
                        }
                        root.close();
                        root.finished();
                    }

                    Txt {
                        anchors.centerIn: parent
                        text: root.editing ? "保存" : "创建"
                        font.pixelSize: Constants.fsSmall
                        font.weight: Font.DemiBold
                        color: Constants.accentInk
                    }

                    HoverHandler { id: okHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: confirmBtn.commit()
                    }
                }

                Rectangle {
                    width: 76
                    height: 34
                    radius: Constants.radiusS
                    color: cancelHover.hovered ? Constants.controlHover : "transparent"
                    border.width: 1
                    border.color: Constants.line

                    Txt {
                        anchors.centerIn: parent
                        text: "取消"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkMuted
                    }

                    HoverHandler { id: cancelHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: root.close()
                    }
                }
            }
        }
    }

    FileDialog {
        id: coverDialog
        title: "选择封面"
        nameFilters: ["图片 (*.png *.jpg *.jpeg *.bmp *.webp)"]
        onAccepted: root.coverPath = selectedFile
    }
}
