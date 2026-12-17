import QtQuick
import QtQuick.Effects
import SwizuPlayer

/*! 单个玻璃面板身后的模糊底图。
    从主窗口的原图纹理中截取面板所在的实际区域，按毛玻璃模糊半径处理，再铺上
    面板自己的半透明底色。依赖全局背景原图而不是屏幕截图，因此滑块变化时能
    实时重算，且窗口本身始终保持不透明。 */
Item {
    id: root

    property real radius: 0
    property color tint: Constants.surface
    /* 常规范围直接按 blurMax 提质量；超过 48 px 后锁定 blurMax 和采样数，
       改用 blurMultiplier 拉大半径，以少量清晰度换明显更低的 GPU 开销。 */
    readonly property real blurRatio: Constants.customBackgroundBlur / Constants.customBackgroundBlurQualityMax
    readonly property real qualityBlur: Math.min(1.0, blurRatio)
    readonly property real coarseMultiplier: Math.max(0.0, blurRatio - 1.0)

    Rectangle {
        anchors.fill: parent
        radius: root.radius
        color: Constants.bgBase
    }

    ShaderEffectSource {
        id: artRegion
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
        source: artRegion
        opacity: Constants.customBackgroundOpacity
        autoPaddingEnabled: false
        blurEnabled: Constants.customBackgroundBlur > 0.001
        blur: root.qualityBlur
        blurMax: Constants.customBackgroundBlurQualityMax
        blurMultiplier: root.coarseMultiplier
        maskEnabled: true
        maskSource: maskShape
    }

    Rectangle {
        anchors.fill: parent
        radius: root.radius
        color: root.tint
    }
}
