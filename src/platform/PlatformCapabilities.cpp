#include "PlatformCapabilities.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QDebug>
#include <QStringList>

#if defined(Q_OS_LINUX)
#  include <qguiapplication_platform.h>
#  include <wayland-client.h>
#  include <xcb/xcb.h>
#endif

PlatformCapabilities *PlatformCapabilities::instance()
{
    static PlatformCapabilities *s_instance = nullptr;
    if (!s_instance) {
        s_instance = new PlatformCapabilities(qApp);
    }
    return s_instance;
}

PlatformCapabilities::PlatformCapabilities(QObject *parent)
    : QObject(parent)
{
    detect();
}

#if defined(Q_OS_LINUX)
namespace {

QStringList queryWaylandGlobals()
{
    QStringList globals;
#if QT_CONFIG(wayland)
    auto *wa = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>() : nullptr;
    if (!wa || !wa->display()) {
        qWarning().noquote() << "[platform] 无法获取 Wayland wl_display，协议探测失败";
        return globals;
    }

    struct Context {
        QStringList *globals;
    } ctx{ &globals };

    static const wl_registry_listener listener = {
        [](void *data, wl_registry *, uint32_t, const char *interface, uint32_t) {
            static_cast<Context *>(data)->globals->append(QString::fromLatin1(interface));
        },
        [](void *, wl_registry *, uint32_t) {}
    };

    wl_display *display = wa->display();
    wl_registry *registry = wl_display_get_registry(display);
    if (!registry) {
        qWarning().noquote() << "[platform] wl_display_get_registry 返回空";
        return globals;
    }
    wl_registry_add_listener(registry, &listener, &ctx);
    wl_display_roundtrip(display);
    wl_display_roundtrip(display);
    wl_registry_destroy(registry);
#else
        qWarning().noquote() << "[platform] 当前 Qt 运行时未提供 Wayland 原生接口，无法探测合成器协议";
#endif
    return globals;
}

bool x11CompositorActive()
{
#if QT_CONFIG(xcb)
    auto *x11 = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QX11Application>() : nullptr;
    xcb_connection_t *connection = x11 ? x11->connection() : nullptr;
    if (!connection) {
        qWarning().noquote() << "[platform] 无法获取 X11 连接，合成器探测失败";
        return false;
    }
    const char atomName[] = "_NET_WM_CM_S0";
    xcb_intern_atom_cookie_t cookie = xcb_intern_atom(connection, 0, uint16_t(sizeof(atomName) - 1), atomName);
    xcb_intern_atom_reply_t *atomReply = xcb_intern_atom_reply(connection, cookie, nullptr);
    if (!atomReply) {
        qWarning().noquote() << "[platform] xcb_intern_atom(_NET_WM_CM_S0) 失败";
        return false;
    }
    const xcb_atom_t atom = atomReply->atom;
    free(atomReply);
    if (atom == XCB_ATOM_NONE)
        return false;
    xcb_get_selection_owner_cookie_t ownerCookie = xcb_get_selection_owner(connection, atom);
    xcb_get_selection_owner_reply_t *ownerReply = xcb_get_selection_owner_reply(connection, ownerCookie, nullptr);
    if (!ownerReply) {
        qWarning().noquote() << "[platform] xcb_get_selection_owner(_NET_WM_CM_S0) 失败";
        return false;
    }
    const bool active = ownerReply->owner != XCB_NONE;
    free(ownerReply);
    return active;
#else
    return false;
#endif
}

} // namespace
#endif

