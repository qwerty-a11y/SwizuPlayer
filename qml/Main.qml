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
    /* 窗口始终不透明：毛玻璃背景由应用自己抓取、模糊并叠色，文字与控件永不随之变淡。 */
    color: Constants.bgBase
    /* 桌面歌词是独立顶层窗口，关主窗口时要连同它一起结束进程，不能留下无主悬浮窗 */
    onClosing: Qt.quit()

    /* 无底图毛玻璃：开启背后画面采集，由 QML MultiEffect 按滑块半径真实模糊。 */
    function syncNativeBackdrop() {
        BackdropCapture.active = Constants.frostedWindowClear;
    }
    Component.onCompleted: {
        BackdropCapture.attach(window);
        Qt.callLater(syncNativeBackdrop);
    }
    Connections {
        target: Constants
        function onNativeEffectKeyChanged() { Qt.callLater(window.syncNativeBackdrop); }
    }

    MainPlayer {
        anchors.fill: parent
    }
}
