import QtQuick
import QtQuick.Window
import SwizuPlayer

/*! 自绘无边框窗口标题栏：透明浮层，不画底色、不画分隔线，直接与主界面融为一体。
    左侧品牌由同一侧栏承担；这里只保留整条拖动区和右上角窗口控制。 */
Item {
    id: root

    property var targetWindow: null
    readonly property bool maximized: targetWindow !== null
                                     && targetWindow.visibility === Window.Maximized
    /* 无底图毛玻璃下标题栏直接叠在可变亮度的背景上，控制图标用与背景极性相反的
       高亮墨色，避免浅色主题的深色图标落在被压暗的透明区域上看不清。 */
    readonly property color glyphColor: Constants.frostedWindowClear ? Constants.contrastLight : Constants.ink

    implicitHeight: 38
    height: 38

    function toggleMaximize() {
        if (!targetWindow)
            return;
        if (maximized)
            targetWindow.showNormal();
        else
            targetWindow.showMaximized();
    }

    /* 整条标题栏是拖动区；右上角按钮压在它之上，点击不会被拖动区截走。 */
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton
        property real lastPressAt: 0
        onPressed: function(mouse) {
            if (mouse.button !== Qt.LeftButton || !root.targetWindow)
                return;
            const now = Date.now();
            if (now - lastPressAt < 360) {
                lastPressAt = 0;
                root.toggleMaximize();
            } else {
                lastPressAt = now;
                root.targetWindow.startSystemMove();
            }
        }
    }

    /* 窗口控制符号：全部由整数物理像素的直角矩形拼成，不走 PathSvg 缩放。
       非整数 DPI（125%/150% 等）下不产生抗锯齿灰边，线宽与方框轮廓保持均匀。 */
    component CrispWindowGlyph: Item {
        id: glyphRoot
        property string symbol: "maximize"
        property color color: root.glyphColor

        readonly property real dpr: Screen.devicePixelRatio > 0 ? Screen.devicePixelRatio : 1
        readonly property real unit: 1 / dpr
        readonly property int linePx: Math.max(1, Math.round(1.2 * dpr))
        readonly property int sidePx: Math.max(9, Math.round(9.4 * dpr))
        readonly property int shiftPx: Math.max(2, Math.round(2.0 * dpr))
        readonly property int squarePx: Math.max(4, sidePx - shiftPx)

        readonly property real box: sidePx * unit
        readonly property real line: linePx * unit
        readonly property real sq: squarePx * unit
        readonly property bool isMinimize: symbol === "minimize"
        readonly property bool isRestore: symbol === "restore"
        readonly property bool isMaximize: !isMinimize && !isRestore
        readonly property real shift: shiftPx * unit

        width: box
        height: box

        /* 最小化：一条居中的横线 */
        Rectangle {
            visible: glyphRoot.isMinimize
            anchors.centerIn: parent
            width: glyphRoot.box
            height: glyphRoot.line
            color: glyphRoot.color
            antialiasing: false
        }

        /* 最大化：四条整数物理像素宽的边，中间镂空 */
        Rectangle { visible: glyphRoot.isMaximize; x: 0; y: 0; width: glyphRoot.box; height: glyphRoot.line; color: glyphRoot.color; antialiasing: false }
        Rectangle { visible: glyphRoot.isMaximize; x: 0; y: glyphRoot.box - glyphRoot.line; width: glyphRoot.box; height: glyphRoot.line; color: glyphRoot.color; antialiasing: false }
        Rectangle { visible: glyphRoot.isMaximize; x: 0; y: glyphRoot.line; width: glyphRoot.line; height: glyphRoot.box - glyphRoot.line * 2; color: glyphRoot.color; antialiasing: false }
        Rectangle { visible: glyphRoot.isMaximize; x: glyphRoot.box - glyphRoot.line; y: glyphRoot.line; width: glyphRoot.line; height: glyphRoot.box - glyphRoot.line * 2; color: glyphRoot.color; antialiasing: false }

        /* 还原：后方窗口只露出上/左与相邻短边，前方窗口完整叠在右下角 */
        Rectangle { visible: glyphRoot.isRestore; x: 0; y: 0; width: glyphRoot.sq; height: glyphRoot.line; color: glyphRoot.color; antialiasing: false }
        Rectangle { visible: glyphRoot.isRestore; x: 0; y: 0; width: glyphRoot.line; height: glyphRoot.sq; color: glyphRoot.color; antialiasing: false }
        Rectangle { visible: glyphRoot.isRestore; x: glyphRoot.sq - glyphRoot.line; y: 0; width: glyphRoot.line; height: glyphRoot.shift; color: glyphRoot.color; antialiasing: false }
        Rectangle { visible: glyphRoot.isRestore; x: 0; y: glyphRoot.sq - glyphRoot.line; width: glyphRoot.shift; height: glyphRoot.line; color: glyphRoot.color; antialiasing: false }

        Rectangle { visible: glyphRoot.isRestore; x: glyphRoot.shift; y: glyphRoot.shift; width: glyphRoot.sq; height: glyphRoot.line; color: glyphRoot.color; antialiasing: false }
        Rectangle { visible: glyphRoot.isRestore; x: glyphRoot.shift; y: glyphRoot.box - glyphRoot.line; width: glyphRoot.sq; height: glyphRoot.line; color: glyphRoot.color; antialiasing: false }
        Rectangle { visible: glyphRoot.isRestore; x: glyphRoot.shift; y: glyphRoot.shift; width: glyphRoot.line; height: glyphRoot.sq; color: glyphRoot.color; antialiasing: false }
        Rectangle { visible: glyphRoot.isRestore; x: glyphRoot.box - glyphRoot.line; y: glyphRoot.shift; width: glyphRoot.line; height: glyphRoot.sq; color: glyphRoot.color; antialiasing: false }
    }

    component WindowControlButton: Item {
        id: button
        property string glyph: ""
        property bool danger: false
        signal activated()

        width: 46
        height: root.height

        Rectangle {
            anchors.fill: parent
            radius: 8
            color: button.danger
                   ? (controlMouse.pressed ? Constants.withAlpha(Constants.danger, 0.72) : (controlMouse.containsMouse ? Constants.withAlpha(Constants.danger, 0.88) : "transparent"))
                   : (controlMouse.pressed ? Constants.withAlpha(root.glyphColor, 0.24) : (controlMouse.containsMouse ? Constants.withAlpha(root.glyphColor, 0.14) : "transparent"))
            Behavior on color { ColorAnimation { duration: 90 } }
        }

        CrispWindowGlyph {
            visible: button.glyph !== "close"
            anchors.centerIn: parent
            symbol: button.glyph === "remove" ? "minimize" : button.glyph
            color: root.glyphColor
        }

        IconGlyph {
            visible: button.glyph === "close"
            anchors.centerIn: parent
            name: "close"
            size: 14
            color: button.danger && controlMouse.containsMouse ? Constants.contrastLight : root.glyphColor
        }

        MouseArea {
            id: controlMouse
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton
            cursorShape: Qt.PointingHandCursor
            onClicked: button.activated()
        }
    }

    Row {
        anchors.right: parent.right
        anchors.rightMargin: 4
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        spacing: 0

        WindowControlButton {
            glyph: "remove"
            onActivated: if (root.targetWindow) root.targetWindow.showMinimized()
        }

        WindowControlButton {
            glyph: root.maximized ? "restore" : "maximize"
            onActivated: root.toggleMaximize()
        }

        WindowControlButton {
            glyph: "close"
            danger: true
            onActivated: if (root.targetWindow) root.targetWindow.close()
        }
    }
}
