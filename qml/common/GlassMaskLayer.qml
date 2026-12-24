import QtQuick
import SwizuPlayer

/*! 全窗玻璃蒙版层：隐藏的 layer 纹理，由 MultiEffect.maskSource 使用。
    每个 GlassPanel 实例只在几何变化时更新自己的白色圆角形状，蒙版移动不触发底图重算。 */
Item {
    id: root
    objectName: "swizuGlassMaskLayer"
    /* 必须始终保持 layer 启用：运行时从关闭切到开启毛玻璃时，若同时才启用
       这张层纹理，MultiEffect 的 maskSource 不会重新绑定，模糊要重启才出现。
       保留的是一张与窗口同尺寸的扁平纹理，换来开关即时生效。 */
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
