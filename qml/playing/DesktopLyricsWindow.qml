import QtQuick
import QtQuick.Window
import SwizuPlayer

/*! 桌面歌词：独立于主窗口的置顶透明浮窗。

    当前行用高亮色放大显示，下一行用较小的白色淡显；只有 LRC 的整行时间轴，
    所以按行切换、不做逐字染色。
    解锁状态可拖动、滚轮（Ctrl + 滚轮）调字号，悬停显示工具条（上一首 / 播放暂停 /
    下一首 / 字号 / 锁定 / 关闭）；锁定后窗口鼠标穿透，工具栏隐藏，只能从主界面
    的设置页或播放条右键菜单解锁。位置、字号、颜色、透明度与显示内容均会保存。 */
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
    readonly property int fontSize: DesktopLyrics.fontSize
    readonly property color accentColor: DesktopLyrics.color
    readonly property real textOpacity: DesktopLyrics.opacity
    readonly property bool showNextLine: DesktopLyrics.showNextLine

    /* 悬浮窗宽度随所落屏幕的可用宽度收放，不跟着歌词长短抖动；
       高度由两行文字的换行结果决定，长句自动折行。 */
    width: Math.max(360, Math.min(1160, Screen.desktopAvailableWidth - 80))
    readonly property real hPad: Math.max(24, Math.round(width * 0.04))
    readonly property real topPad: 18
    readonly property real bottomPad: 12
    readonly property real toolbarGap: 8
    readonly property real toolbarHeight: 40
    height: topPad + lyricColumn.implicitHeight + bottomPad
            + (root.locked ? 0 : toolbarGap + toolbarHeight)

    property var lines: []
    property bool geometryReady: false
    property string hoveredButton: ""
    property string pressedButton: ""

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
    /* 只有时间轴歌词走过首句时间戳之后，当前行才用高亮色；前奏里第一句只是预告。 */
    readonly property bool primaryActive: lines.length > 0 && (!timed || currentIndex >= 0)
    readonly property int primaryPixelSize: hint ? Math.max(16, Math.round(fontSize * 0.6))
                                                 : fontSize
    readonly property int secondaryPixelSize: Math.max(14, Math.round(fontSize * 0.66))
    readonly property bool toolbarShown: !root.locked && pointer.containsMouse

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
        root.x = p.x;
        root.y = p.y;
        root.geometryReady = true;
    }

    function ensureOnScreen() {
        if (!root.visible || !root.geometryReady)
            return;
        const p = DesktopLyrics.clampedPosition(Math.round(root.x), Math.round(root.y),
                                                Math.round(root.width), Math.round(root.height));
        if (p.x !== root.x || p.y !== root.y) {
            root.x = p.x;
            root.y = p.y;
        }
    }

    function savePosition() {
        if (!root.geometryReady)
            return;
        DesktopLyrics.savePosition(Math.round(root.x), Math.round(root.y));
    }

    onXChanged: if (geometryReady && visible) savePosTimer.restart()
    onYChanged: if (geometryReady && visible) savePosTimer.restart()
    onWidthChanged: if (geometryReady && visible) clampTimer.restart()
    onHeightChanged: if (geometryReady && visible) clampTimer.restart()

    onLockedChanged: {
        hoveredButton = "";
        pressedButton = "";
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
            root.x = p.x;
            root.y = p.y;
        }
    }

    /* ── 工具条命中检测与动作 ───────────────────────────────── */
    readonly property var buttonList: [
        { name: "prev", item: prevButton },
        { name: "toggle", item: toggleButton },
        { name: "next", item: nextButton },
        { name: "fontDown", item: fontDownButton },
        { name: "fontUp", item: fontUpButton },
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
        case "lock":
            root.hoveredButton = "";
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
        property color highlightColor: "#38BDF8"

        width: caption.length > 0 ? 32 : 30
        height: 32

        Rectangle {
            anchors.fill: parent
            radius: 16
            color: button.hovered
                   ? (button.danger ? "#4DFF5C7A" : "#40FFFFFF")
                   : "transparent"
            Behavior on color { ColorAnimation { duration: 90 } }
        }

        IconGlyph {
            visible: button.glyph.length > 0
            anchors.centerIn: parent
            name: button.glyph
            size: 17
            color: button.danger && button.hovered ? "#FF9AAE" : "#F4F4F5"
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

        Column {
            id: lyricColumn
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
                font.family: Constants.fontFamily
                font.pixelSize: root.primaryPixelSize
                font.weight: root.hint ? Font.Normal : Font.Bold
                color: root.hint ? "#FFFFFF"
                                 : (root.primaryActive ? root.accentColor : "#FFFFFF")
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
                font.family: Constants.fontFamily
                font.pixelSize: root.secondaryPixelSize
                font.weight: Font.DemiBold
                color: "#FFFFFF"
                opacity: root.textOpacity * 0.62
                style: Text.Outline
                styleColor: "#B3000000"
            }
        }

        Rectangle {
            id: toolbar
            objectName: "desktopLyricsToolbar"
            anchors.horizontalCenter: parent.horizontalCenter
            y: root.topPad + lyricColumn.implicitHeight + root.toolbarGap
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

        /* 唯一的交互入口：覆盖整个悬浮窗，置于最上层。 */
        MouseArea {
            id: pointer
            anchors.fill: parent
            z: 10
            enabled: !root.locked
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton
            preventStealing: true
            cursorShape: root.hoveredButton.length > 0 ? Qt.PointingHandCursor : Qt.OpenHandCursor

            onContainsMouseChanged: {
                if (!containsMouse) {
                    root.hoveredButton = "";
                    root.pressedButton = "";
                }
            }

            onPositionChanged: function(mouse) {
                if (!containsMouse)
                    return;
                root.hoveredButton = root.buttonAt(mouse.x, mouse.y);
            }

            onPressed: function(mouse) {
                if (mouse.button !== Qt.LeftButton)
                    return;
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
                const hit = root.pressedButton;
                root.pressedButton = "";
                if (hit.length > 0)
                    root.invokeButton(hit);
            }

            onCanceled: {
                root.pressedButton = "";
                root.hoveredButton = "";
            }

            onWheel: function(wheel) {
                if ((wheel.modifiers & Qt.ControlModifier) && wheel.angleDelta.y !== 0)
                    DesktopLyrics.setFontSize(root.fontSize + (wheel.angleDelta.y > 0 ? 2 : -2));
            }
        }
    }
}