void PlatformCapabilities::detect()
{
    m_platformName = QGuiApplication::platformName();
    m_isWayland = m_platformName.startsWith(QStringLiteral("wayland"), Qt::CaseInsensitive);
    m_isX11 = (m_platformName == QStringLiteral("xcb"));

#if defined(Q_OS_WIN)
    m_layerShellAvailable = false;
    m_layerShellUnavailableReason = QStringLiteral("Windows 不支持 layer-shell");
    m_blurAvailable = true;
    m_blurBackend = QStringLiteral("DWM");
#elif defined(Q_OS_LINUX)
    QStringList waylandGlobals;
    bool x11Compositor = false;
    if (m_isWayland) {
        waylandGlobals = queryWaylandGlobals();
    } else if (m_isX11) {
        x11Compositor = x11CompositorActive();
    }

#ifdef SWIZU_HAVE_LAYERSHELLQT
    if (m_isWayland) {
        if (waylandGlobals.contains(QStringLiteral("zwlr_layer_shell_v1")))
            m_layerShellAvailable = true;
        else
            m_layerShellUnavailableReason = QStringLiteral("当前桌面环境不支持桌面歌词置顶（需要 KDE Plasma）");
    } else if (m_isX11) {
        m_layerShellUnavailableReason = QStringLiteral("桌面歌词置顶仅在 KDE Plasma Wayland 会话下可用");
    } else {
        m_layerShellUnavailableReason = QStringLiteral("桌面歌词置顶仅在 KDE Plasma Wayland 会话下可用");
    }
#else
    m_layerShellUnavailableReason = QStringLiteral("当前桌面环境不支持桌面歌词置顶（需要 KDE Plasma）");
#endif

#ifdef SWIZU_HAVE_KWINDOWSYSTEM
    if (m_isWayland) {
        const bool hasExt = waylandGlobals.contains(QStringLiteral("ext_background_effect_manager_v1"));
        const bool hasKde = waylandGlobals.contains(QStringLiteral("org_kde_kwin_blur_manager"));
        if (hasExt || hasKde) {
            m_blurAvailable = true;
            m_blurBackend = hasExt ? QStringLiteral("KWin Wayland (ext_background_effect_v1)")
                                   : QStringLiteral("KWin Wayland (org_kde_kwin_blur)");
        } else {
            m_blurUnavailableReason = QStringLiteral("当前桌面环境不支持毛玻璃模糊（需要 KDE Plasma）");
        }
    } else if (m_isX11) {
        const QByteArray desktop = qgetenv("XDG_CURRENT_DESKTOP");
        const bool kwin = qEnvironmentVariableIsSet("KDE_FULL_SESSION")
                          || desktop.toUpper().contains("KDE");
        if (!x11Compositor) {
            m_blurUnavailableReason = QStringLiteral("当前桌面环境未启用合成器，毛玻璃模糊不可用");
        } else if (!kwin) {
            m_blurUnavailableReason = QStringLiteral("当前桌面环境不是 KDE Plasma，毛玻璃模糊不可用");
        } else {
            m_blurAvailable = true;
            m_blurBackend = QStringLiteral("KWin X11");
        }
    } else {
        m_blurUnavailableReason = QStringLiteral("当前窗口系统不支持窗口背后模糊");
    }
#else
    m_blurUnavailableReason = QStringLiteral("当前桌面环境不支持毛玻璃模糊（需要 KDE Plasma）");
#endif
#else
    m_layerShellUnavailableReason = QStringLiteral("当前平台不支持 layer-shell");
    m_blurUnavailableReason = QStringLiteral("当前平台未实现窗口背后模糊");
#endif

    qInfo().noquote() << "[platform] platform=" << m_platformName
                      << "wayland=" << m_isWayland << "x11=" << m_isX11
                      << "layerShell=" << m_layerShellAvailable
                      << "blur=" << m_blurAvailable;
    if (!m_layerShellAvailable && !m_layerShellUnavailableReason.isEmpty())
        qInfo().noquote() << "[platform] layer-shell 不可用:" << m_layerShellUnavailableReason;
    if (!m_blurAvailable && !m_blurUnavailableReason.isEmpty())
        qInfo().noquote() << "[platform] 背景模糊不可用:" << m_blurUnavailableReason;
}
