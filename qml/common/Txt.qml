import QtQuick
import SwizuPlayer

/*! 统一文字样式：全局字体族 + 默认色 + 垂直居中。
    renderType 保持 Qt 默认（QtRendering），距离场随设备像素比缩放不失真；
    NativeRendering 走平台位图字体，高 DPI 下依赖重新栅格化，易发虚且更慢。 */
Text {
    font.family: Constants.fontFamily
    font.pixelSize: Constants.fsBody
    color: Constants.ink
    verticalAlignment: Text.AlignVCenter
    elide: Text.ElideRight
}
