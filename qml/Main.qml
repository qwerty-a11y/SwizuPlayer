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
    /* 整窗透明度由 Qt 直接合成到桌面，保证各环境下确实能透视；模糊仍由原生后端
       提供。留 2% 下限，避免滑到 0 后窗口完全消失无法再操作。 */
    opacity: Constants.frostedWindowClear ? Math.max(0.02, Constants.customBackgroundOpacity) : 1.0
    /* 桌面歌词是独立顶层窗口，关主窗口时要连同它一起结束进程，不能留下无主悬浮窗 */
    onClosing: Qt.quit()

    /* 无底图毛玻璃：QML 保留自定义底色与不透明度，原生侧只负责模糊真实背后内容。 */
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
