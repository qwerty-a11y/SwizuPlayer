import QtQuick
import SwizuPlayer

/*! 设置分组卡片：圆角玻璃面板 + 图标 / 标题 + 默认内容区。
    内容直接声明为子项；高度随内容自动增长。 */
GlassPanel {
    id: root

    property string title: ""
    property string icon: ""

    default property alias content: body.data

    width: parent ? parent.width : 0
    height: body.implicitHeight + 36
    radius: Constants.radiusL
    color: Constants.surface

    Column {
        id: body
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 18
        spacing: 6

        Row {
            width: parent.width
            height: 28
            spacing: 10

            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 28
                height: 28
                radius: Constants.radiusS + 2
                color: Constants.withAlpha(Constants.accent, Constants.dark ? 0.15 : 0.12)
                border.width: 1
                border.color: Constants.withAlpha(Constants.accent, 0.22)

                IconGlyph {
                    anchors.centerIn: parent
                    name: root.icon
                    size: 16
                    color: Constants.accent
                }
            }

            Txt {
                anchors.verticalCenter: parent.verticalCenter
                text: root.title
                font.pixelSize: Constants.fsH3
                font.weight: Font.DemiBold
            }
        }
    }
}
