import QtQuick
import QtQuick.Layouts
import SwizuPlayer

/*! 歌单音量均衡。

    整张歌单量一遍电平，给出一个建议目标响度；用户确认后写入数据库，
    从该歌单起播时叠加在后处理上，音频文件本身不动。

    列表只给概要，点某一行才展开它的波形与单独增益——一屏里同时摆几十条
    波形既看不清也没有意义。 */
Item {
    id: root

    property bool opened: false
    property int playlistId: -1
    property string playlistName: ""
    /*! 界面自己的一份副本，改增益不会去动控制器的数据 */
    property var rows: []
    property real targetLufs: -14.0
    /*! 已经拿到一次结果；之后用户拖滑块就不再被建议值覆盖 */
    property bool hasData: false
    /*! 当前展开的曲目，-1 表示没打开详情层 */
    property int detailIndex: -1
    /*! 打开详情那一刻的增益，取消时用它回滚 */
    property real originalGain: 0
    /*! 与 AppController::LoudnessSort 一致 */
    property int sortMode: 0

    anchors.fill: parent
    visible: opened
    z: 320

    /* 关掉界面时把试听一起收掉，否则它会一直响下去 */
    onVisibleChanged: {
        if (!visible)
            App.stopAudition();
    }

    signal closed()

    function openFor(id, name) {
        playlistId = id;
        playlistName = name;
        rows = [];
        detailIndex = -1;
        hasData = false;
        opened = true;
        App.analyzePlaylistLoudness(id);
    }

    function openDetail(index) {
        if (index < 0 || index >= rows.length)
            return;
        originalGain = rows[index].gainDb;
        detailIndex = index;
    }

    /*! 取消：把这一首改回打开前的值 */
    function cancelDetail() {
        if (detailIndex >= 0 && detailIndex < rows.length)
            setGain(detailIndex, originalGain);
        detailIndex = -1;
    }

    function resetGain() {
        if (detailIndex < 0 || detailIndex >= rows.length)
            return;
        /* 默认值就是当前目标响度下这首该有的增益 */
        setGain(detailIndex, root.targetLufs - rows[detailIndex].lufs);
    }

    /*! 关闭均衡：停用并保留已保存的目标与增益，以后还能再打开 */
    function disableLoudness() {
        App.setPlaylistLoudnessEnabled(root.playlistId, false);
        root.opened = false;
        root.closed();
    }

    /*! 逐曲微调：整份数组换掉，界面才会重算削波标记 */
    function setGain(index, value) {
        const next = rows.slice();
        const item = Object.assign({}, next[index]);
        item.gainDb = value;
        /* 恰好 -1.0 dB 是允许的，越过去才算削波；容差吸收浮点误差 */
        item.clipped = (item.peakDb + value) > -0.9999;
        next[index] = item;
        rows = next;
    }

    function clippedCount() {
        var n = 0;
        for (var i = 0; i < rows.length; ++i)
            if (rows[i].clipped)
                ++n;
        return n;
    }

    Connections {
        target: App

        function onLoudnessReady() {
            if (!root.opened || App.analyzingLoudness)
                return;
            root.rows = App.loudnessRows;
            if (!root.hasData) {
                root.targetLufs = App.suggestedLufs;
                root.hasData = true;
            }
        }
    }

    /* ── 遮罩 ─────────────────────────────── */
    Rectangle {
        anchors.fill: parent
        color: "#B3000000"

        MouseArea {
            anchors.fill: parent
            onClicked: {
                root.opened = false;
                root.closed();
            }
        }

        /* 吃掉滚轮：弹窗开着的时候，背后那个列表不该跟着滚 */
        WheelHandler { }
    }

    /* ── 卡片 ─────────────────────────────── */
    Rectangle {
        anchors.centerIn: parent
        width: Math.min(880, root.width - 64)
        height: Math.min(700, root.height - 64)
        radius: Constants.radiusL
        color: Constants.surface
        border.width: 1
        border.color: Constants.line

        MouseArea { anchors.fill: parent }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 20
            spacing: 12

            /* 标题 */
            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Txt {
                    text: "音量均衡"
                    font.pixelSize: Constants.fsH2
                    font.weight: Font.DemiBold
                }

                Txt {
                    Layout.fillWidth: true
                    text: root.playlistName
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkMuted
                }

                Rectangle {
                    Layout.preferredWidth: 28
                    Layout.preferredHeight: 28
                    radius: 14
                    color: closeHover.hovered ? Constants.surfaceHover : "transparent"

                    IconGlyph {
                        anchors.centerIn: parent
                        name: "close"
                        size: 14
                        color: Constants.inkMuted
                    }

                    HoverHandler { id: closeHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            root.opened = false;
                            root.closed();
                        }
                    }
                }
            }

            /* 响度口径：两种测法各有适合的素材，切换后增益立刻按新口径重算 */
            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Txt {
                    text: "响度口径"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkMuted
                }

                Segmented {
                    options: ["标准", "稀疏补偿"]
                    currentIndex: App.loudnessAlgorithm
                    onActivated: function(i) { App.loudnessAlgorithm = i; }
                }

                /* 两种口径各自适合什么素材，一句话说清就够 */
                Rectangle {
                    id: helpButton
                    Layout.preferredWidth: 20
                    Layout.preferredHeight: 20
                    radius: 10
                    color: helpHover.hovered ? Constants.surfaceHover : "transparent"

                    IconGlyph {
                        anchors.centerIn: parent
                        name: "help"
                        size: 16
                        color: helpHover.hovered ? Constants.ink : Constants.inkFaint
                    }

                    HoverHandler { id: helpHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: helpPopup.visible = !helpPopup.visible
                    }
                }

            }

            /* 整体目标响度 */
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    Txt {
                        text: "目标响度"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkMuted
                    }

                    Rectangle {
                        Layout.preferredWidth: 72
                        Layout.preferredHeight: 28
                        radius: Constants.radiusS + 2
                        color: Constants.surfaceHigh
                        border.width: 1
                        border.color: targetInput.activeFocus ? Constants.accent : Constants.line

                        TextInput {
                            id: targetInput
                            anchors.fill: parent
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                            verticalAlignment: TextInput.AlignVCenter
                            horizontalAlignment: TextInput.AlignRight
                            color: Constants.ink
                            font.family: Constants.fontFamily
                            font.pixelSize: Constants.fsSmall
                            selectByMouse: true
                            text: root.targetLufs.toFixed(1)
                            onEditingFinished: {
                                const v = parseFloat(text);
                                if (!isNaN(v)) {
                                    root.targetLufs = v;
                                    App.previewLoudness(v);
                                }
                            }
                        }
                    }

                    Txt {
                        text: "LUFS"
                        font.pixelSize: Constants.fsTiny
                        color: Constants.inkFaint
                    }

                    Item { Layout.fillWidth: true }

                    Txt {
                        text: "建议 " + App.suggestedLufs.toFixed(1)
                        font.pixelSize: Constants.fsTiny
                        color: Constants.inkFaint
                    }
                }

                /* 自绘滑块：QtQuick.Controls 的原生样式不允许定制 handle / background */
                Item {
                    id: targetSlider
                    Layout.fillWidth: true
                    Layout.preferredHeight: 22

                    readonly property real span: -5 - (-32)
                    readonly property real ratio: Math.max(0, Math.min(1,
                                                        (root.targetLufs + 32) / span))

                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.left: parent.left
                        anchors.right: parent.right
                        height: 3
                        radius: 1.5
                        color: Constants.line

                        Rectangle {
                            width: parent.width * targetSlider.ratio
                            height: parent.height
                            radius: parent.radius
                            color: Constants.accent
                        }
                    }

                    Rectangle {
                        x: targetSlider.ratio * (targetSlider.width - width)
                        anchors.verticalCenter: parent.verticalCenter
                        width: 16
                        height: 16
                        radius: 8
                        color: Constants.surface
                        border.width: 2
                        border.color: Constants.accent
                    }

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor

                        function valueAt(x) {
                            const r = Math.max(0, Math.min(1, x / width));
                            return -32 + r * targetSlider.span;
                        }

                        /* 按 0.5 LU 步进再提交：每次提交都要重算整张歌单的增益 */
                        function commit(x) {
                            const v = Math.round(valueAt(x) * 2) / 2;
                            if (v === root.targetLufs)
                                return;
                            root.targetLufs = v;
                            App.previewLoudness(v);
                        }

                        onPressed: function(mouse) { commit(mouse.x); }
                        onPositionChanged: function(mouse) {
                            if (pressed)
                                commit(mouse.x);
                        }
                    }
                }
            }

            /* 排序方式 + 状态 */
            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Segmented {
                    options: ["默认", "按峰值", "按响度"]
                    currentIndex: root.sortMode
                    small: true
                    onActivated: function(i) {
                        root.sortMode = i;
                        App.setLoudnessSort(i);
                    }
                }

                Item { Layout.fillWidth: true }

                /* 测量进度：整曲解码一遍不便宜，得让人看见还剩多少 */
                RowLayout {
                    Layout.alignment: Qt.AlignVCenter
                    spacing: 8
                    visible: App.analyzingLoudness

                    Rectangle {
                        Layout.preferredWidth: 120
                        Layout.preferredHeight: 3
                        radius: 1.5
                        color: Constants.line

                        Rectangle {
                            width: parent.width * (App.loudnessTotal > 0
                                                   ? Math.min(1, App.loudnessDone / App.loudnessTotal)
                                                   : 0)
                            height: parent.height
                            radius: parent.radius
                            color: Constants.accent

                            Behavior on width {
                                enabled: !Constants.suppressColorAnimation
                                NumberAnimation { duration: 180; easing.type: Easing.OutCubic }
                            }
                        }
                    }

                    Txt {
                        text: App.loudnessDone + " / " + App.loudnessTotal
                        font.pixelSize: Constants.fsTiny
                        color: Constants.inkMuted
                    }
                }

                Txt {
                    visible: !App.analyzingLoudness && root.clippedCount() > 0
                    text: root.clippedCount() + " 首在当前目标下会削波"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.danger
                }
            }

            /* ── 曲目列表（概要） ───────────────── */
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 140
                radius: Constants.radiusM
                color: Constants.bgDeep
                border.width: 1
                border.color: Constants.lineSoft

                ListView {
                    id: list
                    anchors.fill: parent
                    anchors.margins: 6
                    /* 右边留出滚动条的位置，别让行背景压在它下面 */
                    anchors.rightMargin: 12
                    clip: true
                    spacing: 2
                    model: root.rows
                    boundsBehavior: Flickable.StopAtBounds

                    delegate: Rectangle {
                        id: rowItem

                        readonly property bool expanded: index === root.detailIndex

                        width: ListView.view.width
                        height: 44
                        radius: Constants.radiusS
                        color: modelData.clipped
                               ? Qt.rgba(Constants.danger.r, Constants.danger.g, Constants.danger.b, 0.12)
                               : (expanded ? Constants.surfaceHigh
                                           : (rowHover.hovered ? Constants.surfaceHigh : "transparent"))

                        HoverHandler { id: rowHover; cursorShape: Qt.PointingHandCursor }

                        /* 整行点击先声明，行内的按钮才能压在它上面接住自己的点击 */
                        MouseArea {
                            anchors.fill: parent
                            onClicked: root.openDetail(index)
                        }

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 10
                            anchors.rightMargin: 10
                            spacing: 10

                            AlbumArt {
                                Layout.preferredWidth: 30
                                Layout.preferredHeight: 30
                                radius: Constants.radiusS
                                source: modelData.coverPath || "covers/cover_placeholder.png"
                            }

                            IconGlyph {
                                Layout.preferredWidth: 14
                                name: "info"
                                size: 14
                                color: Constants.danger
                                visible: modelData.clipped
                            }

                            Txt {
                                Layout.fillWidth: true
                                text: modelData.title
                                font.pixelSize: Constants.fsSmall
                                color: modelData.clipped ? Constants.danger : Constants.ink
                            }

                            Txt {
                                Layout.preferredWidth: 74
                                horizontalAlignment: Text.AlignRight
                                text: "峰 " + modelData.peakDb.toFixed(1)
                                font.pixelSize: Constants.fsTiny
                                color: Constants.inkFaint
                            }

                            Txt {
                                Layout.preferredWidth: 74
                                horizontalAlignment: Text.AlignRight
                                text: "响 " + modelData.lufs.toFixed(1)
                                font.pixelSize: Constants.fsTiny
                                color: Constants.inkFaint
                            }

                            Txt {
                                Layout.preferredWidth: 68
                                horizontalAlignment: Text.AlignRight
                                text: (modelData.gainDb >= 0 ? "+" : "") + modelData.gainDb.toFixed(1) + " dB"
                                font.pixelSize: Constants.fsTiny
                                color: modelData.clipped ? Constants.danger : Constants.inkMuted
                            }

                            Rectangle {
                                Layout.preferredWidth: 24
                                Layout.preferredHeight: 24
                                radius: 12
                                color: auditionHover.hovered ? Constants.surfaceHover : "transparent"

                                /* 正在试听的就是这一首时，按钮变成中止 */
                                readonly property bool auditioning:
                                    App.auditionTrackId === modelData.trackId

                                IconGlyph {
                                    anchors.centerIn: parent
                                    name: parent.auditioning ? "stop" : "play"
                                    size: 12
                                    color: parent.auditioning ? Constants.accent : Constants.inkMuted
                                }

                                HoverHandler { id: auditionHover; cursorShape: Qt.PointingHandCursor }
                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: App.auditionTrack(modelData.trackId, modelData.gainDb)
                                }
                            }

                            IconGlyph {
                                Layout.preferredWidth: 12
                                name: "arrowDown"
                                size: 12
                                color: Constants.inkFaint
                                rotation: expanded ? 180 : 0
                            }
                        }
                    }
                }

                Txt {
                    anchors.centerIn: parent
                    visible: root.rows.length === 0 && !App.analyzingLoudness
                    text: "这个歌单没有可测量的曲目"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkFaint
                }

                /* 滚动条：内容超出时才出现 */
                Item {
                    id: scrollBar

                    readonly property bool needed: list.contentHeight > list.height + 1
                    readonly property real thumbHeight: Math.max(24, height * list.height
                                                                 / Math.max(1, list.contentHeight))
                    readonly property real maxScroll: Math.max(0, list.contentHeight - list.height)

                    width: 6
                    anchors.right: parent.right
                    anchors.rightMargin: 3
                    anchors.top: parent.top
                    anchors.topMargin: 6
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 6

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
                        color: barHover.hovered || barArea.pressed ? Constants.inkMuted
                                                                  : Constants.inkFaint
                        y: scrollBar.maxScroll > 0
                           ? (list.contentY / scrollBar.maxScroll) * (scrollBar.height - height)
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
                            const usable = scrollBar.height - thumb.height;
                            if (usable <= 0)
                                return;
                            const ratio = Math.max(0, Math.min(1, (mouse.y - thumb.height / 2) / usable));
                            list.contentY = ratio * scrollBar.maxScroll;
                            pressY = mouse.y;
                            startContentY = list.contentY;
                        }

                        onPositionChanged: function(mouse) {
                            if (!pressed || scrollBar.maxScroll <= 0)
                                return;
                            const usable = scrollBar.height - thumb.height;
                            if (usable <= 0)
                                return;
                            const delta = (mouse.y - pressY) / usable * scrollBar.maxScroll;
                            list.contentY = Math.max(0, Math.min(scrollBar.maxScroll, startContentY + delta));
                        }
                    }
                }
            }

            /* ── 底部 ─────────────────────────── */
            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Rectangle {
                    Layout.preferredWidth: 116
                    Layout.preferredHeight: 32
                    radius: Constants.radiusS + 2
                    color: revertHover.hovered ? Constants.surfaceHover : Constants.surfaceHigh
                    border.width: 1
                    border.color: Constants.line

                    Txt {
                        anchors.centerIn: parent
                        text: "关闭音量均衡"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.ink
                    }

                    HoverHandler { id: revertHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: root.disableLoudness()
                    }
                }

                Txt {
                    Layout.fillWidth: true
                    text: "点一行展开波形与单曲增益"
                    font.pixelSize: Constants.fsTiny
                    color: Constants.inkFaint
                }

                Rectangle {
                    Layout.preferredWidth: 78
                    Layout.preferredHeight: 32
                    radius: Constants.radiusS + 2
                    color: cancelHover.hovered ? Constants.surfaceHover : Constants.surfaceHigh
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
                        onClicked: {
                            root.opened = false;
                            root.closed();
                        }
                    }
                }

                Rectangle {
                    Layout.preferredWidth: 116
                    Layout.preferredHeight: 32
                    radius: Constants.radiusS + 2
                    opacity: root.rows.length > 0 ? 1.0 : 0.45
                    color: saveHover.hovered ? Constants.accentHover : Constants.accent

                    Txt {
                        anchors.centerIn: parent
                        text: "保存并启用"
                        font.pixelSize: Constants.fsSmall
                        font.weight: Font.DemiBold
                        color: "#FFFFFF"
                    }

                    HoverHandler { id: saveHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        enabled: root.rows.length > 0
                        onClicked: {
                            if (App.commitPlaylistLoudness(root.playlistId, root.targetLufs, root.rows)) {
                                root.opened = false;
                                root.closed();
                            }
                        }
                    }
                }
            }
        }
    }

    /* ── 口径说明 ───────────────────────────── */
    Rectangle {
        id: helpPopup

        visible: false
        z: 20
        width: 360
        height: helpColumn.height + 32
        radius: Constants.radiusM
        color: Constants.surface
        border.width: 1
        border.color: Constants.line

        /* 挂在问号正下方，紧贴它在屏幕上的实际位置；
           靠近卡片边缘时向内收，避免被裁掉 */
        x: {
            const p = helpButton.mapToItem(parent, 0, 0)
            const want = p.x + helpButton.width / 2 - width / 2
            return Math.max(8, Math.min(parent.width - width - 8, want))
        }
        y: helpButton.mapToItem(parent, 0, 0).y + helpButton.height + 8

        MouseArea { anchors.fill: parent }

        Column {
            id: helpColumn
            x: 16
            y: 16
            width: parent.width - 32
            spacing: 13

            Repeater {
                /* 一句一条，只说适用类型 */
                model: [
                    { title: "标准",     body: "流行、摇滚、民谣、古典等常见音乐" },
                    { title: "稀疏补偿", body: "伴奏、打击乐、拟音、器乐独奏等" }
                ]

                delegate: Column {
                    width: helpColumn.width
                    spacing: 3

                    Txt {
                        text: modelData.title
                        font.pixelSize: Constants.fsSmall
                        font.weight: Font.DemiBold
                        color: Constants.ink
                    }

                    Txt {
                        width: parent.width
                        text: modelData.body
                        wrapMode: Text.WordWrap
                        elide: Text.ElideNone
                        font.pixelSize: Constants.fsTiny
                        lineHeight: 1.5
                        color: Constants.inkMuted
                    }
                }
            }
        }

    }

    /* 弹层开着时点其它地方收起 */
    MouseArea {
        anchors.fill: parent
        visible: helpPopup.visible
        z: 15
        onClicked: helpPopup.visible = false
    }

    /* ── 单曲详情：独立一层，取消会退回原值 ───────────── */
    Rectangle {
        id: detailLayer

        anchors.fill: parent
        color: "#99000000"
        visible: root.detailIndex >= 0 && root.detailIndex < root.rows.length
        z: 10

        readonly property var item: (root.detailIndex >= 0 && root.detailIndex < root.rows.length)
                                    ? root.rows[root.detailIndex] : null

        MouseArea {
            anchors.fill: parent
            onClicked: root.cancelDetail()
        }

        Rectangle {
            anchors.centerIn: parent
            width: Math.min(880, root.width - 80)
            height: 340
            radius: Constants.radiusL
            color: Constants.surface
            border.width: 1
            border.color: Constants.line

            MouseArea { anchors.fill: parent }

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 18
                spacing: 12

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10

                    Txt {
                        Layout.fillWidth: true
                        text: detailLayer.item ? detailLayer.item.title : ""
                        font.pixelSize: Constants.fsBody
                        font.weight: Font.DemiBold
                    }

                    Txt {
                        text: detailLayer.item
                              ? "峰 " + detailLayer.item.peakDb.toFixed(1) + " dBFS"
                                + " · 稀疏度 " + detailLayer.item.sparsityDb.toFixed(1) + " dB"
                                + " · 标准 " + detailLayer.item.lufsBs1770.toFixed(1)
                                + " / 补偿 " + detailLayer.item.lufsSparsity.toFixed(1)
                              : ""
                        font.pixelSize: Constants.fsTiny
                        color: Constants.inkFaint
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    radius: Constants.radiusM
                    color: Constants.bgDeep
                    border.width: 1
                    border.color: Constants.lineSoft

                    Canvas {
                        id: waveCanvas
                        anchors.fill: parent
                        anchors.margins: 6

                        readonly property var item: detailLayer.item
                        readonly property real gainDb: item ? item.gainDb : 0

                        onGainDbChanged: requestPaint()
                        onWidthChanged: requestPaint()
                        onHeightChanged: requestPaint()
                        onItemChanged: requestPaint()
                        Component.onCompleted: requestPaint()

                        onPaint: {
                            const ctx = getContext("2d");
                            const w = width, h = height;
                            ctx.clearRect(0, 0, w, h);

                            const labelW = 36;
                            const plotX = labelW;
                            const plotW = Math.max(1, w - labelW);
                            const mid = h / 2;

                            /* 纵轴画到 ±1.25：满幅之外要留出空间，
                               否则削波那一段永远贴着边框，看不出溢出多少 */
                            const kView = 1.25;
                            const unit = (h / 2 - 2) / kView;

                            /* 削波判据是峰值越过 -1 dBFS，红区必须从同一条线起算。
                               用 1.0 当分界的话，用户看到的"刚变红"和列表里标的
                               "已削波"会差着 1 dB，对不上账。 */
                            const kCeiling = Math.pow(10, -1.0 / 20.0);

                            ctx.font = "10px sans-serif";
                            ctx.lineWidth = 1;

                            const ticks = [1, 0.5, 0, -0.5, -1];
                            for (let t = 0; t < ticks.length; ++t) {
                                const v = ticks[t];
                                const y = mid - v * unit;
                                ctx.strokeStyle = (v === 0) ? Constants.inkFaint : Constants.lineSoft;
                                ctx.beginPath();
                                ctx.moveTo(plotX, y + 0.5);
                                ctx.lineTo(w, y + 0.5);
                                ctx.stroke();

                                ctx.fillStyle = Constants.inkFaint;
                                ctx.fillText(v === 0 ? "0" : v.toFixed(1), 2,
                                             Math.min(h - 2, y + 9));
                            }

                            /* 上限线：越过它就算削波 */
                            ctx.strokeStyle = Constants.danger;
                            ctx.setLineDash([3, 3]);
                            for (const s of [1, -1]) {
                                const y = mid - s * kCeiling * unit;
                                ctx.beginPath();
                                ctx.moveTo(plotX, y + 0.5);
                                ctx.lineTo(w, y + 0.5);
                                ctx.stroke();
                            }
                            ctx.setLineDash([]);

                            if (!item || !item.envelope || item.envelope.length === 0)
                                return;

                            const env = item.envelope;
                            const step = plotW / env.length;
                            const g = Math.pow(10, gainDb / 20);

                            /* 主体：统一画到上限线为止，超出的部分留给下面标红 */
                            ctx.fillStyle = Constants.accent;
                            ctx.globalAlpha = 0.8;
                            for (let i = 0; i < env.length; ++i) {
                                const amp = env[i] * g;
                                if (amp <= 0.0005)
                                    continue;
                                const hh = Math.min(amp, kCeiling) * unit;
                                ctx.fillRect(plotX + i * step, mid - hh,
                                             Math.max(1, step), hh * 2);
                            }

                            /* 溢出：只把越过上限线的那一段标红，主体保持原色 */
                            ctx.fillStyle = Constants.danger;
                            ctx.globalAlpha = 0.9;
                            for (let i = 0; i < env.length; ++i) {
                                const amp = env[i] * g;
                                if (amp <= kCeiling)
                                    continue;

                                const inner = kCeiling * unit;
                                const outer = Math.min(amp, kView) * unit;
                                if (outer <= inner)
                                    continue;

                                const x = plotX + i * step;
                                const bw = Math.max(1, step);
                                ctx.fillRect(x, mid - outer, bw, outer - inner);
                                ctx.fillRect(x, mid + inner, bw, outer - inner);
                            }
                            ctx.globalAlpha = 1.0;
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10

                    Txt {
                        text: "本曲增益"
                        font.pixelSize: Constants.fsTiny
                        color: Constants.inkMuted
                    }

                    Item {
                        id: gainSlider
                        Layout.fillWidth: true
                        Layout.preferredHeight: 22

                        readonly property real span: 48
                        readonly property real current: detailLayer.item ? detailLayer.item.gainDb : 0
                        readonly property real ratio: Math.max(0, Math.min(1, (current + 24) / span))

                        /* 拖滑块时同步输入框；正在打字就不动它，免得抢光标 */
                        onCurrentChanged: {
                            if (!gainInput.activeFocus)
                                gainInput.text = (current >= 0 ? "+" : "") + current.toFixed(1);
                        }

                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.left: parent.left
                            anchors.right: parent.right
                            height: 3
                            radius: 1.5
                            color: Constants.line

                            Rectangle {
                                width: parent.width * gainSlider.ratio
                                height: parent.height
                                radius: parent.radius
                                color: Constants.accent
                            }
                        }

                        Rectangle {
                            x: gainSlider.ratio * (gainSlider.width - width)
                            anchors.verticalCenter: parent.verticalCenter
                            width: 14
                            height: 14
                            radius: 7
                            color: Constants.surface
                            border.width: 2
                            border.color: Constants.accent
                        }

                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor

                            function commit(x) {
                                if (root.detailIndex < 0 || root.detailIndex >= root.rows.length)
                                    return;
                                const r = Math.max(0, Math.min(1, x / width));
                                const v = Math.round((-24 + r * gainSlider.span) * 2) / 2;
                                if (v === root.rows[root.detailIndex].gainDb)
                                    return;
                                root.setGain(root.detailIndex, v);
                            }

                            onPressed: function(mouse) { commit(mouse.x); }
                            onPositionChanged: function(mouse) {
                                if (pressed)
                                    commit(mouse.x);
                            }
                        }
                    }

                    /* 拖动和输入是同一个值的两条入口：
                       拖滑块改数字，改数字也能反推滑块位置 */
                    Rectangle {
                        Layout.preferredWidth: 58
                        Layout.preferredHeight: 24
                        radius: Constants.radiusS + 2
                        color: Constants.surfaceHigh
                        border.width: 1
                        border.color: gainInput.activeFocus ? Constants.accent : Constants.line

                        TextInput {
                            id: gainInput
                            anchors.fill: parent
                            anchors.leftMargin: 6
                            anchors.rightMargin: 6
                            verticalAlignment: TextInput.AlignVCenter
                            horizontalAlignment: TextInput.AlignRight
                            color: Constants.ink
                            font.family: Constants.fontFamily
                            font.pixelSize: Constants.fsSmall
                            selectByMouse: true
                            text: (gainSlider.current >= 0 ? "+" : "") + gainSlider.current.toFixed(1)

                            onEditingFinished: {
                                const v = parseFloat(text);
                                if (isNaN(v) || root.detailIndex < 0
                                        || root.detailIndex >= root.rows.length)
                                    return;
                                /* 键入就是键入，不做量化——只有拖滑块才按半格走，
                                   那受限于滑块自身的分辨率，和手打无关 */
                                const lim = gainSlider.span / 2;
                                const clamped = Math.max(-lim, Math.min(lim, v));
                                if (clamped !== root.rows[root.detailIndex].gainDb)
                                    root.setGain(root.detailIndex, clamped);
                                /* 输入不合法或原地未动时把显示拉回真实值 */
                                text = (gainSlider.current >= 0 ? "+" : "")
                                       + gainSlider.current.toFixed(1);
                            }
                        }
                    }

                    Txt {
                        text: "dB"
                        font.pixelSize: Constants.fsTiny
                        color: Constants.inkFaint
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10

                    Rectangle {
                        Layout.preferredWidth: 92
                        Layout.preferredHeight: 30
                        radius: Constants.radiusS + 2
                        color: resetHover.hovered ? Constants.surfaceHover : Constants.surfaceHigh
                        border.width: 1
                        border.color: Constants.line

                        Txt {
                            anchors.centerIn: parent
                            text: "恢复默认"
                            font.pixelSize: Constants.fsSmall
                            color: Constants.ink
                        }

                        HoverHandler { id: resetHover; cursorShape: Qt.PointingHandCursor }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: root.resetGain()
                        }
                    }

                    Rectangle {
                        Layout.preferredWidth: 78
                        Layout.preferredHeight: 30
                        radius: Constants.radiusS + 2
                        color: detailAuditionHover.hovered ? Constants.surfaceHover : Constants.surfaceHigh
                        border.width: 1
                        border.color: Constants.line

                        /* 正在试听这一首时，按钮变成中止 */
                        readonly property bool auditioning:
                            detailLayer.item !== null
                            && App.auditionTrackId === detailLayer.item.trackId

                        RowLayout {
                            anchors.centerIn: parent
                            spacing: 6

                            IconGlyph {
                                Layout.preferredWidth: 12
                                name: parent.parent.auditioning ? "stop" : "play"
                                size: 12
                                color: parent.parent.auditioning ? Constants.accent : Constants.ink
                            }

                            Txt {
                                text: parent.parent.auditioning ? "停止" : "试听"
                                font.pixelSize: Constants.fsSmall
                                color: parent.parent.auditioning ? Constants.accent : Constants.ink
                            }
                        }

                        HoverHandler { id: detailAuditionHover; cursorShape: Qt.PointingHandCursor }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: {
                                if (!detailLayer.item)
                                    return;
                                /* 再点一次就是停：与按钮当前显示的含义一致 */
                                if (App.auditionTrackId === detailLayer.item.trackId)
                                    App.stopAudition();
                                else
                                    App.auditionTrack(detailLayer.item.trackId,
                                                      detailLayer.item.gainDb);
                            }
                        }
                    }

                    Item { Layout.fillWidth: true }

                    Rectangle {
                        Layout.preferredWidth: 78
                        Layout.preferredHeight: 30
                        radius: Constants.radiusS + 2
                        color: detailCancelHover.hovered ? Constants.surfaceHover : Constants.surfaceHigh
                        border.width: 1
                        border.color: Constants.line

                        Txt {
                            anchors.centerIn: parent
                            text: "取消"
                            font.pixelSize: Constants.fsSmall
                            color: Constants.ink
                        }

                        HoverHandler { id: detailCancelHover; cursorShape: Qt.PointingHandCursor }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: root.cancelDetail()
                        }
                    }

                    Rectangle {
                        Layout.preferredWidth: 78
                        Layout.preferredHeight: 30
                        radius: Constants.radiusS + 2
                        color: detailOkHover.hovered ? Constants.accentHover : Constants.accent

                        Txt {
                            anchors.centerIn: parent
                            text: "确定"
                            font.pixelSize: Constants.fsSmall
                            font.weight: Font.DemiBold
                            color: "#FFFFFF"
                        }

                        HoverHandler { id: detailOkHover; cursorShape: Qt.PointingHandCursor }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: root.detailIndex = -1
                        }
                    }
                }
            }
        }
    }
}
