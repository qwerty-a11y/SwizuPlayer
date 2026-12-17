import QtQuick
import SwizuPlayer

/*! 设置页数值滑杆：主题色轨道与描边旋钮。值由调用方持有，拖动时通过 moved 实时回写。 */
Item {
    id: root

    property real from: 0
    property real to: 1
    property real value: from
    property real stepSize: 0
    property string text: ""
    signal moved(real value)

    readonly property real span: Math.max(0.000001, to - from)
    readonly property real ratio: Math.max(0, Math.min(1, (value - from) / span))
    readonly property real knobInset: 8

    width: 208
    height: 22

    function valueAt(x) {
        var r = Math.max(0, Math.min(1, x / track.width));
        var v = root.from + r * root.span;
        if (root.stepSize > 0)
            v = root.from + Math.round((v - root.from) / root.stepSize) * root.stepSize;
        return Math.max(root.from, Math.min(root.to, v));
    }

    function commit(x) {
        var v = root.valueAt(x);
        if (Math.abs(v - root.value) > 0.000001)
            root.moved(v);
    }

    Item {
        id: track
        width: parent.width - 58
        height: parent.height

        Rectangle {
            id: rail
            x: root.knobInset
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - root.knobInset * 2
            height: 4
            radius: 2
            color: Constants.line

            Rectangle {
                width: parent.width * root.ratio
                height: parent.height
                radius: parent.radius
                color: Constants.accent
            }
        }

        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            x: root.knobInset + root.ratio * rail.width - width / 2
            width: 16
            height: 16
            radius: 8
            color: Constants.surface
            border.width: 2
            border.color: Constants.accent
            scale: pointer.pressed ? 1.16 : pointer.containsMouse ? 1.06 : 1.0
            Behavior on scale { NumberAnimation { duration: 90; easing.type: Easing.OutCubic } }
        }

        MouseArea {
            id: pointer
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onPressed: function(mouse) { root.commit(mouse.x); }
            onPositionChanged: function(mouse) { if (pressed) root.commit(mouse.x); }
        }
    }

    Txt {
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        width: 50
        horizontalAlignment: Text.AlignRight
        text: root.text
        font.pixelSize: Constants.fsSmall
        color: Constants.ink
    }
}
