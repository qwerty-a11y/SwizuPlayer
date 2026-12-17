import QtQuick
import SwizuPlayer

/*! 可局部毛玻璃化的矩形表面。开关/无底图时与普通 Rectangle 一致；开启有底图毛玻璃后，仅在
    自身范围内取身后面板区域的底图并模糊，窗口其它区域仍是清晰原图。 */
Rectangle {
    id: root

    readonly property bool glassActive: Constants.frostedSurfaceActive
                                         && root.width > 0 && root.height > 0

    GlassBackdrop {
        anchors.fill: parent
        anchors.margins: root.border.width > 0 ? 1 : 0
        radius: Math.max(0, root.radius - (root.border.width > 0 ? 1 : 0))
        tint: root.color
        visible: root.glassActive
    }
}
