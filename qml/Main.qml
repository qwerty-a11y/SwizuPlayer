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
    color: Constants.frostedWindowClear ? "transparent" : Constants.bgBase
    /* 桌面歌词是独立顶层窗口，关主窗口时要连同它一起结束进程，不能留下无主悬浮窗 */
    onClosing: Qt.quit()

    /* 无底图的毛玻璃：QML 背景透明，借 Windows Acrylic 模糊主窗口身后的桌面与
       其它应用；模糊半径归零时只用透明渐变，不开背后模糊。 */
    function syncNativeBackdrop() {
        WindowFx.applyAcrylic(window, Constants.frostedWindowClear, Constants.bgBase,
                              Constants.customBackgroundOpacity, Constants.customBackgroundBlur);
    }
    Component.onCompleted: Qt.callLater(syncNativeBackdrop)
    Connections {
        target: Constants
        function onNativeEffectKeyChanged() { Qt.callLater(window.syncNativeBackdrop); }
    }

    MainPlayer {
        anchors.fill: parent
    }
}
