import QtQuick
import QtQuick.Layouts
import SwizuPlayer

/*! 歌单详情：曲目均来自数据库引用 */
Item {
    id: root

    property int playlistId: -1

    signal menuRequested(var items, real sceneX, real sceneY)
    /*! 请求打开挑歌单弹窗 */
    signal pickerRequested(var trackIds)

    signal back()

    /*! 多选模式：默认关着，勾选只服务于批量操作 */
    property bool selectionMode: false
    /*! 排序模式：默认关着，开启后每行左侧显出把手，拖它调整顺序 */
    property bool reorderMode: false

    /*! 该歌单的音量均衡是否开启。库里的状态不是属性，改完要主动回查 */
    property bool loudnessOn: false

    function refreshLoudness() {
        loudnessOn = playlistId > 0 && App.playlistLoudnessEnabled(playlistId);
    }

    onPlaylistIdChanged: refreshLoudness()
    Component.onCompleted: refreshLoudness()

    LoudnessDialog {
        id: loudnessDialog
        anchors.fill: parent
        onClosed: root.refreshLoudness()
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Constants.pagePadding
        spacing: 20

        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 30

            /* 返回区的点击范围跟着文字走，别占满整行——右边还要放均衡入口 */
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

            Rectangle {
                id: selectBtn

                anchors.right: loudBtn.left
                anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                width: 74
                height: 30
                radius: Constants.radiusS + 2
                color: selectHover.hovered ? Constants.surfaceHover : Constants.surfaceHigh
                border.width: 1
                border.color: Constants.line

                Txt {
                    anchors.centerIn: parent
                    text: root.selectionMode ? "取消" : "选择"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.ink
                }

                HoverHandler { id: selectHover; cursorShape: Qt.PointingHandCursor }
                MouseArea {
                    anchors.fill: parent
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
            }

            Rectangle {
                id: reorderBtn

                anchors.right: selectBtn.left
                anchors.rightMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                width: 74
                height: 30
                radius: Constants.radiusS + 2
                color: reorderHover.hovered ? Constants.surfaceHover : Constants.surfaceHigh
                border.width: 1
                border.color: root.reorderMode ? Constants.accent : Constants.line

                Txt {
                    anchors.centerIn: parent
                    text: root.reorderMode ? "完成" : "排序"
                    font.pixelSize: Constants.fsSmall
                    color: root.reorderMode ? Constants.accent : Constants.ink
                }

                HoverHandler { id: reorderHover; cursorShape: Qt.PointingHandCursor }
                MouseArea {
                    anchors.fill: parent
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
            }

            Rectangle {
                id: loudBtn

                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: 92
                height: 30
                radius: Constants.radiusS + 2
                color: loudHover.hovered ? Constants.surfaceHover : Constants.surfaceHigh
                border.width: 1
                border.color: Constants.line

                RowLayout {
                    anchors.centerIn: parent
                    spacing: 6

                    /* 只有一个点：实心表示开着，空心表示没开 */
                    Rectangle {
                        Layout.preferredWidth: 7
                        Layout.preferredHeight: 7
                        radius: 3.5
                        color: root.loudnessOn ? Constants.accent : "transparent"
                        border.width: 1
                        border.color: root.loudnessOn ? Constants.accent : Constants.inkFaint
                    }

                    Txt {
                        text: "音量均衡"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.ink
                    }
                }

                HoverHandler { id: loudHover; cursorShape: Qt.PointingHandCursor }
                MouseArea {
                    anchors.fill: parent
                    onClicked: loudnessDialog.openFor(root.playlistId, App.currentPlaylistName)
                }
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
                    source: App.currentPlaylistCover
                }

                Column {
                    width: parent.width - 172
                    height: parent.height
                    spacing: 10

                    Row {
                        width: parent.width
                        spacing: 10

                        Txt {
                            text: App.currentPlaylistName
                            font.pixelSize: 28
                            font.weight: Font.DemiBold
                            width: parent.width - 34
                        }

                        Item {
                            width: 26
                            height: 26
                            anchors.verticalCenter: parent.verticalCenter
                            visible: !App.currentPlaylistIsSystem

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
                                    root.menuRequested([
                                        { label: "重命名歌单", action: function() {
                                            prompt.value = App.currentPlaylistName;
                                            prompt.open();
                                        } },
                                        { label: "删除歌单", danger: true, action: function() {
                                            confirm.title = "删除歌单";
                                            confirm.message = "《" + App.currentPlaylistName + "》将被删除，其中的曲目仍保留在音乐库。";
                                            confirm.opened = true;
                                        } }
                                    ], p.x, p.y);
                                }
                            }
                        }
                    }

                    Txt {
                        text: App.playlistTracks.count + " 首曲目"
                        font.pixelSize: Constants.fsBody
                        color: Constants.inkMuted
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
                                    color: "#FFFFFF"
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.horizontalCenterOffset: 1
                                }
                                Txt {
                                    text: "播放全部"
                                    font.pixelSize: 13
                                    font.weight: Font.DemiBold
                                    color: "#FFFFFF"
                                }
                            }

                            HoverHandler { id: playAllHover; cursorShape: Qt.PointingHandCursor }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: App.playPlaylistTrack(0)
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
            color: Constants.surfaceHigh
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
            color: Constants.surfaceHigh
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
                    color: allSelHover.hovered ? Constants.surfaceHover : Constants.surface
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
                    color: batchAddHover.hovered ? Constants.surfaceHover : Constants.surface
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
                           ? (batchDelHover.hovered ? "#C81E44" : Constants.danger)
                           : Constants.surfaceHigh
                    border.width: 1
                    border.color: trackTable.selectedCount > 0 ? "transparent" : Constants.line

                    Txt {
                        anchors.centerIn: parent
                        text: "移除"
                        font.pixelSize: Constants.fsSmall
                        font.weight: Font.DemiBold
                        color: trackTable.selectedCount > 0 ? "#FFFFFF" : Constants.inkFaint
                    }

                    HoverHandler { id: batchDelHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        enabled: trackTable.selectedCount > 0
                        onClicked: {
                            const ids = trackTable.selectedIdList();
                            for (let i = 0; i < ids.length; ++i)
                                App.removeTrackFromPlaylist(root.playlistId, ids[i]);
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
            trackModel: App.playlistTracks
            rowCount: App.playlistTracks.count
            bottomInset: Constants.playerHeight
            emptyHint: "这个歌单还没有曲目"
            selectionMode: root.selectionMode
            /* 歌单顺序由用户自己定，音乐库不行 */
            reorderMode: root.reorderMode

            onMoveRequested: function(from, to) { App.movePlaylistTrack(from, to) }
            onPlayRequested: function(index) { App.playPlaylistTrack(index) }
            onMenuRequested: function(index, posX, posY) {
                var row = App.playlistTracks.trackAtRow(index);
                if (!row || !row.trackId)
                    return;
                var liked = App.isLiked(row.trackId);
                var items = [
                    { label: "下一首播放", action: function() { App.enqueueNext(row.trackId); } },
                    { label: liked ? "取消收藏" : "收藏到我喜欢的音乐",
                      action: function() { App.toggleLike(row.trackId); } }
                ];

                /* 主机与格式各自声明自己能做什么，界面不需要认识任何具体能力 */
                var extraActions = App.trackActions(row.trackId);
                for (var ai = 0; ai < extraActions.length; ++ai) {
                    (function(a) {
                        items.push({
                            label: a.label,
                            enabled: a.enabled,
                            danger: a.danger,
                            action: function() { App.runTrackAction(row.trackId, a.id); }
                        });
                    })(extraActions[ai]);
                }

                items.push({
                    label: "加入其他歌单…",
                    action: function() { root.pickerRequested([row.trackId]); }
                });

                items.push({ label: "从歌单移除", danger: true, action: function() {
                    App.removeTrackFromPlaylist(root.playlistId, row.trackId);
                } });

                root.menuRequested(items, posX, posY);
            }
        }
    }

    PromptDialog {
        id: prompt
        title: "重命名歌单"
        confirmText: "保存"
        onAccepted: function(text) { App.renamePlaylist(root.playlistId, text); }
    }

    ConfirmDialog {
        id: confirm
        confirmText: "删除"
        onConfirmed: {
            App.deletePlaylist(root.playlistId);
            root.back();
        }
    }
}
