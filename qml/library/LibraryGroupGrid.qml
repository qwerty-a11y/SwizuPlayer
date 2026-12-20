import QtQuick
import QtQuick.Controls
import SwizuPlayer

/*! 分组浏览：把曲目按某个维度聚合成的卡片网格，点一下进入该组。

    只负责呈现，聚合与过滤都在主程序里：这里拿到的就是排好序、
    算好曲目数的清单。 */
Item {
    id: root

    property var groups: []
    property string iconName: "note"

    signal opened(string key)

    /*! 每格的最窄宽度，列数按可用宽度自动决定 */
    readonly property real minCellWidth: 216
    readonly property int columns: Math.max(1, Math.floor(width / minCellWidth))
    readonly property real cellWidth: width / columns

    GridView {
        id: grid
        anchors.fill: parent
        clip: true
        cellWidth: root.cellWidth
        cellHeight: 76
        model: root.groups
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: AppScrollBar {
            /* 网格底边已留出页面下边距，轨道只再避开播放条并留 6px 间隙。 */
            trackBottomMargin: Constants.playerHeight - Constants.pagePadding + 6
        }

        delegate: Item {
            width: grid.cellWidth
            height: grid.cellHeight

            /* 与其他页面的卡片一致，用 GlassPanel 登记形状，毛玻璃开启时
               卡片区域背后的底图才会一起模糊。 */
            GlassPanel {
                anchors.fill: parent
                anchors.topMargin: 4
                anchors.bottomMargin: 4
                anchors.rightMargin: 8
                radius: Constants.radiusM
                color: cardHover.hovered ? Constants.surfaceHover : Constants.surface

                Behavior on color {
                    enabled: !Constants.suppressColorAnimation
                    ColorAnimation { duration: 130 }
                }

                Row {
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 14
                    spacing: 12

                    Rectangle {
                        width: 42
                        height: 42
                        radius: width / 2
                        anchors.verticalCenter: parent.verticalCenter
                        color: Constants.accentSoft

                        IconGlyph {
                            anchors.centerIn: parent
                            name: root.iconName
                            size: 19
                            color: Constants.accent
                        }
                    }

                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width - 42 - 12
                        spacing: 2

                        Txt {
                            width: parent.width
                            text: modelData.label
                            font.pixelSize: Constants.fsBody
                            elide: Text.ElideRight
                        }

                        Txt {
                            text: modelData.count + " 首"
                            font.pixelSize: Constants.fsTiny
                            color: Constants.inkFaint
                        }
                    }
                }
            }

            HoverHandler { id: cardHover; cursorShape: Qt.PointingHandCursor }

            MouseArea {
                anchors.fill: parent
                onClicked: root.opened(modelData.key)
            }
        }
    }

    Txt {
        anchors.centerIn: parent
        visible: root.groups.length === 0
        text: "没有可显示的分组"
        font.pixelSize: Constants.fsSmall
        color: Constants.inkFaint
    }
}
