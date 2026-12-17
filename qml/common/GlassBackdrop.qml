import QtQuick
import QtQuick.Effects
import SwizuPlayer

/*! 单个玻璃面板身后的模糊底图。
    全窗只生成一张 sharedBlurSnapshot 模糊纹理；这里用统一坐标在片元着色器里
    直接读取该纹理的对应窗口区域，不再为每个面板重新捕捉/模糊源图。因此相邻
    卡片的底图是同一像素空间的连续切片，模糊半径也只计算一次。 */
Item {
    id: root

    property real radius: 0
    property color tint: Constants.surface

    readonly property var sharedTexture: Constants.backdropBlurItem

    Rectangle {
        anchors.fill: parent
        radius: root.radius
        color: Constants.bgBase
    }

    ShaderEffect {
        id: blurredRegion
        anchors.fill: parent
        property variant source: root.sharedTexture
        property vector2d origin: {
            const tex = root.sharedTexture;
            if (!tex)
                return Qt.vector2d(0, 0);
            const p = root.mapToItem(tex, 0, 0);
            return Qt.vector2d(Math.round(p.x), Math.round(p.y));
        }
        property vector2d region: Qt.vector2d(Math.max(1, root.width), Math.max(1, root.height))
        property vector2d textureSize: {
            const tex = root.sharedTexture;
            return tex ? Qt.vector2d(Math.max(1, tex.width), Math.max(1, tex.height))
                       : Qt.vector2d(1, 1);
        }
        fragmentShader: "
            #version 440
            layout(location = 0) in vec2 qt_TexCoord0;
            layout(location = 0) out vec4 fragColor;
            layout(std140, binding = 0) uniform buf {
                mat4 qt_Matrix;
                float qt_Opacity;
                vec2 origin;
                vec2 region;
                vec2 textureSize;
            };
            layout(binding = 1) uniform sampler2D source;
            void main() {
                vec2 uv = (origin + qt_TexCoord0 * region) / textureSize;
                fragColor = texture(source, uv) * qt_Opacity;
            }"
    }

    Rectangle {
        id: maskShape
        anchors.fill: parent
        radius: root.radius
        color: Constants.maskColor
        visible: false
        layer.enabled: true
    }

    /* 只做圆角遮罩，不再对每个面板重复执行任何模糊计算。 */
    MultiEffect {
        anchors.fill: parent
        source: blurredRegion
        autoPaddingEnabled: false
        maskEnabled: true
        maskSource: maskShape
    }

    Rectangle {
        anchors.fill: parent
        radius: root.radius
        color: root.tint
    }
}
