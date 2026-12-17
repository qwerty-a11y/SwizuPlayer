import QtQuick
import SwizuPlayer

/*! 自绘开关，避开 Material 控件默认外观 */
Item {
    id: root

    property bool checked: false
    property bool interactive: true

    signal toggled(bool value)

    implicitWidth: 46
    implicitHeight: 26

    /* Item 默认宽高为 0，implicit 只是建议值；
       没有布局容器时会退化成 0×0，点击区随之消失 */
    width: implicitWidth
    height: implicitHeight

    opacity: interactive ? 1.0 : 0.45

    Rectangle {
        anchors.fill: parent
        radius: height / 2
        color: root.checked ? Constants.accent : Constants.controlHover
        border.width: 1
        border.color: root.checked ? "transparent" : Constants.line
        Behavior on color { ColorAnimation { duration: 140 } }
    }

    Rectangle {
        width: 20
        height: 20
        radius: 10
        y: 3
        x: root.checked ? parent.width - width - 3 : 3
        color: root.checked ? Constants.accentInk : Constants.inkMuted
        Behavior on x { NumberAnimation { duration: 150; easing.type: Easing.OutCubic } }
        Behavior on color { ColorAnimation { duration: 150 } }
    }

    HoverHandler {
        enabled: root.interactive
        cursorShape: Qt.PointingHandCursor
    }

    MouseArea {
        anchors.fill: parent
        enabled: root.interactive
        onClicked: root.toggled(!root.checked)
    }
}
