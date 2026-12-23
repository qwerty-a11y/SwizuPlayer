#include "LayerShellController.h"

#include <QDebug>
#include <QGuiApplication>
#include <QMargins>
#include <QScreen>

#include "PlatformCapabilities.h"

#if defined(Q_OS_LINUX) && defined(SWIZU_HAVE_LAYERSHELLQT)
#  include <LayerShellQt/Window>
#endif

LayerShellController::LayerShellController(QObject *parent)
    : QObject(parent)
{
}

bool LayerShellController::attach(QObject *windowObject)
{
#if defined(Q_OS_LINUX) && defined(SWIZU_HAVE_LAYERSHELLQT)
    auto *window = qobject_cast<QWindow *>(windowObject);
    if (!window) {
        qWarning().noquote() << "[layer-shell] 挂接失败：传入对象不是 QWindow";
        return false;
    }
    auto *caps = PlatformCapabilities::instance();
    if (!caps->layerShellAvailable()) {
        qWarning().noquote() << "[layer-shell] 挂接失败：" << caps->layerShellUnavailableReason();
        return false;
    }
    if (window->isVisible()) {
        qWarning().noquote() << "[layer-shell] 挂接失败：窗口已经可见，必须在首次显示前挂接";
        return false;
    }

    if (QScreen *screen = QGuiApplication::primaryScreen())
        window->setScreen(screen);

    auto *layer = LayerShellQt::Window::get(window);
    if (!layer) {
        qWarning().noquote() << "[layer-shell] LayerShellQt::Window::get 返回空";
        return false;
    }
    layer->setScope(QStringLiteral("swizu-desktop-lyrics"));
    layer->setLayer(LayerShellQt::Window::LayerOverlay);
    /* 左上锚点 + 相对边距：位置用相对输出左上角的边距表达，拖动由指针增量更新边距。 */
    LayerShellQt::Window::Anchors anchors;
    anchors |= LayerShellQt::Window::AnchorTop;
    anchors |= LayerShellQt::Window::AnchorLeft;
    layer->setAnchors(anchors);
    layer->setExclusiveZone(0);
    layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
    layer->setCloseOnDismissed(false);
    layer->setMargins(QMargins(0, 0, 0, 0));

    m_window = window;
    m_layer = layer;
    if (!m_active) {
        m_active = true;
        emit activeChanged();
    }
    qInfo().noquote() << "[layer-shell] 桌面歌词窗口已挂接（Overlay，左上锚点）";
    return true;
#else
    Q_UNUSED(windowObject)
    qWarning().noquote() << "[layer-shell] 挂接失败：当前桌面环境不支持桌面歌词置顶（需要 KDE Plasma）";
    return false;
#endif
}

void LayerShellController::setMargins(int left, int top, int right, int bottom)
{
#if defined(Q_OS_LINUX) && defined(SWIZU_HAVE_LAYERSHELLQT)
    if (!m_layer) {
        qWarning().noquote() << "[layer-shell] setMargins 失败：窗口尚未挂接";
        return;
    }
    m_layer->setMargins(QMargins(left, top, right, bottom));
#else
    Q_UNUSED(left) Q_UNUSED(top) Q_UNUSED(right) Q_UNUSED(bottom)
#endif
}

void LayerShellController::requestCommit()
{
    if (!m_window) {
        qWarning().noquote() << "[layer-shell] requestCommit 失败：窗口为空";
        return;
    }
    /* Layer-shell 的边距是双缓冲状态，必须等 wl_surface.commit 才生效。 */
    m_window->requestUpdate();
}

void LayerShellController::setKeyboardInteractive(bool interactive)
{
#if defined(Q_OS_LINUX) && defined(SWIZU_HAVE_LAYERSHELLQT)
    if (!m_layer) {
        qWarning().noquote() << "[layer-shell] setKeyboardInteractive 失败：窗口尚未挂接";
        return;
    }
    m_layer->setKeyboardInteractivity(interactive
        ? LayerShellQt::Window::KeyboardInteractivityOnDemand
        : LayerShellQt::Window::KeyboardInteractivityNone);
#else
    Q_UNUSED(interactive)
#endif
}
