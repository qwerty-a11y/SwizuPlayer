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
        color: Constants.controlHigh
    }

    Image {
        id: img
        anchors.fill: parent
        source: root.source
        /* sourceSize 的单位是设备无关像素，Qt 在交给图片提供器前会再乘一次
           窗口的 devicePixelRatio。这里只能传控件逻辑尺寸；再手动乘一次
           会让 Linux 分数缩放下按 DPR² 解码（1.5 倍屏实际解成 3 倍像素，
           列表缩略图从 57×57 变成 114×114），解码和 GPU 纹理都成倍浪费。 */
        sourceSize.width: Math.max(1, Math.ceil(width))
        sourceSize.height: Math.max(1, Math.ceil(height))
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
