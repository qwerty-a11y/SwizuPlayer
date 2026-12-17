#include "WindowEffects.h"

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
#ifndef DWMSBT_AUTO
#define DWMSBT_AUTO 0
#define DWMSBT_NONE 1
#define DWMSBT_MAINWINDOW 2
#define DWMSBT_TRANSIENTWINDOW 3
#endif
#endif

WindowEffects::WindowEffects(QObject *parent)
    : QObject(parent)
{
}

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
    /* Windows 11 22H2+ 的官方 Acrylic（TransientWindow）会真实采样窗口后的内容。
       Windows 10 不认识该属性时返回失败，再回退到未文档化的 BlurBehind/Acrylic。 */
    int backdrop = wantBlur ? DWMSBT_TRANSIENTWINDOW : DWMSBT_NONE;
    HRESULT hr = E_FAIL;
    if (enabled) {
        hr = DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop));
        if (SUCCEEDED(hr)) {
            const bool darkTint = (0.2126 * tint.redF() + 0.7152 * tint.greenF() + 0.0722 * tint.blueF()) < 0.45;
            BOOL dark = darkTint ? TRUE : FALSE;
            DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
            MARGINS margins{-1, -1, -1, -1};
            DwmExtendFrameIntoClientArea(hwnd, &margins);
            return;
        }
    } else {
        int none = DWMSBT_NONE;
        DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &none, sizeof(none));
        MARGINS margins{};
        DwmExtendFrameIntoClientArea(hwnd, &margins);
    }

    /* Windows 10 回退：仅作为模糊层，取色与透明度统一由 QML 绘制。 */
    using SetWindowCompositionAttributeFn = BOOL (WINAPI *)(HWND, void *);
    static SetWindowCompositionAttributeFn setter = nullptr;
    if (!setter) {
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        if (user32)
            setter = reinterpret_cast<SetWindowCompositionAttributeFn>(
                GetProcAddress(user32, "SetWindowCompositionAttribute"));
    }
    if (!setter)
        return;
    struct AccentPolicy { DWORD state; DWORD flags; DWORD gradientColor; DWORD animationId; };
    struct CompositionData { DWORD attribute; void *data; SIZE_T size; };
    AccentPolicy policy{};
    if (enabled) {
        policy.state = wantBlur ? 4u : 2u;
        policy.flags = wantBlur ? 0u : 2u;
        policy.gradientColor = 0x01000000u;
    }
    CompositionData data{19u, &policy, sizeof(policy)};
    setter(hwnd, &data);
#endif
}
