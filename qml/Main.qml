import QtQuick
import QtQuick.Window
import SwizuPlayer

Window {
    id: window

    /* 设备无关像素；高 DPI 下桌面逻辑尺寸变小，窗口不能写死 */
    readonly property int fitWidth: Math.min(Constants.width, Screen.desktopAvailableWidth - 80)
    readonly property int fitHeight: Math.min(Constants.height, Screen.desktopAvailableHeight - 80)

    width: fitWidth
    height: fitHeight
    minimumWidth: Math.min(Constants.minimumWidth, fitWidth)
    minimumHeight: Math.min(Constants.minimumHeight, fitHeight)
    visible: true
    title: "Swizu Player"
    /* 无底图透明玻璃：由 Qt 合成带 alpha 的根背景；不改变窗口内任何内容的透明度。 */
    color: Constants.frostedWindowClear ? "transparent" : Constants.bgBase
    /* 桌面歌词是独立顶层窗口，关主窗口时要连同它一起结束进程，不能留下无主悬浮窗 */
    onClosing: Qt.quit()

    MainPlayer {
        anchors.fill: parent
    }
}
