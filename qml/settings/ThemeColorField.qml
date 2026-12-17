import QtQuick
import SwizuPlayer

/*! 主题自定义色的 RGB 混色器：色块、HEX 与三条通道滑杆，全部使用主题令牌。 */
Row {
    id: root

    property color value: Constants.customForegroundColor
    signal picked(color value)

    function hex2(n) {
        var s = Math.round(n).toString(16).toUpperCase();
        return s.length < 2 ? "0" + s : s;
    }
    readonly property string hexText: "#" + hex2(value.r * 255) + hex2(value.g * 255) + hex2(value.b * 255)

    width: 468
    height: 32
    spacing: 10

    Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        width: 30; height: 30; radius: 9
        color: root.value
        border.width: 1
        border.color: Constants.withAlpha(Constants.ink, 0.28)
        Rectangle { anchors.fill: parent; anchors.margins: 3; radius: 6; color: "transparent"; border.width: 1; border.color: Constants.withAlpha(Constants.accentInk, 0.30) }
    }

    Txt {
        anchors.verticalCenter: parent.verticalCenter
        width: 62
        text: root.hexText
        font.pixelSize: Constants.fsSmall
        font.weight: Font.DemiBold
        font.family: Constants.fontFamily
        color: Constants.ink
    }

    component ChannelSlider: Row {
        id: channel
        property string label: "R"
        property real amount: 0
        signal edited(real next)

        width: 112; height: 32; spacing: 4

        Txt { anchors.verticalCenter: parent.verticalCenter; width: 10; text: channel.label; font.pixelSize: Constants.fsTiny; color: Constants.inkMuted }

        Item {
            id: track
            anchors.verticalCenter: parent.verticalCenter
            width: 66; height: 24

            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 4; radius: 2; color: Constants.line }
            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width * channel.amount / 255; height: 4; radius: 2; color: Constants.accent }
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                x: channel.amount / 255 * (parent.width - width)
                width: 12; height: 12; radius: 6
                color: Constants.accentInk
                border.width: 2
                border.color: Constants.accent
            }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                function applyAt(px) {
                    var ratio = Math.max(0, Math.min(1, px / track.width));
                    channel.edited(Math.round(ratio * 255));
                }
                onPressed: function(mouse) { applyAt(mouse.x); }
                onPositionChanged: function(mouse) { if (pressed) applyAt(mouse.x); }
            }
        }

        Txt { anchors.verticalCenter: parent.verticalCenter; width: 22; horizontalAlignment: Text.AlignRight; text: Math.round(channel.amount); font.pixelSize: Constants.fsTiny; color: Constants.inkMuted }
    }

    ChannelSlider {
        anchors.verticalCenter: parent.verticalCenter
        label: "R"; amount: root.value.r * 255
        onEdited: function(v) { root.picked(Qt.rgba(v / 255, root.value.g, root.value.b, 1)); }
    }
    ChannelSlider {
        anchors.verticalCenter: parent.verticalCenter
        label: "G"; amount: root.value.g * 255
        onEdited: function(v) { root.picked(Qt.rgba(root.value.r, v / 255, root.value.b, 1)); }
    }
    ChannelSlider {
        anchors.verticalCenter: parent.verticalCenter
        label: "B"; amount: root.value.b * 255
        onEdited: function(v) { root.picked(Qt.rgba(root.value.r, root.value.g, v / 255, 1)); }
    }
}
