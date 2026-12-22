#include "FileRevealer.h"

#if defined(Q_OS_WIN)
#  include "WindowsFileRevealer.h"
#elif defined(Q_OS_LINUX)
#  include <QDBusConnection>
#  include <QDBusMessage>
#  include <QDebug>
#  include <QDesktopServices>
#  include <QFileInfo>
#  include <QUrl>
#else
#  include <QDesktopServices>
#  include <QFileInfo>
#  include <QUrl>
#endif

namespace {

#if defined(Q_OS_LINUX)
/*! Linux：优先走 org.freedesktop.FileManager1.ShowItems 让文件管理器选中文件；
    服务不存在、调用失败或超时都记录原因并回退到打开所在目录。 */
class LinuxFileRevealer : public FileRevealer
{
public:
    bool reveal(const QString &path) override
    {
        const QFileInfo info(path);
        if (!info.exists()) {
            qWarning().noquote() << "[reveal] 文件不存在:" << path;
            return false;
        }
        const QString absolute = info.absoluteFilePath();
        const QString uri = QUrl::fromLocalFile(absolute).toString(QUrl::FullyEncoded);
        QDBusConnection bus = QDBusConnection::sessionBus();
        if (!bus.isConnected()) {
            qWarning().noquote() << "[reveal] 无法连接会话 D-Bus:" << bus.lastError().message()
                                 << "，回退打开所在目录";
        } else {
            QDBusMessage message = QDBusMessage::createMethodCall(
                QStringLiteral("org.freedesktop.FileManager1"),
                QStringLiteral("/org/freedesktop/FileManager1"),
                QStringLiteral("org.freedesktop.FileManager1"),
                QStringLiteral("ShowItems"));
            message << QStringList{ uri } << QString();
            const QDBusMessage reply = bus.call(message, QDBus::Block, 1500);
            if (reply.type() == QDBusMessage::ReplyMessage) {
                qInfo().noquote() << "[reveal] 已通过 FileManager1 定位:" << absolute;
                return true;
            }
            qWarning().noquote() << "[reveal] FileManager1.ShowItems 失败:"
                                 << reply.errorName() << reply.errorMessage()
                                 << "，回退打开所在目录";
        }
        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(info.absolutePath()))) {
            qWarning().noquote() << "[reveal] 打开所在目录失败:" << info.absolutePath();
            return false;
        }
        return true;
    }
};
#elif !defined(Q_OS_WIN)
/*! 其它平台只能打开所在目录。

    没有统一的「选中某个文件」标准：macOS 要 AppleScript 跟 Finder 说话，
    Linux 各文件管理器各有各的 D-Bus 接口，都试一遍的代价远大于收益。
    打开目录已经解决了用户的问题——找到那个文件。 */
class GenericFileRevealer : public FileRevealer
{
public:
    bool reveal(const QString &path) override
    {
        const QFileInfo info(path);
        if (!info.exists()) {
            qWarning().noquote() << "[reveal] 文件不存在:" << path;
            return false;
        }
        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(info.absolutePath()))) {
            qWarning().noquote() << "[reveal] 打开所在目录失败:" << info.absolutePath();
            return false;
        }
        return true;
    }
};
#endif

} // namespace

std::unique_ptr<FileRevealer> FileRevealer::create()
{
#if defined(Q_OS_WIN)
    return std::make_unique<WindowsFileRevealer>();
#elif defined(Q_OS_LINUX)
    return std::make_unique<LinuxFileRevealer>();
#else
    return std::make_unique<GenericFileRevealer>();
#endif
}
