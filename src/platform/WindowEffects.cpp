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
        /* 0：完全关闭；2：透明渐变（无模糊）；3：旧式模糊；4：Acrylic。
        radius 为 0 时只保留透明，不启用背后模糊；开启后由系统合成模糊。 */
        policy.state = blurRadius < 0.5 ? 2u : (blurRadius <= 16.0 ? 3u : 4u);
        const int alpha = qBound(0, qRound(opacity * 255.0), 255);
        /* AccentPolicy 的渐变颜色是 0xAABBGGRR。 */
        policy.gradientColor = (DWORD(alpha) << 24)
                             | (DWORD(tint.blue()) << 16)
                             | (DWORD(tint.green()) << 8)
                             | DWORD(tint.red());
    } else {
        policy.state = 0;
        policy.gradientColor = 0;
    }
    CompositionData data{19u, &policy, sizeof(policy)}; /* WCA_ACCENT_POLICY */
    setter(hwnd, &data);
#endif
}
