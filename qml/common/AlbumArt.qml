import QtQuick
import QtQuick.Effects
import SwizuPlayer

/*! 封面：图片 + 圆角遮罩裁切；图片未就绪时显示纯色底。

    圆角只能靠离屏遮罩做——QQuickItem::clip 只裁边界框，不认 radius。
    真正的开销不在遮罩，在图片本身：一张 2400×2400 的封面按原尺寸解码
    是 22 MB，而这里最大只用到几百像素。sourceSize 让解码器直接吐出
    缩小版，位图内存随之降到零头。 */
Item {
    id: root

    property url source: ""
    property real radius: 10

    implicitWidth: 56
    implicitHeight: 56
    width: implicitWidth
    height: implicitHeight

    readonly property bool hasImage: img.status === Image.Ready

    Rectangle {
        anchors.fill: parent
        radius: root.radius
        color: Constants.surfaceHigh
    }

    Image {
        id: img
        anchors.fill: parent
        source: root.source
        /* 按控件实际像素尺寸解码。列表里的封面只有几十像素，
           按原图解码等于把二十兆的位图塞进一个拇指大的格子。 */
        sourceSize.width: Math.max(1, Math.ceil(width * Screen.devicePixelRatio))
        sourceSize.height: Math.max(1, Math.ceil(height * Screen.devicePixelRatio))
        fillMode: Image.PreserveAspectCrop
        asynchronous: true
        cache: false
        visible: false
        layer.enabled: true
    }

    MultiEffect {
        anchors.fill: parent
        visible: root.hasImage
        source: img
        maskEnabled: true
        maskSource: maskShape
        autoPaddingEnabled: false
    }

    Rectangle {
        id: maskShape
        anchors.fill: parent
        radius: root.radius
        color: Constants.maskColor
        antialiasing: true
        visible: false
        layer.enabled: true
    }
}
