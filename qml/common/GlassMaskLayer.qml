import QtQuick
import SwizuPlayer

/*! 全窗玻璃蒙版层：隐藏的 layer 纹理，由 MultiEffect.maskSource 使用。
    每个 GlassPanel 实例只在几何变化时更新自己的白色圆角形状，蒙版移动不触发底图重算。 */
Item {
    id: root
    objectName: "swizuGlassMaskLayer"
    layer.enabled: true
    layer.smooth: true
    /* 始终可见并由后面的不透明底色层遮住：可见的 layer 会随动态子项移动正常重录；
       之前设为 visible:false 再手动开关 layer.enabled 会丢掉模糊效果。 */
    visible: true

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
