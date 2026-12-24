import QtQuick
import SwizuPlayer

/*! 设置项行：左侧标题/说明，右侧由调用方塞入控件 */
Item {
    id: root

    property string title: ""
    property string subtitle: ""

    default property alias slot: slotItem.data

    implicitHeight: subtitle.length > 0 ? 62 : 52

    Column {
        anchors.left: parent.left
        anchors.right: slotItem.left
        anchors.rightMargin: 16
        anchors.verticalCenter: parent.verticalCenter
        spacing: 3

        Txt {
            text: root.title
            font.pixelSize: Constants.fsBody
            font.weight: Font.Medium
            width: parent.width
        }

        Txt {
            text: root.subtitle
            visible: root.subtitle.length > 0
            font.pixelSize: Constants.fsSmall
            color: Constants.inkMuted
            width: parent.width
        }
    }

    Item {
        id: slotItem
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        width: childrenRect.width
        height: childrenRect.height
    }
}
