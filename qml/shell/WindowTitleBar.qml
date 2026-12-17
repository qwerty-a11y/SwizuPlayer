import QtQuick
import QtQuick.Window
import SwizuPlayer

/*! 自绘无边框窗口标题栏：本身透明并参与底层毛玻璃，左侧品牌、右侧窗口控制。
    拖拽、双击最大化、最小化、最大化/还原、关闭均由 QML 实现。 */
GlassPanel {
    id: root

    property var targetWindow: null
    readonly property bool maximized: targetWindow !== null
                                     && targetWindow.visibility === Window.Maximized

    implicitHeight: 38
    height: 38
    color: "transparent"

    function toggleMaximize() {
        if (!targetWindow)
            return;
        if (maximized)
            targetWindow.showNormal();
        else
            targetWindow.showMaximized();
    }

    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 1
        color: Constants.withAlpha(Constants.ink, 0.10)
    }

    /* 整条标题栏是拖动区；后面的按钮压在它之上，点击不会被拖动区截走。 */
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

    Row {
        anchors.left: parent.left
        anchors.leftMargin: 14
        anchors.verticalCenter: parent.verticalCenter
        spacing: 8

        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: 20; height: 20; radius: 6
            color: Constants.accent
            IconGlyph { anchors.centerIn: parent; name: "note"; size: 12; color: Constants.accentInk }
        }

        Txt {
            anchors.verticalCenter: parent.verticalCenter
            text: "Swizu Player"
            font.pixelSize: Constants.fsSmall
            font.weight: Font.DemiBold
            color: Constants.ink
        }
    }

    component WindowControlButton: Item {
        id: button
        property string glyph: ""
        property bool danger: false
        property string action: ""
        signal activated()

        width: 46
        height: root.height

        Rectangle {
            anchors.fill: parent
            color: button.danger
                   ? (controlMouse.pressed ? Constants.withAlpha(Constants.danger, 0.72) : (controlMouse.containsMouse ? Constants.withAlpha(Constants.danger, 0.88) : "transparent"))
                   : (controlMouse.pressed ? Constants.withAlpha(Constants.ink, 0.18) : (controlMouse.containsMouse ? Constants.withAlpha(Constants.ink, 0.10) : "transparent"))
            Behavior on color { ColorAnimation { duration: 90 } }
        }

        IconGlyph {
            anchors.centerIn: parent
            name: button.glyph
            size: 14
            color: button.danger && controlMouse.containsMouse ? Constants.contrastLight : Constants.ink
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
        anchors.top: parent.top
        anchors.bottom: parent.bottom

        WindowControlButton {
            glyph: "remove"
            action: "minimize"
            onActivated: if (root.targetWindow) root.targetWindow.showMinimized()
        }

        WindowControlButton {
            glyph: root.maximized ? "restore" : "maximize"
            action: "maximize"
            onActivated: root.toggleMaximize()
        }

        WindowControlButton {
            glyph: "close"
            action: "close"
            danger: true
            onActivated: if (root.targetWindow) root.targetWindow.close()
        }
    }
}
