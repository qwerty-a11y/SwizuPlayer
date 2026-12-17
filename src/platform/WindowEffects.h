#pragma once

#include <QColor>
#include <QObject>

class QWindow;

/*! 为无底图透明玻璃提供系统背后模糊：Win10 使用 BlurBehind 合成，
    Win11 22H2+ 优先使用官方 SystemBackdrop。只负责模糊，不给窗口上色。 */
class WindowEffects : public QObject
{
    Q_OBJECT
public:
    explicit WindowEffects(QObject *parent = nullptr);

    Q_INVOKABLE void applyAcrylic(QObject *windowObject, bool enabled,
                                  const QColor &tint, qreal opacity, qreal blurRadius);
};
