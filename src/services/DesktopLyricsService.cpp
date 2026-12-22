#include "DesktopLyricsService.h"

#include <QGuiApplication>
#include <QScreen>
#include <QSettings>

namespace {

/* 外观偏好由各 setter 写在 ui/desktopLyrics/... 下；窗口位置单独放在 desktopLyrics/...，
   与旧版本保存的 x/y 及新锚点保持同一分组。 */
const QString kPreferencesGroup = QStringLiteral("ui/desktopLyrics");
const QString kPositionGroup = QStringLiteral("desktopLyrics");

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
    s.beginGroup(kPreferencesGroup);
    m_enabled = s.value(QStringLiteral("enabled"), false).toBool();
    m_locked = s.value(QStringLiteral("locked"), false).toBool();
    /* 旧版本只有一个 fontSize（当时是当前句字号，下一句按 0.66 倍推导）。
       新键缺失时从旧值迁移，之后两项各自独立持久化。 */
    const int legacySize = qBound(kMinFontSize, s.value(QStringLiteral("fontSize"), 40).toInt(), kMaxFontSize);
    m_currentFontSize = qBound(kMinFontSize, s.value(QStringLiteral("currentFontSize"), legacySize).toInt(), kMaxFontSize);
    const int derivedNext = qBound(kMinNextFontSize, qRound(legacySize * 0.66), kMaxFontSize);
    m_nextFontSize = qBound(kMinNextFontSize, s.value(QStringLiteral("nextFontSize"), derivedNext).toInt(), kMaxFontSize);
    /* 旧版本只有一个 color 设置（当时作用于当前句）：读不到新键时沿用它。
        两个新键都没存过时保持透明哨兵，QML 端按主题 accent/对比色推导默认值。 */
    const QVariant oldColor = s.value(QStringLiteral("color"));
    const QVariant savedCurrent = s.value(QStringLiteral("currentColor"), oldColor);
    if (savedCurrent.isValid() && !savedCurrent.toString().isEmpty()) {
        const QColor current(savedCurrent.toString());
        if (current.isValid() && current.alpha() > 0)
            m_currentColor = QColor(current.red(), current.green(), current.blue());
    }
    const QVariant savedNext = s.value(QStringLiteral("nextColor"));
    if (savedNext.isValid() && !savedNext.toString().isEmpty()) {
        const QColor next(savedNext.toString());
        if (next.isValid() && next.alpha() > 0)
            m_nextColor = QColor(next.red(), next.green(), next.blue());
    }
    const QString family = s.value(QStringLiteral("fontFamily")).toString().trimmed();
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

void DesktopLyricsService::setCurrentFontSize(int px)
{
    const int clamped = qBound(kMinFontSize, px, kMaxFontSize);
    if (m_currentFontSize == clamped)
        return;
    m_currentFontSize = clamped;
    QSettings s;
    s.setValue(QStringLiteral("ui/desktopLyrics/currentFontSize"), clamped);
    s.sync();
    emit currentFontSizeChanged();
}

void DesktopLyricsService::setNextFontSize(int px)
{
    const int clamped = qBound(kMinNextFontSize, px, kMaxFontSize);
    if (m_nextFontSize == clamped)
        return;
    m_nextFontSize = clamped;
    QSettings s;
    s.setValue(QStringLiteral("ui/desktopLyrics/nextFontSize"), clamped);
    s.sync();
    emit nextFontSizeChanged();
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
    /* 水平居中；纵向把窗口中心放在屏幕可用区域约 72% 处（避开底部任务栏与
       播放器窗口）。中心目标不能把窗口底边推出屏幕：竖排默认尺寸较高时
       向上收，整窗始终落在可用区域内。 */
    const qreal maxX = qMax<qreal>(area.x(), area.x() + area.width() - width);
    const qreal maxY = qMax<qreal>(area.y(), area.y() + area.height() - height);
    const qreal x = qBound<qreal>(area.x(), area.x() + (area.width() - width) / 2.0, maxX);
    const qreal y = qBound<qreal>(area.y(), area.y() + area.height() * 0.72 - height / 2.0, maxY);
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
    s.beginGroup(kPositionGroup);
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

bool DesktopLyricsService::hasSavedAnchor() const
{
    QSettings s;
    s.beginGroup(kPositionGroup);
    const bool saved = s.contains(QStringLiteral("anchorX")) && s.contains(QStringLiteral("anchorY"));
    s.endGroup();
    return saved;
}

QPointF DesktopLyricsService::restoredAnchor() const
{
    QSettings s;
    s.beginGroup(kPositionGroup);
    const QPointF anchor(s.value(QStringLiteral("anchorX")).toDouble(),
                         s.value(QStringLiteral("anchorY")).toDouble());
    s.endGroup();
    return anchor;
}

void DesktopLyricsService::saveAnchor(qreal centerX, qreal bottom)
{
    QSettings s;
    s.beginGroup(kPositionGroup);
    s.setValue(QStringLiteral("anchorX"), qRound(centerX));
    s.setValue(QStringLiteral("anchorY"), qRound(bottom));
    s.endGroup();
    s.sync();
}

bool DesktopLyricsService::hasSavedLayerMargins() const
{
    QSettings s;
    s.beginGroup(kPositionGroup);
    const bool saved = s.contains(QStringLiteral("layerMarginLeft"))
                       && s.contains(QStringLiteral("layerMarginTop"));
    s.endGroup();
    return saved;
}

QPointF DesktopLyricsService::restoredLayerMargins() const
{
    QSettings s;
    s.beginGroup(kPositionGroup);
    const QPointF margins(s.value(QStringLiteral("layerMarginLeft")).toDouble(),
                          s.value(QStringLiteral("layerMarginTop")).toDouble());
    s.endGroup();
    return margins;
}

void DesktopLyricsService::saveLayerMargins(qreal left, qreal top)
{
    QSettings s;
    s.beginGroup(kPositionGroup);
    s.setValue(QStringLiteral("layerMarginLeft"), qRound(left));
    s.setValue(QStringLiteral("layerMarginTop"), qRound(top));
    s.endGroup();
    s.sync();
}

namespace {

QString sizeKey(bool vertical, const char *part)
{
    return (vertical ? QStringLiteral("vertical") : QStringLiteral("horizontal"))
           + QLatin1String(part);
}

} // namespace

bool DesktopLyricsService::hasSavedSize(bool vertical) const
{
    QSettings s;
    s.beginGroup(kPositionGroup);
    const bool saved = s.contains(sizeKey(vertical, "Width")) && s.contains(sizeKey(vertical, "Height"));
    s.endGroup();
    return saved;
}

QPointF DesktopLyricsService::restoredSize(bool vertical) const
{
    QSettings s;
    s.beginGroup(kPositionGroup);
    const QPointF size(s.value(sizeKey(vertical, "Width")).toDouble(),
                       s.value(sizeKey(vertical, "Height")).toDouble());
    s.endGroup();
    return size;
}

void DesktopLyricsService::saveSize(bool vertical, int width, int height)
{
    if (width <= 0 || height <= 0)
        return;
    QSettings s;
    s.beginGroup(kPositionGroup);
    s.setValue(sizeKey(vertical, "Width"), width);
    s.setValue(sizeKey(vertical, "Height"), height);
    s.endGroup();
    s.sync();
}

void DesktopLyricsService::clearSize(bool vertical)
{
    QSettings s;
    s.beginGroup(kPositionGroup);
    s.remove(sizeKey(vertical, "Width"));
    s.remove(sizeKey(vertical, "Height"));
    s.endGroup();
    s.sync();
}
