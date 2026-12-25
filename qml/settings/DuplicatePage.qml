import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import SwizuPlayer

/*! 设置页内嵌：音乐特征查重。顶部导航分栏（重复音乐 / 特征不一致 / 无法建立特征 / 目录优先级），
    回收站由页头按钮切换。 */
Item {
    id: root

    width: parent ? parent.width : 800
    property real availableHeight: 600
    implicitHeight: height
    height: availableHeight

    property string tab: "repeat"
    property string view: "groups"
    property int sortMode: 0
    property string noticeText: ""
    readonly property string noticeKind: noticeText.indexOf("失败") >= 0 ? "danger"
        : ((noticeText.indexOf("无法") >= 0 || noticeText.indexOf("跳过") >= 0 || noticeText.indexOf("中断") >= 0) ? "warn" : "info")

    readonly property bool busy: Duplicate.busy
    readonly property bool scanning: Duplicate.scanning
    readonly property bool cleanupRunning: Duplicate.cleanupRunning

    readonly property var sortedGroups: {
        var arr = Duplicate.groups.slice();
        if (root.sortMode === 1) {
            arr.sort(function(a, b) {
                return (a.needsChoice ? 0 : 1) - (b.needsChoice ? 0 : 1);
            });
        }
        return arr;
    }

    readonly property var tabs: {
        var out = [{ key: "repeat", label: "重复音乐", count: Duplicate.groups.length, tone: "" }];
        if (Duplicate.mismatches.length > 0)
            out.push({ key: "mismatch", label: "特征不一致", count: Duplicate.mismatches.length, tone: "warn" });
        if (Duplicate.fingerprintFailureCount > 0)
            out.push({ key: "failures", label: "无法建立特征", count: Duplicate.fingerprintFailureCount, tone: "danger" });
        out.push({ key: "priority", label: "目录优先级", count: 0, tone: "" });
        return out;
    }

    function progressRatio() {
        if (Duplicate.stage === "comparing")
            return Duplicate.compareTotal > 0 ? Math.min(1, Duplicate.compared / Duplicate.compareTotal) : 0;
        return Duplicate.analyzeTotal > 0 ? Math.min(1, Duplicate.analyzed / Duplicate.analyzeTotal) : 0;
    }
    function progressText() {
        if (Duplicate.stage === "comparing")
            return Duplicate.compared + " / " + Duplicate.compareTotal + " 首";
        return Duplicate.analyzed + " / " + Duplicate.analyzeTotal + " 首";
    }
    function progressPct() { return Math.round(root.progressRatio() * 100); }
    function fmtSize(bytes) { return (bytes / 1048576).toFixed(2) + " MB"; }
    function fmtTime(ms) { return new Date(ms).toLocaleString(); }

    Connections {
        target: Duplicate
        function onNotice(text) {
            root.noticeText = text;
        }
        function onScanCompleted(groups, presentWindow) {
        }
    }

    component Tag: Rectangle {
        property string text: ""
        property string kind: "plain"
        width: tagLabel.width + 14
        height: 20
        radius: 6
        color: kind === "keep" ? Constants.accent
             : kind === "good" ? Constants.withAlpha(Constants.accent, Constants.dark ? 0.16 : 0.12)
             : kind === "warn" ? Qt.rgba(0.96, 0.73, 0.37, 0.14)
             : kind === "danger" ? Constants.dangerSoft
             : Constants.glassFill
        border.width: kind === "keep" ? 0 : 1
        border.color: kind === "good" ? Constants.withAlpha(Constants.accent, 0.28)
                    : kind === "warn" ? Qt.rgba(0.96, 0.73, 0.37, 0.30)
                    : kind === "danger" ? Constants.withAlpha(Constants.danger, 0.35)
                    : Constants.line
        Txt {
            id: tagLabel
            anchors.centerIn: parent
            text: parent.text
            font.pixelSize: Constants.fsTiny
            font.weight: Font.Medium
            color: parent.kind === "keep" ? Constants.accentInk
                 : parent.kind === "good" ? Constants.accent
                 : parent.kind === "warn" ? (Constants.dark ? "#ffd08a" : "#8a5a12")
                 : parent.kind === "danger" ? Constants.danger
                 : Constants.inkMuted
        }
    }

    component FlatBtn: Rectangle {
        id: fb
        property string label: ""
        property string icon: ""
        property bool primary: false
        property bool active: true
        /*! 直接放在背景上的按钮才单独铺一层模糊；卡片上的按钮透出卡片即可。 */
        property bool overBackground: false
        signal clicked()
        width: fbRow.width + 24
        height: 32
        radius: Constants.radiusS + 2
        opacity: enabled ? 1.0 : 0.4
        color: fb.overBackground ? "transparent"
             : (primary ? (fbHover.hovered && enabled ? Constants.accentHover : Constants.accent)
                        : (fbHover.hovered && enabled ? Constants.glassFillHover : Constants.glassFill))
        border.width: fb.overBackground || primary ? 0 : 1
        border.color: Constants.line

        GlassPanel {
            visible: fb.overBackground
            anchors.fill: parent
            radius: fb.radius
            color: fb.primary ? (fbHover.hovered && fb.enabled ? Constants.accentHover : Constants.accent)
                 : (fbHover.hovered && fb.enabled ? Constants.glassFillHover : Constants.glassFill)
            border.width: fb.primary ? 0 : 1
            border.color: Constants.line
        }

        Row {
            id: fbRow
            anchors.centerIn: parent
            spacing: fb.icon.length > 0 ? 6 : 0
            IconGlyph {
                visible: fb.icon.length > 0
                width: visible ? 13 : 0
                height: 13
                anchors.verticalCenter: parent.verticalCenter
                name: fb.icon
                size: 13
                color: fb.primary ? Constants.accentInk : Constants.ink
            }
            Txt {
                anchors.verticalCenter: parent.verticalCenter
                text: fb.label
                font.pixelSize: Constants.fsSmall
                font.weight: fb.primary ? Font.DemiBold : Font.Normal
                color: fb.primary ? Constants.accentInk : (fb.active ? Constants.ink : Constants.inkMuted)
            }
        }
        HoverHandler { id: fbHover; cursorShape: fb.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor }
        MouseArea { anchors.fill: parent; enabled: fb.enabled; onClicked: fb.clicked() }
    }

    component Card: GlassPanel {
        default property alias body: cardCol.data
        property int spacing: 0
        width: parent ? parent.width : 0
        height: cardCol.height + 28
        radius: Constants.radiusL
        color: Constants.surface
        border.width: 1
        border.color: Constants.line
        Column {
            id: cardCol
            x: 16
            y: 14
            width: parent.width - 32
            spacing: 0
        }
    }

    FolderDialog {
        id: priorityFolderDialog
        title: "选择具有更高保留优先级的目录"
        onAccepted: Duplicate.addPriorityDirectory(selectedFolder)
    }

    Column {
        id: content
        width: parent.width
        spacing: 12

        /* ══ 页头：标题 + 总开关 + 操作 ══ */
        Item {
            width: parent.width
            height: 34

            Txt {
                anchors.left: parent.left
                anchors.leftMargin: 2
                anchors.verticalCenter: parent.verticalCenter
                text: "音乐特征查重"
                font.pixelSize: Constants.fsH2
                font.weight: Font.DemiBold
            }

            Row {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                spacing: 9

                Txt {
                    anchors.verticalCenter: parent.verticalCenter
                    text: "启用"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkMuted
                }

                ToggleSwitch {
                    anchors.verticalCenter: parent.verticalCenter
                    checked: Duplicate.enabled
                    onToggled: function(v) { Duplicate.enabled = v; }
                }

                Rectangle { anchors.verticalCenter: parent.verticalCenter; width: 1; height: 18; color: Constants.line }

                FlatBtn {
                    anchors.verticalCenter: parent.verticalCenter
                    overBackground: true
                    label: "清除查重数据"
                    active: false
                    enabled: Duplicate.enabled && !Duplicate.busy
                    onClicked: Duplicate.clearFingerprintCache()
                }

                FlatBtn {
                    anchors.verticalCenter: parent.verticalCenter
                    overBackground: true
                    icon: root.view === "trash" ? "arrowBack" : "folder"
                    label: root.view === "trash" ? "返回重复组" : "应用回收站 (" + Duplicate.appTrashEntries.length + ")"
                    onClicked: root.view = root.view === "trash" ? "groups" : "trash"
                }

                FlatBtn {
                    anchors.verticalCenter: parent.verticalCenter
                    overBackground: true
                    primary: true
                    icon: Duplicate.scanning ? "stop" : "search"
                    label: Duplicate.scanning ? "停止查重" : "开始全盘查重"
                    enabled: Duplicate.scanning || (Duplicate.enabled && !Duplicate.busy)
                    onClicked: {
                        if (Duplicate.scanning)
                            Duplicate.cancelScan();
                        else
                            Duplicate.startScan();
                    }
                }
            }
        }

        /* ══ 提示条（notice / 清理摘要 / 清理受阻） ══ */
        Rectangle {
            visible: root.noticeText.length > 0
            width: parent.width
            height: visible ? noticeTxt.height + 20 : 0
            radius: Constants.radiusM
            color: root.noticeKind === "danger" ? Constants.dangerSoft
                 : root.noticeKind === "warn" ? Qt.rgba(0.96, 0.73, 0.37, 0.10)
                 : Constants.glassFill
            border.width: 1
            border.color: root.noticeKind === "danger" ? Constants.danger
                        : root.noticeKind === "warn" ? Qt.rgba(0.96, 0.73, 0.37, 0.30)
                        : Constants.line

            IconGlyph {
                x: 12
                y: 11
                name: root.noticeKind === "danger" ? "info" : (root.noticeText.indexOf("完成") >= 0 ? "check" : "info")
                size: 14
                color: root.noticeKind === "danger" ? Constants.danger
                     : root.noticeKind === "warn" ? (Constants.dark ? "#ffd08a" : "#8a5a12")
                     : Constants.accent
            }

            Txt {
                id: noticeTxt
                x: 34
                y: 10
                width: parent.width - 66
                text: root.noticeText
                font.pixelSize: Constants.fsSmall
                color: Constants.ink
                wrapMode: Text.WordWrap
                lineHeight: 1.25
            }
            IconGlyph { anchors.right: parent.right; anchors.rightMargin: 10; anchors.top: parent.top; anchors.topMargin: 10; name: "close"; size: 11; color: Constants.inkMuted }
            MouseArea { anchors.fill: parent; onClicked: root.noticeText = "" }
        }

        Card {
            visible: Duplicate.lastCleanupSummary.length > 0 && !Duplicate.cleanupRunning
            Rectangle {
                width: parent.width
                height: summaryRow.height + 20
                radius: Constants.radiusM
                color: Duplicate.lastCleanupSummary.indexOf("失败") >= 0 ? Constants.dangerSoft : Constants.glassFill
                border.width: 1
                border.color: Duplicate.lastCleanupSummary.indexOf("失败") >= 0 ? Constants.danger : Constants.line
                Row {
                    id: summaryRow
                    x: 12
                    y: 10
                    width: parent.width - 24
                    spacing: 10
                    Txt {
                        width: parent.width - (retryCleanup.visible ? retryCleanup.width + 10 : 0)
                        text: Duplicate.lastCleanupSummary
                        font.pixelSize: Constants.fsSmall
                        color: Constants.ink
                        wrapMode: Text.WordWrap
                        lineHeight: 1.3
                    }
                    FlatBtn {
                        id: retryCleanup
                        anchors.verticalCenter: parent.verticalCenter
                        visible: Duplicate.lastCleanupSummary.indexOf("失败") >= 0 && !Duplicate.busy
                        label: "重试清理"
                        onClicked: Duplicate.requestCleanup()
                    }
                }
            }
        }

        Card {
            visible: Duplicate.pendingVolume && Duplicate.pendingVolume.total > 0
            Rectangle {
                width: parent.width
                height: blockedCol.height + 24
                radius: Constants.radiusM
                color: Qt.rgba(0.96, 0.73, 0.37, 0.08)
                border.width: 1
                border.color: Qt.rgba(0.96, 0.73, 0.37, 0.32)

                Column {
                    id: blockedCol
                    x: 14
                    y: 12
                    width: parent.width - 28
                    spacing: 9

                    Row {
                        spacing: 8
                        IconGlyph { anchors.verticalCenter: parent.verticalCenter; name: "folder"; size: 15; color: Constants.dark ? "#ffd08a" : "#8a5a12" }
                        Txt {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "该存储介质不能保证进入回收站"
                            font.pixelSize: Constants.fsBody
                            font.weight: Font.DemiBold
                            color: Constants.ink
                        }
                    }

                    Txt {
                        width: parent.width
                        text: "卷 " + Duplicate.pendingVolume.label + "（第 " + Duplicate.pendingVolume.index + " / " + Duplicate.pendingVolume.total + " 个）· "
                              + Duplicate.pendingVolume.count + " 个待处理文件，共 " + root.fmtSize(Duplicate.pendingVolume.bytes)
                              + " · 原因：" + Duplicate.pendingVolume.reason
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkMuted
                        wrapMode: Text.WordWrap
                    }

                    Flow {
                        width: parent.width
                        spacing: 8
                        FlatBtn {
                            primary: true
                            label: "存入应用数据目录的回收站"
                            onClicked: Duplicate.chooseCleanupMode(0)
                        }
                        FlatBtn {
                            label: "跳过此介质"
                            onClicked: Duplicate.chooseCleanupMode(2)
                        }
                        FlatBtn {
                            label: "彻底删除此卷的待处理文件"
                            onClicked: Duplicate.chooseCleanupMode(1)
                        }
                        FlatBtn {
                            label: "取消本次清理"
                            active: false
                            onClicked: Duplicate.cancelCleanupDecision()
                        }
                    }
                }
            }
        }

        /* ══ 顶部导航 ══ */
        Item {
            visible: root.view === "groups"
            width: parent.width
            height: 38

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: Constants.line
            }

            Row {
                anchors.left: parent.left
                anchors.leftMargin: 2
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                spacing: 26

                Repeater {
                    model: root.tabs
                    delegate: Item {
                        property var tb: modelData
                        property bool active: root.tab === tb.key
                        width: tabRow.width
                        height: 38

                        Row {
                            id: tabRow
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 7

                            Rectangle {
                                visible: tb.tone.length > 0
                                anchors.verticalCenter: parent.verticalCenter
                                width: 6; height: 6; radius: 3
                                color: tb.tone === "danger" ? Constants.danger : (Constants.dark ? "#f4b95e" : "#b7791f")
                            }
                            Txt {
                                anchors.verticalCenter: parent.verticalCenter
                                text: tb.label
                                font.pixelSize: Constants.fsBody
                                font.weight: parent.parent.active ? Font.DemiBold : Font.Normal
                                color: parent.parent.active ? Constants.ink : Constants.inkMuted
                            }
                            Rectangle {
                                visible: tb.count > 0
                                anchors.verticalCenter: parent.verticalCenter
                                width: cntTxt.width + 12; height: 18; radius: 6
                                color: Constants.glassFill
                                Txt { id: cntTxt; anchors.centerIn: parent; text: tb.count; font.pixelSize: Constants.fsTiny; color: Constants.inkMuted }
                            }
                        }

                        Rectangle {
                            visible: parent.active
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            height: 2
                            radius: 1
                            color: Constants.accent
                        }

                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.tab = parent.tb.key
                        }
                    }
                }
            }

            /* 重复音乐：排序 */
            Segmented {
                visible: root.tab === "repeat" && Duplicate.groups.length > 0
                anchors.right: parent.right
                anchors.rightMargin: 2
                anchors.verticalCenter: parent.verticalCenter
                small: true
                glassTrack: true
                segWidth: 68
                options: ["默认排序", "未选择置顶"]
                currentIndex: root.sortMode
                onActivated: function(i) { root.sortMode = i; }
            }
        }

        /* 内容区在页面内滚动，页面总高不超过可用高度 */
        Flickable {
            id: bodyFlick
            width: parent.width
            height: Math.max(200, root.height - bodyFlick.y)
            contentWidth: width
            contentHeight: bodyColumn.height
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: AppScrollBar { }

            Column {
                id: bodyColumn
                width: bodyFlick.width - 14
                spacing: 12

            /* ══ 回收站视图 ══ */
            Column {
                visible: root.view === "trash"
                width: parent.width
                spacing: 12
    
                Card {
                    Row {
                        width: parent.width
                        height: 28
                        spacing: 10
                        Txt {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "应用回收站"
                            font.pixelSize: Constants.fsH3
                            font.weight: Font.DemiBold
                        }
                        Tag { anchors.verticalCenter: parent.verticalCenter; text: Duplicate.appTrashEntries.length + " 个文件"; kind: "plain" }
                        Item { width: parent.width - 320; height: 1 }
                        FlatBtn {
                            anchors.verticalCenter: parent.verticalCenter
                            label: "在资源管理器中打开"
                            onClicked: Duplicate.openAppTrashFolder()
                        }
                    }
                }
    
                Card {
                    visible: Duplicate.appTrashEntries.length === 0
                    Item {
                        width: parent.width
                        height: 180
                        Column {
                            anchors.centerIn: parent
                            spacing: 10
                            Rectangle {
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: 46; height: 46; radius: 14
                                color: Constants.glassFill
                                IconGlyph { anchors.centerIn: parent; name: "delete"; size: 22; color: Constants.inkMuted }
                            }
                            Txt { anchors.horizontalCenter: parent.horizontalCenter; text: "应用回收站为空"; font.pixelSize: Constants.fsBody; font.weight: Font.Medium; color: Constants.ink }
                        }
                    }
                }
    
                Repeater {
                    model: Duplicate.appTrashEntries
                    delegate: Card {
                        property var entry: modelData
                        Row {
                            width: parent.width
                            height: 46
                            spacing: 12
    
                            Column {
                                anchors.verticalCenter: parent.verticalCenter
                                width: parent.width - 92
                                spacing: 3
                                Txt { width: parent.width; text: entry.originalName; font.pixelSize: Constants.fsBody; font.weight: Font.Medium; color: Constants.ink; elide: Text.ElideRight }
                                Txt { width: parent.width; text: entry.originalPath; font.pixelSize: Constants.fsTiny; color: Constants.inkFaint; elide: Text.ElideMiddle }
                                Txt { text: root.fmtSize(entry.size) + " · 移入时间 " + root.fmtTime(entry.movedAtMs); font.pixelSize: Constants.fsTiny; color: Constants.inkFaint }
                            }
    
                            FlatBtn {
                                anchors.verticalCenter: parent.verticalCenter
                                primary: true
                                label: "还原"
                                onClicked: Duplicate.restoreAppTrashEntry(entry.entryId)
                            }
                        }
                    }
                }
            }

            /* ══ 重复音乐 ══ */
            Column {
                visible: root.view === "groups" && root.tab === "repeat"
                width: parent.width
                spacing: 12
    
                /* 处理中（分析 / 比对 / 清理） */
                Card {
                    visible: Duplicate.scanning || Duplicate.cleanupRunning
                    Item {
                        width: parent.width
                        height: 210
                        Column {
                            anchors.centerIn: parent
                            spacing: 9
    
                            Txt {
                                anchors.horizontalCenter: parent.horizontalCenter
                                visible: Duplicate.scanning
                                text: root.progressPct() + "%"
                                font.pixelSize: 42
                                font.weight: Font.DemiBold
                                color: Constants.accent
                            }
                            Txt {
                                anchors.horizontalCenter: parent.horizontalCenter
                                text: Duplicate.cleanupRunning ? "正在清理"
                                      : (Duplicate.stage === "comparing" ? "正在全库比对" : "正在分析音乐特征")
                                font.pixelSize: Constants.fsBody
                                font.weight: Font.Medium
                                color: Constants.ink
                            }
                            Txt {
                                anchors.horizontalCenter: parent.horizontalCenter
                                visible: Duplicate.scanning
                                text: root.progressText()
                                font.pixelSize: Constants.fsSmall
                                color: Constants.inkMuted
                            }
                            Rectangle {
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: 320
                                height: 4
                                radius: 2
                                color: Constants.line
                                Rectangle {
                                    width: parent.width * (Duplicate.scanning ? root.progressRatio() : 0.34)
                                    height: parent.height
                                    radius: 2
                                    color: Constants.accent
                                }
                            }
                        }
                    }
                }
    
                Card {
                    visible: !Duplicate.scanning && !Duplicate.cleanupRunning && Duplicate.groups.length === 0
                    Item {
                        width: parent.width
                        height: 200
                        Column {
                            anchors.centerIn: parent
                            spacing: 10
                            Rectangle {
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: 46; height: 46; radius: 14
                                color: Constants.glassFill
                                IconGlyph {
                                    anchors.centerIn: parent
                                    name: Duplicate.enabled ? "check" : "lock"
                                    size: 22
                                    color: Constants.inkMuted
                                }
                            }
                            Txt {
                                anchors.horizontalCenter: parent.horizontalCenter
                                text: !Duplicate.enabled ? "音乐特征查重未开启"
                                      : (Duplicate.mismatches.length > 0 ? "没有重复组" : "没有发现重复音乐")
                                font.pixelSize: Constants.fsBody
                                font.weight: Font.Medium
                                color: Constants.ink
                            }
                            FlatBtn {
                                anchors.horizontalCenter: parent.horizontalCenter
                                visible: Duplicate.enabled
                                primary: true
                                label: "重新查重"
                                onClicked: Duplicate.startScan()
                            }
                        }
                    }
                }
    
                Repeater {
                    model: Duplicate.scanning || Duplicate.cleanupRunning ? [] : root.sortedGroups
                    delegate: Card {
                        id: groupCard
                        property var gd: modelData
    
                        Row {
                            width: parent.width
                            height: 30
                            spacing: 8
    
                            Txt {
                                anchors.verticalCenter: parent.verticalCenter
                                text: (index + 1 < 10 ? "0" : "") + (index + 1)
                                font.pixelSize: Constants.fsTiny
                                color: Constants.inkFaint
                                width: 18
                            }
                            Txt {
                                anchors.verticalCenter: parent.verticalCenter
                                text: "重复组 · " + gd.memberCount + " 首"
                                font.pixelSize: Constants.fsSmall
                                font.weight: Font.DemiBold
                                color: Constants.inkMuted
                            }
                            Tag {
                                anchors.verticalCenter: parent.verticalCenter
                                text: gd.needsChoice ? "待确认" : "已保留"
                                kind: gd.needsChoice ? "warn" : "good"
                            }
                            Item { width: parent.width - 330; height: 1 }
                            FlatBtn {
                                anchors.verticalCenter: parent.verticalCenter
                                label: "忽略此组"
                                active: false
                                onClicked: Duplicate.ignoreGroup(gd.id)
                            }
                        }
    
                        Repeater {
                            model: gd.members
                            delegate: Item {
                                property var md: modelData
                                property var grp: parent && parent.parent ? parent.parent.gd : null
                                width: parent.width
                                height: 62
                                Rectangle {
                                    anchors.fill: parent
                                    anchors.topMargin: 4
                                    radius: Constants.radiusS + 2
                                    color: md.keeper ? Constants.withAlpha(Constants.accent, Constants.dark ? 0.12 : 0.09) : "transparent"
                                    border.width: 1
                                    border.color: md.keeper ? Constants.withAlpha(Constants.accent, 0.35) : Constants.lineSoft
                                    Rectangle {
                                        visible: md.keeper
                                        anchors.left: parent.left
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 3; height: 38; radius: 1.5
                                        color: Constants.accent
                                    }
                                }
    
                                Row {
                                    anchors.fill: parent
                                    anchors.leftMargin: 12
                                    anchors.rightMargin: 10
                                    anchors.topMargin: 4
                                    spacing: 11
    
                                    Tag {
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 52
                                        text: md.keeper ? "保留" : (grp && grp.needsChoice ? "待确认" : "待处理")
                                        kind: md.keeper ? "keep" : (grp && grp.needsChoice ? "warn" : "plain")
                                    }
    
                                    Column {
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: parent.width - 52 - 84 - 30
                                        spacing: 3
    
                                        Row {
                                            width: parent.width
                                            spacing: 6
                                            Txt {
                                                text: md.title
                                                font.pixelSize: Constants.fsBody
                                                font.weight: Font.Medium
                                                color: Constants.ink
                                                elide: Text.ElideRight
                                                width: Math.min(implicitWidth, parent.width - (md.artist.length > 0 ? 120 : 60))
                                            }
                                            Txt {
                                                visible: md.artist.length > 0
                                                anchors.baseline: parent.bottom
                                                text: "— " + md.artist
                                                font.pixelSize: Constants.fsSmall
                                                color: Constants.inkMuted
                                                elide: Text.ElideRight
                                            }
                                            Txt {
                                                anchors.baseline: parent.bottom
                                                text: md.durationText
                                                font.pixelSize: Constants.fsTiny
                                                color: Constants.inkFaint
                                            }
                                        }
    
                                        Row {
                                            width: parent.width
                                            spacing: 6
                                            Txt { text: md.qualityLabel; font.pixelSize: Constants.fsTiny; color: Constants.accent }
                                            Txt { visible: !md.available; text: "· 文件不可用"; font.pixelSize: Constants.fsTiny; color: Constants.danger }
                                        }
    
                                        Txt {
                                            width: parent.width
                                            text: md.path
                                            font.family: "Consolas"
                                            font.pixelSize: Constants.fsTiny
                                            color: Constants.inkFaint
                                            elide: Text.ElideMiddle
                                        }
                                    }
    
                                    FlatBtn {
                                        anchors.verticalCenter: parent.verticalCenter
                                        visible: !md.keeper
                                        label: "设为保留"
                                        onClicked: Duplicate.setKeeper(grp.id, md.path)
                                    }
                                }
                            }
                        }
                    }
                }
            }
    
            /* ══ 特征不一致 ══ */
            Column {
                visible: root.view === "groups" && root.tab === "mismatch"
                width: parent.width
                spacing: 12
    
                Repeater {
                    model: Duplicate.mismatches
                    delegate: Card {
                        property var mm: modelData
                        property int mmIndex: index
    
                        Row {
                            width: parent.width
                            height: 24
                            spacing: 8
                            Txt {
                                anchors.verticalCenter: parent.verticalCenter
                                text: mm.title + (mm.artist.length > 0 ? " — " + mm.artist : "")
                                font.pixelSize: Constants.fsBody
                                font.weight: Font.DemiBold
                                color: Constants.ink
                            }
                            Item { width: parent.width - 400; height: 1 }
                            Txt {
                                anchors.verticalCenter: parent.verticalCenter
                                text: mm.reason
                                font.pixelSize: Constants.fsSmall
                                color: Constants.dark ? "#ffd08a" : "#8a5a12"
                            }
                        }
    
                        /* 条目 1：该路径 */
                        Item {
                            width: parent.width
                            height: 48
                            Rectangle {
                                anchors.fill: parent
                                anchors.topMargin: 5
                                radius: Constants.radiusS + 2
                                color: Qt.rgba(0, 0, 0, Constants.dark ? 0.18 : 0.04)
                                border.width: 1
                                border.color: Constants.lineSoft
                            }
                            Row {
                                anchors.fill: parent
                                anchors.leftMargin: 10
                                anchors.rightMargin: 10
                                anchors.topMargin: 5
                                spacing: 9
    
                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 18; height: 18; radius: 9
                                    color: Constants.glassFill
                                    Txt { anchors.centerIn: parent; text: "1"; font.pixelSize: Constants.fsTiny; color: Constants.inkMuted }
                                }
                                Txt {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: parent.width - 18 - 9 - 9 - 130 - 30 - 34
                                    text: mm.path
                                    font.family: "Consolas"
                                    font.pixelSize: Constants.fsSmall
                                    color: Constants.ink
                                    elide: Text.ElideMiddle
                                }
                                Txt {
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: mm.qualityLabel
                                    font.pixelSize: Constants.fsTiny
                                    color: Constants.inkFaint
                                }
                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 28; height: 28; radius: 14
                                    color: auditionHover1.hovered ? Constants.glassHover : "transparent"
                                    IconGlyph { anchors.centerIn: parent; name: "play"; size: 12; color: Constants.inkMuted }
                                    HoverHandler { id: auditionHover1; cursorShape: Qt.PointingHandCursor }
                                    MouseArea { anchors.fill: parent; onClicked: Loudness.auditionPath(mm.path) }
                                }
                            }
                        }
    
                        /* 条目 2：参照路径 */
                        Item {
                            width: parent.width
                            height: 48
                            Rectangle {
                                anchors.fill: parent
                                anchors.topMargin: 5
                                radius: Constants.radiusS + 2
                                color: Qt.rgba(0, 0, 0, Constants.dark ? 0.18 : 0.04)
                                border.width: 1
                                border.color: Constants.lineSoft
                            }
                            Row {
                                anchors.fill: parent
                                anchors.leftMargin: 10
                                anchors.rightMargin: 10
                                anchors.topMargin: 5
                                spacing: 9
    
                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 18; height: 18; radius: 9
                                    color: Constants.glassFill
                                    Txt { anchors.centerIn: parent; text: "2"; font.pixelSize: Constants.fsTiny; color: Constants.inkMuted }
                                }
                                Txt {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: parent.width - 18 - 9 - 9 - 130 - 30 - 34
                                    text: mm.referencePath
                                    font.family: "Consolas"
                                    font.pixelSize: Constants.fsSmall
                                    color: Constants.ink
                                    elide: Text.ElideMiddle
                                }
                                Txt {
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: mm.referenceQualityLabel
                                    font.pixelSize: Constants.fsTiny
                                    color: Constants.inkFaint
                                }
                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 28; height: 28; radius: 14
                                    color: auditionHover2.hovered ? Constants.glassHover : "transparent"
                                    IconGlyph { anchors.centerIn: parent; name: "play"; size: 12; color: Constants.inkMuted }
                                    HoverHandler { id: auditionHover2; cursorShape: Qt.PointingHandCursor }
                                    MouseArea { anchors.fill: parent; onClicked: Loudness.auditionPath(mm.referencePath) }
                                }
                            }
                        }
    
                        Item {
                            width: parent.width
                            height: 34
                            FlatBtn {
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                primary: true
                                label: "拆分为独立曲目"
                                onClicked: Library.splitTrackPath(mm.trackId, mm.path)
                            }
                        }
                    }
                }
            }
    
            /* ══ 无法建立特征 ══ */
            Column {
                visible: root.view === "groups" && root.tab === "failures"
                width: parent.width
                spacing: 12
    
                Card {
                    Row {
                        width: parent.width
                        height: 28
                        spacing: 10
                        Txt {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "无法建立特征"
                            font.pixelSize: Constants.fsH3
                            font.weight: Font.DemiBold
                        }
                        Tag { anchors.verticalCenter: parent.verticalCenter; text: Duplicate.fingerprintFailureCount + " 条"; kind: "danger" }
                        Item { width: parent.width - 320; height: 1 }
                        FlatBtn {
                            anchors.verticalCenter: parent.verticalCenter
                            label: "重试分析"
                            onClicked: Duplicate.retryFailedFingerprints()
                        }
                    }
                }
    
                Card {
                    Repeater {
                        model: Duplicate.fingerprintFailures
                        delegate: Item {
                            property var ff: modelData
                            width: parent.width
                            height: 44
                            Row {
                                anchors.fill: parent
                                spacing: 10
                                Txt {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 130
                                    text: ff.title
                                    font.pixelSize: Constants.fsSmall
                                    font.weight: Font.DemiBold
                                    color: Constants.ink
                                    elide: Text.ElideRight
                                }
                                Txt {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: parent.width - 130 - 10 - 270 - 10
                                    text: ff.path
                                    font.family: "Consolas"
                                    font.pixelSize: Constants.fsTiny
                                    color: Constants.inkFaint
                                    elide: Text.ElideMiddle
                                }
                                Txt {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 270
                                    horizontalAlignment: Text.AlignRight
                                    text: ff.reason
                                    font.pixelSize: Constants.fsTiny
                                    color: Constants.danger
                                    elide: Text.ElideRight
                                }
                            }
                            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Constants.lineSoft }
                        }
                    }
                }
            }
    
            /* ══ 目录优先级 ══ */
            Column {
                visible: root.view === "groups" && root.tab === "priority"
                width: parent.width
                spacing: 12
    
                Card {
                    Repeater {
                        model: Duplicate.directoryPriority
                        delegate: Item {
                            property string dirPath: modelData
                            property int dirIndex: index
                            width: parent.width
                            height: 38
    
                            Row {
                                anchors.fill: parent
                                spacing: 8
                                Txt {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 18
                                    text: (parent.parent.dirIndex + 1)
                                    font.pixelSize: Constants.fsSmall
                                    color: Constants.accent
                                }
                                Txt {
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: parent.width - 18 - 8 - 120
                                    text: parent.parent.dirPath
                                    font.pixelSize: Constants.fsSmall
                                    color: Constants.ink
                                    elide: Text.ElideMiddle
                                }
                                FlatBtn {
                                    anchors.verticalCenter: parent.verticalCenter
                                    label: "↑"
                                    enabled: parent.parent.dirIndex > 0
                                    onClicked: Duplicate.movePriorityDirectory(parent.parent.dirIndex, -1)
                                }
                                FlatBtn {
                                    anchors.verticalCenter: parent.verticalCenter
                                    label: "↓"
                                    enabled: parent.parent.dirIndex + 1 < Duplicate.directoryPriority.length
                                    onClicked: Duplicate.movePriorityDirectory(parent.parent.dirIndex, 1)
                                }
                                FlatBtn {
                                    anchors.verticalCenter: parent.verticalCenter
                                    label: "×"
                                    onClicked: Duplicate.removePriorityDirectory(parent.parent.dirIndex)
                                }
                            }
                            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Constants.lineSoft }
                        }
                    }
    
                    Item {
                        width: parent.width
                        height: 40
    
                        Txt {
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            visible: Duplicate.directoryPriority.length === 0
                            text: "尚未设置目录优先级"
                            font.pixelSize: Constants.fsSmall
                            color: Constants.inkFaint
                        }
    
                        FlatBtn {
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            icon: "add"
                            label: "添加目录…"
                            onClicked: priorityFolderDialog.open()
                        }
                    }
                }
            }
            }
        }

    }
}
