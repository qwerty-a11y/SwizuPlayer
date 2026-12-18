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
    /* 自绘标题栏：去掉原生非客户区，透明交换链覆盖包括标题栏在内的整个窗口。
       FramelessWindowHint 会把窗口降成纯 WS_POPUP；显式保留最小化/最大化/系统菜单样式位，
       否则任务栏按钮点击和「显示桌面」发出的系统最小化指令不会生效。 */
    flags: Qt.Window | Qt.FramelessWindowHint
           | Qt.WindowMinimizeButtonHint | Qt.WindowMaximizeButtonHint
           | Qt.WindowSystemMenuHint | Qt.WindowCloseButtonHint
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

    /* 无边框窗口仍保留完整拖拽缩放：四边与四角命中后交回系统缩放。 */
    component ResizeHandle: MouseArea {
        id: handle
        property int resizeEdges: 0
        acceptedButtons: Qt.LeftButton
        enabled: window.visibility !== Window.Maximized && window.visibility !== Window.FullScreen
        onPressed: window.startSystemResize(handle.resizeEdges)
    }

    ResizeHandle { anchors.left: parent.left; anchors.top: parent.top; anchors.bottom: parent.bottom; width: 5; resizeEdges: Qt.LeftEdge; cursorShape: Qt.SizeHorCursor }
    ResizeHandle { anchors.right: parent.right; anchors.top: parent.top; anchors.bottom: parent.bottom; width: 5; resizeEdges: Qt.RightEdge; cursorShape: Qt.SizeHorCursor }
    ResizeHandle { anchors.top: parent.top; anchors.left: parent.left; anchors.right: parent.right; height: 5; resizeEdges: Qt.TopEdge; cursorShape: Qt.SizeVerCursor }
    ResizeHandle { anchors.bottom: parent.bottom; anchors.left: parent.left; anchors.right: parent.right; height: 5; resizeEdges: Qt.BottomEdge; cursorShape: Qt.SizeVerCursor }
    ResizeHandle { anchors.left: parent.left; anchors.top: parent.top; width: 8; height: 8; resizeEdges: Qt.LeftEdge | Qt.TopEdge; cursorShape: Qt.SizeFDiagCursor }
    ResizeHandle { anchors.right: parent.right; anchors.top: parent.top; width: 8; height: 8; resizeEdges: Qt.RightEdge | Qt.TopEdge; cursorShape: Qt.SizeBDiagCursor }
    ResizeHandle { anchors.left: parent.left; anchors.bottom: parent.bottom; width: 8; height: 8; resizeEdges: Qt.LeftEdge | Qt.BottomEdge; cursorShape: Qt.SizeBDiagCursor }
    ResizeHandle { anchors.right: parent.right; anchors.bottom: parent.bottom; width: 8; height: 8; resizeEdges: Qt.RightEdge | Qt.BottomEdge; cursorShape: Qt.SizeFDiagCursor }
}
