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
    /* 旧版本只有一个 color 设置（当时作用于当前句）：读不到新键时沿用它，
        下一句的颜色默认白色。 */
    const QVariant oldColor = s.value(QStringLiteral("color"));
    const QColor current(s.value(QStringLiteral("currentColor"),
                                 oldColor.isValid() ? oldColor : QStringLiteral("#38BDF8")).toString());
    if (current.isValid())
        m_currentColor = QColor(current.red(), current.green(), current.blue());
    const QColor next(s.value(QStringLiteral("nextColor"), QStringLiteral("#FFFFFF")).toString());
    if (next.isValid())
        m_nextColor = QColor(next.red(), next.green(), next.blue());
    const QString family = s.value(QStringLiteral("fontFamily"), QStringLiteral("Microsoft YaHei UI")).toString().trimmed();
    if (!family.isEmpty())
        m_fontFamily = family;
    m_verticalLayout = s.value(QStringLiteral("verticalLayout"), false).toBool();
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

void DesktopLyricsService::setCurrentColor(const QColor &color)
{
    if (!color.isValid())
        return;
    const QColor opaque(color.red(), color.green(), color.blue());
    if (m_currentColor == opaque)
        return;
    m_currentColor = opaque;
    QSettings s;
    s.setValue(QStringLiteral("ui/desktopLyrics/currentColor"), opaque.name(QColor::HexRgb));
    s.remove(QStringLiteral("ui/desktopLyrics/color"));
    s.sync();
    emit currentColorChanged();
}

void DesktopLyricsService::setNextColor(const QColor &color)
{
    if (!color.isValid())
        return;
    const QColor opaque(color.red(), color.green(), color.blue());
    if (m_nextColor == opaque)
        return;
    m_nextColor = opaque;
    QSettings s;
    s.setValue(QStringLiteral("ui/desktopLyrics/nextColor"), opaque.name(QColor::HexRgb));
    s.sync();
    emit nextColorChanged();
}

void DesktopLyricsService::setFontFamily(const QString &family)
{
    const QString trimmed = family.trimmed();
    if (trimmed.isEmpty() || m_fontFamily == trimmed)
        return;
    m_fontFamily = trimmed;
    QSettings s;
    s.setValue(QStringLiteral("ui/desktopLyrics/fontFamily"), trimmed);
    s.sync();
    emit fontFamilyChanged();
}

void DesktopLyricsService::setVerticalLayout(bool on)
{
    if (m_verticalLayout == on)
        return;
    m_verticalLayout = on;
    QSettings s;
    s.setValue(QStringLiteral("ui/desktopLyrics/verticalLayout"), on);
    s.sync();
    emit verticalLayoutChanged();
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

void DesktopLyricsService::adjustOpacity(qreal delta)
{
    setOpacity(clampOpacity(m_opacity + delta));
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
