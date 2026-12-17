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
    /*! 指示环实际画在 SV 方块上的饱和度位置；与参与混色的原始 sat 分开，
        只在暗部做感知收敛，拖动时仍严格跟随指针。 */
    property real knobSat: 0
    property bool editing: false
    property string hexInput: ""
    property bool hexInvalid: false
    readonly property bool popupVisible: popup.visible
    signal picked(color value)

    /* 标准 HSV 在接近纯黑时 S=(max-min)/max 会被极小的分母放大：#000001 的
        一个蓝色最低位会被算成 100% 饱和，色块从最左端跳到最右端。极暗区域里
        这点色差几乎不可见，因此显示位置按明度平滑收敛到无彩色。实际 hex 数值
        与取色结果不变，只稳定暗部的旋钮位置和色相。 */
    readonly property real darkStabilizeRange: 16.0 / 255.0
    readonly property real hueFloor: 1.5 / 255.0

    function stabilizedSat(s, v) {
        var t = Math.max(0, Math.min(1, v / root.darkStabilizeRange));
        return s * t * t * (3 - 2 * t);
    }

    function adoptHsv(hsv) {
        /* 灰阶或仅一个最低位非零的极暗色没有可靠的色相，沿用当前色相。 */
        if (hsv.s > 0.00001 && hsv.v > root.hueFloor)
            root.hue = hsv.h;
        root.sat = hsv.s;
        root.val = hsv.v;
        root.knobSat = root.stabilizedSat(hsv.s, hsv.v);
    }

    /*! 外观可替换：主设置页沿用全局主题令牌；桌面歌词的固定深色面板传入自己的中性
        黑灰白调色，其余取色逻辑、弹出层结构和交互完全共用。 */
    property color surfaceColor: Constants.surfaceHigh
    property color surfaceHoverColor: Constants.surfaceHover
    property color panelColor: Constants.surfaceSolid
    property color outlineColor: Constants.line
    property color accentColor: Constants.accent
    property color accentHoverColor: Constants.accentHover
    property color accentInkColor: Constants.accentInk
    property color textColor: Constants.ink
    property color textMutedColor: Constants.inkMuted
    property color invalidColor: Constants.danger

    function hex2(n) {
        var s = Math.round(Math.max(0, Math.min(255, n))).toString(16).toUpperCase();
        return s.length < 2 ? "0" + s : s;
    }
    function toHex(c) {
        return "#" + hex2(c.r * 255) + hex2(c.g * 255) + hex2(c.b * 255);
    }
    readonly property string hexText: toHex(value)

    /*! 接受 #RRGGBB（# 可省），键入时只认六位；回车/失焦/确定再接受 #RGB 简写。 */
    function normalizeHex(text, allowShort) {
        var s = String(text).trim();
        if (s.length > 0 && s.charAt(0) === "#")
            s = s.substring(1);
        if (/^[0-9a-fA-F]{6}$/.test(s))
            return "#" + s.toUpperCase();
        if (allowShort && /^[0-9a-fA-F]{3}$/.test(s)) {
            var r = s.charAt(0), g = s.charAt(1), b = s.charAt(2);
            return ("#" + r + r + g + g + b + b).toUpperCase();
        }
        return "";
    }

    function colorFromHex(normalized) {
        return Qt.rgba(parseInt(normalized.substr(1, 2), 16) / 255,
                       parseInt(normalized.substr(3, 2), 16) / 255,
                       parseInt(normalized.substr(5, 2), 16) / 255, 1);
    }

    function syncFromValue() {
        var hsv = Constants.rgbToHsv(root.value);
        root.adoptHsv(hsv);
        root.hexInput = root.toHex(root.value);
        root.hexInvalid = false;
    }

    function emitHsv() {
        var c = Constants.rgbFromHsv(root.hue, root.sat, root.val, 1);
        root.hexInput = root.toHex(c);
        root.hexInvalid = false;
        root.editing = true;
        root.picked(c);
        Qt.callLater(function() { root.editing = false; });
    }

    function applyHexInput(text, finalize) {
        var normalized = root.normalizeHex(text, finalize);
        if (normalized.length === 0) {
            root.hexInvalid = true;
            return false;
        }
        var c = root.colorFromHex(normalized);
        var hsv = Constants.rgbToHsv(c);
        root.adoptHsv(hsv);
        root.hexInput = finalize ? normalized : String(text);
        root.hexInvalid = false;
        root.editing = true;
        root.picked(c);
        Qt.callLater(function() { root.editing = false; });
        return true;
    }

    function finishHexEdit() {
        var normalized = root.normalizeHex(hexField.text, true);
        if (normalized.length > 0)
            root.applyHexInput(normalized, true);
        else
            root.hexInvalid = true;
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
        color: fieldHover.hovered || popup.visible ? root.surfaceHoverColor : root.surfaceColor
        border.width: 1
        border.color: popup.visible ? root.accentColor : root.outlineColor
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
            border.color: Constants.withAlpha(root.textColor, 0.28)
        }
        Txt { anchors.verticalCenter: parent.verticalCenter; width: 68; text: root.hexText; font.pixelSize: Constants.fsSmall; font.weight: Font.DemiBold; color: root.textColor }
        IconGlyph { anchors.verticalCenter: parent.verticalCenter; name: "arrowDown"; size: 12; color: root.textMutedColor }
    }

    HoverHandler { id: fieldHover; cursorShape: Qt.PointingHandCursor }
    MouseArea { anchors.fill: parent; onClicked: root.openPicker() }

    Popup {
        id: popup
        /* 独立顶层弹窗：不再作为主窗口或歌词悬浮窗内的子项绘制，因此不会被
           宿主窗口边界裁切；靠近屏幕底部时由 Qt 自行换向并约束在屏幕可用区内。 */
        popupType: Popup.Window
        x: root.width - width
        y: root.height + 8
        width: 268
        height: 252
        padding: 0
        modal: false
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        onOpened: Qt.callLater(function() { hexField.forceActiveFocus(); hexField.selectAll(); })
        onClosed: {
            root.hexInput = root.hexText;
            root.hexInvalid = false;
        }

        background: Rectangle {
            radius: 16
            color: root.panelColor
            border.width: 1
            border.color: root.outlineColor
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
                    x: root.knobSat * (svArea.width - 16)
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
                        /* 手动选取时原始饱和度就是真实落点，旋钮贴着指针走。 */
                        root.knobSat = root.sat;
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
                    border.width: 1; border.color: Constants.withAlpha(root.textColor, 0.28)
                }
                Rectangle {
                    x: 38; anchors.verticalCenter: parent.verticalCenter
                    width: 86; height: 30; radius: 8
                    color: root.surfaceColor
                    border.width: 1
                    border.color: root.hexInvalid ? root.invalidColor
                                : hexField.activeFocus ? root.accentColor : root.outlineColor

                    TextInput {
                        id: hexField
                        anchors.fill: parent
                        leftPadding: 8; rightPadding: 8
                        verticalAlignment: TextInput.AlignVCenter
                        color: root.textColor
                        selectionColor: root.accentColor
                        selectedTextColor: root.accentInkColor
                        font.family: Constants.fontFamily
                        font.pixelSize: Constants.fsSmall
                        font.weight: Font.DemiBold
                        maximumLength: 7
                        selectByMouse: true
                        text: root.hexInput
                        onActiveFocusChanged: if (activeFocus) selectAll()
                        onTextEdited: {
                            root.hexInput = text;
                            root.applyHexInput(text, false);
                        }
                        onAccepted: root.finishHexEdit()
                        onEditingFinished: root.finishHexEdit()
                    }
                }

                Rectangle {
                    id: cancelButton
                    anchors.right: okButton.left; anchors.rightMargin: 8; anchors.verticalCenter: parent.verticalCenter
                    width: 48; height: 30; radius: 8
                    color: cancelHover.hovered ? root.surfaceHoverColor : root.surfaceColor
                    border.width: 1; border.color: root.outlineColor
                    Txt { anchors.centerIn: parent; text: "取消"; font.pixelSize: Constants.fsSmall; color: root.textColor }
                    HoverHandler { id: cancelHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            root.editing = true;
                            root.picked(root.originalColor);
                            root.adoptHsv(Constants.rgbToHsv(root.originalColor));
                            root.hexInput = root.toHex(root.originalColor);
                            root.hexInvalid = false;
                            Qt.callLater(function() { root.editing = false; });
                            popup.close();
                        }
                    }
                }

                Rectangle {
                    id: okButton
                    anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                    width: 50; height: 30; radius: 8
                    color: okHover.hovered ? root.accentHoverColor : root.accentColor
                    Txt { anchors.centerIn: parent; text: "确定"; font.pixelSize: Constants.fsSmall; font.weight: Font.DemiBold; color: root.accentInkColor }
                    HoverHandler { id: okHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            if (root.applyHexInput(hexField.text, true)) {
                                popup.close();
                            } else {
                                hexField.forceActiveFocus();
                                hexField.selectAll();
                            }
                        }
                    }
                }
            }
        }
    }
}
