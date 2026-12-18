import QtQuick
import QtQuick.Layouts
import SwizuPlayer

/*! 音量均衡：全库视图。

    目标是全局的，与音频从哪个歌单来无关。这里只看得到每首曲目的测量值
    和它的手动偏移——点一行展开波形，拖动改的是这一首的偏移（相对自动增益）。

    真正在播的那首会立刻跟着变；其余曲目下次播到时生效。 */
Item {
    id: root

    property bool opened: false
    /*! 当前展开的曲目，-1 表示没打开详情层 */
    property int detailIndex: -1
    /*! 与 LoudnessService::Sort 一致 */
    property int sortMode: 0
    readonly property var sortOptions: ["默认", "按峰值", "按响度", "按增益"]
    /*! 搜索词：按标题 / 作者 / 专辑名过滤；空串显示全部 */
    property string searchText: ""

    /* 过滤结果仍然交给 Qt 内置的 ListView：它只实例化可见区域的委托，
       长列表的虚拟化由视图自身负责，这里只做轻量的数据筛选。 */
    readonly property var rows: {
        const all = Loudness.rows;
        const needle = searchText.trim().toLowerCase();
        if (needle.length === 0)
            return all;
        return all.filter(function(row) {
            return (row.title || "").toLowerCase().indexOf(needle) >= 0
                || (row.artist || "").toLowerCase().indexOf(needle) >= 0
                || (row.album || "").toLowerCase().indexOf(needle) >= 0;
        });
    }
    /*! 调过偏移的曲目数 */
    readonly property int adjustedCount: {
        var n = 0;
        for (var i = 0; i < rows.length; ++i)
            if (Math.abs(rows[i].offsetDb) > 0.05)
                ++n;
        return n;
    }
    /*! 独立歌单的「跟随全局」也是模式之一，不单独占一行；音乐库没有上层目标 */
    readonly property bool independentContext: Loudness.context > 0
    readonly property var modeOptions: independentContext
                                        ? ["跟随全局", "关闭", "固定值", "自动"]
                                        : ["关闭", "固定值", "自动"]
    readonly property int modeIndex: independentContext
                                     ? (Loudness.followGlobal ? 0 : Loudness.mode + 1)
                                     : Loudness.mode

    anchors.fill: parent
    visible: opened
    z: 320

    /* 关掉界面时把试听一起收掉，否则它会一直响下去 */
    onVisibleChanged: {
        if (!visible) {
            sortMenu.visible = false;
            Loudness.stopAudition();
        }
    }

    signal closed()

    function open() {
        detailIndex = -1;
        searchText = "";
        sortMenu.visible = false;
        fixedTargetInput.text = Loudness.fixedTargetDb.toFixed(1);
        opened = true;
    }

    function openDetail(index) {
        if (index < 0 || index >= rows.length)
            return;
        detailIndex = index;
    }

    /*! 逐曲偏移。存的是与自动增益的差值，目标变了照样成立 */
    function setOffset(index, delta) {
        if (index < 0 || index >= rows.length)
            return;
        Loudness.setOffset(rows[index].trackId, delta);
    }

    /*! 恢复全部：把每首的偏移清零 */
    function resetAll() {
        Loudness.resetAllOffsets();
    }

    /*! 把分段控件的选项映射回后端的跟随开关与独立模式。
        离开「跟随全局」只关掉继承，之前保存的独立模式与目标原样保留。 */
    function selectMode(index) {
        if (root.independentContext && index === 0) {
            Loudness.followGlobal = true;
            return;
        }
        const mode = index - (root.independentContext ? 1 : 0);
        if (root.independentContext)
            Loudness.followGlobal = false;
        Loudness.mode = mode;
        if (mode === 1)
            fixedTargetInput.text = Loudness.fixedTargetDb.toFixed(1);
    }

    /* 分段控件点击时会自行改写 currentIndex，外部绑定会随之断开；
       每次配置或上下文变化后主动把高亮拨回真实模式。 */
    Connections {
        target: Loudness
        function onSettingsChanged() { modeSelector.currentIndex = root.modeIndex; }
        function onContextChanged() { modeSelector.currentIndex = root.modeIndex; }
    }

    /* ── 遮罩 ─────────────────────────────── */
    Rectangle {
        anchors.fill: parent
        color: Constants.scrim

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
    GlassPanel {
        blursBehind: true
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

                Item { Layout.fillWidth: true }

                Txt {
                    readonly property real d: Loudness.globalDeltaDb
                    visible: Loudness.mode === 2 && !Loudness.followGlobal
                    text: "自动 " + (d >= 0 ? "+" : "") + d.toFixed(1) + " dB"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkMuted
                }

                Rectangle {
                    Layout.preferredWidth: 28
                    Layout.preferredHeight: 28
                    radius: 14
                    color: closeHover.hovered ? Constants.controlHover : "transparent"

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
                    currentIndex: Loudness.algorithm
                    onActivated: function(i) { Loudness.algorithm = i; }
                }

                /* 两种口径各自适合什么素材，一句话说清就够 */
                Rectangle {
                    id: helpButton
                    Layout.preferredWidth: 20
                    Layout.preferredHeight: 20
                    radius: 10
                    color: helpHover.hovered ? Constants.controlHover : "transparent"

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

            /* 模式：独立歌单把「跟随全局」与关闭/固定值/自动收在同一个分段控件里；
               从音乐库打开改的是音乐库的配置，从独立歌单打开改的是那张歌单自己的配置。 */
            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Txt {
                    text: "模式"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkMuted
                }

                Segmented {
                    id: modeSelector
                    options: root.modeOptions
                    currentIndex: root.modeIndex
                    onActivated: function(i) { root.selectMode(i); }
                }

                /* 跟随全局：就在模式行说明此刻采用的目标，不再另起一行 */
                Txt {
                    visible: Loudness.followGlobal
                    text: Loudness.globalActive
                          ? "当前目标 " + Loudness.targetDb.toFixed(1) + " LUFS（来自音乐库设置）"
                          : "音乐库的全局音量均衡未开启，不叠加增益"
                    font.pixelSize: Constants.fsSmall
                    color: Loudness.globalActive ? Constants.accent : Constants.inkMuted
                }

                Rectangle {
                    visible: Loudness.mode === 1 && !Loudness.followGlobal
                    Layout.preferredWidth: 76
                    Layout.preferredHeight: 30
                    radius: Constants.radiusS + 2
                    color: Constants.controlHigh
                    border.width: 1
                    border.color: fixedTargetInput.activeFocus ? Constants.accent : Constants.line

                    TextInput {
                        id: fixedTargetInput
                        anchors.fill: parent
                        anchors.leftMargin: 8
                        anchors.rightMargin: 8
                        verticalAlignment: TextInput.AlignVCenter
                        horizontalAlignment: TextInput.AlignRight
                        color: Constants.ink
                        font.family: Constants.fontFamily
                        font.pixelSize: Constants.fsSmall
                        selectByMouse: true
                        text: Loudness.fixedTargetDb.toFixed(1)
                        onEditingFinished: {
                            const v = parseFloat(text);
                            if (!isNaN(v))
                                Loudness.fixedTargetDb = v;
                            text = Loudness.fixedTargetDb.toFixed(1);
                        }
                    }
                }

                Txt {
                    visible: Loudness.mode === 1 && !Loudness.followGlobal
                    text: "LUFS"
                    font.pixelSize: Constants.fsTiny
                    color: Constants.inkFaint
                }

                Txt {
                    visible: Loudness.mode === 1 && !Loudness.followGlobal
                    text: "常见 -16 ~ -14"
                    font.pixelSize: Constants.fsTiny
                    color: Constants.inkFaint
                }

                Txt {
                    visible: Loudness.mode === 0 && !Loudness.followGlobal
                    text: "关闭后不叠加均衡增益，测量数据仍保留"
                    font.pixelSize: Constants.fsTiny
                    color: Constants.inkFaint
                }

                Item { Layout.fillWidth: true }

                /* 排序图标放在模式行右侧空白处；非默认排序时点亮 */
                Item {
                    id: sortButton
                    Layout.preferredWidth: 30
                    Layout.preferredHeight: 28
                    Layout.alignment: Qt.AlignVCenter

                    IconGlyph {
                        anchors.centerIn: parent
                        name: "sort"
                        size: 20
                        color: root.sortMode !== 0
                               ? Constants.accent
                               : ((sortHover.hovered || sortMenu.visible) ? Constants.ink : Constants.inkMuted)
                    }

                    HoverHandler { id: sortHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            if (sortMenu.visible) {
                                sortMenu.visible = false;
                                return;
                            }
                            const p = sortButton.mapToItem(root, 0, sortButton.height + 6);
                            sortMenu.x = Math.max(16, Math.min(root.width - sortMenu.width - 16,
                                                              p.x + sortButton.width - sortMenu.width));
                            sortMenu.y = Math.min(p.y, root.height - sortMenu.height - 16);
                            sortMenu.visible = true;
                        }
                    }
                }
            }

            /* 自动模式：冻结上限 + 全局偏移，并显示当前生效目标与重新推算入口 */
            RowLayout {
                visible: Loudness.mode === 2 && !Loudness.followGlobal
                Layout.fillWidth: true
                spacing: 8

                Txt {
                    text: "偏移"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkMuted
                }

                Item {
                    id: dialogDeltaSlider
                    Layout.preferredWidth: 150
                    Layout.preferredHeight: 22

                    readonly property real span: 24
                    readonly property real current: Loudness.globalDeltaDb
                    readonly property real ratio: Math.max(0, Math.min(1, (current + 12) / span))

                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.left: parent.left
                        anchors.right: parent.right
                        height: 3
                        radius: 1.5
                        color: Constants.line

                        Rectangle {
                            width: parent.width * dialogDeltaSlider.ratio
                            height: parent.height
                            radius: parent.radius
                            color: Constants.accent
                        }
                    }

                    Rectangle {
                        x: dialogDeltaSlider.ratio * (dialogDeltaSlider.width - width)
                        anchors.verticalCenter: parent.verticalCenter
                        width: 16
                        height: 16
                        radius: 8
                        color: Constants.control
                        border.width: 2
                        border.color: Constants.accent
                    }

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor

                        function commit(x) {
                            const r = Math.max(0, Math.min(1, x / width));
                            const v = Math.round((-12 + r * dialogDeltaSlider.span) * 2) / 2;
                            if (v !== Loudness.globalDeltaDb)
                                Loudness.globalDeltaDb = v;
                        }

                        onPressed: function(mouse) { commit(mouse.x); }
                        onPositionChanged: function(mouse) {
                            if (pressed)
                                commit(mouse.x);
                        }
                    }
                }

                Txt {
                    Layout.preferredWidth: 58
                    horizontalAlignment: Text.AlignRight
                    readonly property real d: Loudness.globalDeltaDb
                    text: (d >= 0 ? "+" : "") + d.toFixed(1) + " dB"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.ink
                }

                Txt {
                    text: "> 0 可能损失音质"
                    font.pixelSize: Constants.fsTiny
                    color: Loudness.globalDeltaDb > 0 ? Constants.danger : Constants.inkFaint
                }

                Item { Layout.fillWidth: true }

                Txt {
                    text: "目标"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkMuted
                }

                Txt {
                    text: Loudness.hasUpper ? Loudness.targetDb.toFixed(1) + " LUFS" : "尚未推算"
                    font.pixelSize: Constants.fsSmall
                    color: Loudness.hasUpper ? Constants.ink : Constants.inkFaint
                }

                Rectangle {
                    Layout.preferredWidth: 76
                    Layout.preferredHeight: 30
                    radius: Constants.radiusS + 2
                    color: recalcHover.hovered && !Loudness.analyzing ? Constants.controlHover : Constants.controlHigh
                    border.width: 1
                    border.color: Constants.line
                    opacity: Loudness.analyzing ? 0.55 : 1.0

                    Txt {
                        anchors.centerIn: parent
                        text: Loudness.analyzing ? Loudness.done + " / " + Loudness.total : "重新推算"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.ink
                    }

                    HoverHandler { id: recalcHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        enabled: !Loudness.analyzing
                        onClicked: Loudness.recomputeUpper()
                    }
                }
            }

            /* 搜索 + 状态：搜索覆盖标题/作者/专辑名，进度与削波提示保留在右侧 */
            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Rectangle {
                    id: searchBox
                    Layout.preferredWidth: 300
                    Layout.preferredHeight: 32
                    radius: Constants.radiusM
                    color: Constants.controlHigh
                    border.width: 1
                    border.color: searchInput.activeFocus ? Constants.accent : Constants.lineSoft

                    IconGlyph {
                        id: searchIcon
                        anchors.left: parent.left
                        anchors.leftMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        name: "search"
                        size: 15
                        color: searchInput.activeFocus ? Constants.accent : Constants.inkFaint
                    }

                    TextInput {
                        id: searchInput
                        anchors.left: searchIcon.right
                        anchors.leftMargin: 7
                        anchors.right: searchClear.left
                        anchors.verticalCenter: parent.verticalCenter
                        color: Constants.ink
                        font.family: Constants.fontFamily
                        font.pixelSize: Constants.fsSmall
                        selectByMouse: true
                        verticalAlignment: TextInput.AlignVCenter
                        clip: true
                        text: root.searchText
                        onTextEdited: {
                            root.searchText = text;
                            list.positionViewAtBeginning();
                        }
                    }

                    Txt {
                        visible: searchInput.text.length === 0
                        anchors.left: searchInput.left
                        anchors.right: parent.right
                        anchors.rightMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        text: "搜索标题、作者、专辑"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkFaint
                        elide: Text.ElideRight
                    }

                    Item {
                        id: searchClear
                        visible: searchInput.text.length > 0
                        anchors.right: parent.right
                        anchors.rightMargin: 4
                        anchors.verticalCenter: parent.verticalCenter
                        width: 24
                        height: 24

                        IconGlyph {
                            anchors.centerIn: parent
                            name: "close"
                            size: 11
                            color: clearHover.hovered ? Constants.ink : Constants.inkFaint
                        }
                        HoverHandler { id: clearHover; cursorShape: Qt.PointingHandCursor }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: {
                                searchInput.text = "";
                                root.searchText = "";
                                list.positionViewAtBeginning();
                                searchInput.forceActiveFocus();
                            }
                        }
                    }
                }

                Item { Layout.fillWidth: true }

                /* 测量进度：整曲解码一遍不便宜，得让人看见还剩多少 */
                RowLayout {
                    Layout.alignment: Qt.AlignVCenter
                    spacing: 8
                    visible: Loudness.analyzing

                    Rectangle {
                        Layout.preferredWidth: 120
                        Layout.preferredHeight: 3
                        radius: 1.5
                        color: Constants.line

                        Rectangle {
                            width: parent.width * (Loudness.total > 0
                                                   ? Math.min(1, Loudness.done / Loudness.total)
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
                        text: Loudness.done + " / " + Loudness.total
                        font.pixelSize: Constants.fsTiny
                        color: Constants.inkMuted
                    }
                }

                Txt {
                    visible: !Loudness.analyzing && Loudness.clipCount > 0
                    text: Loudness.clipCount + " 首可能损失音质"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkMuted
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
                               : (expanded ? Constants.controlHigh
                                           : (rowHover.hovered ? Constants.controlHigh : "transparent"))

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
                                source: modelData.coverPath || Constants.coverPlaceholder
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
                                text: (modelData.effectiveDb >= 0 ? "+" : "")
                                      + modelData.effectiveDb.toFixed(1) + " dB"
                                font.pixelSize: Constants.fsTiny
                                color: modelData.clipped ? Constants.danger
                                     : (Math.abs(modelData.offsetDb) > 0.05
                                        ? Constants.accent : Constants.inkMuted)
                            }

                            Rectangle {
                                Layout.preferredWidth: 24
                                Layout.preferredHeight: 24
                                radius: 12
                                color: auditionHover.hovered ? Constants.controlHover : "transparent"

                                /* 正在试听的就是这一首时，按钮变成中止 */
                                readonly property bool auditioning:
                                    Loudness.auditionTrackId === modelData.trackId

                                IconGlyph {
                                    anchors.centerIn: parent
                                    name: parent.auditioning ? "stop" : "play"
                                    size: 12
                                    color: parent.auditioning ? Constants.accent : Constants.inkMuted
                                }

                                HoverHandler { id: auditionHover; cursorShape: Qt.PointingHandCursor }
                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: Loudness.audition(modelData.trackId)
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
                    visible: root.rows.length === 0 && !Loudness.analyzing
                    text: root.searchText.trim().length > 0 ? "没有匹配的音乐" : "还没有测量结果"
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
                    Layout.preferredWidth: 108
                    Layout.preferredHeight: 32
                    radius: Constants.radiusS + 2
                    opacity: root.adjustedCount > 0 ? 1.0 : 0.45
                    color: revertHover.hovered ? Constants.controlHover : Constants.controlHigh
                    border.width: 1
                    border.color: Constants.line

                    Txt {
                        anchors.centerIn: parent
                        text: "恢复全部" + (root.adjustedCount > 0
                                         ? "（" + root.adjustedCount + "）" : "")
                        font.pixelSize: Constants.fsSmall
                        color: Constants.ink
                    }

                    HoverHandler { id: revertHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        enabled: root.adjustedCount > 0
                        onClicked: root.resetAll()
                    }
                }

                Item { Layout.fillWidth: true }

                Rectangle {
                    Layout.preferredWidth: 78
                    Layout.preferredHeight: 32
                    radius: Constants.radiusS + 2
                    color: cancelHover.hovered ? Constants.controlHover : Constants.controlHigh
                    border.width: 1
                    border.color: Constants.line

                    Txt {
                        anchors.centerIn: parent
                        text: "关闭"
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
            }
        }
    }

    /* ── 排序菜单 ───────────────────────────── */
    Rectangle {
        id: sortMenu

        visible: false
        z: 30
        width: 136
        height: sortMenuColumn.implicitHeight + 12
        radius: Constants.radiusM
        color: Constants.controlHigh
        border.width: 1
        border.color: Constants.line

        Column {
            id: sortMenuColumn
            y: 6
            width: parent.width

            Repeater {
                model: root.sortOptions

                delegate: Rectangle {
                    width: sortMenuColumn.width
                    height: 34
                    radius: Constants.radiusS
                    color: itemHover.hovered ? Constants.controlHover
                                             : Constants.transparentOf(Constants.controlHover)

                    Txt {
                        anchors.left: parent.left
                        anchors.leftMargin: 12
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData
                        font.pixelSize: Constants.fsSmall
                        font.weight: index === root.sortMode ? Font.DemiBold : Font.Normal
                        color: index === root.sortMode ? Constants.accent : Constants.ink
                    }

                    IconGlyph {
                        visible: index === root.sortMode
                        anchors.right: parent.right
                        anchors.rightMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        name: "check"
                        size: 13
                        color: Constants.accent
                    }

                    HoverHandler { id: itemHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            root.sortMode = index;
                            Loudness.setSort(index);
                            sortMenu.visible = false;
                        }
                    }
                }
            }
        }
    }

    /* 排序菜单开着时点其它地方先收起菜单，不关闭对话框 */
    MouseArea {
        anchors.fill: parent
        visible: sortMenu.visible
        z: 29
        onClicked: sortMenu.visible = false
        onWheel: function(event) { event.accepted = true; }
    }

    /* ── 口径说明 ───────────────────────────── */
    Rectangle {
        id: helpPopup

        visible: false
        z: 20
        width: 360
        height: helpColumn.height + 32
        radius: Constants.radiusM
        color: Constants.control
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
        color: Constants.scrimSoft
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
            color: Constants.control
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
                        readonly property real offsetDb: item ? item.offsetDb : 0

                        onOffsetDbChanged: requestPaint()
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
                            const g = Math.pow(10, (item ? item.effectiveDb : 0) / 20);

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
                        text: "本曲偏移"
                        font.pixelSize: Constants.fsTiny
                        color: Constants.inkMuted
                    }

                    Item {
                        id: gainSlider
                        Layout.fillWidth: true
                        Layout.preferredHeight: 22

                        readonly property real span: 24
                        readonly property real current: detailLayer.item ? detailLayer.item.offsetDb : 0
                        readonly property real ratio: Math.max(0, Math.min(1, (current + 12) / span))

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
                            color: Constants.control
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
                                const v = Math.round((-12 + r * gainSlider.span) * 2) / 2;
                                if (v === root.rows[root.detailIndex].offsetDb)
                                    return;
                                root.setOffset(root.detailIndex, v);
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
                        color: Constants.controlHigh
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
                                if (clamped !== root.rows[root.detailIndex].offsetDb)
                                    root.setOffset(root.detailIndex, clamped);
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
                        color: resetHover.hovered ? Constants.controlHover : Constants.controlHigh
                        border.width: 1
                        border.color: Constants.line

                        Txt {
                            anchors.centerIn: parent
                            text: "恢复"
                            font.pixelSize: Constants.fsSmall
                            color: Constants.ink
                        }

                        HoverHandler { id: resetHover; cursorShape: Qt.PointingHandCursor }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: root.setOffset(root.detailIndex, 0)
                        }
                    }

                    Rectangle {
                        Layout.preferredWidth: 78
                        Layout.preferredHeight: 30
                        radius: Constants.radiusS + 2
                        color: detailAuditionHover.hovered ? Constants.controlHover : Constants.controlHigh
                        border.width: 1
                        border.color: Constants.line

                        /* 正在试听这一首时，按钮变成中止 */
                        readonly property bool auditioning:
                            detailLayer.item !== null
                            && Loudness.auditionTrackId === detailLayer.item.trackId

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
                                if (Loudness.auditionTrackId === detailLayer.item.trackId)
                                    Loudness.stopAudition();
                                else
                                    Loudness.audition(detailLayer.item.trackId);
                            }
                        }
                    }

                    Item { Layout.fillWidth: true }

                    Rectangle {
                        Layout.preferredWidth: 78
                        Layout.preferredHeight: 30
                        radius: Constants.radiusS + 2
                        color: detailCancelHover.hovered ? Constants.controlHover : Constants.controlHigh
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
                            color: Constants.accentInk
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
