#pragma once

#include <QColor>
#include <QObject>
#include <QPointF>
#include <QString>

/*! 桌面歌词：偏好设置与悬浮窗位置。

    只是歌词浮窗的展示与交互配置，不参与歌词解析和播放调度；
    持久化沿用 UiSettings 的 ui/ 分组。 */
class DesktopLyricsService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(bool locked READ locked WRITE setLocked NOTIFY lockedChanged)
    Q_PROPERTY(int fontSize READ fontSize WRITE setFontSize NOTIFY fontSizeChanged)
    Q_PROPERTY(QColor currentColor READ currentColor WRITE setCurrentColor NOTIFY currentColorChanged)
    Q_PROPERTY(QColor nextColor READ nextColor WRITE setNextColor NOTIFY nextColorChanged)
    Q_PROPERTY(QString fontFamily READ fontFamily WRITE setFontFamily NOTIFY fontFamilyChanged)
    Q_PROPERTY(bool verticalLayout READ verticalLayout WRITE setVerticalLayout NOTIFY verticalLayoutChanged)
    Q_PROPERTY(qreal opacity READ opacity WRITE setOpacity NOTIFY opacityChanged)
    Q_PROPERTY(bool showNextLine READ showNextLine WRITE setShowNextLine NOTIFY showNextLineChanged)
public:
    static constexpr int kMinFontSize = 24;
    static constexpr int kMaxFontSize = 96;
    static constexpr qreal kMinOpacity = 0.2;

    explicit DesktopLyricsService(QObject *parent = nullptr);

    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    bool locked() const { return m_locked; }
    void setLocked(bool on);
    int fontSize() const { return m_fontSize; }
    Q_INVOKABLE void setFontSize(int px);
    QColor currentColor() const { return m_currentColor; }
    void setCurrentColor(const QColor &color);
    QColor nextColor() const { return m_nextColor; }
    void setNextColor(const QColor &color);
    QString fontFamily() const { return m_fontFamily; }
    void setFontFamily(const QString &family);
    bool verticalLayout() const { return m_verticalLayout; }
    void setVerticalLayout(bool on);
    qreal opacity() const { return m_opacity; }
    void setOpacity(qreal value);
    /*! 按给定步长调整不透明度（限制在 20%–100%），供右键菜单快捷调整。 */
    Q_INVOKABLE void adjustOpacity(qreal delta);
    bool showNextLine() const { return m_showNextLine; }
    void setShowNextLine(bool on);

    /*! 读取上次保存的悬浮窗左上角位置；没保存过或已不在任何屏幕的可用区域内时，
        回到主屏可用区域的底部居中。返回位置会按窗口尺寸约束在屏幕范围内。 */
    Q_INVOKABLE QPointF restoredPosition(int width, int height) const;
    /*! 把给定位置约束到存续屏幕的可用区域内；完全脱离所有屏幕时回到底部居中。 */
    Q_INVOKABLE QPointF clampedPosition(int x, int y, int width, int height) const;
    /*! 记住悬浮窗位置（窗口坐标，逻辑像素）。 */
    Q_INVOKABLE void savePosition(int x, int y);

signals:
    void enabledChanged();
    void lockedChanged();
    void fontSizeChanged();
    void currentColorChanged();
    void nextColorChanged();
    void fontFamilyChanged();
    void verticalLayoutChanged();
    void opacityChanged();
    void showNextLineChanged();
    /*! 屏幕拓扑或可用区域变化，悬浮窗需要重新约束位置。 */
    void screensChanged();

private:
    QPointF constrain(const QPointF &saved, int width, int height) const;
    QPointF defaultPosition(int width, int height) const;

    bool m_enabled = false;
    bool m_locked = false;
    int m_fontSize = 40;
    QColor m_currentColor = QColor(QStringLiteral("#38BDF8"));
    QColor m_nextColor = QColor(QStringLiteral("#FFFFFF"));
    QString m_fontFamily = QStringLiteral("Microsoft YaHei UI");
    bool m_verticalLayout = false;
    qreal m_opacity = 1.0;
    bool m_showNextLine = true;
};
