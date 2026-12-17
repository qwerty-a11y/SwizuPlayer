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
    /* 必须从第一帧起就是透明 clear color，Qt 的 D3D 交换链才会按 alpha 模式创建；
       若启动时用不透明颜色、之后再切 transparent，RHI 已创建的表面仍是不透明的。
       普通界面的不透明背景由 MainPlayer 内最底层 Rectangle 负责铺满。 */
    color: "transparent"
    /* 桌面歌词是独立顶层窗口，关主窗口时要连同它一起结束进程，不能留下无主悬浮窗 */
    onClosing: Qt.quit()

    /* 仅启用系统背后模糊；自定义底色、透明度和前景内容都由 QML 分层控制。 */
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
