#pragma once

#include <QColor>
#include <QObject>

class QWindow;

/*! Windows 原生背景模糊适配：Windows 11 用官方 SystemBackdrop(Acrylic)，
    Windows 10 回退到 BlurBehind/Acrylic。只提供模糊，不代替 QML 的自定义底色。 */
class WindowEffects : public QObject
{
    Q_OBJECT
public:
    explicit WindowEffects(QObject *parent = nullptr);

    Q_INVOKABLE void applyAcrylic(QObject *windowObject, bool enabled,
                                  const QColor &tint, qreal opacity, qreal blurRadius);
};
