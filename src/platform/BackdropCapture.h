#pragma once

#include <QImage>
#include <QMutex>
#include <QObject>
#include <QQuickImageProvider>
#include <QTimer>

class QQuickWindow;

/*! 无底图毛玻璃的背后画面采集：把窗口身后的真实桌面/窗口以固定频率抓成图像，
    再由 QML 的 MultiEffect 按用户半径做真正可控的模糊。窗口自身不参与截图，
    因此不会出现递归画面。 */
class BackdropCapture : public QQuickImageProvider
{
    Q_OBJECT
    Q_PROPERTY(QString source READ source NOTIFY frameChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY frameChanged)
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
public:
    explicit BackdropCapture(QObject *parent = nullptr);

    QString source() const;
    bool ready() const { return m_ready; }
    bool active() const { return m_active; }
    void setActive(bool active);

    Q_INVOKABLE void attach(QObject *windowObject);
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

signals:
    void frameChanged();
    void activeChanged();

private slots:
    void capture();

private:
    QQuickWindow *m_window = nullptr;
    QTimer m_timer;
    mutable QMutex m_mutex;
    QImage m_frame;
    quint64 m_serial = 0;
    bool m_ready = false;
    bool m_active = false;
};
