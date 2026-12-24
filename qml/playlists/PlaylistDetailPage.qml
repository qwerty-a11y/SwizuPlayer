import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import SwizuPlayer

/*! 歌单详情：曲目均来自数据库引用 */
Item {
    id: root

    /*! 主界面根节点。模态对话框挂到它下面，才能位于可捕获的底层场景之外。 */
    property Item overlayHost: null

    /* 挂出去的对话框不再是本页的子项，页面销毁时手动收走，避免留在浮层上。 */
    Component.onDestruction: {
        if (confirm)
            confirm.destroy();
        if (convertConfirm)
            convertConfirm.destroy();
        if (cleanDbConfirm)
            cleanDbConfirm.destroy();
    }

    property int playlistId: -1

    signal menuRequested(var items, real sceneX, real sceneY)
    /*! 查看曲目属性 */
    signal propertiesRequested(int trackId)
    /*! 请求打开在线音乐信息检索 */
    signal metadataSearchRequested(int trackId, var meta)
    /*! 请求打开全歌单元数据获取 */
    signal batchMetadataRequested()
    /*! 请求打开挑歌单弹窗 */
    signal pickerRequested(var trackIds)

    signal back()

    /*! 多选模式：默认关着，勾选只服务于批量操作 */
    property bool selectionMode: false
    /*! 排序模式：默认关着，开启后每行左侧显出把手，拖它调整顺序 */
    property bool reorderMode: false

    /* 切换歌单时退出多选/排序，避免上一张的模式带到另一类歌单 */
    onPlaylistIdChanged: {
        selectionMode = false;
        reorderMode = false;
        trackTable.clearSelection();
    }

    /*! 请求打开独立歌单自己的音量均衡视图 */
    signal loudnessRequested()
    /*! 编辑歌单：名字和封面都在全局那个对话框里改 */
    signal editRequested()

    /* 头部工具按钮：没有边框和底板，直接放矢量图标；悬停给颜色反馈，
        激活态变成强调色，文字含义只在悬停提示里补充。 */
    component HeaderIconButton: Item {
        id: button
        property string glyph: ""
        property string tip: ""
        property bool active: false
        signal clicked()

        width: 32
        height: 32

        IconGlyph {
            anchors.centerIn: parent
            name: button.glyph
            size: 21
            color: button.active ? Constants.accent
                   : (hover.hovered ? Constants.ink : Constants.inkMuted)
        }

        HoverHandler { id: hover; cursorShape: Qt.PointingHandCursor }
        MouseArea {
            anchors.fill: parent
            onClicked: button.clicked()
        }

        ToolTip.visible: hover.hovered
        ToolTip.text: button.tip
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Constants.pagePadding
        spacing: 20

        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 30

            /* 返回区的点击范围跟着文字走，别占满整行——右边还要放工具按钮 */
            Item {
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                width: backRow.implicitWidth + 8

                Row {
                    id: backRow
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 8

                    IconGlyph {
                        name: "arrowBack"
                        size: 17
                        color: backHover.hovered ? Constants.ink : Constants.inkMuted
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    Txt {
                        text: "返回歌单"
                        font.pixelSize: Constants.fsSmall
                        color: backHover.hovered ? Constants.ink : Constants.inkMuted
                    }
                }

                HoverHandler { id: backHover; cursorShape: Qt.PointingHandCursor }
                MouseArea {
                    anchors.fill: parent
                    onClicked: root.back()
                }
            }

            HeaderIconButton {
                id: selectBtn
                /* 独立歌单不允许手动增删曲目，多选批量移除入口不出现 */
                visible: !Playlists.currentIsIndependent

                anchors.right: parent.right
                anchors.rightMargin: 0
                anchors.verticalCenter: parent.verticalCenter
                glyph: "checklist"
                tip: root.selectionMode ? "退出多选" : "多选"
                active: root.selectionMode
                onClicked: {
                    if (root.selectionMode) {
                        trackTable.clearSelection();
                        root.selectionMode = false;
                    } else {
                        root.reorderMode = false;
                        root.selectionMode = true;
                    }
                }
            }

            HeaderIconButton {
                id: reorderBtn

                anchors.right: Playlists.currentIsIndependent ? loudBtn.left : selectBtn.left
                anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                glyph: "sort"
                tip: root.reorderMode ? "完成排序" : "排序"
                active: root.reorderMode
                onClicked: {
                    if (root.reorderMode) {
                        root.reorderMode = false;
                    } else {
                        trackTable.clearSelection();
                        root.selectionMode = false;
                        root.reorderMode = true;
                    }
                }
            }

            HeaderIconButton {
                id: loudBtn
                /* 独立歌单拥有与音乐库分开的均衡配置，入口只对它显示 */
                visible: Playlists.currentIsIndependent

                anchors.right: parent.right
                anchors.rightMargin: 0
                anchors.verticalCenter: parent.verticalCenter
                glyph: "equalizer"
                tip: "音量均衡"
                onClicked: root.loudnessRequested()
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 150

            Row {
                anchors.fill: parent
                spacing: 22

                AlbumArt {
                    width: 150
                    height: 150
                    radius: Constants.radiusL
                    source: Playlists.currentCover || Constants.coverPlaceholder
                }

                Column {
                    width: parent.width - 172
                    height: parent.height
                    spacing: 10

                    Item {
                        id: titleLine
                        width: parent.width
                        height: Math.max(titleText.implicitHeight, 26)

                        Row {
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 10

                            Txt {
                                id: titleText
                                text: Playlists.currentName
                                font.pixelSize: 28
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                                /* 按名字实际宽度占位，只有真的放不下才省略；右侧菜单单独靠右 */
                                width: Math.min(implicitWidth, titleLine.width - moreBtn.width - 10
                                                - (independentMark.visible ? independentMark.width + 10 : 0))
                            }

                            /* 独立歌单：标题后只带一个文件夹图标 */
                            IconGlyph {
                                id: independentMark
                                visible: Playlists.currentIsIndependent
                                name: "folder"
                                size: 24
                                color: Constants.accent
                                anchors.verticalCenter: parent.verticalCenter
                            }
                        }

                        Item {
                            id: moreBtn
                            width: 26
                            height: 26
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter

                            IconGlyph {
                                anchors.centerIn: parent
                                name: "more"
                                size: 18
                                color: plMoreHover.hovered ? Constants.ink : Constants.inkMuted
                            }

                            HoverHandler { id: plMoreHover; cursorShape: Qt.PointingHandCursor }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: function(mouse) {
                                    var p = mapToItem(null, mouse.x, mouse.y);
                                    var items = [];
                                    items.push({ label: "全歌单获取元数据…", action: function() {
                                        root.batchMetadataRequested();
                                    } });
                                    if (!Playlists.currentIsSystem) {
                                        items.push({ label: "编辑歌单", action: function() {
                                            root.editRequested();
                                        } });
                                    }
                                    if (Playlists.currentIsIndependent) {
                                        /* 独立歌单可整体导入为常规歌单：曲目进音乐库，歌单原地转类型 */
                                        items.push({ label: "导入为常规歌单", action: function() {
                                            convertConfirm.message = "将把《" + Playlists.currentName + "》的曲目导入音乐库，并把这张歌单转换为常规歌单。独立歌单目录里的音频文件、歌词与独立数据库都会保留。";
                                            convertConfirm.opened = true;
                                        } });
                                    } else {
                                        /* 常规歌单可导出成独立歌单目录；只写文件，不自动添加歌单 */
                                        items.push({ label: "导出为独立歌单…", action: function() {
                                            if (Qt.platform.os === "linux") {
                                                const u = NativeDialogs.openDirectory("选择导出为独立歌单的目录");
                                                if (u && String(u).length > 0)
                                                    Playlists.exportAsIndependent(root.playlistId, u);
                                                return;
                                            }
                                            exportFolderDialog.open();
                                        } });
                                    }
                                    if (!Playlists.currentIsSystem) {
                                        items.push({ label: "删除歌单", danger: true, action: function() {
                                            confirm.title = "删除歌单";
                                            confirm.message = Playlists.currentIsIndependent
                                                ? "《" + Playlists.currentName + "》将从播放器中移除；目录里的音频文件、歌词和独立数据库都会保留，不会被删除。"
                                                : "《" + Playlists.currentName + "》将被删除，其中的曲目仍保留在音乐库。";
                                            confirm.opened = true;
                                        } });
                                    }
                                    root.menuRequested(items, p.x, p.y);
                                }
                            }
                        }
                    }

                    Txt {
                        text: Playlists.tracks.count + " 首曲目"
                        font.pixelSize: Constants.fsBody
                        color: Constants.inkMuted
                    }

                    /* 打开独立歌单后后台自动测算均衡数据；这里给出持续可见的进度提醒 */
                    Row {
                        visible: Playlists.currentIsIndependent
                                 && Loudness.context === Playlists.currentId
                                 && Loudness.analyzing
                        height: visible ? implicitHeight : 0
                        spacing: 7

                        Rectangle {
                            width: 6
                            height: 6
                            radius: 3
                            color: Constants.accent
                            anchors.verticalCenter: parent.verticalCenter
                        }

                        Txt {
                            text: "正在后台测算音量均衡数据 "
                                  + Loudness.done + " / " + Loudness.total
                                  + "，完成后可点「音量均衡」查看"
                            font.pixelSize: Constants.fsSmall
                            color: Constants.accent
                        }
                    }

                    Item { width: 1; height: 6 }

                    Row {
                        spacing: 10

                        Rectangle {
                            width: 132
                            height: 38
                            radius: Constants.radiusM
                            color: playAllHover.hovered ? Constants.accentHover : Constants.accent


                            Row {
                                anchors.centerIn: parent
                                spacing: 7

                                IconGlyph {
                                    name: "play"
                                    size: 16
                                    color: Constants.accentInk
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.horizontalCenterOffset: 1
                                }
                                Txt {
                                    text: "播放全部"
                                    font.pixelSize: 13
                                    font.weight: Font.DemiBold
                                    color: Constants.accentInk
                                }
                            }

                            HoverHandler { id: playAllHover; cursorShape: Qt.PointingHandCursor }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: Playlists.playAll()
                            }
                        }
                    }
                }
            }
        }

        /* 排序提示条：只在排序模式下出现，说明把手怎么用 */
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: root.reorderMode ? 44 : 0
            visible: height > 0
            radius: Constants.radiusM
            color: Constants.controlHigh
            border.width: 1
            border.color: Constants.line
            clip: true

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 12

                IconGlyph {
                    Layout.preferredWidth: 16
                    name: "dragHandle"
                    size: 16
                    color: Constants.accent
                }

                Txt {
                    text: "按住每行左侧的把手上下拖动，调整播放顺序"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkMuted
                }

                Item { Layout.fillWidth: true }
            }
        }

        /* 批量操作条：只在选择模式下出现 */
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: root.selectionMode ? 52 : 0
            visible: height > 0
            radius: Constants.radiusM
            color: Constants.controlHigh
            border.width: 1
            border.color: Constants.line
            clip: true

            Behavior on Layout.preferredHeight {
                NumberAnimation { duration: 140; easing.type: Easing.OutCubic }
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 12

                Txt {
                    text: "已选 " + trackTable.selectedCount + " 首"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.ink
                }

                Item { Layout.fillWidth: true }

                Rectangle {
                    Layout.preferredWidth: 74
                    Layout.preferredHeight: 30
                    radius: Constants.radiusS + 2
                    color: allSelHover.hovered ? Constants.glassFillHover : Constants.glassFill
                    border.width: 1
                    border.color: Constants.line

                    Txt {
                        anchors.centerIn: parent
                        text: "全选"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.ink
                    }

                    HoverHandler { id: allSelHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: trackTable.selectAll()
                    }
                }

                Rectangle {
                    Layout.preferredWidth: 88
                    Layout.preferredHeight: 30
                    radius: Constants.radiusS + 2
                    color: batchAddHover.hovered ? Constants.glassFillHover : Constants.glassFill
                    border.width: 1
                    border.color: Constants.line
                    enabled: trackTable.selectedCount > 0

                    Txt {
                        anchors.centerIn: parent
                        text: "加入歌单"
                        font.pixelSize: Constants.fsSmall
                        color: enabled ? Constants.ink : Constants.inkFaint
                    }

                    HoverHandler { id: batchAddHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        enabled: trackTable.selectedCount > 0
                        onClicked: root.pickerRequested(trackTable.selectedIdList())
                    }
                }

                Rectangle {
                    Layout.preferredWidth: 78
                    Layout.preferredHeight: 30
                    radius: Constants.radiusS + 2
                    color: trackTable.selectedCount > 0
                           ? (batchDelHover.hovered ? Constants.dangerHover : Constants.danger)
                           : Constants.controlHigh
                    border.width: 1
                    border.color: trackTable.selectedCount > 0 ? "transparent" : Constants.line

                    Txt {
                        anchors.centerIn: parent
                        text: "移除"
                        font.pixelSize: Constants.fsSmall
                        font.weight: Font.DemiBold
                        color: trackTable.selectedCount > 0 ? Constants.accentInk : Constants.inkFaint
                    }

                    HoverHandler { id: batchDelHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        enabled: trackTable.selectedCount > 0
                        onClicked: {
                            const ids = trackTable.selectedIdList();
                            for (let i = 0; i < ids.length; ++i)
                                Playlists.removeTrack(root.playlistId, ids[i]);
                            trackTable.clearSelection();
                            root.selectionMode = false;
                        }
                    }
                }
            }
        }

        TrackTable {
            id: trackTable
            Layout.fillWidth: true
            Layout.fillHeight: true
            trackModel: Playlists.tracks
            rowCount: Playlists.tracks.count
            bottomInset: Constants.playerHeight
            scrollBarBottomMargin: Constants.playerHeight - Constants.pagePadding + 6
            emptyHint: "这个歌单还没有曲目"
            selectionMode: root.selectionMode
            /* 歌单顺序由用户自己定，音乐库不行 */
            reorderMode: root.reorderMode

            onMoveRequested: function(from, to) { Playlists.moveTrack(from, to) }
            onPlayRequested: function(index) { Playlists.playTrack(index) }
            onMenuRequested: function(index, posX, posY) {
                var row = Playlists.tracks.trackAtRow(index);
                if (!row || !row.trackId)
                    return;

                var items = [];
                if (Playlists.currentIsIndependent) {
                    items.push({ label: "下一首播放", action: function() { Playlists.enqueueNext(row.trackId); } });
                    items.push({ label: "在线检索音乐信息…", action: function() {
                        root.metadataSearchRequested(row.trackId, row);
                    } });

                    if (row.libraryId && row.libraryId > 0) {
                        /* 已加入音乐库：用音乐库曲目 id 加入库内歌单，独立歌单本身不接收引用 */
                        items.push({
                            label: "加入歌单…",
                            action: function() { root.pickerRequested([row.libraryId]); }
                        });
                    } else {
                        items.push({ label: "加入音乐库", action: function() { Playlists.addTrackToLibrary(row.trackId); } });
                    }

                    items.push({ label: "属性", action: function() { root.propertiesRequested(row.trackId); } });
                } else {
                    var liked = Playlists.isLiked(row.trackId);
                    items = [
                        { label: "下一首播放", action: function() { Playback.enqueueNext(row.trackId); } },
                        { label: liked ? "取消收藏" : "收藏到我喜欢的音乐",
                      action: function() { Playlists.toggleLike(row.trackId); } }
                    ];
                    items.push({ label: "在线检索音乐信息…", action: function() {
                        root.metadataSearchRequested(row.trackId, row);
                    } });

                    /* 主机与格式各自声明自己能做什么，界面不需要认识任何具体能力 */
                    var extraActions = Plugins.trackActions(row.trackId);
                    for (var ai = 0; ai < extraActions.length; ++ai) {
                        (function(a) {
                            items.push({
                                label: a.label,
                                enabled: a.enabled,
                                danger: a.danger,
                                action: function() { Plugins.runTrackAction(row.trackId, a.id); }
                            });
                        })(extraActions[ai]);
                    }

                    items.push({
                        label: "加入其他歌单…",
                        action: function() { root.pickerRequested([row.trackId]); }
                    });

                    items.push({ label: "属性", action: function() { root.propertiesRequested(row.trackId); } });

                    items.push({ label: "从歌单移除", danger: true, action: function() {
                        Playlists.removeTrack(root.playlistId, row.trackId);
                    } });
                }

                root.menuRequested(items, posX, posY);
            }
        }
    }

    ConfirmDialog {
        id: confirm
        parent: root.overlayHost ? root.overlayHost : root
        confirmText: "删除"
        onConfirmed: {
            Playlists.remove(root.playlistId);
            root.back();
        }
    }

    /* 独立歌单转常规歌单：导入曲目并原地改类型，不删目录与独立数据库 */
    ConfirmDialog {
        id: convertConfirm
        parent: root.overlayHost ? root.overlayHost : root
        title: "导入为常规歌单"
        confirmText: "导入"
        danger: false
        onConfirmed: Playlists.importIndependentAsRegular(root.playlistId)
    }

    /* 常规歌单导出为独立歌单：选择目标目录，只写文件，不在播放器里新增歌单 */
    FolderDialog {
        id: exportFolderDialog
        title: "选择导出为独立歌单的目录"
        onAccepted: Playlists.exportAsIndependent(root.playlistId, selectedFolder)
    }

    /* 独立歌单清理数据库：二次确认后删除全部不可用缓存行 */
    ConfirmDialog {
        id: cleanDbConfirm
        parent: root.overlayHost ? root.overlayHost : root
        title: "清理独立歌单数据库"
        message: "将永久删除 " + Playlists.currentUnavailableCount
            + " 条不可用记录及其缓存的元数据与封面。已失效的记录被清理后不会自动复活；目录里的音频文件不受影响。"
        confirmText: "清理"
        onConfirmed: Playlists.cleanCurrentUnavailable()
    }
}
