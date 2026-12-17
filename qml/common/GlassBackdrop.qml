import QtQuick
import QtQuick.Effects
import SwizuPlayer

/*! 单个玻璃面板身后的模糊底图。
    模糊只在 MainPlayer 的全窗纹理上计算一次；这里仅按面板在窗口中的位置，从同一份
    模糊结果中裁出对应区域，再做圆角遮罩和面板着色。各卡片共享同一坐标空间，
    边界两侧的底图连续衔接，不会再各自独立模糊产生接缝或错位。 */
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
        id: blurredRegion
        anchors.fill: parent
        visible: false
        sourceItem: Constants.backdropBlurItem
        sourceRect: {
            const blurred = Constants.backdropBlurItem;
            if (!blurred || root.width <= 0 || root.height <= 0)
                return Qt.rect(0, 0, 1, 1);
            const p = root.mapToItem(blurred, 0, 0);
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

    /* 只做圆角遮罩，不再对每个面板重复执行卷积。 */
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
