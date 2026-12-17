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
        /* DWM 只负责提供背后的模糊；自定义底色和整体不透明度由 QML 的根背景层
           绘制，这样自定义背景色不会被系统 Acrylic 的默认灰色替换。给一个几乎
           全透明的黑色渐变仅用于启用合成。 */
        policy.gradientColor = 0x01000000u;
    } else {
        policy.state = 0;
        policy.gradientColor = 0;
    }
    CompositionData data{19u, &policy, sizeof(policy)}; /* WCA_ACCENT_POLICY */
    setter(hwnd, &data);
#endif
}
