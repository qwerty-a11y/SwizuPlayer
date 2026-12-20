import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as Basic
import SwizuPlayer

/*! 全局统一的竖向滚动条：主题化细轨道与圆角滑块。
    只关联给 ListView / GridView / Flickable 的 ScrollBar.vertical；内容未溢出时
    AsNeeded 策略会自动隐藏，溢出时始终保留可拖动、可点击跳转的滑块。 */
Basic.ScrollBar {
    id: root

    /*! 轨道底端距滚动区域底边的距离，用来给底部播放条等常驻浮层让位。
        只收缩轨道与滑块的绘制区域，视图高度和滚动范围保持不变。 */
    property real trackBottomMargin: 0

    policy: Basic.ScrollBar.AsNeeded
    minimumSize: 0.08
    topPadding: 3
    leftPadding: 3
    rightPadding: 3
    bottomPadding: 3 + trackBottomMargin
    /* Basic 样式的可见性只区分 AlwaysOff；这里显式按可滚动比例隐藏，
       内容完全容纳在视口内时连轨道也不出现。 */
    visible: root.policy !== Basic.ScrollBar.AlwaysOff
             && (root.policy === Basic.ScrollBar.AlwaysOn || root.size < 0.9999)

    contentItem: Rectangle {
        implicitWidth: 6
        implicitHeight: 6
        radius: width / 2
        color: root.pressed ? Constants.accent
             : root.hovered ? Constants.accentHover
             : Constants.withAlpha(Constants.ink, 0.42)
        opacity: root.active ? 1.0 : 0.82
        Behavior on color { ColorAnimation { duration: 100 } }
    }

    background: Item {
        implicitWidth: 6
        implicitHeight: 6

        Rectangle {
            width: parent.width
            height: Math.max(0, parent.height - root.trackBottomMargin)
            radius: width / 2
            color: Constants.withAlpha(Constants.ink, root.active ? 0.12 : 0.07)
            Behavior on color { ColorAnimation { duration: 100 } }
        }
    }
}
