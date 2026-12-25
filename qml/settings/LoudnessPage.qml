import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import SwizuPlayer

/*! 设置页内嵌：音量均衡（音乐库）。列表、展开详情、搜索排序都在本页内完成，不再弹窗。 */
Item {
    id: root

    width: parent ? parent.width : 800
    property real availableHeight: 600
    implicitHeight: height
    height: availableHeight

    property string searchText: ""
    property int sortMode: 0
    property int expandedTrackId: -1
    property string noticeText: ""
    property bool noticeBad: false

    readonly property var sortOptions: ["默认", "峰值", "响度", "增益"]
    readonly property var filteredRows: {
        var all = Loudness.rows;
        var q = root.searchText.trim().toLowerCase();
        var out = [];
        for (var i = 0; i < all.length; ++i) {
            var r = all[i];
            if (q.length === 0
                    || String(r.title || "").toLowerCase().indexOf(q) >= 0
                    || String(r.artist || "").toLowerCase().indexOf(q) >= 0
                    || String(r.album || "").toLowerCase().indexOf(q) >= 0)
                out.push(r);
        }
        return out;
    }
    readonly property int adjustedCount: {
        var n = 0;
        var all = Loudness.rows;
        for (var i = 0; i < all.length; ++i)
            if (Math.abs(all[i].offsetDb) > 0.05)
                ++n;
        return n;
    }

    function signed(v) { return (v >= 0 ? "+" : "") + v.toFixed(1); }
    function gainText(row) {
        if (Loudness.mode === 0)
            return "—";
        return signed(row.effectiveDb) + " dB";
    }
    function peakRatio(row) { return Math.max(0.06, Math.min(1, ((row.peakDb || -6) + 6) / 6)); }
    function lufsRatio(row) { return Math.max(0.06, Math.min(1, ((row.lufs || -24) + 24) / 14)); }

    Connections {
        target: Loudness
        function onNotice(text) {
            if (text.indexOf("已测算") >= 0 && text.indexOf("完成") >= 0 && text.indexOf("失败") < 0)
                return;
            root.noticeText = text;
            root.noticeBad = text.indexOf("失败") >= 0;
        }
        function onRowsChanged() {
            if (root.expandedTrackId >= 0) {
                var found = false;
                var all = Loudness.rows;
                for (var i = 0; i < all.length; ++i)
                    if (all[i].trackId === root.expandedTrackId)
                        found = true;
                if (!found)
                    root.expandedTrackId = -1;
            }
        }
    }

    Column {
        id: content
        width: parent.width
        spacing: 14

        /* 页头 */
        Item {
            width: parent.width
            height: 30

            Txt {
                anchors.left: parent.left
                anchors.leftMargin: 2
                anchors.verticalCenter: parent.verticalCenter
                text: "音量均衡"
                font.pixelSize: Constants.fsH2
                font.weight: Font.DemiBold
            }

            GlassPanel {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: resetRow.width + 24
                height: 30
                radius: Constants.radiusS + 2
                color: resetHover.hovered && root.adjustedCount > 0 ? Constants.glassFillHover : Constants.glassFill
                border.width: 1
                border.color: Constants.line
                opacity: root.adjustedCount > 0 ? 1.0 : 0.42

                Row {
                    id: resetRow
                    anchors.centerIn: parent
                    spacing: 6

                    IconGlyph {
                        anchors.verticalCenter: parent.verticalCenter
                        name: "restore"
                        size: 13
                        color: Constants.ink
                    }

                    Txt {
                        anchors.verticalCenter: parent.verticalCenter
                        text: "恢复全部" + (root.adjustedCount > 0 ? "（" + root.adjustedCount + "）" : "")
                        font.pixelSize: Constants.fsSmall
                        color: Constants.ink
                    }
                }

                HoverHandler { id: resetHover; cursorShape: Qt.PointingHandCursor }
                MouseArea {
                    anchors.fill: parent
                    enabled: root.adjustedCount > 0
                    onClicked: Loudness.resetAllOffsets()
                }
            }
        }

        /* 错误 / 状态提示 */
        Rectangle {
            visible: root.noticeText.length > 0
            width: parent.width
            height: visible ? noticeBody.height + 20 : 0
            radius: Constants.radiusM
            color: root.noticeBad ? Constants.dangerSoft : Constants.controlHigh
            border.width: 1
            border.color: root.noticeBad ? Constants.danger : Constants.line

            Row {
                id: noticeBody
                x: 12
                y: 10
                width: parent.width - 24
                spacing: 8

                IconGlyph {
                    anchors.verticalCenter: parent.verticalCenter
                    name: "info"
                    size: 15
                    color: root.noticeBad ? Constants.danger : Constants.inkMuted
                }

                Txt {
                    width: parent.width - 48
                    anchors.verticalCenter: parent.verticalCenter
                    text: root.noticeText
                    font.pixelSize: Constants.fsSmall
                    color: Constants.ink
                    elide: Text.ElideRight
                }
            }

            Rectangle {
                anchors.right: parent.right
                anchors.rightMargin: 6
                anchors.verticalCenter: parent.verticalCenter
                width: 24
                height: 24
                radius: 12
                color: closeNoticeHover.hovered ? Constants.glassHover : "transparent"
                IconGlyph { anchors.centerIn: parent; name: "close"; size: 11; color: Constants.inkMuted }
                HoverHandler { id: closeNoticeHover; cursorShape: Qt.PointingHandCursor }
                MouseArea { anchors.fill: parent; onClicked: root.noticeText = "" }
            }
        }

        /* 均衡设置 */
        GlassPanel {
            width: parent.width
            height: eqBody.height + 32
            radius: Constants.radiusL
            color: Constants.surface
            border.width: 1
            border.color: Constants.line

            Column {
                id: eqBody
                x: 18
                y: 16
                width: parent.width - 36
                spacing: 12

                Row {
                    width: parent.width
                    height: 30
                    spacing: 9

                    Txt {
                        anchors.verticalCenter: parent.verticalCenter
                        text: "模式"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkMuted
                    }

                    Segmented {
                        id: modeSeg
                        anchors.verticalCenter: parent.verticalCenter
                        options: ["关闭", "固定值", "自动"]
                        currentIndex: Loudness.mode
                        onActivated: function(i) { Loudness.mode = i; }
                    }

                    Item { width: 6; height: 1 }

                    Txt {
                        anchors.verticalCenter: parent.verticalCenter
                        text: "响度口径"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkMuted
                    }

                    Segmented {
                        anchors.verticalCenter: parent.verticalCenter
                        options: ["标准", "稀疏补偿"]
                        currentIndex: Loudness.algorithm
                        onActivated: function(i) { Loudness.algorithm = i; }
                    }

                    Item { width: 2; height: 1 }

                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 20
                        height: 20
                        radius: 10
                        color: helpHover.hovered ? Constants.glassHover : "transparent"
                        IconGlyph { anchors.centerIn: parent; name: "help"; size: 15; color: Constants.inkFaint }
                        HoverHandler { id: helpHover; cursorShape: Qt.PointingHandCursor }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: algorithmTip.visible = !algorithmTip.visible
                        }
                        Rectangle {
                            id: algorithmTip
                            visible: false
                            x: -180
                            y: 28
                            width: 240
                            height: 54
                            radius: Constants.radiusM
                            color: Constants.surfaceHigh
                            border.width: 1
                            border.color: Constants.line
                            z: 10
                            Txt {
                                anchors.fill: parent
                                anchors.margins: 10
                                text: "标准：适合大多数流行、摇滚等常规曲目。稀疏补偿：适合独奏、环境等留白较多的素材。"
                                font.pixelSize: Constants.fsTiny
                                color: Constants.inkMuted
                                wrapMode: Text.WordWrap
                                lineHeight: 1.35
                            }
                        }
                    }
                }

                /* 自动模式一行：目标读数 + 偏移 + 重新推算 */
                Item {
                    visible: Loudness.mode === 2
                    width: parent.width
                    height: Math.max(mainRow.height, 46)

                    Row {
                        id: mainRow
                        anchors.left: parent.left
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 18

                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 3
                        Txt { text: "目标"; font.pixelSize: Constants.fsTiny; color: Constants.inkFaint }
                        Row {
                            spacing: 5
                            Txt {
                                anchors.baseline: parent.bottom
                                text: Loudness.hasUpper ? Loudness.targetDb.toFixed(1) : "—"
                                font.pixelSize: 23
                                font.weight: Font.DemiBold
                                color: Constants.accent
                            }
                            Txt { anchors.baseline: parent.bottom; text: "LUFS"; font.pixelSize: Constants.fsTiny; color: Constants.inkFaint }
                        }
                    }

                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 3
                        Txt { text: "偏移"; font.pixelSize: Constants.fsTiny; color: Constants.inkFaint }
                        Row {
                            spacing: 9
                            Item {
                                id: deltaSlider
                                anchors.verticalCenter: parent.verticalCenter
                                width: 170
                                height: 22
                                readonly property real cur: Loudness.globalDeltaDb
                                readonly property real ratio: Math.max(0, Math.min(1, (cur + 12) / 24))

                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    height: 4
                                    radius: 2
                                    color: Constants.line
                                    Rectangle {
                                        width: parent.width * deltaSlider.ratio
                                        height: parent.height
                                        radius: parent.radius
                                        color: Constants.accent
                                    }
                                }
                                Rectangle {
                                    x: deltaSlider.ratio * (deltaSlider.width - width)
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 15
                                    height: 15
                                    radius: 7.5
                                    color: Constants.control
                                    border.width: 2
                                    border.color: Constants.accent
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    function commit(x) {
                                        const r = Math.max(0, Math.min(1, x / width));
                                        const v = Math.round((-12 + r * 24) * 2) / 2;
                                        if (v !== Loudness.globalDeltaDb)
                                            Loudness.globalDeltaDb = v;
                                    }
                                    onPressed: function(mouse) { commit(mouse.x); }
                                    onPositionChanged: function(mouse) { if (pressed) commit(mouse.x); }
                                }
                            }
                            Txt {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 58
                                horizontalAlignment: Text.AlignRight
                                text: root.signed(Loudness.globalDeltaDb) + " dB"
                                font.pixelSize: Constants.fsBody
                                font.weight: Font.Medium
                                color: Constants.ink
                            }
                            Txt {
                                anchors.verticalCenter: parent.verticalCenter
                                visible: Loudness.globalDeltaDb > 0
                                text: "> 0 可能损失音质"
                                font.pixelSize: Constants.fsTiny
                                color: Constants.danger
                            }
                        }
                    }

                    }


                    Rectangle {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        width: 86
                        height: 30
                        radius: Constants.radiusS + 2
                        color: recalcHover.hovered && !Loudness.analyzing ? Constants.glassFillHover : Constants.glassFill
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

                /* 固定值一行 */
                Row {
                    visible: Loudness.mode === 1
                    width: parent.width
                    spacing: 14

                    Txt {
                        anchors.verticalCenter: parent.verticalCenter
                        text: "目标响度"
                        font.pixelSize: Constants.fsTiny
                        color: Constants.inkFaint
                    }

                    Rectangle {
                        anchors.verticalCenter: parent.verticalCenter
                        width: 86
                        height: 32
                        radius: Constants.radiusS + 2
                        color: Constants.controlHigh
                        border.width: 1
                        border.color: fixedInput.activeFocus ? Constants.accent : Constants.line

                        TextInput {
                            id: fixedInput
                            anchors.fill: parent
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                            verticalAlignment: TextInput.AlignVCenter
                            horizontalAlignment: TextInput.AlignRight
                            color: Constants.ink
                            font.family: Constants.fontFamily
                            font.pixelSize: Constants.fsBody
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
                        anchors.verticalCenter: parent.verticalCenter
                        text: "LUFS"
                        font.pixelSize: Constants.fsTiny
                        color: Constants.inkFaint
                    }
                }
            }
        }

        /* 曲目明细：占满剩余高度，列表在卡内滚动 */
        GlassPanel {
            id: tracksCard
            width: parent.width
            height: Math.max(220, root.height - tracksCard.y)
            radius: Constants.radiusL
            color: Constants.surface
            border.width: 1
            border.color: Constants.line

            Column {
                id: tracksColumn
                anchors.fill: parent

                /* 卡头：标题 + 计数 + 搜索 + 排序 */
                Item {
                    width: parent.width
                    height: 54

                    Row {
                        anchors.left: parent.left
                        anchors.leftMargin: 18
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 10

                        Txt {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "曲目明细"
                            font.pixelSize: Constants.fsH3
                            font.weight: Font.DemiBold
                        }

                        Txt {
                            anchors.verticalCenter: parent.verticalCenter
                            visible: Loudness.rows.length > 0
                            text: Loudness.rows.length + " 首" + (root.adjustedCount > 0 ? " · " + root.adjustedCount + " 首已调偏移" : "")
                            font.pixelSize: Constants.fsTiny
                            color: Constants.inkFaint
                        }

                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            visible: Loudness.clipCount > 0 && Loudness.mode !== 0
                            width: clipTxt.width + 14
                            height: 20
                            radius: 6
                            color: Constants.dangerSoft
                            Txt {
                                id: clipTxt
                                anchors.centerIn: parent
                                text: Loudness.clipCount + " 首可能损失音质"
                                font.pixelSize: Constants.fsTiny
                                font.weight: Font.Medium
                                color: Constants.danger
                            }
                        }
                    }

                    Row {
                        anchors.right: parent.right
                        anchors.rightMargin: 18
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 14

                        Segmented {
                            anchors.verticalCenter: parent.verticalCenter
                            options: root.sortOptions
                            currentIndex: root.sortMode
                            small: true
                            segWidth: 52
                            onActivated: function(i) {
                                root.sortMode = i;
                                Loudness.setSort(i);
                            }
                        }

                        Rectangle {
                            anchors.verticalCenter: parent.verticalCenter
                            width: 196
                            height: 30
                            radius: Constants.radiusM
                            color: Constants.controlHigh
                            border.width: 1
                            border.color: searchInput.activeFocus ? Constants.accent : Constants.lineSoft

                            IconGlyph {
                                anchors.left: parent.left
                                anchors.leftMargin: 9
                                anchors.verticalCenter: parent.verticalCenter
                                name: "search"
                                size: 14
                                color: Constants.inkFaint
                            }

                            TextInput {
                                id: searchInput
                                anchors.left: parent.left
                                anchors.leftMargin: 30
                                anchors.right: parent.right
                                anchors.rightMargin: 26
                                anchors.verticalCenter: parent.verticalCenter
                                verticalAlignment: TextInput.AlignVCenter
                                color: Constants.ink
                                font.family: Constants.fontFamily
                                font.pixelSize: Constants.fsSmall
                                selectByMouse: true
                                clip: true
                                text: root.searchText
                                onTextEdited: root.searchText = text
                            }

                            Txt {
                                visible: searchInput.text.length === 0
                                anchors.left: searchInput.left
                                anchors.verticalCenter: parent.verticalCenter
                                text: "搜索标题、作者、专辑"
                                font.pixelSize: Constants.fsSmall
                                color: Constants.inkFaint
                            }

                            Rectangle {
                                visible: searchInput.text.length > 0
                                anchors.right: parent.right
                                anchors.rightMargin: 4
                                anchors.verticalCenter: parent.verticalCenter
                                width: 22
                                height: 22
                                radius: 11
                                color: clearHover.hovered ? Constants.glassHover : "transparent"
                                IconGlyph { anchors.centerIn: parent; name: "close"; size: 10; color: Constants.inkFaint }
                                HoverHandler { id: clearHover; cursorShape: Qt.PointingHandCursor }
                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: {
                                        searchInput.text = "";
                                        root.searchText = "";
                                    }
                                }
                            }
                        }
                    }
                }

                Rectangle { width: parent.width; height: 1; color: Constants.lineSoft }

                /* 测量进度 */
                Item {
                    visible: Loudness.analyzing
                    width: parent.width
                    height: visible ? progressCol.height + 24 : 0

                    Column {
                        id: progressCol
                        x: 18
                        y: 12
                        width: parent.width - 36
                        spacing: 8

                    Item {
                        width: parent.width
                        height: 14
                        Txt {
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            text: "正在测量曲目响度"
                            font.pixelSize: Constants.fsSmall
                            color: Constants.inkMuted
                        }
                        Txt {
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            text: Loudness.done + " / " + Loudness.total
                            font.pixelSize: Constants.fsSmall
                            color: Constants.accent
                        }
                    }
                    Rectangle {
                        width: parent.width
                        height: 4
                        radius: 2
                        color: Constants.line
                        Rectangle {
                            width: parent.width * (Loudness.total > 0 ? Math.min(1, Loudness.done / Loudness.total) : 0)
                            height: parent.height
                            radius: 2
                            color: Constants.accent
                        }
                    }
                    }
                }

                /* 表头 */
                Item {
                    visible: root.filteredRows.length > 0
                    width: parent.width - 14
                    height: 34

                    Row {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 12
                        spacing: 0

                        Txt { width: parent.width - 96*2 - 108 - 64; anchors.verticalCenter: parent.verticalCenter; text: "曲目"; font.pixelSize: Constants.fsTiny; color: Constants.inkFaint }
                        Txt { width: 96; anchors.verticalCenter: parent.verticalCenter; horizontalAlignment: Text.AlignRight; text: "峰值 dBFS"; font.pixelSize: Constants.fsTiny; color: Constants.inkFaint }
                        Txt { width: 96; anchors.verticalCenter: parent.verticalCenter; horizontalAlignment: Text.AlignRight; text: "响度 LUFS"; font.pixelSize: Constants.fsTiny; color: Constants.inkFaint }
                        Txt { width: 108; anchors.verticalCenter: parent.verticalCenter; horizontalAlignment: Text.AlignRight; text: "增益 dB"; font.pixelSize: Constants.fsTiny; color: Constants.inkFaint }
                        Item { width: 40; height: 1 }
                        Item { width: 24; height: 1 }
                    }
                }

                /* 空态 / 搜索无结果 / 首次测量 */
                Item {
                    id: emptyBox
                    visible: root.filteredRows.length === 0
                    width: parent.width
                    height: visible ? Math.max(120, tracksCard.height - emptyBox.y - 12) : 0

                    Column {
                        anchors.centerIn: parent
                        spacing: 10

                        Rectangle {
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: 46; height: 46; radius: 14
                            color: Constants.glassFill
                            IconGlyph { anchors.centerIn: parent; name: root.searchText.length > 0 ? "search" : "equalizer"; size: 22; color: Constants.inkMuted }
                        }

                        Txt {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: root.searchText.length > 0 ? "没有匹配的音乐"
                                  : (Loudness.analyzing ? "正在测量 " + Loudness.done + " / " + Loudness.total + " 首"
                                                        : (Loudness.rows.length === 0 ? "还没有测量结果" : "没有匹配的音乐"))
                            font.pixelSize: Constants.fsBody
                            font.weight: Font.Medium
                            color: Constants.ink
                        }

                        Rectangle {
                            visible: root.searchText.length > 0 || (!Loudness.analyzing && Loudness.rows.length === 0)
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: 96
                            height: 30
                            radius: Constants.radiusS + 2
                            color: Constants.accent
                            Txt {
                                anchors.centerIn: parent
                                text: root.searchText.length > 0 ? "清除搜索" : "开始测量"
                                font.pixelSize: Constants.fsSmall
                                font.weight: Font.DemiBold
                                color: Constants.accentInk
                            }
                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    if (root.searchText.length > 0) {
                                        searchInput.text = "";
                                        root.searchText = "";
                                    } else {
                                        Loudness.analyze();
                                    }
                                }
                            }
                        }
                    }
                }

                /* 曲目列表 */
                ListView {
                    id: list
                    visible: root.filteredRows.length > 0
                    width: parent.width - 14
                    height: visible ? Math.max(120, tracksCard.height - list.y - 12) : 0
                    clip: true
                    model: root.filteredRows
                    spacing: 2
                    boundsBehavior: Flickable.StopAtBounds
                    interactive: false
                    ScrollBar.vertical: AppScrollBar { }

                    /* 滚轮只滚曲目列表；到边界才把事件交回外层设置页，避免两条滚动条同时移动。 */
                    WheelHandler {
                        acceptedButtons: Qt.NoButton
                        onWheel: function(event) {
                            var maxY = Math.max(0, list.contentHeight - list.height);
                            if (maxY <= 0) {
                                event.accepted = false;
                                return;
                            }
                            var dy = event.angleDelta.y !== 0 ? event.angleDelta.y / 120 * 66 : event.pixelDelta.y;
                            var next = Math.max(0, Math.min(maxY, list.contentY - dy));
                            if (next === list.contentY) {
                                event.accepted = false;
                                return;
                            }
                            list.contentY = next;
                            event.accepted = true;
                        }
                    }

                    delegate: Column {
                        id: trackItem
                        width: list.width
                        spacing: 0

                        readonly property bool expanded: root.expandedTrackId === modelData.trackId

                        Rectangle {
                            width: parent.width
                            height: 56
                            color: modelData.clipped ? Constants.withAlpha(Constants.danger, 0.09)
                                 : (trackItem.expanded ? Constants.glassFill : (rowHover.hovered ? Constants.glassHover : "transparent"))
                            radius: Constants.radiusS + 2

                            HoverHandler { id: rowHover; cursorShape: Qt.PointingHandCursor }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: root.expandedTrackId = trackItem.expanded ? -1 : modelData.trackId
                            }

                            Row {
                                anchors.fill: parent
                                anchors.leftMargin: 12
                                anchors.rightMargin: 12
                                spacing: 0

                                Item {
                                    width: parent.width - 96*2 - 108 - 64
                                    height: parent.height

                                    Row {
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: parent.width
                                        spacing: 11

                                        AlbumArt {
                                            anchors.verticalCenter: parent.verticalCenter
                                            width: 34
                                            height: 34
                                            radius: Constants.radiusS
                                            source: modelData.coverPath || ""
                                        }

                                        Column {
                                            anchors.verticalCenter: parent.verticalCenter
                                            width: parent.width - 45
                                            spacing: 3

                                            Row {
                                                width: parent.width
                                                spacing: 6
                                                Txt {
                                                    text: modelData.title
                                                    font.pixelSize: Constants.fsBody
                                                    font.weight: Font.Medium
                                                    color: modelData.clipped ? Constants.danger : Constants.ink
                                                    elide: Text.ElideRight
                                                    width: Math.min(implicitWidth, parent.width - (modelData.clipped ? 70 : 0))
                                                }
                                                Rectangle {
                                                    visible: modelData.clipped
                                                    width: clipTag.width + 12
                                                    height: 18
                                                    radius: 5
                                                    color: Constants.dangerSoft
                                                    Txt { id: clipTag; anchors.centerIn: parent; text: "可能削波"; font.pixelSize: Constants.fsTiny; color: Constants.danger }
                                                }
                                            }

                                            Txt {
                                                width: parent.width
                                                text: (modelData.artist && modelData.artist.length > 0 ? modelData.artist : "") + (modelData.album && modelData.album.length > 0 ? " · " + modelData.album : "")
                                                font.pixelSize: Constants.fsTiny
                                                color: Constants.inkFaint
                                                elide: Text.ElideRight
                                            }
                                        }
                                    }
                                }

                                /* 峰值 + 迷你条 */
                                Column {
                                    width: 96
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: 4

                                    Txt {
                                        anchors.right: parent.right
                                        text: (modelData.peakDb !== undefined ? modelData.peakDb.toFixed(1) : "—")
                                        font.pixelSize: Constants.fsSmall
                                        color: modelData.clipped ? Constants.danger : Constants.inkMuted
                                    }
                                    Rectangle {
                                        anchors.right: parent.right
                                        width: 72; height: 3; radius: 1.5
                                        color: Constants.line
                                        Rectangle {
                                            anchors.right: parent.right
                                            width: parent.width * root.peakRatio(modelData)
                                            height: parent.height
                                            radius: 1.5
                                            color: modelData.clipped ? Constants.danger : Constants.inkFaint
                                        }
                                    }
                                }

                                /* 响度 + 迷你条 */
                                Column {
                                    width: 96
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: 4

                                    Txt {
                                        anchors.right: parent.right
                                        text: (modelData.lufs !== undefined ? modelData.lufs.toFixed(1) : "—")
                                        font.pixelSize: Constants.fsSmall
                                        color: Constants.inkMuted
                                    }
                                    Rectangle {
                                        anchors.right: parent.right
                                        width: 72; height: 3; radius: 1.5
                                        color: Constants.line
                                        Rectangle {
                                            anchors.right: parent.right
                                            width: parent.width * root.lufsRatio(modelData)
                                            height: parent.height
                                            radius: 1.5
                                            color: Constants.accent
                                        }
                                    }
                                }

                                /* 增益胶囊 */
                                Item {
                                    width: 108
                                    height: parent.height

                                    Rectangle {
                                        anchors.right: parent.right
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: gainLbl.width + 18
                                        height: 24
                                        radius: 7
                                        color: modelData.clipped ? Constants.dangerSoft
                                             : (modelData.effectiveDb > 0.05 && Loudness.mode !== 0
                                                ? Constants.withAlpha(Constants.accent, 0.14)
                                                : Constants.glassFill)
                                        border.width: 1
                                        border.color: modelData.clipped ? Constants.danger
                                                      : (modelData.effectiveDb > 0.05 && Loudness.mode !== 0 ? Constants.withAlpha(Constants.accent, 0.25) : Constants.line)

                                        Row {
                                            id: gainLbl
                                            anchors.centerIn: parent
                                            spacing: 4
                                            Txt {
                                                text: root.gainText(modelData)
                                                font.pixelSize: Constants.fsSmall
                                                font.weight: Font.Medium
                                                color: modelData.clipped ? Constants.danger
                                                     : (modelData.effectiveDb > 0.05 && Loudness.mode !== 0 ? Constants.accent : Constants.ink)
                                            }
                                            Rectangle {
                                                visible: Math.abs(modelData.offsetDb) > 0.05 && Loudness.mode !== 0
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: 5; height: 5; radius: 2.5
                                                color: Constants.accent
                                            }
                                        }
                                    }
                                }

                                /* 试听 */
                                Item {
                                    width: 40
                                    height: parent.height

                                    Rectangle {
                                        anchors.centerIn: parent
                                        width: 28; height: 28; radius: 14
                                        color: auditionHover.hovered ? Constants.glassHover
                                             : (Loudness.auditionTrackId === modelData.trackId ? Constants.accent : "transparent")
                                        IconGlyph {
                                            anchors.centerIn: parent
                                            name: Loudness.auditionTrackId === modelData.trackId ? "pause" : "play"
                                            size: 12
                                            color: Loudness.auditionTrackId === modelData.trackId ? Constants.accentInk : Constants.inkMuted
                                        }
                                        HoverHandler { id: auditionHover; cursorShape: Qt.PointingHandCursor }
                                        MouseArea {
                                            anchors.fill: parent
                                            onClicked: Loudness.audition(modelData.trackId)
                                        }
                                    }
                                }

                                /* 展开箭头 */
                                Item {
                                    width: 24
                                    height: parent.height
                                    IconGlyph {
                                        anchors.centerIn: parent
                                        name: "arrowDown"
                                        size: 12
                                        color: Constants.inkFaint
                                        rotation: trackItem.expanded ? 180 : 0
                                    }
                                }
                            }
                        }

                        /* 行内展开：包络 + 偏移 */
                        Rectangle {
                            visible: trackItem.expanded
                            width: parent.width
                            height: visible ? detailBody.height + 28 : 0
                            radius: Constants.radiusS + 2
                            color: Qt.rgba(0, 0, 0, Constants.dark ? 0.22 : 0.05)
                            border.width: visible ? 1 : 0
                            border.color: Constants.lineSoft
                            clip: true

                            Item {
                                id: detailBody
                                x: 14
                                y: 14
                                width: parent.width - 28
                                height: detailRow.height

                                Row {
                                    id: detailRow
                                    width: parent.width
                                    spacing: 18

                                    /* 包络波形 */
                                    Column {
                                        width: parent.width - 254
                                        spacing: 6

                                        Item {
                                            width: parent.width
                                            height: 16
                                            Txt { anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter; text: "包络"; font.pixelSize: Constants.fsTiny; color: Constants.inkFaint }
                                            Txt {
                                                anchors.right: parent.right
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "峰值 " + root.signed(modelData.peakDb + modelData.effectiveDb) + " dBFS · 上限 -1 dBFS"
                                                font.pixelSize: Constants.fsTiny
                                                color: Constants.inkFaint
                                            }
                                        }

                                        Rectangle {
                                            width: parent.width
                                            height: 88
                                            radius: 8
                                            color: Constants.bgDeep
                                            border.width: 1
                                            border.color: Constants.lineSoft

                                            Canvas {
                                                id: waveCanvas
                                                anchors.fill: parent
                                                anchors.margins: 4
                                                property var env: modelData.envelope
                                                property real gainLinear: Math.pow(10, (modelData.effectiveDb || 0) / 20)
                                                onEnvChanged: requestPaint()
                                                onGainLinearChanged: requestPaint()
                                                onWidthChanged: requestPaint()
                                                onHeightChanged: requestPaint()
                                                Component.onCompleted: requestPaint()

                                                onPaint: {
                                                    const ctx = getContext("2d");
                                                    const w = width, h = height;
                                                    ctx.clearRect(0, 0, w, h);
                                                    if (w <= 0 || h <= 0)
                                                        return;
                                                    const mid = h / 2;
                                                    const kView = 1.25;
                                                    const unit = (h / 2 - 2) / kView;
                                                    const kCeiling = Math.pow(10, -1.0 / 20.0);
                                                    const env = waveCanvas.env || [];
                                                    const g = waveCanvas.gainLinear || 1;
                                                    const n = env.length;
                                                    if (n > 0) {
                                                        const step = w / n;
                                                        const bw = Math.max(1, step - 1);
                                                        ctx.fillStyle = Constants.accent;
                                                        ctx.globalAlpha = 0.75;
                                                        for (let i = 0; i < n; ++i) {
                                                            const amp = env[i] * g;
                                                            if (amp <= 0.0005)
                                                                continue;
                                                            const hh = Math.min(amp, kCeiling) * unit;
                                                            ctx.fillRect(i * step, mid - hh, bw, hh * 2);
                                                        }
                                                        ctx.fillStyle = Constants.danger;
                                                        ctx.globalAlpha = 0.9;
                                                        for (let i = 0; i < n; ++i) {
                                                            const amp = env[i] * g;
                                                            if (amp <= kCeiling)
                                                                continue;
                                                            const inner = kCeiling * unit;
                                                            const outer = Math.min(amp, kView) * unit;
                                                            if (outer <= inner)
                                                                continue;
                                                            ctx.fillRect(i * step, mid - outer, bw, outer - inner);
                                                            ctx.fillRect(i * step, mid + inner, bw, outer - inner);
                                                        }
                                                    }
                                                    ctx.globalAlpha = 1;
                                                    ctx.strokeStyle = modelData.clipped ? Constants.danger : Constants.inkFaint;
                                                    ctx.lineWidth = 1;
                                                    ctx.setLineDash([3, 3]);
                                                    for (const s of [1, -1]) {
                                                        const y = mid - s * kCeiling * unit;
                                                        ctx.beginPath();
                                                        ctx.moveTo(0, y + 0.5);
                                                        ctx.lineTo(w, y + 0.5);
                                                        ctx.stroke();
                                                    }
                                                    ctx.setLineDash([]);
                                                }
                                            }
                                        }
                                    }

                                    /* 偏移控制 */
                                    Column {
                                        width: 236
                                        spacing: 9

                                        Item {
                                            width: parent.width
                                            height: 32
                                            Column {
                                                anchors.left: parent.left
                                                anchors.verticalCenter: parent.verticalCenter
                                                spacing: 2
                                                Txt { text: "手动偏移"; font.pixelSize: Constants.fsTiny; color: Constants.inkFaint }
                                                Txt {
                                                    text: root.signed(modelData.offsetDb) + " dB"
                                                    font.pixelSize: 16
                                                    font.weight: Font.DemiBold
                                                    color: Math.abs(modelData.offsetDb) > 0.05 ? Constants.accent : Constants.ink
                                                }
                                            }
                                        }

                                        Item {
                                            id: offsetSlider
                                            width: parent.width
                                            height: 22
                                            readonly property real ratio: Math.max(0, Math.min(1, (modelData.offsetDb + 12) / 24))

                                            Rectangle {
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: parent.width
                                                height: 4
                                                radius: 2
                                                color: Constants.line
                                                Rectangle {
                                                    width: parent.width * offsetSlider.ratio
                                                    height: parent.height
                                                    radius: 2
                                                    color: Constants.accent
                                                }
                                            }
                                            Rectangle {
                                                x: offsetSlider.ratio * (offsetSlider.width - width)
                                                anchors.verticalCenter: parent.verticalCenter
                                                width: 15; height: 15; radius: 7.5
                                                color: Constants.control
                                                border.width: 2
                                                border.color: Constants.accent
                                            }
                                            MouseArea {
                                                anchors.fill: parent
                                                cursorShape: Qt.PointingHandCursor
                                                function commit(x) {
                                                    const r = Math.max(0, Math.min(1, x / width));
                                                    const v = Math.round((-12 + r * 24) * 2) / 2;
                                                    if (Math.abs(v - modelData.offsetDb) > 0.001)
                                                        Loudness.setOffset(modelData.trackId, v);
                                                }
                                                onPressed: function(mouse) { commit(mouse.x); }
                                                onPositionChanged: function(mouse) { if (pressed) commit(mouse.x); }
                                            }
                                        }

                                        Row {
                                            width: parent.width
                                            spacing: 8

                                            Rectangle {
                                                width: 74; height: 28; radius: Constants.radiusS + 2
                                                color: Constants.controlHigh
                                                border.width: 1
                                                border.color: offsetInput.activeFocus ? Constants.accent : Constants.line

                                                TextInput {
                                                    id: offsetInput
                                                    anchors.fill: parent
                                                    anchors.leftMargin: 8
                                                    anchors.rightMargin: 8
                                                    verticalAlignment: TextInput.AlignVCenter
                                                    horizontalAlignment: TextInput.AlignRight
                                                    color: Constants.ink
                                                    font.family: Constants.fontFamily
                                                    font.pixelSize: Constants.fsSmall
                                                    selectByMouse: true
                                                    text: root.signed(modelData.offsetDb)
                                                    onEditingFinished: {
                                                        const v = parseFloat(text);
                                                        if (!isNaN(v))
                                                            Loudness.setOffset(modelData.trackId, Math.max(-12, Math.min(12, Math.round(v * 2) / 2)));
                                                        text = root.signed(modelData.offsetDb);
                                                    }
                                                }
                                            }

                                            Rectangle {
                                                width: 70; height: 28; radius: Constants.radiusS + 2
                                                color: resetOneHover.hovered && Math.abs(modelData.offsetDb) > 0.05 ? Constants.glassFillHover : Constants.glassFill
                                                border.width: 1
                                                border.color: Constants.line
                                                opacity: Math.abs(modelData.offsetDb) > 0.05 ? 1.0 : 0.42
                                                Txt { anchors.centerIn: parent; text: "恢复此曲"; font.pixelSize: Constants.fsSmall; color: Constants.ink }
                                                HoverHandler { id: resetOneHover; cursorShape: Qt.PointingHandCursor }
                                                MouseArea {
                                                    anchors.fill: parent
                                                    enabled: Math.abs(modelData.offsetDb) > 0.05
                                                    onClicked: Loudness.resetOffset(modelData.trackId)
                                                }
                                            }

                                            Txt {
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: Loudness.mode === 0 ? "" : "自动 " + root.signed(modelData.gainDb) + " → 生效 " + root.signed(modelData.effectiveDb) + " dB"
                                                font.pixelSize: Constants.fsTiny
                                                color: Constants.inkMuted
                                            }
                                        }

                                        Txt {
                                            visible: modelData.clipped
                                            text: "峰值超过 -1 dBFS，可能削波"
                                            font.pixelSize: Constants.fsTiny
                                            color: Constants.danger
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

            }
        }
    }
}
