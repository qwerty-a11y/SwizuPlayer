import QtQuick
import QtQuick.Effects
import SwizuPlayer

/*! 毛玻璃卡片/边栏身后的局部模糊底图。
    只有该组件所在区域从原始背景图中取样并模糊；窗口其余部分始终是清晰底图。
    取样坐标来自面板自身在原始背景图中的位置，所有面板使用相同算法与坐标空间。 */
Item {
    id: root

    property real radius: 0
    property color tint: Constants.surface

    Rectangle {
        anchors.fill: parent
        radius: root.radius
        color: Constants.bgBase
    }

    ShaderEffectSource {
        id: localSource
        anchors.fill: parent
        visible: false
        sourceItem: Constants.backdropSourceItem
        sourceRect: {
            const art = Constants.backdropSourceItem;
            if (!art || root.width <= 0 || root.height <= 0)
                return Qt.rect(0, 0, 1, 1);
            const p = root.mapToItem(art, 0, 0);
            return Qt.rect(Math.round(p.x), Math.round(p.y),
                           Math.max(1, Math.round(root.width)),
                           Math.max(1, Math.round(root.height)));
        }
        live: true
        recursive: false
    }

    Rectangle {
        id: maskShape
        anchors.fill: parent
        radius: root.radius
        color: Constants.maskColor
        visible: false
        layer.enabled: true
    }

    MultiEffect {
        anchors.fill: parent
        source: localSource
        opacity: Constants.customBackgroundOpacity
        autoPaddingEnabled: false
        blurEnabled: Constants.customBackgroundBlur > 0.001
        blur: Math.min(1.0, Constants.customBackgroundBlur / Constants.customBackgroundBlurQualityMax)
        blurMax: Constants.customBackgroundBlurQualityMax
        blurMultiplier: Math.max(0.0, Constants.customBackgroundBlur / Constants.customBackgroundBlurQualityMax - 1.0)
        maskEnabled: true
        maskSource: maskShape
    }

    Rectangle {
        anchors.fill: parent
        radius: root.radius
        color: root.tint
    }
}
