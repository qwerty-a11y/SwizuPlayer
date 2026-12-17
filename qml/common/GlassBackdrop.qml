import QtQuick
import QtQuick.Effects
import QtQuick.Window
import SwizuPlayer

/*! 毛玻璃卡片/边栏身后的局部模糊底图。
    所有坐标和源图都在实例内部：每个面板拥有自己的背景 Image，通过自身在窗口中的
    实时位置截取对应的窗口区域。不引用任何全局图元对象，多个面板之间不共享捕捉源。 */
Item {
    id: root

    property real radius: 0
    property color tint: Constants.surface

    readonly property point windowPos: {
        const p = root.mapToItem(null, 0, 0);
        return Qt.point(Math.round(p.x), Math.round(p.y));
    }
    readonly property real windowWidth: Window.window ? Window.window.width : root.width
    readonly property real windowHeight: Window.window ? Window.window.height : root.height

    Rectangle {
        anchors.fill: parent
        radius: root.radius
        color: Constants.bgBase
    }

    /* 每个实例独有的 Image：与窗口同尺寸、同排版，偏移后与最终窗口坐标对齐。 */
    Image {
        id: localArt
        x: -root.windowPos.x
        y: -root.windowPos.y
        width: root.windowWidth
        height: root.windowHeight
        source: Constants.customBackgroundImage
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        cache: false
        smooth: true
        visible: false
        layer.enabled: true
    }

    ShaderEffectSource {
        id: localSource
        anchors.fill: parent
        visible: false
        sourceItem: localArt
        sourceRect: Qt.rect(root.windowPos.x, root.windowPos.y,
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
