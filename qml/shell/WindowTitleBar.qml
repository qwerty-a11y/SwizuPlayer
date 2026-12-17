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

        IconGlyph {
            anchors.centerIn: parent
            name: button.glyph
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
