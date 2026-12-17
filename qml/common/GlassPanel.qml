import QtQuick
import SwizuPlayer

/*! 可毛玻璃化的矩形表面。未开启毛玻璃或没有底图时与普通 Rectangle 完全一致；
    开启后内部先画一层模糊底图，再叠原本的半透明主题底色，原有子项与边框不变。 */
Rectangle {
    id: root

    property bool frosted: true
    readonly property bool glassActive: root.frosted && Constants.frostedSurfaceActive
                                         && root.width > 0 && root.height > 0
    readonly property int glassInset: root.border.width > 0 ? 1 : 0

    GlassBackdrop {
        anchors.fill: parent
        anchors.margins: root.glassInset
        radius: Math.max(0, root.radius - root.glassInset)
        tint: root.color
        visible: root.glassActive
    }
}
