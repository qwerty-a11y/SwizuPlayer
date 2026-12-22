#pragma once

#include <QObject>
#include <QPointer>
#include <QWindow>

namespace LayerShellQt { class Window; }

/*! 桌面歌词窗口的 Wayland layer-shell 挂接与几何控制。

   仅当运行环境提供了 zwlr_layer_shell_v1 时使用；窗口必须在首次显示前挂接。
   坐标采用“锚定左上角 + 相对输出边距”的形式，由合成器负责最终摆放。 */
class LayerShellController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)

public:
    explicit LayerShellController(QObject *parent = nullptr);

    bool active() const { return m_active; }

    Q_INVOKABLE bool attach(QObject *windowObject);
    Q_INVOKABLE void setMargins(int left, int top, int right, int bottom);
    Q_INVOKABLE void requestCommit();
    Q_INVOKABLE void setKeyboardInteractive(bool interactive);

signals:
    void activeChanged();

private:
    QPointer<QWindow> m_window;
    LayerShellQt::Window *m_layer = nullptr;
    bool m_active = false;
};
