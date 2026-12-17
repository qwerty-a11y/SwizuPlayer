#pragma once

#include <QColor>
#include <QObject>

class QWindow;

/*! 主窗口的原生毛玻璃背景（Windows Acrylic）。
    无底图的毛玻璃模式下，QML 背景保持透明，由 DWM 模糊窗口后面的桌面/其它
    应用；关闭或切回不透明状态时恢复系统默认绘制。 */
class WindowEffects : public QObject
{
    Q_OBJECT
public:
    explicit WindowEffects(QObject *parent = nullptr);

    Q_INVOKABLE void applyAcrylic(QObject *windowObject, bool enabled,
                                  const QColor &tint, qreal opacity, qreal blurRadius);
};
