import QtQuick
import QtQuick.Effects
import SwizuPlayer

/*! 毛玻璃卡片/边栏身后的局部模糊底图。
    每个面板拥有独立的背景 Image 对象，再从中只截取本面板覆盖的窗口区域；
    不共享可捕捉的图元，避免多个 ShaderEffectSource 争用同一底层纹理而串用内容。
    只有组件自身区域被模糊，窗口其它部分始终使用清晰原图。 */
Item {
    id: root

    property real radius: 0
    property color tint: Constants.surface

    readonly property var host: Constants.backdropSourceItem
    readonly property point hostOrigin: {
        if (!host)
            return Qt.point(0, 0);
        const p = root.mapToItem(host, 0, 0);
        return Qt.point(Math.round(p.x), Math.round(p.y));
    }

    Rectangle {
        anchors.fill: parent
        radius: root.radius
        color: Constants.bgBase
    }

    /* 独立对象：与窗口背景同尺寸、同排版，平移后与主窗口背景完全重合。 */
    Image {
        id: localArt
        x: -root.hostOrigin.x
        y: -root.hostOrigin.y
        width: root.host ? root.host.width : 1
        height: root.host ? root.host.height : 1
        source: Constants.customBackgroundImage
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        cache: true
        smooth: true
        visible: false
        layer.enabled: true
    }

    ShaderEffectSource {
        id: localSource
        anchors.fill: parent
        visible: false
        sourceItem: localArt
        sourceRect: Qt.rect(root.hostOrigin.x, root.hostOrigin.y,
                            Math.max(1, Math.round(root.width)),
                            Math.max(1, Math.round(root.height)))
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
