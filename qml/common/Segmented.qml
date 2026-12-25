import QtQuick
import SwizuPlayer

/*! 分段选择器：options 为字符串数组，每段等宽 */
Item {
    id: root

    property var options: []
    property int currentIndex: 0
    property bool small: false
    /*! 分段控件直接放在背景上时置 true，轨道单独铺模糊；在玻璃卡片内保持 false。 */
    property bool glassTrack: false
    property real segWidth: small ? 74 : 94

    signal activated(int index)

    readonly property real pad: 4

    implicitWidth: segWidth * Math.max(1, options.length) + pad * 2
    implicitHeight: small ? 30 : 36

    width: implicitWidth
    height: implicitHeight

    GlassPanel {
        visible: root.glassTrack
        anchors.fill: parent
        radius: Constants.radiusM
        color: Constants.dark ? Qt.rgba(0, 0, 0, 0.22)
                              : Qt.rgba(0.047, 0.078, 0.141, 0.055)
        border.width: 1
        border.color: Constants.dark ? Qt.rgba(1, 1, 1, 0.07)
                                     : Qt.rgba(0.047, 0.078, 0.141, 0.05)
    }

    Rectangle {
        visible: !root.glassTrack
        anchors.fill: parent
        radius: Constants.radiusM
        /* 中性半透明轨道，不再用由底色压暗得到的实色；自定义背景图上不会带出脏灰。 */
        color: Constants.dark ? Qt.rgba(0, 0, 0, 0.22)
                              : Qt.rgba(0.047, 0.078, 0.141, 0.055)
        border.width: 1
        border.color: Constants.dark ? Qt.rgba(1, 1, 1, 0.07)
                                     : Qt.rgba(0.047, 0.078, 0.141, 0.05)
    }

    Rectangle {
        id: indicator
        readonly property real segW: (root.width - root.pad * 2) / Math.max(1, root.options.length)
        width: segW
        height: root.height - root.pad * 2
        y: root.pad
        x: root.pad + segW * Math.max(0, Math.min(root.options.length - 1, root.currentIndex))
        radius: Constants.radiusS + 2
        color: Constants.dark ? Constants.control : Constants.lift(Constants.bgBase, 0.9)
        Behavior on x { NumberAnimation { duration: 170; easing.type: Easing.OutCubic } }
    }

    Row {
        id: row
        x: root.pad
        y: root.pad
        width: root.width - root.pad * 2
        height: root.height - root.pad * 2
        spacing: 0

        Repeater {
            model: root.options

            delegate: Item {
                /* 单元格尺寸只由 root 决定。取 row.height 会形成
                   root.height → row.height → delegate.height 的求值环，
                   构造期 Row 尚未完成初始化，这条绑定会被求成 undefined 后作废，
                   结果只有最后创建的那个 delegate 拿到正确高度。 */
                width: (root.width - root.pad * 2) / Math.max(1, root.options.length)
                height: root.height - root.pad * 2

                Txt {
                    anchors.centerIn: parent
                    text: modelData
                    font.pixelSize: root.small ? Constants.fsSmall : Constants.fsBody
                    font.weight: root.currentIndex === index ? Font.DemiBold : Font.Normal
                    color: root.currentIndex === index ? Constants.ink : Constants.inkMuted
                    horizontalAlignment: Text.AlignHCenter
                    width: parent.width - 6
                }

                HoverHandler { cursorShape: Qt.PointingHandCursor }

                MouseArea {
                    anchors.fill: parent
                    onClicked: {
                        root.currentIndex = index;
                        root.activated(index);
                    }
                }
            }
        }
    }
}
