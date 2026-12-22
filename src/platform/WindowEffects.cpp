#include "WindowEffects.h"
#include "PlatformCapabilities.h"

#include <QDebug>
#include <QWindow>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif
#ifndef DWMSBT_TRANSIENTWINDOW
#define DWMSBT_TRANSIENTWINDOW 3
#endif
#ifndef DWMSBT_NONE
#define DWMSBT_NONE 1
#endif
#elif defined(Q_OS_LINUX) && defined(SWIZU_HAVE_KWINDOWSYSTEM)
#include <KWindowEffects>
#endif

WindowEffects::WindowEffects(QObject *parent) : QObject(parent) {}

void WindowEffects::applyAcrylic(QObject *windowObject, bool enabled,
                                 const QColor &tint, qreal opacity, qreal blurRadius)
{
    Q_UNUSED(opacity)
#ifdef Q_OS_WIN
    auto *window = qobject_cast<QWindow *>(windowObject);
    if (!window)
        return;
    HWND hwnd = reinterpret_cast<HWND>(window->winId());
    if (!hwnd)
        return;

    const bool wantBlur = enabled && blurRadius >= 0.5;
    if (!wantBlur) {
        int none = DWMSBT_NONE;
        DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &none, sizeof(none));
        MARGINS noMargins{};
        DwmExtendFrameIntoClientArea(hwnd, &noMargins);
    } else {
        /* Windows 11 22H2+：官方 Acrylic 背景，真实采样窗口后的内容。 */
        int backdrop = DWMSBT_TRANSIENTWINDOW;
        if (SUCCEEDED(DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop)))) {
            const bool darkTint = (0.2126 * tint.redF() + 0.7152 * tint.greenF() + 0.0722 * tint.blueF()) < 0.45;
            BOOL dark = darkTint ? TRUE : FALSE;
            DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
            MARGINS margins{-1, -1, -1, -1};
            DwmExtendFrameIntoClientArea(hwnd, &margins);
            return;
        }
    }

    /* Windows 10 的有效路径：SetWindowCompositionAttribute + BLURBEHIND。
       必须保持 gradientColor 为透明且不上色，透明度和底色统一由 QML 根背景层完成。 */
    using SwcaFn = BOOL (WINAPI *)(HWND, void *);
    static SwcaFn setter = nullptr;
    if (!setter) {
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        if (user32)
            setter = reinterpret_cast<SwcaFn>(GetProcAddress(user32, "SetWindowCompositionAttribute"));
    }
    if (!setter) {
        qWarning() << "[glass] SetWindowCompositionAttribute unavailable";
        return;
    }
    struct AccentPolicy { DWORD state; DWORD flags; DWORD gradientColor; DWORD animationId; };
    struct CompositionData { DWORD attribute; void *data; SIZE_T size; };
    AccentPolicy policy{};
    if (wantBlur) {
        policy.state = 3u;          /* ACCENT_ENABLE_BLURBEHIND */
        policy.flags = 2u;
        policy.gradientColor = 0u;   /* 透明：不覆盖 QML 的自定义背景色 */
    }
    CompositionData data{19u, &policy, sizeof(policy)};
    const BOOL ok = setter(hwnd, &data);
    if (!ok)
        qWarning() << "[glass] SetWindowCompositionAttribute BlurBehind failed";
    else if (qEnvironmentVariableIsSet("SWIZU_GLASS_LOG"))
        qInfo() << "[glass] Win10 BlurBehind enabled hwnd=" << hwnd;
#elif defined(Q_OS_LINUX)
    Q_UNUSED(tint)
    auto *window = qobject_cast<QWindow *>(windowObject);
    if (!window) {
        qWarning().noquote() << "[glass] applyAcrylic: 传入对象不是 QWindow";
        return;
    }
    const bool wantBlur = enabled && blurRadius >= 0.5;
    auto *caps = PlatformCapabilities::instance();
#ifdef SWIZU_HAVE_KWINDOWSYSTEM
    if (wantBlur) {
        if (!caps->blurAvailable()) {
            qWarning().noquote() << "[glass] 窗口背后模糊不可用:" << caps->blurUnavailableReason();
            return;
        }
        KWindowEffects::enableBlurBehind(window, true);
        if (qEnvironmentVariableIsSet("SWIZU_GLASS_LOG"))
            qInfo().noquote() << "[glass] 已请求窗口背后模糊，后端:" << caps->blurBackend();
    } else if (caps->blurAvailable()) {
        KWindowEffects::enableBlurBehind(window, false);
    }
#else
    if (wantBlur) {
        qWarning().noquote() << "[glass] 窗口背后模糊不可用:" << caps->blurUnavailableReason();
    }
#endif
#endif
}
