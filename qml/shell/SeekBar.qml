import QtQuick
import SwizuPlayer

/*! 细长进度/音量条：0..1，点击与拖动均可 seek，hover 加粗并显示把手 */
Item {
    id: root

    property real value: 0
    property color activeColor: Constants.accent
    property color railColor: Constants.surfaceHover
    property bool hovered: hoverHandler.hovered
    property bool dragging: mouseArea.pressed

    signal scrubbed(real ratio)

    implicitHeight: 20
    height: implicitHeight

    Rectangle {
        id: rail
        width: parent.width
        height: root.hovered || root.dragging ? 5 : 4
        radius: height / 2
        color: root.railColor
        anchors.verticalCenter: parent.verticalCenter
        Behavior on height { NumberAnimation { duration: 110; easing.type: Easing.OutCubic } }
    }

    Rectangle {
        id: filled
        width: Math.max(0, Math.min(1, root.value)) * parent.width
        height: rail.height
        radius: rail.radius
        color: root.hovered || root.dragging ? Constants.accentHover : root.activeColor
        anchors.verticalCenter: parent.verticalCenter
        Behavior on height { NumberAnimation { duration: 110; easing.type: Easing.OutCubic } }
        Behavior on color { ColorAnimation { duration: 110 } }
    }

    Rectangle {
        id: handle
        width: 12
        height: 12
        radius: 6
        color: Constants.ink
        border.color: root.activeColor
        border.width: 0
        opacity: root.hovered || root.dragging ? 1 : 0
        anchors.verticalCenter: parent.verticalCenter
        x: Math.max(0, Math.min(root.width, Math.max(0, Math.min(1, root.value)) * root.width)) - width / 2
        Behavior on opacity { NumberAnimation { duration: 110 } }
    }

    HoverHandler {
        id: hoverHandler
        cursorShape: Qt.PointingHandCursor
    }

    MouseArea {
        id: mouseArea
        anchors.fill: parent
        anchors.topMargin: -7
        anchors.bottomMargin: -7
        preventStealing: true
        acceptedButtons: Qt.LeftButton
        onPressed: function(mouse) {
            root.scrubbed(Math.max(0, Math.min(1, mouse.x / root.width)));
        }
        onPositionChanged: function(mouse) {
            if (mouseArea.pressed)
                root.scrubbed(Math.max(0, Math.min(1, mouse.x / root.width)));
        }
    }
}