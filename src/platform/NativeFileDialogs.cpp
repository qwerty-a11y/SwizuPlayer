#include "NativeFileDialogs.h"

#include <QDebug>

#if defined(Q_OS_LINUX)
#  include <QApplication>
#  include <QFileDialog>
#  include <QStandardPaths>
#endif

NativeFileDialogs::NativeFileDialogs(QObject *parent)
    : QObject(parent)
{
}

#if defined(Q_OS_LINUX)
namespace {

QUrl defaultStartDir(const QString &kind)
{
    QString location;
    if (kind == QLatin1String("image"))
        location = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (location.isEmpty())
        location = QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
    return location.isEmpty() ? QUrl() : QUrl::fromLocalFile(location);
}

} // namespace
#endif

QUrl NativeFileDialogs::openImage(const QString &title)
{
#if defined(Q_OS_LINUX)
    if (!qobject_cast<QApplication *>(QCoreApplication::instance())) {
        qWarning().noquote() << "[filedialog] 原生对话框需要 QApplication";
        return {};
    }
    const QString filter = QStringLiteral("图片 (*.jpg *.jpeg *.png *.bmp *.webp);;所有文件 (*)");
    const QUrl url = QFileDialog::getOpenFileUrl(nullptr, title, defaultStartDir(QStringLiteral("image")), filter);
    return url;
#else
    Q_UNUSED(title)
    return {};
#endif
}

QUrl NativeFileDialogs::openFile(const QString &title, const QString &filter)
{
#if defined(Q_OS_LINUX)
    if (!qobject_cast<QApplication *>(QCoreApplication::instance())) {
        qWarning().noquote() << "[filedialog] 原生对话框需要 QApplication";
        return {};
    }
    return QFileDialog::getOpenFileUrl(nullptr, title, defaultStartDir(QString()), filter);
#else
    Q_UNUSED(title) Q_UNUSED(filter)
    return {};
#endif
}

QList<QUrl> NativeFileDialogs::openFiles(const QString &title, const QString &filter)
{
#if defined(Q_OS_LINUX)
    if (!qobject_cast<QApplication *>(QCoreApplication::instance())) {
        qWarning().noquote() << "[filedialog] 原生对话框需要 QApplication";
        return {};
    }
    return QFileDialog::getOpenFileUrls(nullptr, title, defaultStartDir(QString()), filter);
#else
    Q_UNUSED(title) Q_UNUSED(filter)
    return {};
#endif
}

QUrl NativeFileDialogs::openDirectory(const QString &title)
{
#if defined(Q_OS_LINUX)
    if (!qobject_cast<QApplication *>(QCoreApplication::instance())) {
        qWarning().noquote() << "[filedialog] 原生对话框需要 QApplication";
        return {};
    }
    return QFileDialog::getExistingDirectoryUrl(nullptr, title, defaultStartDir(QString()));
#else
    Q_UNUSED(title)
    return {};
#endif
}
