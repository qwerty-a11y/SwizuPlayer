import QtQuick
import SwizuPlayer

/*! 鼠标位置的上下文菜单。点击菜单外部任意位置即关闭。 */
Item {
    id: root

    property var items: []          // [{ label, danger, action }]
    property bool opened: false

    /* 铺满父级用于捕获外部点击 */
    anchors.fill: parent
    visible: opened
    z: 200

    InputShield {
        onLeftClicked: root.opened = false
    }

    Rectangle {
        id: panel

        property real anchorX: 0
        property real anchorY: 0

        readonly property int gap: 6

        /* 优先向下、向右展开；空间不足时翻转到反方向 */
        readonly property real desiredX: anchorX + gap
        readonly property real desiredY: anchorY + gap

        x: {
            var v = desiredX;
            if (v + width > root.width - 8)
                v = anchorX - width - gap;
            return Math.max(8, Math.min(v, root.width - width - 8));
        }
        y: {
            var v = desiredY;
            if (v + height > root.height - 8)
                v = anchorY - height - gap;
            return Math.max(8, Math.min(v, root.height - height - 8));
        }
        width: 188
        height: body.height + 12
        radius: Constants.radiusM
        color: Constants.controlHigh
        border.width: 1
        border.color: Constants.line

        Column {
            id: body
            y: 6
            width: parent.width

            Repeater {
                model: root.items

                delegate: Rectangle {
                    readonly property bool usable: modelData.enabled !== false

                    width: body.width
                    height: 36
                    radius: Constants.radiusS

                    color: (usable && itemHover.hovered) ? Constants.controlHover
                                                         : Constants.transparentOf(Constants.controlHover)

                    Txt {
                        anchors.left: parent.left
                        anchors.leftMargin: 14
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData.label
                        font.pixelSize: 13
                        color: !parent.usable ? Constants.inkFaint
                                              : (modelData.danger ? Constants.danger : Constants.ink)
                    }

                    HoverHandler {
                        id: itemHover
                        enabled: parent.usable
                        cursorShape: Qt.PointingHandCursor
                    }
                    MouseArea {
                        anchors.fill: parent
                        enabled: parent.usable
                        onClicked: {
                            /* 先取出回调引用：关闭菜单会销毁 delegate，
                               之后再访问 modelData 可能已经失效 */
                            var act = modelData.action;
                            root.closeMenu();
                            if (act)
                                act();
                        }
                    }
                }
            }
        }
    }

    function closeMenu() {
        opened = false;
    }

    /* px/py 为场景坐标，这里换算成菜单自身的坐标系 */
    function openAtScene(sceneX, sceneY, list) {
        /* 模态弹窗打开期间不再弹右键菜单；正常从弹窗控件触发时由弹窗自己处理菜单。 */
        if (OverlayManager.modalOpen)
            return;
        var local = mapFromItem(null, sceneX, sceneY);
        items = list;
        panel.anchorX = local.x;
        panel.anchorY = local.y;
        opened = true;
    }
}
