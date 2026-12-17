#include "WindowEffects.h"

#include <QWindow>
#include <QtMath>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

WindowEffects::WindowEffects(QObject *parent)
    : QObject(parent)
{
}

void WindowEffects::applyAcrylic(QObject *windowObject, bool enabled,
                                 const QColor &tint, qreal opacity, qreal blurRadius)
{
    Q_UNUSED(windowObject)
    Q_UNUSED(enabled)
    Q_UNUSED(tint)
    Q_UNUSED(opacity)
    Q_UNUSED(blurRadius)
#ifdef Q_OS_WIN
    auto *window = qobject_cast<QWindow *>(windowObject);
    if (!window)
        return;
    HWND hwnd = reinterpret_cast<HWND>(window->winId());
    if (!hwnd)
        return;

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

    struct AccentPolicy {
        DWORD state;
        DWORD flags;
        DWORD gradientColor;
        DWORD animationId;
    };
    struct CompositionData {
        DWORD attribute;
        void *data;
        SIZE_T size;
    };

    AccentPolicy policy{};
    if (enabled) {
        /* 0：完全关闭；2：透明渐变（无模糊）；3：BlurBehind。
           Win11 上未文档化的 Acrylic 状态会忽略很低的 tint alpha 并回退成不透明
           纯色，导致窗口看起来是白底；BlurBehind 保留真实的背后合成，也更轻量。
           radius 为 0 时不启用模糊，只让 QML 的半透明底色透出真实背景。 */
        policy.state = blurRadius < 0.5 ? 2u : 3u;
        policy.flags = 2u;
        /* DWM 只提供模糊，几乎透明的黑色渐变仅用于启用合成；自定义底色仍由 QML
           根背景层着色，避免被系统默认的灰白 tint 覆盖。 */
        policy.gradientColor = 0x20000000u;
    } else {
        policy.state = 0;
        policy.gradientColor = 0;
    }
    CompositionData data{19u, &policy, sizeof(policy)}; /* WCA_ACCENT_POLICY */
    setter(hwnd, &data);
#endif
}
