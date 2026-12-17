import QtQuick
import SwizuPlayer

/*! 一次性结果提示：出现后停留片刻再淡出，不打断当前操作。 */
Item {
    id: root

    property string text: ""
    property bool opened: false

    anchors.horizontalCenter: parent.horizontalCenter
    anchors.bottom: parent.bottom
    anchors.bottomMargin: Constants.playerHeight + 20

    width: Math.max(label.implicitWidth + 40, 120)
    height: 38
    opacity: opened ? 1 : 0
    visible: opacity > 0.01
    z: 900

    Rectangle {
        anchors.fill: parent
        radius: Constants.radiusM
        color: Constants.controlHigh
        border.width: 1
        border.color: Constants.line
    }

    Txt {
        id: label
        anchors.centerIn: parent
        text: root.text
        font.pixelSize: 13
        color: Constants.ink
    }

    Behavior on opacity {
        enabled: !Constants.suppressColorAnimation
        NumberAnimation { duration: 160 }
    }

    Timer {
        id: hideTimer
        interval: 2600
        onTriggered: root.opened = false
    }

    function show(message) {
        text = message;
        opened = true;
        hideTimer.restart();
    }
}
