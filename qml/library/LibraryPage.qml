import QtQuick
import QtQuick.Layouts
import QtQuick.Dialogs
import SwizuPlayer

/*! 音乐库：本地数据库中的曲目，可按歌曲 / 歌手 / 专辑 / 文件夹查看 */
Item {
    id: root

    /*! 主界面根节点。模态对话框挂到它下面，才能位于可捕获的底层场景之外。 */
    property Item overlayHost: null

    Component.onCompleted: console.log("[perf] LibraryPage completed", Date.now())

    /* 挂出去的对话框不再是本页的子项，页面销毁时手动收走，避免留在浮层上。 */
    Component.onDestruction: {
        if (editor)
            editor.destroy();
        if (confirm)
            confirm.destroy();
    }

    readonly property var model: Library.tracks

    /* 分组维度与枚举值一一对应，Segmented 的下标可以直接当枚举值用 */
    readonly property var groupOptions: ["歌曲", "歌手", "专辑", "文件夹"]

    /*! 正在看分组清单（已选维度但还没点进某一组） */
    readonly property bool showingGroups: Library.group !== Constants.LibraryGroup.None
                                          && !Library.groupOpened

    readonly property string groupIcon: Library.group === Constants.LibraryGroup.Folder ? "folder"
                                      : Library.group === Constants.LibraryGroup.Album  ? "playlist"
                                      : "note"

    /* 菜单交给 MainPlayer 显示，才能盖住播放条等常驻组件 */
    signal menuRequested(var items, real sceneX, real sceneY)
    /*! 查看曲目属性 */
    signal propertiesRequested(int trackId)
    /*! 请求打开在线音乐信息检索 */
    signal metadataSearchRequested(int trackId, var meta)

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Constants.pagePadding
        spacing: 16

        /* ── 标题 · 搜索 · 导入：同一行 ───────────────────────── */
        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            Column {
                Layout.preferredWidth: 132
                Layout.alignment: Qt.AlignVCenter
                spacing: 2

                Txt {
                    text: "音乐库"
                    font.pixelSize: Constants.fsH1
                    font.weight: Font.DemiBold
                    font.letterSpacing: 0.5
                }
                Txt {
                    text: Library.count + " 首本地曲目"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkMuted
                }
            }

            Item { Layout.fillWidth: true }

            Rectangle {
                id: searchBox
                Layout.preferredWidth: 200
                Layout.preferredHeight: 38
                Layout.alignment: Qt.AlignVCenter
                radius: Constants.radiusM
                color: Constants.control
                border.width: 1
                border.color: searchInput.activeFocus ? Constants.accent : Constants.lineSoft

                IconGlyph {
                    id: searchIcon
                    name: "search"
                    size: 16
                    color: searchInput.activeFocus ? Constants.accent : Constants.inkFaint
                    anchors.left: parent.left
                    anchors.leftMargin: 11
                    anchors.verticalCenter: parent.verticalCenter
                }

                TextInput {
                    id: searchInput
                    anchors.left: searchIcon.right
                    anchors.right: parent.right
                    anchors.leftMargin: 8
                    anchors.rightMargin: 11
                    anchors.verticalCenter: parent.verticalCenter
                    height: parent.height
                    verticalAlignment: TextInput.AlignVCenter
                    color: Constants.ink
                    font.family: Constants.fontFamily
                    font.pixelSize: 13
                    selectionColor: Constants.accent
                    selectByMouse: true
                    clip: true
                    onTextChanged: Library.setSearchFilter(text)
                }

                Txt {
                    anchors.left: searchInput.left
                    anchors.right: searchInput.right
                    anchors.verticalCenter: parent.verticalCenter
                    text: "搜索"
                    font.pixelSize: 13
                    color: Constants.inkFaint
                    visible: searchInput.text.length === 0
                }
            }

            Rectangle {
                Layout.preferredWidth: 88
                Layout.preferredHeight: 32
                Layout.alignment: Qt.AlignVCenter
                radius: Constants.radiusS + 2
                color: importHover.hovered ? Constants.accentHover : Constants.accent

                Txt {
                    anchors.centerIn: parent
                    text: "导入文件"
                    font.pixelSize: Constants.fsSmall
                    font.weight: Font.DemiBold
                    color: Constants.accentInk
                }

                HoverHandler { id: importHover; cursorShape: Qt.PointingHandCursor }
                MouseArea {
                    anchors.fill: parent
                    onClicked: {
                        if (Qt.platform.os === "linux") {
                            const urls = NativeDialogs.openFiles("导入音乐文件", "所有文件 (*)");
                            if (urls && urls.length > 0)
                                Library.importFiles(urls);
                            return;
                        }
                        importDialog.open();
                    }
                }
            }

            Rectangle {
                Layout.preferredWidth: 100
                Layout.preferredHeight: 32
                Layout.alignment: Qt.AlignVCenter
                radius: Constants.radiusS + 2
                color: folderHover.hovered ? Constants.controlHover : Constants.controlHigh
                border.width: 1
                border.color: Constants.line

                Txt {
                    anchors.centerIn: parent
                    text: "导入文件夹"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.ink
                }

                HoverHandler { id: folderHover; cursorShape: Qt.PointingHandCursor }
                MouseArea {
                    anchors.fill: parent
                    onClicked: {
                        if (Qt.platform.os === "linux") {
                            const u = NativeDialogs.openDirectory("选择音乐文件夹");
                            if (u && String(u).length > 0)
                                Library.importFolder(u);
                            return;
                        }
                        folderDialog.open();
                    }
                }
            }

            /* 多选是一个显式的模式，不靠"点了就有选择"来隐式进入 */
            Rectangle {
                Layout.preferredWidth: 76
                Layout.preferredHeight: 32
                Layout.alignment: Qt.AlignVCenter
                radius: Constants.radiusS + 2
                color: table.selectionMode
                       ? (multiHover.hovered ? Constants.accentHover : Constants.accent)
                       : (multiHover.hovered ? Constants.controlHover : Constants.controlHigh)
                border.width: table.selectionMode ? 0 : 1
                border.color: Constants.line

                Behavior on color {
                    enabled: !Constants.suppressColorAnimation
                    ColorAnimation { duration: 140 }
                }

                Txt {
                    anchors.centerIn: parent
                    text: table.selectionMode ? "完成" : "多选"
                    font.pixelSize: Constants.fsSmall
                    font.weight: table.selectionMode ? Font.DemiBold : Font.Normal
                    color: table.selectionMode ? Constants.accentInk : Constants.ink
                }

                HoverHandler { id: multiHover; cursorShape: Qt.PointingHandCursor }
                MouseArea {
                    anchors.fill: parent
                    onClicked: table.selectionMode = !table.selectionMode
                }
            }
        }

        /* ── 分类浏览 ─────────────────────────────────────────── */
        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            /* 返回放在最左：点进来之后视线和指针都在左侧，往回走也在左侧。
               它只在进入分组时出现，出现时把内容向右让，不会推开右边的维度切换。 */
            Rectangle {
                visible: Library.groupOpened
                Layout.preferredWidth: backLabel.implicitWidth + 28
                Layout.preferredHeight: 30
                Layout.alignment: Qt.AlignVCenter
                radius: Constants.radiusS + 2
                color: backHover.hovered ? Constants.controlHover : Constants.controlHigh
                border.width: 1
                border.color: Constants.line

                Txt {
                    id: backLabel
                    anchors.centerIn: parent
                    text: "\u2039 " + Library.groupTitle
                    font.pixelSize: Constants.fsSmall
                    color: Constants.ink
                }

                HoverHandler { id: backHover; cursorShape: Qt.PointingHandCursor }
                MouseArea {
                    anchors.fill: parent
                    onClicked: Library.closeGroup()
                }
            }

            Txt {
                Layout.alignment: Qt.AlignVCenter
                text: "正在比对导入音乐特征 " + Math.min(Duplicate.importDone, Duplicate.importTotal)
                      + " / " + Duplicate.importTotal
                      + (Duplicate.importCurrent.length > 0 ? " · " + Duplicate.importCurrent : "")
                font.pixelSize: Constants.fsSmall
                font.weight: Font.DemiBold
                color: Constants.accent
                visible: Duplicate.importMerging
                elide: Text.ElideRight
                Layout.maximumWidth: 420
            }

            Txt {
                Layout.alignment: Qt.AlignVCenter
                text: Library.lastImportSummary
                font.pixelSize: Constants.fsSmall
                color: Constants.inkFaint
                visible: !Duplicate.importMerging && !Library.groupOpened && !table.selectionMode
                       && Library.lastImportSummary.length > 0
            }

            Item { Layout.fillWidth: true }

            /* 维度切换钉在右边：进出分组时它的位置始终不动，
               任何时候都能随手换一个维度看 */
            Segmented {
                Layout.alignment: Qt.AlignVCenter
                options: root.groupOptions
                currentIndex: Library.group
                small: true
                onActivated: function(i) { Library.group = i; }
            }
        }

        /* 批量操作栏：只在多选模式下占位，不随单击出现或消失 */
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            visible: table.selectionMode

            Txt {
                text: table.selectedCount > 0
                      ? "已选 " + table.selectedCount + " 首"
                      : "点选曲目，Shift 可选一段"
                font.pixelSize: Constants.fsSmall
                color: table.selectedCount > 0 ? Constants.ink : Constants.inkFaint
            }

            Item { Layout.fillWidth: true }

            Rectangle {
                width: 78
                height: 30
                radius: Constants.radiusS + 2
                color: selAllHover.hovered ? Constants.controlHover : Constants.controlHigh
                border.width: 1
                border.color: Constants.line

                Txt {
                    anchors.centerIn: parent
                    text: "全选"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.ink
                }

                HoverHandler { id: selAllHover; cursorShape: Qt.PointingHandCursor }
                MouseArea {
                    anchors.fill: parent
                    onClicked: table.selectAll()
                }
            }

            Rectangle {
                width: 78
                height: 30
                radius: Constants.radiusS + 2
                color: selNoneHover.hovered ? Constants.controlHover : Constants.controlHigh
                border.width: 1
                border.color: Constants.line

                Txt {
                    anchors.centerIn: parent
                    text: "取消选择"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.ink
                }

                HoverHandler { id: selNoneHover; cursorShape: Qt.PointingHandCursor }
                MouseArea {
                    anchors.fill: parent
                    onClicked: table.clearSelection()
                }
            }

            /* 文件可能被重新编码、补了标签、整段换掉，重扫一遍把它们认回来 */
            Rectangle {
                width: 92
                height: 30
                radius: Constants.radiusS + 2
                color: refreshHover.hovered ? Constants.controlHover : Constants.controlHigh
                border.width: 1
                border.color: Constants.line

                Txt {
                    anchors.centerIn: parent
                    text: "重读信息"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.ink
                }

                HoverHandler { id: refreshHover; cursorShape: Qt.PointingHandCursor }
                MouseArea {
                    anchors.fill: parent
                    onClicked: {
                        Library.refreshTracks(table.selectedIdList());
                        table.clearSelection();
                    }
                }
            }

            Rectangle {
                id: addToBtn
                width: 88
                height: 30
                radius: Constants.radiusS + 2
                color: addToHover.hovered ? Constants.controlHover : Constants.controlHigh
                border.width: 1
                border.color: Constants.line

                Txt {
                    anchors.centerIn: parent
                    text: "加入歌单"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.ink
                }

                HoverHandler { id: addToHover; cursorShape: Qt.PointingHandCursor }
                MouseArea {
                    anchors.fill: parent
                    onClicked: {
                        root.openPlaylistPicker(table.selectedIdList());
                        table.clearSelection();
                    }
                }
            }

            Rectangle {
                width: 78
                height: 30
                radius: Constants.radiusS + 2
                color: batchDelHover.hovered ? Constants.dangerHover : Constants.danger

                Txt {
                    anchors.centerIn: parent
                    text: "删除"
                    font.pixelSize: Constants.fsSmall
                    font.weight: Font.DemiBold
                    color: Constants.accentInk
                }

                HoverHandler { id: batchDelHover; cursorShape: Qt.PointingHandCursor }
                MouseArea {
                    anchors.fill: parent
                    onClicked: root.askDelete(table.selectedIdList(), "")
                }
            }
        }

        /* ── 内容：分组清单 或 曲目列表 ────────────────────────── */
        LibraryGroupGrid {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: root.showingGroups
            groups: Library.groups
            iconName: root.groupIcon
            onOpened: function(key) { Library.openGroup(key) }
        }

        TrackTable {
            id: table
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !root.showingGroups
            trackModel: root.model
            rowCount: Library.count
            bottomInset: Constants.playerHeight
            /* 页面底边已留出 pagePadding，滚动条只补剩下的播放条高度，再留 6px 间隙。 */
            scrollBarBottomMargin: Constants.playerHeight - Constants.pagePadding + 6
            emptyHint: Library.groupOpened ? "这一组没有曲目" : "库里没有曲目"

            onPlayRequested: function(index) { Library.playTrack(index) }

            onEditRequested: function(index) { root.openEditor(index) }

            onMenuRequested: function(index, posX, posY) {
                var row = Library.tracks.trackAtRow(index);
                if (!row || !row.trackId)
                    return;

                var liked = Playlists.isLiked(row.trackId);
                var items = [
                    { label: "下一首播放", action: function() { Playback.enqueueNext(row.trackId); } },
                    {
                        label: liked ? "取消收藏" : "收藏到我喜欢的音乐",
                        action: function() { Playlists.toggleLike(row.trackId); }
                    },
                    {
                        label: "加入其他歌单…",
                        action: function() { root.openPlaylistPicker([row.trackId]); }
                    }
                ];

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

                items.push({ label: "在线检索音乐信息…", action: function() {
                    root.metadataSearchRequested(row.trackId, row);
                } });
                items.push({ label: "属性", action: function() { root.propertiesRequested(row.trackId); } });
                items.push({ label: "编辑曲目信息", action: function() { root.openEditor(index); } });
                items.push({ label: "从库中删除", danger: true, action: function() {
                    root.askDelete([row.trackId], row.title ? row.title : "");
                } });

                root.menuRequested(items, posX, posY);
            }
        }
    }

    property int editorOpenedId: -1

    property var pendingDeleteIds: []

    function askDelete(ids, title) {
        pendingDeleteIds = ids;
        confirm.title = "删除曲目";
        if (ids.length > 1) {
            confirm.message = "选中的 " + ids.length + " 首曲目将从音乐库中移除，并同时从所有歌单中删除。";
        } else {
            confirm.message = (title.length > 0 ? "《" + title + "》" : "该曲目")
                            + "将从音乐库中移除，并同时从所有歌单中删除。";
        }
        confirm.confirmText = "删除";
        confirm.opened = true;
    }

    /* 挑歌单交给全局弹窗：居中、带封面，不再挤在菜单里 */
    signal pickerRequested(var trackIds)
    function openPlaylistPicker(trackIds) {
        pickerRequested(trackIds);
    }

    function openEditor(index) {
        var row = Library.tracks.trackAtRow(index);
        if (!row || !row.trackId)
            return;
        editorOpenedId = row.trackId;
        editor.meta = Library.trackMeta(row.trackId);
        editor.coverSource = row.coverPath ? row.coverPath : "";
        editor.opened = true;
    }

    EditTrackDialog {
        id: editor
        parent: root.overlayHost ? root.overlayHost : root
        anchors.centerIn: parent
        onSaved: function(title, artist, album) {
            if (editorOpenedId > 0)
                Library.updateTrackMeta(editorOpenedId, title, artist, album);
        }
        onDeleteRequested: {
            if (editorOpenedId > 0)
                root.askDelete([editorOpenedId], editor.meta.title ? editor.meta.title : "");
            editorOpenedId = -1;
        }
        onCoverChanged: function(image) {
            if (editorOpenedId > 0)
                Library.updateTrackCover(editorOpenedId, image);
        }
    }

    ConfirmDialog {
        id: confirm
        parent: root.overlayHost ? root.overlayHost : root
        onConfirmed: {
            if (pendingDeleteIds.length > 0) {
                Library.removeTracks(pendingDeleteIds);
                table.clearSelection();
            }
            pendingDeleteIds = [];
        }
        onCancelled: pendingDeleteIds = []
    }

    FileDialog {
        id: importDialog
        title: "导入音乐文件"
        fileMode: FileDialog.OpenFiles
        /* 不按扩展名筛：能不能导入由文件头判定，改了后缀的文件也得能选进来 */
        nameFilters: ["所有文件 (*)"]
        onAccepted: Library.importFiles(selectedFiles)
    }

    FolderDialog {
        id: folderDialog
        title: "选择音乐文件夹"
        onAccepted: Library.importFolder(selectedFolder)
    }
}
