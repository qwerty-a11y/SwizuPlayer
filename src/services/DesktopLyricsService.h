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
    Q_PROPERTY(int currentFontSize READ currentFontSize WRITE setCurrentFontSize NOTIFY currentFontSizeChanged)
    Q_PROPERTY(int nextFontSize READ nextFontSize WRITE setNextFontSize NOTIFY nextFontSizeChanged)
    Q_PROPERTY(QColor currentColor READ currentColor WRITE setCurrentColor NOTIFY currentColorChanged)
    Q_PROPERTY(QColor nextColor READ nextColor WRITE setNextColor NOTIFY nextColorChanged)
    Q_PROPERTY(QString fontFamily READ fontFamily WRITE setFontFamily NOTIFY fontFamilyChanged)
    Q_PROPERTY(bool verticalLayout READ verticalLayout WRITE setVerticalLayout NOTIFY verticalLayoutChanged)
    Q_PROPERTY(qreal opacity READ opacity WRITE setOpacity NOTIFY opacityChanged)
    Q_PROPERTY(bool showNextLine READ showNextLine WRITE setShowNextLine NOTIFY showNextLineChanged)
public:
    static constexpr int kMinFontSize = 24;
    static constexpr int kMinNextFontSize = 14;
    static constexpr int kMaxFontSize = 96;
    static constexpr qreal kMinOpacity = 0.2;

    explicit DesktopLyricsService(QObject *parent = nullptr);

    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    bool locked() const { return m_locked; }
    void setLocked(bool on);
    int currentFontSize() const { return m_currentFontSize; }
    Q_INVOKABLE void setCurrentFontSize(int px);
    int nextFontSize() const { return m_nextFontSize; }
    Q_INVOKABLE void setNextFontSize(int px);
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

    /*! 读取旧版本保存的悬浮窗左上角位置（只作没有新锚点时的回退）；没保存过或已不在
        任何屏幕的可用区域内时，回到主屏可用区域的底部居中。 */
    Q_INVOKABLE QPointF restoredPosition(int width, int height) const;
    /*! 把给定位置约束到存续屏幕的可用区域内；完全脱离所有屏幕时回到底部居中。 */
    Q_INVOKABLE QPointF clampedPosition(int x, int y, int width, int height) const;
    /*! 新版本按「歌词块底部中心」锚点记录位置：内容变长、换行或改字号时窗口向四周
        伸缩，锚点在屏幕上保持不动。是否有锚点由 hasSavedAnchor() 判断。 */
    Q_INVOKABLE bool hasSavedAnchor() const;
    Q_INVOKABLE QPointF restoredAnchor() const;
    Q_INVOKABLE void saveAnchor(qreal centerX, qreal bottom);
    /*! layer-shell 桌词的相对输出边距（逻辑像素），与 X11/Windows 屏幕坐标分开保存。 */
    Q_INVOKABLE bool hasSavedLayerMargins() const;
    Q_INVOKABLE QPointF restoredLayerMargins() const;
    Q_INVOKABLE void saveLayerMargins(qreal left, qreal top);
    /*! 用户拖拽边缘自定义的歌词舞台尺寸，按排版方向分别记住。保存的是歌词显示区域
       本身的宽高（不含工具条与设置面板），返回 QPointF(width, height)。 */
    Q_INVOKABLE bool hasSavedSize(bool vertical) const;
    Q_INVOKABLE QPointF restoredSize(bool vertical) const;
    Q_INVOKABLE void saveSize(bool vertical, int width, int height);
    /*! 清除某一排版方向的自定义尺寸，回到内置默认大小。 */
    Q_INVOKABLE void clearSize(bool vertical);

signals:
    void enabledChanged();
    void lockedChanged();
    void currentFontSizeChanged();
    void nextFontSizeChanged();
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
    int m_currentFontSize = 40;
    int m_nextFontSize = 26;
    /* 透明哨兵＝用户还没挑过颜色，由 QML 从当前主题强调色/对比色实时推导。 */
    QColor m_currentColor = QColor(Qt::transparent);
    QColor m_nextColor = QColor(Qt::transparent);
    /* 空串表示未选择，QML 回退到平台默认字体（Windows 上仍是 Microsoft YaHei UI）。 */
    QString m_fontFamily;
    bool m_verticalLayout = false;
    qreal m_opacity = 1.0;
    bool m_showNextLine = true;
};
