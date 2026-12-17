import QtQuick
import SwizuPlayer

/*! 全窗玻璃蒙版层：隐藏的 layer 纹理，由 MultiEffect.maskSource 使用。
    每个 GlassPanel 实例只在几何变化时更新自己的白色圆角形状，蒙版移动不触发底图重算。 */
Item {
    id: root
    objectName: "swizuGlassMaskLayer"
    layer.enabled: true
    layer.smooth: true
    visible: false

    property int shapeCount: 0

    Component {
        id: shapeComponent
        Rectangle { color: "white"; antialiasing: true }
    }

    function createShape() {
        ++shapeCount;
        return shapeComponent.createObject(root, { "opacity": 0 });
    }

    /* 动态子项移动/显隐后强制重录蒙版纹理。只重建这张小型 alpha 蒙版，不重算底图模糊。 */
    function invalidate() {
        layer.enabled = false;
        layer.enabled = true;
    }
}
