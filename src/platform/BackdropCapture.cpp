#include "BackdropCapture.h"

#include <QImage>
#include <QMutexLocker>
#include <QPixmap>
#include <QQuickWindow>
#include <QScreen>

#ifdef Q_OS_WIN
#include <windows.h>
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif
#endif

BackdropCapture::BackdropCapture(QObject *parent)
    : QQuickImageProvider(QQuickImageProvider::Image)
{
    Q_UNUSED(parent)
    m_timer.setInterval(120);
    connect(&m_timer, &QTimer::timeout, this, &BackdropCapture::capture);
}

QString BackdropCapture::source() const
{
    return m_ready ? QStringLiteral("image://swizu-backdrop/frame-%1").arg(m_serial) : QString();
}

void BackdropCapture::attach(QObject *windowObject)
{
    m_window = qobject_cast<QQuickWindow *>(windowObject);
}

void BackdropCapture::setActive(bool active)
{
    if (m_active == active)
        return;
    m_active = active;
#ifdef Q_OS_WIN
    if (m_window) {
        HWND hwnd = reinterpret_cast<HWND>(m_window->winId());
        SetWindowDisplayAffinity(hwnd, active ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE);
    }
#endif
    if (active) {
        m_timer.start();
        capture();
    } else {
        m_timer.stop();
        { QMutexLocker lock(&m_mutex); m_frame = QImage(); m_ready = false; }
        emit frameChanged();
    }
    emit activeChanged();
}

void BackdropCapture::capture()
{
    if (!m_active || !m_window || !m_window->isVisible())
        return;
    QScreen *screen = m_window->screen();
    if (!screen)
        return;
    const QPoint topLeft = m_window->mapToGlobal(QPoint(0, 0));
    const QRect screenGeometry = screen->geometry();
    const QSize logicalSize = m_window->size();
    if (logicalSize.width() <= 0 || logicalSize.height() <= 0)
        return;
    QPixmap pixmap = screen->grabWindow(0, topLeft.x() - screenGeometry.x(),
                                         topLeft.y() - screenGeometry.y(),
                                         logicalSize.width(), logicalSize.height());
    if (pixmap.isNull())
        return;
    QImage image = pixmap.toImage().convertToFormat(QImage::Format_RGBA8888);
    if (image.size() != logicalSize)
        image = image.scaled(logicalSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    if (image.isNull())
        return;
    {
        QMutexLocker lock(&m_mutex);
        if (m_ready && m_frame == image)
            return;
        m_frame = image;
        m_ready = true;
        ++m_serial;
    }
    emit frameChanged();
}

QImage BackdropCapture::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    Q_UNUSED(id)
    Q_UNUSED(requestedSize)
    QMutexLocker lock(&m_mutex);
    if (size)
        *size = m_frame.size();
    return m_frame;
}
