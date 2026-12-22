#include "AppPaths.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QStandardPaths>

namespace AppPaths {

QString userDataDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
}

QStringList builtinDataDirs()
{
    QStringList dirs;
    const QString appDir = QCoreApplication::applicationDirPath();

#if defined(Q_OS_LINUX)
    const QByteArray appImageDir = qgetenv("APPDIR");
    if (!appImageDir.isEmpty())
        dirs << QDir(QString::fromLocal8Bit(appImageDir)).filePath(QStringLiteral("usr/share/swizu-player"));

    QDir binDir(appDir);
    if (binDir.cdUp())
        dirs << binDir.filePath(QStringLiteral("share/swizu-player"));

#ifdef SWIZU_BUILTIN_DATA_DIR
    dirs << QStringLiteral(SWIZU_BUILTIN_DATA_DIR);
#endif
#endif

    /* 开发构建、Windows 以及未安装目录结构下的回退位置。 */
    dirs << appDir;
    dirs.removeDuplicates();
    return dirs;
}

QStringList pluginSearchDirs()
{
    QStringList out;
#if defined(Q_OS_LINUX)
    QSet<QString> seen;
    auto addIfDir = [&out, &seen](const QString &dir) {
        if (dir.isEmpty())
            return;
        const QFileInfo info(dir);
        if (!info.isDir())
            return;
        const QString key = info.canonicalFilePath().isEmpty() ? info.absoluteFilePath()
                                                               : info.canonicalFilePath();
        if (seen.contains(key))
            return;
        seen.insert(key);
        out << dir;
    };
    const QString appDir = QCoreApplication::applicationDirPath();
    const QByteArray appImageDir = qgetenv("APPDIR");
    if (!appImageDir.isEmpty())
        addIfDir(QDir(QString::fromLocal8Bit(appImageDir)).filePath(QStringLiteral("usr/lib/swizu-player/formatplugins")));
    QDir binDir(appDir);
    if (binDir.cdUp()) {
        addIfDir(binDir.filePath(QStringLiteral("lib/swizu-player/formatplugins")));
        addIfDir(binDir.filePath(QStringLiteral("lib64/swizu-player/formatplugins")));
    }
#ifdef SWIZU_BUILTIN_PLUGIN_DIR
    addIfDir(QStringLiteral(SWIZU_BUILTIN_PLUGIN_DIR));
#endif
    for (const QString &base : builtinDataDirs()) {
        addIfDir(QDir(base).filePath(QStringLiteral("formatplugins")));
    }
    const QString user = userDataDir();
    if (!user.isEmpty()) {
        addIfDir(QDir(user).filePath(QStringLiteral("formatplugins")));
    }
#else
    const QString dir = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("formatplugins"));
    out << dir;
#endif
    return out;
}

QString pluginWriteDir()
{
#if defined(Q_OS_LINUX)
    const QString user = userDataDir();
    if (!user.isEmpty())
        return QDir(user).filePath(QStringLiteral("formatplugins"));
#endif
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("formatplugins"));
}

} // namespace AppPaths
