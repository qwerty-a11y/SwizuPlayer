import QtQuick
import SwizuPlayer

/*! 全窗玻璃蒙版层：隐藏的 layer 纹理，由 MultiEffect.maskSource 使用。
    每个 GlassPanel 实例只在几何变化时更新自己的白色圆角形状，蒙版移动不触发底图重算。 */
Item {
    id: root
    objectName: "swizuGlassMaskLayer"
    /* 本层只在毛玻璃开启期间由 MainPlayer 的 Loader 创建，关闭即销毁并释放纹理；
       不在已有对象上运行时切换 layer.enabled —— 那会让 MultiEffect 保持空蒙版。 */
    layer.enabled: true
    layer.smooth: true
    visible: true

    signal layerDestroyed()
    Component.onDestruction: layerDestroyed()

    property int shapeCount: 0

    Component {
        id: shapeComponent
        Rectangle { color: "white"; antialiasing: true }
    }

    function createShape() {
        ++shapeCount;
        return shapeComponent.createObject(root, { "opacity": 0 });
    }

}
