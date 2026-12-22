import QtQuick
import QtQuick.Window
import SwizuPlayer

/*! 曲目表格：表头 + 可滚动行，播放中行高亮并显示均衡器动画 */
Item {
    id: root

    property var trackModel: null
    property int rowCount: trackModel ? trackModel.count : 0
    property bool showAlbum: true
    /*! 独立歌单曲目不属于音乐库，没有「喜欢」入口 */
    property bool showLike: true
    property real bottomInset: 0
    /*! 滚动条轨道底端距表格底边的距离，用来避开压在页面底部的播放条。 */
    property real scrollBarBottomMargin: 6
    property string emptyHint: "没有匹配的曲目"
    property string playingPath: Player ? Player.sourceFile : ""

    /*! 多选模式。关闭时单击只表示"我要放这一首"，不产生选择集，
        因此批量操作栏不会因为点了一首歌就冒出来把列表顶下去。 */
    property bool selectionMode: false

    /*! 排序模式。只有歌单里有意义——音乐库的顺序是固定的，
        队列的顺序由播放逻辑决定，都不该被手动改。

        单独开一个模式而不是随时可拖：拖拽和滚动抢的是同一个手势，
        没有明确入口的话，用户既不知道该能拖，也容易误触。 */
    property bool reorderMode: false

    /*! 拖动时内容的挂载点。

        必须挂到窗口级，不能留在行里：行在 ListView 中会被重排，父级一动
        子项跟着平移，累计起来就飞了。挂到窗口根之后，它的坐标与世界无关，
        重排、滚动都影响不到它，拖出列表边界也不会被 clip 裁掉。 */
    readonly property Item dragLayer: Window.window ? Window.window.contentItem : null

    /* 选择集：以曲目 id 为键 */
    property var selectedIds: ({})
    property int anchorRow: -1
    readonly property int selectedCount: Object.keys(selectedIds).length

    signal selectionChanged()

    Component.onCompleted: console.log("[perf] TrackTable completed", Date.now())

    Timer {
        interval: 500
        repeat: false
        running: true
        onTriggered: console.log("[perf] TrackTable delegates", listView.contentItem.children.length,
                                 "height", listView.height, "count", listView.count)
    }

    /* 退出多选模式即丢弃选择，两个状态不会各自残留 */
    onSelectionModeChanged: {
        if (!selectionMode)
            clearSelection();
    }

    function isSelected(trackId) {
        return selectedIds[trackId] === true;
    }

    function clearSelection() {
        selectedIds = ({});
        anchorRow = -1;
        selectionChanged();
    }

    function selectAll() {
        var s = ({});
        for (var i = 0; i < rowCount; ++i) {
            var t = trackModel.trackAtRow(i);
            if (t && t.trackId)
                s[t.trackId] = true;
        }
        selectedIds = s;
        selectionChanged();
    }

    function selectedIdList() {
        var out = [];
        for (var k in selectedIds)
            if (selectedIds[k])
                out.push(Number(k));
        return out;
    }

    function handleRowClick(trackId, index, modifiers) {
        /* 普通模式下单击什么也不改：选中是为了批量操作，不是为了点歌 */
        if (!selectionMode)
            return;

        var s = ({});
        if (modifiers & Qt.ShiftModifier && anchorRow >= 0) {
            /* 区间选择：从锚点到当前行整段选上，锚点本身不动 */
            var from = Math.min(anchorRow, index);
            var to = Math.max(anchorRow, index);
            for (var i = from; i <= to; ++i) {
                var t = trackModel.trackAtRow(i);
                if (t && t.trackId)
                    s[t.trackId] = true;
            }
        } else {
            /* 多选模式下单击就是切换，不需要按 Ctrl */
            for (var k in selectedIds)
                s[k] = selectedIds[k];
            if (s[trackId])
                delete s[trackId];
            else
                s[trackId] = true;
            anchorRow = index;
        }
        selectedIds = s;
        selectionChanged();
    }

    signal playRequested(int index)
    signal editRequested(int index)
    signal menuRequested(int index, real posX, real posY)
    /*! 用户把第 from 行拖到了第 to 行。只在松手时发一次。 */
    signal moveRequested(int from, int to)

    /* 内容区宽度：扣掉右侧滚动条条带，列宽与行宽都以此为准 */
    readonly property real contentWidth: Math.max(0, width - 10)

    readonly property real colIndex: 46
    readonly property real colAlbum: showAlbum ? 176 : 0
    readonly property real colDur: 66
    readonly property real colAct: 78
    readonly property real titleWidth: Math.max(160,
                                               contentWidth - colIndex - colDur - colAct
                                               - (showAlbum ? colAlbum : 0) - 16)
    readonly property bool playingNow: Player ? Player.playing : false

    Column {
        anchors.fill: parent
        spacing: 0

        /* ── 表头 ───────────────────────────── */
        Item {
            width: root.contentWidth
            height: 34

            Row {
                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 10

                Txt {
                    width: root.colIndex
                    text: "#"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkFaint
                    horizontalAlignment: Text.AlignLeft
                }
                Txt {
                    width: root.titleWidth
                    text: "标题"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkFaint
                }
                Txt {
                    width: root.colAlbum
                    visible: root.showAlbum
                    text: "专辑"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkFaint
                }
                Txt {
                    width: root.colDur
                    text: "时长"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkFaint
                    horizontalAlignment: Text.AlignRight
                }
                Item { width: root.colAct; height: 1 }
            }
        }

        /* ── 行列表 ─────────────────────────── */
        ListView {
            id: listView
            /* 留出滚动条条带，避免行背景被压在滚动条下面 */
            width: root.contentWidth
            height: Math.max(0, parent.height - 34)
            rightMargin: 12
            clip: true
            spacing: 2
            boundsBehavior: Flickable.StopAtBounds
            model: root.trackModel
            onCountChanged: console.log("[perf] TrackTable listView count", count, Date.now())

            /* 列表末尾补一段等于播放条高度的空位，让最后一行能滚到播放条上方。
               这段空间只属于内容末尾，不常驻占用列表高度。 */
            footer: Item {
                width: listView.width
                height: root.rowCount > 0 ? root.bottomInset : 0
            }

            /* 补位完全交给视图。拖动过程中每跨过一行就调用一次模型移动，
               行是真换位，displaced 从这里起播，不需要任何手算偏移。 */
            displaced: Transition {
                NumberAnimation { properties: "x,y"; duration: 180; easing.type: Easing.OutCubic }
            }
            moveDisplaced: Transition {
                NumberAnimation { properties: "x,y"; duration: 180; easing.type: Easing.OutCubic }
            }

            delegate: DraggableItem {
                /* 拖动层挂到窗口根：拖出列表边界也不会被裁，重排与滚动都够不着它。
                拖起来的换位只在松手时发一次，拖动全程不动数据。 */
                draggedItemParent: root.dragLayer
                dragEnabled: root.reorderMode && !root.selectionMode
                onMoveItemRequested: function(from, to) { root.moveRequested(from, to) }

                Rectangle {
                    id: rowItem

                    width: listView.width
                    height: 56
                    radius: Constants.radiusM

                    readonly property bool isCurrent: (model.path !== undefined) && model.path === root.playingPath
                    readonly property bool hovered: rowHover.hovered

                    readonly property bool picked: root.isSelected(model.trackId)

                    color: picked ? Constants.accentSoft
                    : (isCurrent ? Constants.accentSoft
                        : (hovered ? Constants.controlHigh
                            : Constants.transparentOf(Constants.controlHigh)))

                    Behavior on color {
                        enabled: !Constants.suppressColorAnimation
                        ColorAnimation { duration: 110 }
                    }

                    /* 内容容器。拖动由外层 DraggableItem 负责，这里只负责把内容包起来。 */
                    Item {
                        id: dragContent
                        width: rowItem.width
                        height: rowItem.height

                        Rectangle {
                            width: 2
                            height: parent.height - 16
                            radius: 1
                            anchors.left: parent.left
                            anchors.leftMargin: 2
                            anchors.verticalCenter: parent.verticalCenter
                            color: Constants.accent
                            visible: rowItem.picked
                        }


                        MouseArea {
                            anchors.fill: parent
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            onClicked: function(mouse) {
                                if (mouse.button === Qt.RightButton) {
                                    var p = mapToItem(null, mouse.x, mouse.y);
                                    root.menuRequested(index, p.x, p.y);
                                } else {
                                    root.handleRowClick(model.trackId, index, mouse.modifiers);
                                }
                            }
                            onDoubleClicked: function(mouse) {
                                if (mouse.button === Qt.LeftButton && !root.selectionMode)
                                    root.playRequested(index);
                            }
                        }

                        Row {
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 10

                            /* 序号 / 播放态 */
                            Item {
                                width: root.colIndex
                                height: parent.height

                                Txt {
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: (index + 1 < 10 ? "0" : "") + (index + 1)
                                    font.pixelSize: Constants.fsSmall
                                    color: rowItem.hovered ? Constants.inkMuted : Constants.inkFaint
                                    visible: !rowItem.isCurrent && !root.reorderMode
                                }

                                /* 排序模式下序号让位给把手：图标本身就是"这里能拖"的提示 */
                                IconGlyph {
                                    anchors.centerIn: parent
                                    name: "dragHandle"
                                    size: 16
                                    color: root.reorderMode ? Constants.accent : Constants.inkFaint
                                    visible: root.reorderMode && !rowItem.isCurrent
                                }

                                /* 多选模式下这一格显示序号，不暗示"点一下就播" */
                                IconGlyph {
                                    anchors.centerIn: parent
                                    name: "play"
                                    size: 14
                                    color: Constants.ink
                                    /* 排序模式下这一格归把手，播放图标让位，否则两层图标叠在一起 */
                                    visible: rowItem.hovered && !rowItem.isCurrent
                                    && !root.selectionMode && !root.reorderMode
                                    opacity: 0.8
                                }

                                Row {
                                    id: eqRow
                                    anchors.centerIn: parent
                                    spacing: 2
                                    visible: rowItem.isCurrent

                                    Repeater {
                                        model: 3

                                        Item {
                                            width: 3
                                            height: 14

                                            Rectangle {
                                                id: eqBar
                                                width: 3
                                                radius: 1.5
                                                color: Constants.accentAlt
                                                anchors.bottom: parent.bottom
                                                height: 4

                                                SequentialAnimation {
                                                    running: eqRow.visible && root.playingNow
                                                    loops: Animation.Infinite

                                                    NumberAnimation {
                                                        target: eqBar
                                                        property: "height"
                                                        to: 13
                                                        duration: 320 + index * 120
                                                        easing.type: Easing.InOutSine
                                                    }
                                                    NumberAnimation {
                                                        target: eqBar
                                                        property: "height"
                                                        to: 4
                                                        duration: 320 + index * 120
                                                        easing.type: Easing.InOutSine
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }

                            /* 标题 + 封面 */
                            Item {
                                width: root.titleWidth
                                height: parent.height

                                Row {
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.left: parent.left
                                    spacing: 12

                                    AlbumArt {
                                        width: 38
                                        height: 38
                                        radius: Constants.radiusS + 2
                                        source: model.coverPath || Constants.coverPlaceholder
                                        anchors.verticalCenter: parent.verticalCenter
                                    }

                                    Column {
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: root.titleWidth - 50
                                        spacing: 2

                                        Txt {
                                            text: model.title
                                            width: parent.width
                                            font.pixelSize: 14
                                            font.weight: rowItem.isCurrent ? Font.DemiBold : Font.Normal
                                            color: rowItem.isCurrent ? Constants.accent : Constants.ink
                                        }

                                        Txt {
                                            text: model.artist
                                            width: parent.width
                                            font.pixelSize: Constants.fsSmall
                                            color: Constants.inkFaint
                                        }
                                    }
                                }
                            }

                            /* 专辑 */
                            Txt {
                                width: root.colAlbum
                                height: parent.height
                                visible: root.showAlbum
                                text: model.album
                                font.pixelSize: Constants.fsSmall
                                color: Constants.inkMuted
                            }

                            /* 时长 */
                            Txt {
                                width: root.colDur
                                height: parent.height
                                horizontalAlignment: Text.AlignRight
                                text: model.duration
                                font.pixelSize: Constants.fsSmall
                                color: Constants.inkMuted
                            }

                            /* 操作 */
                            Item {
                                width: root.colAct
                                height: parent.height

                                Row {
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: 6

                                    Item {
                                        id: heartBtn
                                        width: root.showLike ? 26 : 0
                                        height: 26
                                        visible: root.showLike

                                        readonly property bool liked: model.liked !== undefined ? model.liked : false

                                        IconGlyph {
                                            anchors.centerIn: parent
                                            name: heartBtn.liked ? "heart" : "heartOutline"
                                            size: 17
                                            color: heartBtn.liked ? Constants.danger
                                            : (heartHover.hovered ? Constants.ink : Constants.inkFaint)
                                        }

                                        HoverHandler { id: heartHover; cursorShape: Qt.PointingHandCursor }

                                        MouseArea {
                                            anchors.fill: parent
                                            onClicked: Playlists.toggleLike(model.trackId)
                                        }
                                    }

                                    Item {
                                        id: moreBtn
                                        width: 26
                                        height: 26

                                        IconGlyph {
                                            anchors.centerIn: parent
                                            name: "more"
                                            size: 17
                                            color: rowMoreHover.hovered ? Constants.ink : Constants.inkFaint
                                        }

                                        HoverHandler { id: rowMoreHover; cursorShape: Qt.PointingHandCursor }
                                        MouseArea {
                                            anchors.fill: parent
                                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                                            onClicked: function(mouse) {
                                                /* 转到场景坐标，接收方再换算到自己的坐标系 */
                                                var p = mapToItem(null, mouse.x, mouse.y);
                                                root.menuRequested(index, p.x, p.y);
                                            }
                                        }
                                    }
                                }
                            }
                        }

                        HoverHandler { id: rowHover; cursorShape: Qt.PointingHandCursor }
                    }
                }
            }
        }
    }

    /* 滚动条：内容超出时才出现 */
    Item {
        id: scrollBar

        readonly property real trackTop: 34
        readonly property bool needed: listView.contentHeight > listView.height + 1
        readonly property real thumbHeight: Math.max(28, height * listView.height
                                                         / Math.max(1, listView.contentHeight))
        readonly property real maxScroll: Math.max(0, listView.contentHeight - listView.height)

        width: 6
        anchors.right: parent.right
        anchors.rightMargin: 0
        anchors.top: parent.top
        anchors.topMargin: trackTop
        anchors.bottom: parent.bottom
        anchors.bottomMargin: root.scrollBarBottomMargin

        opacity: needed ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 140 } }
        visible: opacity > 0.01

        Rectangle {
            anchors.fill: parent
            radius: width / 2
            color: Constants.lineSoft
        }

        Rectangle {
            id: thumb
            width: parent.width
            radius: width / 2
            height: scrollBar.thumbHeight
            color: barHover.hovered || barArea.pressed ? Constants.inkMuted : Constants.inkFaint

            y: scrollBar.maxScroll > 0
               ? (listView.contentY / scrollBar.maxScroll) * (scrollBar.height - height)
               : 0

        }

        HoverHandler { id: barHover; cursorShape: Qt.PointingHandCursor }

        MouseArea {
            id: barArea
            anchors.fill: parent

            property real pressY: 0
            property real startContentY: 0

            onPressed: function(mouse) {
                if (scrollBar.maxScroll <= 0)
                    return;
                var usable = scrollBar.height - thumb.height;
                if (usable <= 0)
                    return;
                var ratio = Math.max(0, Math.min(1, (mouse.y - thumb.height / 2) / usable));
                listView.contentY = ratio * scrollBar.maxScroll;
                pressY = mouse.y;
                startContentY = listView.contentY;
            }

            onPositionChanged: function(mouse) {
                if (!pressed || scrollBar.maxScroll <= 0)
                    return;
                var usable = scrollBar.height - thumb.height;
                if (usable <= 0)
                    return;
                var delta = (mouse.y - pressY) / usable * scrollBar.maxScroll;
                listView.contentY = Math.max(0, Math.min(scrollBar.maxScroll, startContentY + delta));
            }
        }
    }

    Txt {
        anchors.centerIn: parent
        anchors.verticalCenterOffset: 24
        width: parent.width - 80
        horizontalAlignment: Text.AlignHCenter
        visible: root.rowCount === 0
        text: root.emptyHint
        color: Constants.inkFaint
        font.pixelSize: Constants.fsSmall
    }
}
