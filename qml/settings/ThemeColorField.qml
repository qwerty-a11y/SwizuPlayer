import QtQuick
import QtQuick.Controls
import SwizuPlayer

/*! 主题取色器：紧凑的色块/HEX 按钮，点开是 HSV 取色面板（饱和度-明度方块 + 色相条）。
    预览、按钮与边框使用主题令牌；只有取色光谱本身用数学上的纯白/纯黑做渐变端。 */
Item {
    id: root

    property color value: Constants.customForegroundColor
    property color originalColor: value
    property real hue: 0
    property real sat: 0
    property real val: 1
    property bool editing: false
    signal picked(color value)

    function hex2(n) {
        var s = Math.round(Math.max(0, Math.min(255, n))).toString(16).toUpperCase();
        return s.length < 2 ? "0" + s : s;
    }
    readonly property string hexText: "#" + hex2(value.r * 255) + hex2(value.g * 255) + hex2(value.b * 255)

    function syncFromValue() {
        var hsv = Constants.rgbToHsv(root.value);
        root.hue = hsv.h; root.sat = hsv.s; root.val = hsv.v;
    }

    function emitHsv() {
        var c = Constants.rgbFromHsv(root.hue, root.sat, root.val, 1);
        root.editing = true;
        root.picked(c);
        Qt.callLater(function() { root.editing = false; });
    }

    function openPicker() {
        root.originalColor = root.value;
        root.syncFromValue();
        popup.open();
    }

    width: 168
    height: 32

    onValueChanged: if (!root.editing) root.syncFromValue()
    Component.onCompleted: root.syncFromValue()

    Rectangle {
        anchors.fill: parent
        radius: Constants.radiusS + 2
        color: fieldHover.hovered || popup.visible ? Constants.surfaceHover : Constants.surfaceHigh
        border.width: 1
        border.color: popup.visible ? Constants.accent : Constants.line
        Behavior on color { ColorAnimation { duration: 90 } }
    }

    Row {
        anchors.centerIn: parent
        spacing: 9
        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: 20; height: 20; radius: 6
            color: root.value
            border.width: 1
            border.color: Constants.withAlpha(Constants.ink, 0.28)
        }
        Txt { anchors.verticalCenter: parent.verticalCenter; width: 68; text: root.hexText; font.pixelSize: Constants.fsSmall; font.weight: Font.DemiBold; color: Constants.ink }
        IconGlyph { anchors.verticalCenter: parent.verticalCenter; name: "arrowDown"; size: 12; color: Constants.inkMuted }
    }

    HoverHandler { id: fieldHover; cursorShape: Qt.PointingHandCursor }
    MouseArea { anchors.fill: parent; onClicked: root.openPicker() }

    Popup {
        id: popup
        x: root.width - width
        y: root.height + 8
        width: 268
        height: 252
        padding: 0
        modal: false
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

        background: Rectangle {
            radius: 16
            color: Constants.surfaceSolid
            border.width: 1
            border.color: Constants.line
        }

        contentItem: Item {
            Item {
                id: svArea
                x: 16; y: 16
                width: 236; height: 148
                clip: true

                Rectangle { anchors.fill: parent; radius: 12; color: Constants.rgbFromHsv(root.hue, 1, 1, 1) }
                Rectangle {
                    anchors.fill: parent; radius: 12
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0.0; color: Qt.rgba(1, 1, 1, 1) }
                        GradientStop { position: 1.0; color: Qt.rgba(1, 1, 1, 0) }
                    }
                }
                Rectangle {
                    anchors.fill: parent; radius: 12
                    gradient: Gradient {
                        GradientStop { position: 0.0; color: Qt.rgba(0, 0, 0, 0) }
                        GradientStop { position: 1.0; color: Qt.rgba(0, 0, 0, 1) }
                    }
                }

                Item {
                    x: root.sat * (svArea.width - 16)
                    y: (1 - root.val) * (svArea.height - 16)
                    width: 16; height: 16
                    Rectangle { anchors.centerIn: parent; width: 15; height: 15; radius: 7.5; color: "transparent"; border.width: 3; border.color: Qt.rgba(0, 0, 0, 0.38) }
                    Rectangle { anchors.centerIn: parent; width: 13; height: 13; radius: 6.5; color: "transparent"; border.width: 2; border.color: Qt.rgba(1, 1, 1, 0.96) }
                }

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.CrossCursor
                    function pick(mx, my) {
                        root.sat = Math.max(0, Math.min(1, (mx - 8) / (svArea.width - 16)));
                        root.val = 1 - Math.max(0, Math.min(1, (my - 8) / (svArea.height - 16)));
                        root.emitHsv();
                    }
                    onPressed: function(mouse) { pick(mouse.x, mouse.y); }
                    onPositionChanged: function(mouse) { if (pressed) pick(mouse.x, mouse.y); }
                }
            }

            Rectangle {
                id: hueBar
                x: 16; y: 174
                width: 236; height: 14; radius: 7
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0.000; color: Constants.rgbFromHsv(0, 1, 1, 1) }
                    GradientStop { position: 0.167; color: Constants.rgbFromHsv(60, 1, 1, 1) }
                    GradientStop { position: 0.333; color: Constants.rgbFromHsv(120, 1, 1, 1) }
                    GradientStop { position: 0.500; color: Constants.rgbFromHsv(180, 1, 1, 1) }
                    GradientStop { position: 0.667; color: Constants.rgbFromHsv(240, 1, 1, 1) }
                    GradientStop { position: 0.833; color: Constants.rgbFromHsv(300, 1, 1, 1) }
                    GradientStop { position: 1.000; color: Constants.rgbFromHsv(360, 1, 1, 1) }
                }

                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 12; height: 20; radius: 6
                    color: Constants.rgbFromHsv(root.hue, 1, 1, 1)
                    border.width: 2
                    border.color: Qt.rgba(1, 1, 1, 1)
                    x: root.hue / 360 * (hueBar.width - width)
                    Rectangle { anchors.fill: parent; anchors.margins: -3; radius: 9; color: "transparent"; border.width: 1; border.color: Qt.rgba(0, 0, 0, 0.32); z: -1 }
                }

                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.SizeHorCursor
                    function pick(mx) {
                        root.hue = Math.max(0, Math.min(1, mx / hueBar.width)) * 360;
                        root.emitHsv();
                    }
                    onPressed: function(mouse) { pick(mouse.x); }
                    onPositionChanged: function(mouse) { if (pressed) pick(mouse.x); }
                }
            }

            Item {
                x: 16; y: 206
                width: 236; height: 30

                Rectangle {
                    anchors.left: parent.left; anchors.verticalCenter: parent.verticalCenter
                    width: 30; height: 30; radius: 9
                    color: root.value
                    border.width: 1; border.color: Constants.withAlpha(Constants.ink, 0.28)
                }
                Txt { x: 38; anchors.verticalCenter: parent.verticalCenter; width: 72; text: root.hexText; font.pixelSize: Constants.fsSmall; font.weight: Font.DemiBold; color: Constants.ink }

                Rectangle {
                    id: cancelButton
                    anchors.right: okButton.left; anchors.rightMargin: 8; anchors.verticalCenter: parent.verticalCenter
                    width: 54; height: 30; radius: 8
                    color: cancelHover.hovered ? Constants.surfaceHover : Constants.surfaceHigh
                    border.width: 1; border.color: Constants.line
                    Txt { anchors.centerIn: parent; text: "取消"; font.pixelSize: Constants.fsSmall; color: Constants.ink }
                    HoverHandler { id: cancelHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            root.editing = true;
                            root.picked(root.originalColor);
                            root.hue = Constants.rgbToHsv(root.originalColor).h;
                            root.sat = Constants.rgbToHsv(root.originalColor).s;
                            root.val = Constants.rgbToHsv(root.originalColor).v;
                            Qt.callLater(function() { root.editing = false; });
                            popup.close();
                        }
                    }
                }

                Rectangle {
                    id: okButton
                    anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                    width: 56; height: 30; radius: 8
                    color: okHover.hovered ? Constants.accentHover : Constants.accent
                    Txt { anchors.centerIn: parent; text: "确定"; font.pixelSize: Constants.fsSmall; font.weight: Font.DemiBold; color: Constants.accentInk }
                    HoverHandler { id: okHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea { anchors.fill: parent; onClicked: popup.close() }
                }
            }
        }
    }
}
