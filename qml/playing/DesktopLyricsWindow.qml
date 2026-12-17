import QtQuick
import QtQuick.Dialogs
import QtQuick.Window
import SwizuPlayer

/*! 桌面歌词：独立于主窗口的置顶透明浮窗。

    只使用 LRC 的整行时间轴：当前句用「当前句颜色」加粗放大，下一句用「下一句颜色」
    缩小淡显，不做逐字染色。支持横向两行排版与纵向排版（字从上到下、列从右到左）。
    字体、字号、两种颜色、排版方向、透明度和是否显示下一句均可调整并持久化。
    解锁时悬停浮窗可显示工具条，按住拖动，Ctrl + 滚轮调字号；锁定后鼠标穿透。 */
Window {
    id: root
    objectName: "desktopLyricsWindow"
    title: "Swizu 桌面歌词"

    visible: DesktopLyrics.enabled
    color: "transparent"
    /* 独立顶层窗口，不跟随主窗口最小化；Qt.Tool 不占任务栏，也不出现在切换列表。
       WindowDoesNotAcceptFocus 保证点击工具条不抢主窗口输入焦点；
       WindowTransparentForInput 让锁定状态下的鼠标事件穿透到下层窗口。 */
    transientParent: null
    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint
           | Qt.WindowDoesNotAcceptFocus
           | (root.locked ? Qt.WindowTransparentForInput : 0)

    readonly property bool locked: DesktopLyrics.locked
    readonly property bool verticalMode: DesktopLyrics.verticalLayout
    readonly property int fontSize: DesktopLyrics.fontSize
    readonly property color currentColor: DesktopLyrics.currentColor
    readonly property color nextColor: DesktopLyrics.nextColor
    readonly property string lyricFontFamily: DesktopLyrics.fontFamily.length > 0
                                              ? DesktopLyrics.fontFamily : Constants.fontFamily
    readonly property real textOpacity: DesktopLyrics.opacity
    readonly property bool showNextLine: DesktopLyrics.showNextLine

    readonly property real topPad: 18
    readonly property real bottomPad: 12
    readonly property real toolbarGap: 8
    readonly property real toolbarHeight: 40
    readonly property real verticalPadding: 24
    readonly property real settingsPanelWidth: 520
    readonly property real settingsGap: 8
    readonly property int panelPadV: 14
    readonly property var lyricColorPresets: ["#FFFFFF", "#38BDF8", "#FDE047", "#F9A8D4", "#86EFAC", "#FB923C"]

    /* 横向排版的宽度按屏幕可用宽度收放，高度由换行结果决定。
       纵向排版则是窄条：列数由文字长短决定，窗口跟随内容收放。
       桌面歌词的设置面板直接嵌在悬浮窗底部，打开时窗口临时加宽加高，
       关闭后收回到歌词本身的大小。 */
    readonly property real horizontalWidth: Math.max(360, Math.min(1160, Screen.desktopAvailableWidth - 80))
    readonly property real hPad: Math.max(24, Math.round(width * 0.04))
    readonly property real lyricsHeight: root.verticalMode ? verticalRow.implicitHeight : lyricColumn.implicitHeight
    readonly property real baseWidth: root.verticalMode
                                            ? Math.max(toolbarRow.implicitWidth + 36,
                                                       verticalRow.implicitWidth + root.verticalPadding * 2)
                                            : root.horizontalWidth
    readonly property real settingsOpenWidth: Math.max(root.horizontalWidth, root.settingsPanelWidth + 24)
    width: root.settingsOpen ? root.settingsOpenWidth : root.baseWidth
    height: root.topPad + root.lyricsHeight + root.bottomPad
            + (root.locked ? 0 : root.toolbarGap + root.toolbarHeight
               + (root.settingsOpen ? root.settingsGap + settingsPanel.height : 0))

    property var lines: []
    property bool geometryReady: false
    property string hoveredButton: ""
    property string pressedButton: ""
    property bool settingsOpen: false
    property string hoveredControl: ""
    property string pressedControl: ""
    property bool sliderDragging: false

    readonly property bool hasTrack: Player.sourceFile.length > 0
    readonly property bool timed: lines.length > 0 && lines[0].time >= 0
    readonly property int currentIndex: Lyrics.currentIndex
    readonly property bool hint: lines.length === 0

    readonly property string primaryText: {
        if (root.lines.length === 0)
            return root.hasTrack ? "暂无歌词" : "未在播放";
        if (!root.timed)
            return root.lineText(0);
        return root.lineText(Math.max(0, root.currentIndex));
    }
    readonly property string secondaryText: {
        if (!root.showNextLine || root.lines.length === 0)
            return "";
        if (!root.timed)
            return root.lineText(1);
        return root.lineText(Math.max(0, root.currentIndex) + 1);
    }
    /* 只有时间轴歌词走过首句时间戳之后，当前行才使用高亮色；前奏里首句只是预告。 */
    readonly property bool primaryActive: lines.length > 0 && (!timed || currentIndex >= 0)
    readonly property int primaryPixelSize: hint ? Math.max(16, Math.round(fontSize * 0.6))
                                                 : fontSize
    readonly property int secondaryPixelSize: Math.max(14, Math.round(fontSize * 0.66))
    readonly property bool toolbarShown: !root.locked && (pointer.containsMouse || root.settingsOpen)

    /* ── 纵向排版 ─────────────────────────────────────────────
       每列放一段文字，超过屏幕可用高度的长句自动拆成多列。
       列顺序：当前句的列在右，下一句的列排在左边（传统竖排从右向左读）。 */
    readonly property real vColumnGap: Math.max(8, Math.round(fontSize * 0.28))
    readonly property real vColumnWidth: Math.ceil(fontSize * 1.18)
    readonly property real vNextColumnWidth: Math.ceil(secondaryPixelSize * 1.25)
    readonly property int vAdvance: Math.max(1, Math.ceil(fontSize * 1.42))
    readonly property int vMaxChars: Math.max(3, Math.floor(Math.max(120,
        Screen.desktopAvailableHeight - root.topPad - root.bottomPad
        - root.toolbarHeight - root.toolbarGap - 24) / root.vAdvance))
    readonly property var verticalColumns: {
        if (!root.verticalMode)
            return [];
        var result = [];
        var maxChars = root.vMaxChars;
        var addText = function(text, isPrimary) {
            if (!text || text.length === 0)
                return;
            var paragraphs = String(text).split("\n");
            for (var p = 0; p < paragraphs.length; ++p) {
                var chars = [];
                for (var k = 0; k < paragraphs[p].length; ++k)
                    chars.push(paragraphs[p].charAt(k));
                if (chars.length === 0)
                    continue;
                for (var i = 0; i < chars.length; i += maxChars) {
                    var chunk = chars.slice(i, i + maxChars);
                    result.push({ columnText: chunk.join("\n"), primary: isPrimary });
                }
            }
        };
        addText(root.primaryText, true);
        if (root.showNextLine && root.secondaryText.length > 0)
            addText(root.secondaryText, false);
        return result;
    }

    function lineText(i) {
        if (i < 0 || i >= root.lines.length)
            return "";
        const item = root.lines[i];
        if (!item || !item.texts || item.texts.length === 0)
            return "";
        const parts = [];
        for (let k = 0; k < item.texts.length; ++k) {
            const s = String(item.texts[k]);
            if (s.length > 0)
                parts.push(s);
        }
        return parts.join("\n");
    }

    function reloadLyrics() {
        root.lines = Lyrics.lines();
    }

    /* ── 窗口位置：恢复、约束与持久化 ───────────────────────── */
    function restorePosition() {
        const p = DesktopLyrics.restoredPosition(Math.round(root.width), Math.round(root.height));
        root.x = Math.round(p.x);
        root.y = Math.round(p.y);
        root.geometryReady = true;
    }

    function ensureOnScreen() {
        if (!root.visible || !root.geometryReady)
            return;
        const p = DesktopLyrics.clampedPosition(Math.round(root.x), Math.round(root.y),
                                                Math.round(root.width), Math.round(root.height));
        if (p.x !== root.x || p.y !== root.y) {
            root.x = Math.round(p.x);
            root.y = Math.round(p.y);
        }
    }

    function savePosition() {
        if (!root.geometryReady)
            return;
        DesktopLyrics.savePosition(Math.round(root.x), Math.round(root.y));
    }

    /* 打开 / 关闭内嵌设置面板。面板只改变窗口宽度（纵向排版时窗口会加宽）；
       为保持歌词视觉中心不跳，左右对称地挪动窗口左边界。 */
    function setSettingsOpen(open) {
        const next = open && !root.locked;
        if (root.settingsOpen === next)
            return;
        const oldWidth = root.width;
        root.settingsOpen = next;
        const newWidth = next ? root.settingsOpenWidth : root.baseWidth;
        const dx = Math.round((newWidth - oldWidth) / 2);
        if (dx !== 0 && root.geometryReady)
            root.x = Math.round(root.x) - dx;
        root.hoveredControl = "";
        root.pressedControl = "";
        root.sliderDragging = false;
    }

    function toggleSettings() {
        root.setSettingsOpen(!root.settingsOpen);
    }

    function sameColor(a, b) {
        return Math.abs(a.r - b.r) < 0.002 && Math.abs(a.g - b.g) < 0.002 && Math.abs(a.b - b.b) < 0.002;
    }

    function insideItem(item, px, py) {
        if (!item || !item.visible)
            return false;
        const p = item.mapToItem(frame, 0, 0);
        return px >= p.x && px <= p.x + item.width && py >= p.y && py <= p.y + item.height;
    }

    /* 内嵌设置面板的控件命中检测（控件只是视觉件，交互统一走 pointer）。 */
    function panelControlAt(px, py) {
        if (!root.settingsOpen || root.locked)
            return "";
        if (root.insideItem(fontButton, px, py))
            return "font";
        if (root.insideItem(layoutHorizontalButton, px, py))
            return "layoutH";
        if (root.insideItem(layoutVerticalButton, px, py))
            return "layoutV";
        for (let i = 0; i < root.lyricColorPresets.length; ++i) {
            if (root.insideItem(currentSwatches.itemAt(i), px, py))
                return "current" + i;
            if (root.insideItem(nextSwatches.itemAt(i), px, py))
                return "next" + i;
        }
        if (root.insideItem(currentCustomButton, px, py))
            return "currentCustom";
        if (root.insideItem(nextCustomButton, px, py))
            return "nextCustom";
        if (root.insideItem(opacitySlider, px, py))
            return "opacity";
        if (root.insideItem(nextLineToggle, px, py))
            return "nextLine";
        return "";
    }

    function invokePanelControl(ctl) {
        if (ctl === "font") {
            lyricsFontDialog.selectedFont = Qt.font({ family: root.lyricFontFamily });
            lyricsFontDialog.open();
        } else if (ctl === "layoutH") {
            DesktopLyrics.verticalLayout = false;
        } else if (ctl === "layoutV") {
            DesktopLyrics.verticalLayout = true;
        } else if (ctl === "currentCustom") {
            lyricsCurrentColorDialog.selectedColor = DesktopLyrics.currentColor;
            lyricsCurrentColorDialog.open();
        } else if (ctl === "nextCustom") {
            lyricsNextColorDialog.selectedColor = DesktopLyrics.nextColor;
            lyricsNextColorDialog.open();
        } else if (ctl === "nextLine") {
            DesktopLyrics.showNextLine = !DesktopLyrics.showNextLine;
        } else if (ctl.indexOf("current") === 0) {
            const i = parseInt(ctl.substring(7), 10);
            if (!isNaN(i) && i >= 0 && i < root.lyricColorPresets.length)
                DesktopLyrics.currentColor = root.lyricColorPresets[i];
        } else if (ctl.indexOf("next") === 0) {
            const i = parseInt(ctl.substring(4), 10);
            if (!isNaN(i) && i >= 0 && i < root.lyricColorPresets.length)
                DesktopLyrics.nextColor = root.lyricColorPresets[i];
        }
    }

    function setOpacityFromX(px) {
        const origin = opacitySlider.mapToItem(frame, 0, 0);
        const ratio = (px - origin.x) / Math.max(1, opacitySlider.width);
        DesktopLyrics.opacity = 0.2 + Math.max(0, Math.min(1, ratio)) * 0.8;
    }

    onXChanged: if (geometryReady && visible) savePosTimer.restart()
    onYChanged: if (geometryReady && visible) savePosTimer.restart()
    onWidthChanged: if (geometryReady && visible) clampTimer.restart()
    onHeightChanged: if (geometryReady && visible) clampTimer.restart()

    onLockedChanged: {
        hoveredButton = "";
        pressedButton = "";
        hoveredControl = "";
        pressedControl = "";
        sliderDragging = false;
        if (locked && settingsOpen)
            setSettingsOpen(false);
        if (locked && geometryReady)
            savePosition();
        /* 切换穿透标志会重建原生窗口；稍等片刻按已保存的位置复位，避免窗口跳回屏幕左上角 */
        if (geometryReady && visible)
            lockTimer.restart();
    }

    onVisibleChanged: {
        if (visible) {
            reloadLyrics();
            if (!geometryReady)
                Qt.callLater(root.restorePosition);
            else
                Qt.callLater(root.ensureOnScreen);
        } else {
            savePosTimer.stop();
            hoveredButton = "";
            pressedButton = "";
            hoveredControl = "";
            pressedControl = "";
            sliderDragging = false;
            if (geometryReady)
                savePosition();
        }
    }

    Component.onCompleted: {
        reloadLyrics();
        Qt.callLater(root.restorePosition);
    }

    Connections {
        target: Lyrics
        function onLyricsChanged() { root.reloadLyrics(); }
    }

    Connections {
        target: DesktopLyrics
        function onScreensChanged() {
            if (root.visible)
                Qt.callLater(root.ensureOnScreen);
        }
    }

    Timer {
        id: savePosTimer
        interval: 250
        repeat: false
        onTriggered: root.savePosition()
    }

    Timer {
        id: clampTimer
        interval: 120
        repeat: false
        onTriggered: root.ensureOnScreen()
    }

    Timer {
        id: lockTimer
        interval: 40
        repeat: false
        onTriggered: {
            if (!root.visible)
                return;
            const p = DesktopLyrics.restoredPosition(Math.round(root.width), Math.round(root.height));
            root.x = Math.round(p.x);
            root.y = Math.round(p.y);
        }
    }

    /* ── 工具条命中检测与动作 ───────────────────────────────── */
    readonly property var buttonList: [
        { name: "prev", item: prevButton },
        { name: "toggle", item: toggleButton },
        { name: "next", item: nextButton },
        { name: "fontDown", item: fontDownButton },
        { name: "fontUp", item: fontUpButton },
        { name: "settings", item: settingsButton },
        { name: "lock", item: lockButton },
        { name: "close", item: closeButton }
    ]

    function buttonAt(px, py) {
        if (root.locked || !pointer.containsMouse)
            return "";
        for (let i = 0; i < root.buttonList.length; ++i) {
            const entry = root.buttonList[i];
            const it = entry.item;
            if (!it || !it.visible)
                continue;
            const origin = it.mapToItem(frame, 0, 0);
            if (px >= origin.x && px <= origin.x + it.width
                    && py >= origin.y && py <= origin.y + it.height)
                return entry.name;
        }
        return "";
    }

    function invokeButton(name) {
        switch (name) {
        case "prev": Playback.playPrevious(); break;
        case "toggle": Player.toggle(); break;
        case "next": Playback.playNext(); break;
        case "fontDown": DesktopLyrics.setFontSize(root.fontSize - 2); break;
        case "fontUp": DesktopLyrics.setFontSize(root.fontSize + 2); break;
        case "settings": root.toggleSettings(); break;
        case "lock":
            root.hoveredButton = "";
            if (root.settingsOpen)
                root.setSettingsOpen(false);
            root.savePosition();
            DesktopLyrics.locked = true;
            break;
        case "close":
            root.hoveredButton = "";
            DesktopLyrics.enabled = false;
            break;
        }
    }

    /* 工具条按钮只是视觉件：全部点击 / 悬停 / 拖动都由同一个鼠标区按命中结果处理，
       避免按钮自己的 MouseArea 与背景悬停区互相抢事件。 */
    component LyricToolButton: Item {
        id: button

        property string glyph: ""
        property string caption: ""
        property bool hovered: false
        property bool danger: false
        property bool active: false

        width: caption.length > 0 ? 32 : 30
        height: 32

        Rectangle {
            anchors.fill: parent
            radius: 16
            color: button.hovered
                   ? (button.danger ? "#4DFF5C7A" : "#40FFFFFF")
                   : (button.active ? "#3338BDF8" : "transparent")
            Behavior on color { ColorAnimation { duration: 90 } }
        }

        IconGlyph {
            visible: button.glyph.length > 0
            anchors.centerIn: parent
            name: button.glyph
            size: 17
            color: button.active ? "#38BDF8" : (button.danger && button.hovered ? "#FF9AAE" : "#F4F4F5")
        }

        Text {
            visible: button.caption.length > 0
            anchors.centerIn: parent
            text: button.caption
            font.family: Constants.fontFamily
            font.pixelSize: 12
            font.weight: Font.DemiBold
            color: "#F4F4F5"
            horizontalAlignment: Text.AlignHCenter
        }
    }

    Rectangle {
        id: frame
        anchors.fill: parent
        color: "transparent"

        /* 横向排版：当前句在上，下一句在下；超长自动折行 */
        Column {
            id: lyricColumn
            visible: !root.verticalMode
            x: root.hPad
            y: root.topPad
            width: root.width - root.hPad * 2
            spacing: Math.max(4, Math.round(root.fontSize * 0.16))

            Text {
                id: primaryText
                objectName: "desktopPrimaryText"
                width: parent.width
                visible: text.length > 0
                text: root.primaryText
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                lineHeight: 1.12
                font.family: root.lyricFontFamily
                font.pixelSize: root.primaryPixelSize
                font.weight: root.hint ? Font.Normal : Font.Bold
                color: root.hint ? "#FFFFFF"
                                 : (root.primaryActive ? root.currentColor : "#FFFFFF")
                opacity: root.textOpacity * (root.hint ? 0.72 : 1.0)
                style: Text.Outline
                styleColor: "#D9000000"
                Behavior on color {
                    enabled: !Constants.suppressColorAnimation
                    ColorAnimation { duration: 130 }
                }
            }

            Text {
                id: secondaryText
                objectName: "desktopSecondaryText"
                width: parent.width
                visible: text.length > 0
                text: root.secondaryText
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                lineHeight: 1.12
                font.family: root.lyricFontFamily
                font.pixelSize: root.secondaryPixelSize
                font.weight: Font.DemiBold
                color: root.nextColor
                opacity: root.textOpacity * 0.78
                style: Text.Outline
                styleColor: "#B3000000"
            }
        }

        /* 纵向排版：每个 Text 是一列，字符用换行符纵向堆叠；行方向从右到左 */
        Row {
            id: verticalRow
            objectName: "desktopLyricsVerticalRow"
            visible: root.verticalMode
            anchors.horizontalCenter: parent.horizontalCenter
            y: root.topPad
            layoutDirection: Qt.RightToLeft
            spacing: root.vColumnGap

            Repeater {
                model: root.verticalColumns

                delegate: Text {
                    readonly property bool isPrimary: modelData.primary

                    width: isPrimary ? root.vColumnWidth : root.vNextColumnWidth
                    text: modelData.columnText
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.NoWrap
                    lineHeight: 1.05
                    font.family: root.lyricFontFamily
                    font.pixelSize: isPrimary ? root.primaryPixelSize : root.secondaryPixelSize
                    font.weight: isPrimary ? (root.hint ? Font.Normal : Font.Bold) : Font.DemiBold
                    color: isPrimary
                           ? (root.hint ? "#FFFFFF"
                                        : (root.primaryActive ? root.currentColor : "#FFFFFF"))
                           : root.nextColor
                    opacity: isPrimary
                             ? root.textOpacity * (root.hint ? 0.72 : 1.0)
                             : root.textOpacity * 0.78
                    style: Text.Outline
                    styleColor: isPrimary ? "#D9000000" : "#B3000000"
                }
            }
        }

        Rectangle {
            id: toolbar
            objectName: "desktopLyricsToolbar"
            anchors.horizontalCenter: parent.horizontalCenter
            y: root.topPad + root.lyricsHeight + root.toolbarGap
            width: toolbarRow.implicitWidth + 20
            height: root.toolbarHeight
            radius: height / 2
            color: "#D911151A"
            border.width: 1
            border.color: "#40FFFFFF"

            opacity: root.toolbarShown ? 1 : 0
            visible: opacity > 0.01
            Behavior on opacity {
                NumberAnimation { duration: 130; easing.type: Easing.OutCubic }
            }

            Row {
                id: toolbarRow
                anchors.centerIn: parent
                spacing: 2

                LyricToolButton {
                    id: prevButton
                    glyph: "prev"
                    hovered: root.hoveredButton === "prev"
                }

                LyricToolButton {
                    id: toggleButton
                    glyph: Player.playing ? "pause" : "play"
                    hovered: root.hoveredButton === "toggle"
                }

                LyricToolButton {
                    id: nextButton
                    glyph: "next"
                    hovered: root.hoveredButton === "next"
                }

                Item {
                    width: 9
                    height: root.toolbarHeight
                    Rectangle {
                        anchors.centerIn: parent
                        width: 1
                        height: 16
                        color: "#33FFFFFF"
                    }
                }

                LyricToolButton {
                    id: fontDownButton
                    caption: "A-"
                    hovered: root.hoveredButton === "fontDown"
                }

                Text {
                    width: 30
                    height: root.toolbarHeight
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    text: DesktopLyrics.fontSize
                    font.family: Constants.fontFamily
                    font.pixelSize: 11
                    color: "#C7CDD6"
                }

                LyricToolButton {
                    id: fontUpButton
                    caption: "A+"
                    hovered: root.hoveredButton === "fontUp"
                }

                Item {
                    width: 9
                    height: root.toolbarHeight
                    Rectangle {
                        anchors.centerIn: parent
                        width: 1
                        height: 16
                        color: "#33FFFFFF"
                    }
                }

                LyricToolButton {
                    id: settingsButton
                    glyph: "palette"
                    active: root.settingsOpen
                    hovered: root.hoveredButton === "settings"
                }

                LyricToolButton {
                    id: lockButton
                    glyph: "lock"
                    hovered: root.hoveredButton === "lock"
                }

                LyricToolButton {
                    id: closeButton
                    glyph: "close"
                    danger: true
                    hovered: root.hoveredButton === "close"
                }
            }
        }

        /* ── 内嵌设置面板：桌面歌词的选项全部在这里直接调，不进入应用设置页 ── */
        Rectangle {
            id: settingsPanel
            objectName: "desktopLyricsSettingsPanel"
            anchors.horizontalCenter: parent.horizontalCenter
            y: toolbar.y + toolbar.height + root.settingsGap
            width: root.settingsPanelWidth
            height: panelColumn.implicitHeight + root.panelPadV * 2
            radius: 16
            color: "#E611151A"
            border.width: 1
            border.color: "#40FFFFFF"
            visible: root.settingsOpen && !root.locked

            Column {
                id: panelColumn
                x: 16
                y: root.panelPadV
                width: parent.width - 32
                spacing: 10

                /* 字体 + 排版 */
                Row {
                    height: 28
                    spacing: 18

                    Row {
                        height: 28
                        spacing: 8

                        Text { width: 32; height: 28; verticalAlignment: Text.AlignVCenter; text: "字体"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: "#C7CDD6" }
                        Text { width: 120; height: 28; verticalAlignment: Text.AlignVCenter; text: DesktopLyrics.fontFamily; elide: Text.ElideRight; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: "#F4F4F5" }
                        Rectangle {
                            id: fontButton
                            width: 86; height: 28; radius: 8
                            color: root.hoveredControl === "font" ? "#40FFFFFF" : "#1AFFFFFF"
                            border.width: 1
                            border.color: root.hoveredControl === "font" ? "#99FFFFFF" : "#33FFFFFF"
                            Text { anchors.centerIn: parent; text: "选择字体…"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: "#F4F4F5" }
                        }
                    }

                    Row {
                        height: 28
                        spacing: 6

                        Text { width: 32; height: 28; verticalAlignment: Text.AlignVCenter; text: "排版"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: "#C7CDD6" }
                        Rectangle {
                            id: layoutHorizontalButton
                            width: 58; height: 28; radius: 8
                            readonly property bool selected: !DesktopLyrics.verticalLayout
                            color: selected ? "#38BDF8" : (root.hoveredControl === "layoutH" ? "#40FFFFFF" : "#1AFFFFFF")
                            Text { anchors.centerIn: parent; text: "横向"; font.family: Constants.fontFamily; font.pixelSize: 12; font.weight: Font.DemiBold; color: parent.selected ? "#0B1116" : "#E5E7EB" }
                        }
                        Rectangle {
                            id: layoutVerticalButton
                            width: 58; height: 28; radius: 8
                            readonly property bool selected: DesktopLyrics.verticalLayout
                            color: selected ? "#38BDF8" : (root.hoveredControl === "layoutV" ? "#40FFFFFF" : "#1AFFFFFF")
                            Text { anchors.centerIn: parent; text: "纵向"; font.family: Constants.fontFamily; font.pixelSize: 12; font.weight: Font.DemiBold; color: parent.selected ? "#0B1116" : "#E5E7EB" }
                        }
                    }
                }

                /* 当前句颜色：预设色块 + 自定义取色 */
                Row {
                    height: 28
                    spacing: 8

                    Text { width: 64; height: 28; verticalAlignment: Text.AlignVCenter; text: "当前句颜色"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: "#C7CDD6" }

                    Row {
                        height: 28
                        spacing: 6
                        Repeater {
                            id: currentSwatches
                            model: root.lyricColorPresets
                            delegate: Item {
                                width: 26; height: 28
                                readonly property bool selected: root.sameColor(DesktopLyrics.currentColor, modelData)
                                Rectangle {
                                    anchors.centerIn: parent
                                    width: 20; height: 20; radius: 10
                                    color: modelData
                                    border.width: selected ? 2 : 1
                                    border.color: selected ? "#FFFFFF" : "#40FFFFFF"
                                    scale: root.hoveredControl === "current" + index ? 1.15 : 1.0
                                    Behavior on scale { NumberAnimation { duration: 90; easing.type: Easing.OutCubic } }
                                }
                            }
                        }
                    }

                    Rectangle {
                        id: currentCustomButton
                        width: 68; height: 28; radius: 8
                        color: root.hoveredControl === "currentCustom" ? "#40FFFFFF" : "#1AFFFFFF"
                        border.width: 1
                        border.color: root.hoveredControl === "currentCustom" ? "#99FFFFFF" : "#33FFFFFF"
                        Text { anchors.centerIn: parent; text: "自定义…"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: "#F4F4F5" }
                    }
                }

                /* 下一句颜色 */
                Row {
                    height: 28
                    spacing: 8

                    Text { width: 64; height: 28; verticalAlignment: Text.AlignVCenter; text: "下一句颜色"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: "#C7CDD6" }

                    Row {
                        height: 28
                        spacing: 6
                        Repeater {
                            id: nextSwatches
                            model: root.lyricColorPresets
                            delegate: Item {
                                width: 26; height: 28
                                readonly property bool selected: root.sameColor(DesktopLyrics.nextColor, modelData)
                                Rectangle {
                                    anchors.centerIn: parent
                                    width: 20; height: 20; radius: 10
                                    color: modelData
                                    border.width: selected ? 2 : 1
                                    border.color: selected ? "#FFFFFF" : "#40FFFFFF"
                                    scale: root.hoveredControl === "next" + index ? 1.15 : 1.0
                                    Behavior on scale { NumberAnimation { duration: 90; easing.type: Easing.OutCubic } }
                                }
                            }
                        }
                    }

                    Rectangle {
                        id: nextCustomButton
                        width: 68; height: 28; radius: 8
                        color: root.hoveredControl === "nextCustom" ? "#40FFFFFF" : "#1AFFFFFF"
                        border.width: 1
                        border.color: root.hoveredControl === "nextCustom" ? "#99FFFFFF" : "#33FFFFFF"
                        Text { anchors.centerIn: parent; text: "自定义…"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: "#F4F4F5" }
                    }
                }

                /* 不透明度 + 是否显示下一句 */
                Row {
                    height: 28
                    spacing: 18

                    Row {
                        height: 28
                        spacing: 8

                        Text { width: 64; height: 28; verticalAlignment: Text.AlignVCenter; text: "不透明度"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: "#C7CDD6" }
                        Item {
                            id: opacitySlider
                            width: 150; height: 28
                            readonly property real ratio: Math.max(0, Math.min(1, (DesktopLyrics.opacity - 0.2) / 0.8))
                            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 4; radius: 2; color: "#40FFFFFF" }
                            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width * opacitySlider.ratio; height: 4; radius: 2; color: "#38BDF8" }
                            Rectangle {
                                anchors.verticalCenter: parent.verticalCenter
                                x: opacitySlider.ratio * (parent.width - width)
                                width: 12; height: 12; radius: 6; color: "#FFFFFF"
                                border.width: (root.sliderDragging || root.hoveredControl === "opacity") ? 2 : 0
                                border.color: "#38BDF8"
                            }
                        }
                        Text { width: 40; height: 28; verticalAlignment: Text.AlignVCenter; horizontalAlignment: Text.AlignRight; text: Math.round(DesktopLyrics.opacity * 100) + "%"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: "#C7CDD6" }
                    }

                    Row {
                        height: 28
                        spacing: 8

                        Text { width: 64; height: 28; verticalAlignment: Text.AlignVCenter; text: "显示下一句"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: "#C7CDD6" }
                        Item {
                            id: nextLineToggle
                            width: 44; height: 28
                            Rectangle {
                                anchors.centerIn: parent
                                width: 40; height: 22; radius: 11
                                color: DesktopLyrics.showNextLine ? "#38BDF8" : "#4B5563"
                                border.width: 1
                                border.color: root.hoveredControl === "nextLine" ? "#FFFFFF" : "transparent"
                                Rectangle {
                                    y: 3
                                    x: DesktopLyrics.showNextLine ? parent.width - width - 3 : 3
                                    width: 16; height: 16; radius: 8; color: "#FFFFFF"
                                    Behavior on x { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
                                }
                            }
                        }
                    }
                }
            }
        }

        /* 唯一的交互入口：覆盖整个悬浮窗（含工具条与内嵌设置面板），置于最上层。 */
        MouseArea {
            id: pointer
            anchors.fill: parent
            z: 10
            enabled: !root.locked
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton
            preventStealing: true
            cursorShape: (root.hoveredButton.length > 0 || root.hoveredControl.length > 0)
                         ? Qt.PointingHandCursor : Qt.OpenHandCursor

            onContainsMouseChanged: {
                if (!containsMouse) {
                    root.hoveredButton = "";
                    root.pressedButton = "";
                    root.hoveredControl = "";
                    root.pressedControl = "";
                    root.sliderDragging = false;
                }
            }

            onPositionChanged: function(mouse) {
                if (!containsMouse)
                    return;
                if (root.sliderDragging && pointer.pressed) {
                    root.setOpacityFromX(mouse.x);
                    return;
                }
                root.hoveredButton = root.buttonAt(mouse.x, mouse.y);
                root.hoveredControl = root.panelControlAt(mouse.x, mouse.y);
            }

            onPressed: function(mouse) {
                if (mouse.button !== Qt.LeftButton)
                    return;
                const control = root.panelControlAt(mouse.x, mouse.y);
                if (control.length > 0) {
                    root.pressedControl = control;
                    root.hoveredControl = control;
                    if (control === "opacity") {
                        root.sliderDragging = true;
                        root.setOpacityFromX(mouse.x);
                    }
                    return;
                }
                const hit = root.buttonAt(mouse.x, mouse.y);
                root.pressedButton = hit;
                root.hoveredButton = hit;
                if (hit.length === 0) {
                    /* 交还给窗口管理器拖动，多屏、DPI 与吸附都由系统处理 */
                    root.startSystemMove();
                }
            }

            onClicked: function(mouse) {
                if (mouse.button !== Qt.LeftButton)
                    return;
                const control = root.pressedControl;
                if (control.length > 0) {
                    root.pressedControl = "";
                    if (control !== "opacity")
                        root.invokePanelControl(control);
                    return;
                }
                const hit = root.pressedButton;
                root.pressedButton = "";
                if (hit.length > 0)
                    root.invokeButton(hit);
            }

            onReleased: {
                if (root.sliderDragging) {
                    root.sliderDragging = false;
                    if (root.pressedControl === "opacity")
                        root.pressedControl = "";
                }
            }

            onCanceled: {
                root.pressedButton = "";
                root.hoveredButton = "";
                root.pressedControl = "";
                root.hoveredControl = "";
                root.sliderDragging = false;
            }

            onWheel: function(wheel) {
                if ((wheel.modifiers & Qt.ControlModifier) && wheel.angleDelta.y !== 0)
                    DesktopLyrics.setFontSize(root.fontSize + (wheel.angleDelta.y > 0 ? 2 : -2));
            }
        }

        /* 桌面歌词自己的取色与字体对话框（只在悬浮窗的设置面板里唤起） */
        FontDialog {
            id: lyricsFontDialog
            title: "选择桌面歌词字体"
            onAccepted: DesktopLyrics.fontFamily = selectedFont.family
        }

        ColorDialog {
            id: lyricsCurrentColorDialog
            title: "选择当前句颜色"
            onAccepted: DesktopLyrics.currentColor = selectedColor
        }

        ColorDialog {
            id: lyricsNextColorDialog
            title: "选择下一句颜色"
            onAccepted: DesktopLyrics.nextColor = selectedColor
        }
    }
}
