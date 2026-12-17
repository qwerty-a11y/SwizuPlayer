#include "DesktopLyricsService.h"

#include <QGuiApplication>
#include <QScreen>
#include <QSettings>

namespace {

const QString kSettingsGroup = QStringLiteral("desktopLyrics");

qreal clampOpacity(qreal value)
{
    return qBound(DesktopLyricsService::kMinOpacity, value, 1.0);
}

/*! 窗口是否仍落在一块真实屏幕的可用区域内。留下一点余量：完全跑到屏幕外
    或者只剩看不见的边角都算脱离，这时回到主屏，避免窗口开着却找不到。 */
bool mostlyVisible(const QRectF &window, const QRect &available)
{
    const QRectF vis = QRectF(available).intersected(window);
    return vis.width() >= qMin<qreal>(window.width(), 160.0)
           && vis.height() >= qMin<qreal>(window.height(), 44.0);
}

} // namespace

DesktopLyricsService::DesktopLyricsService(QObject *parent)
    : QObject(parent)
{
    QSettings s;
    s.beginGroup(kSettingsGroup);
    m_enabled = s.value(QStringLiteral("enabled"), false).toBool();
    m_locked = s.value(QStringLiteral("locked"), false).toBool();
    m_fontSize = qBound(kMinFontSize, s.value(QStringLiteral("fontSize"), 40).toInt(), kMaxFontSize);
    const QColor color(s.value(QStringLiteral("color"), QStringLiteral("#38BDF8")).toString());
    if (color.isValid())
        m_color = QColor(color.red(), color.green(), color.blue());
    m_opacity = clampOpacity(s.value(QStringLiteral("opacity"), 1.0).toReal());
    m_showNextLine = s.value(QStringLiteral("showNextLine"), true).toBool();
    s.endGroup();

    if (auto *app = qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
        connect(app, &QGuiApplication::screenAdded, this, &DesktopLyricsService::screensChanged);
        connect(app, &QGuiApplication::screenRemoved, this, &DesktopLyricsService::screensChanged);
        for (QScreen *screen : QGuiApplication::screens()) {
            connect(screen, &QScreen::availableGeometryChanged, this,
                    &DesktopLyricsService::screensChanged);
            connect(screen, &QScreen::logicalDotsPerInchChanged, this,
                    &DesktopLyricsService::screensChanged);
        }
    }
}

void DesktopLyricsService::setEnabled(bool on)
{
    if (m_enabled == on)
        return;
    m_enabled = on;
    QSettings s;
    s.setValue(QStringLiteral("ui/desktopLyrics/enabled"), on);
    s.sync();
    emit enabledChanged();
}

void DesktopLyricsService::setLocked(bool on)
{
    if (m_locked == on)
        return;
    m_locked = on;
    QSettings s;
    s.setValue(QStringLiteral("ui/desktopLyrics/locked"), on);
    s.sync();
    emit lockedChanged();
}

void DesktopLyricsService::setFontSize(int px)
{
    const int clamped = qBound(kMinFontSize, px, kMaxFontSize);
    if (m_fontSize == clamped)
        return;
    m_fontSize = clamped;
    QSettings s;
    s.setValue(QStringLiteral("ui/desktopLyrics/fontSize"), clamped);
    s.sync();
    emit fontSizeChanged();
}

void DesktopLyricsService::setColor(const QColor &color)
{
    if (!color.isValid())
        return;
    const QColor opaque(color.red(), color.green(), color.blue());
    if (m_color == opaque)
        return;
    m_color = opaque;
    QSettings s;
    s.setValue(QStringLiteral("ui/desktopLyrics/color"), opaque.name(QColor::HexRgb));
    s.sync();
    emit colorChanged();
}

void DesktopLyricsService::setOpacity(qreal value)
{
    const qreal clamped = clampOpacity(value);
    if (qFuzzyCompare(m_opacity, clamped))
        return;
    m_opacity = clamped;
    QSettings s;
    s.setValue(QStringLiteral("ui/desktopLyrics/opacity"), clamped);
    s.sync();
    emit opacityChanged();
}

void DesktopLyricsService::setShowNextLine(bool on)
{
    if (m_showNextLine == on)
        return;
    m_showNextLine = on;
    QSettings s;
    s.setValue(QStringLiteral("ui/desktopLyrics/showNextLine"), on);
    s.sync();
    emit showNextLineChanged();
}

QPointF DesktopLyricsService::defaultPosition(int width, int height) const
{
    QScreen *primary = QGuiApplication::primaryScreen();
    if (!primary)
        return QPointF(0, 0);
    const QRect area = primary->availableGeometry();
    /* 水平居中；纵向放在屏幕下部约 72% 处（避开底部任务栏与播放器窗口）。 */
    const qreal x = area.x() + (area.width() - width) / 2.0;
    const qreal y = area.y() + area.height() * 0.72 - height / 2.0;
    return QPointF(qRound(x), qRound(y));
}

QPointF DesktopLyricsService::constrain(const QPointF &saved, int width, int height) const
{
    const QRectF window(saved.x(), saved.y(), qMax(1, width), qMax(1, height));
    QScreen *host = nullptr;
    for (QScreen *screen : QGuiApplication::screens()) {
        if (mostlyVisible(window, screen->availableGeometry())) {
            host = screen;
            break;
        }
    }
    if (!host)
        return defaultPosition(width, height);

    const QRect area = host->availableGeometry();
    const qreal maxX = qMax<qreal>(area.x(), area.x() + area.width() - window.width());
    const qreal maxY = qMax<qreal>(area.y(), area.y() + area.height() - window.height());
    return QPointF(qBound<qreal>(area.x(), saved.x(), maxX),
                   qBound<qreal>(area.y(), saved.y(), maxY));
}

QPointF DesktopLyricsService::restoredPosition(int width, int height) const
{
    QSettings s;
    s.beginGroup(kSettingsGroup);
    const bool hasX = s.contains(QStringLiteral("x"));
    const bool hasY = s.contains(QStringLiteral("y"));
    const QPointF saved(s.value(QStringLiteral("x")).toDouble(),
                        s.value(QStringLiteral("y")).toDouble());
    s.endGroup();
    if (!hasX || !hasY)
        return defaultPosition(width, height);
    return constrain(saved, width, height);
}

QPointF DesktopLyricsService::clampedPosition(int x, int y, int width, int height) const
{
    return constrain(QPointF(x, y), width, height);
}

void DesktopLyricsService::savePosition(int x, int y)
{
    QSettings s;
    s.beginGroup(kSettingsGroup);
    s.setValue(QStringLiteral("x"), x);
    s.setValue(QStringLiteral("y"), y);
    s.endGroup();
    s.sync();
}
