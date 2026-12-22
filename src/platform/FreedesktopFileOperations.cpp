#include "FreedesktopFileOperations.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStorageInfo>

#include <cerrno>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

namespace {

struct TrashTarget {
    QString filesDir;
    QString infoDir;
    QString volumeId;
    QString volumeLabel;
};

bool canCreateIn(const QString &dirPath)
{
    QString current = QDir::cleanPath(dirPath);
    while (!current.isEmpty()) {
        QFileInfo info(current);
        if (info.exists())
            return info.isDir() && info.isWritable();
        const QString parent = QFileInfo(current).absolutePath();
        if (parent == current)
            break;
        current = parent;
    }
    return false;
}

QStorageInfo storageForExistingPath(QString path)
{
    while (!path.isEmpty()) {
        QStorageInfo info(path);
        if (info.isValid() && info.isReady())
            return info;
        const QString parent = QFileInfo(path).absolutePath();
        if (parent == path)
            break;
        path = parent;
    }
    return QStorageInfo();
}

bool isValidSharedTrash(const QString &topDir)
{
    const QString trash = QDir(topDir).filePath(QStringLiteral(".Trash"));
    QFileInfo info(trash);
    if (!info.exists() || !info.isDir() || info.isSymLink())
        return false;
    const QByteArray native = QFile::encodeName(trash);
    struct stat st {};
    if (::stat(native.constData(), &st) != 0)
        return false;
    if (!S_ISDIR(st.st_mode) || (st.st_mode & S_ISVTX) == 0)
        return false;
    return ::access(native.constData(), W_OK | X_OK) == 0;
}

bool resolveTrashTarget(const QString &filePath, bool create, TrashTarget *target, QString *reason)
{
    const QFileInfo fileInfo(filePath);
    if (!fileInfo.exists() || !fileInfo.isFile()) {
        if (reason)
            *reason = QStringLiteral("目标不是可回收的普通文件: %1").arg(filePath);
        return false;
    }

    QString dataHome = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (dataHome.isEmpty())
        dataHome = QDir(QDir::homePath()).filePath(QStringLiteral(".local/share"));
    const QString homeTrash = QDir(dataHome).filePath(QStringLiteral("Trash"));
    const QStorageInfo fileStorage(fileInfo.absolutePath());
    const QStorageInfo homeStorage = storageForExistingPath(dataHome);
    const bool sameMount = fileStorage.isValid() && homeStorage.isValid()
                           && fileStorage.rootPath() == homeStorage.rootPath();

    QString baseDir;
    QString label;
    QString volumeId;
    if (sameMount) {
        baseDir = homeTrash;
        label = fileStorage.rootPath().isEmpty() ? QStringLiteral("/") : fileStorage.rootPath();
        volumeId = QStringLiteral("trash:") + label;
    } else {
        const QString topDir = fileStorage.rootPath().isEmpty() ? QStringLiteral("/")
                                                                : fileStorage.rootPath();
        const uid_t uid = ::getuid();
        const QString shared = QDir(topDir).filePath(QStringLiteral(".Trash"));
        if (isValidSharedTrash(topDir)) {
            baseDir = QDir(shared).filePath(QString::number(qulonglong(uid)));
        } else {
            baseDir = QDir(topDir).filePath(QStringLiteral(".Trash-") + QString::number(qulonglong(uid)));
        }
        label = topDir;
        volumeId = QStringLiteral("trash:") + topDir;
    }

    target->filesDir = QDir(baseDir).filePath(QStringLiteral("files"));
    target->infoDir = QDir(baseDir).filePath(QStringLiteral("info"));
    target->volumeId = volumeId;
    target->volumeLabel = label;

    if (create) {
        if (!QDir().mkpath(target->filesDir) || !QDir().mkpath(target->infoDir)) {
            if (reason)
                *reason = QStringLiteral("无法创建回收站目录: %1").arg(baseDir);
            return false;
        }
        /* 规范要求回收站目录仅当前用户可访问。 */
        QFile::setPermissions(baseDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                           | QFileDevice::ExeOwner);
        QFile::setPermissions(target->filesDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                                    | QFileDevice::ExeOwner);
        QFile::setPermissions(target->infoDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                                   | QFileDevice::ExeOwner);
        return true;
    }

    const QFileInfo filesInfo(target->filesDir);
    const QFileInfo infoInfo(target->infoDir);
    if (filesInfo.exists() && infoInfo.exists()) {
        if (!filesInfo.isDir() || !infoInfo.isDir() || !filesInfo.isWritable() || !infoInfo.isWritable()) {
            if (reason)
                *reason = QStringLiteral("回收站目录不可写: %1").arg(baseDir);
            return false;
        }
        return true;
    }
    if (!canCreateIn(baseDir)) {
        if (reason)
            *reason = QStringLiteral("无法创建回收站目录: %1").arg(baseDir);
        return false;
    }
    return true;
}

QString uniqueTrashName(const TrashTarget &target, const QString &fileName)
{
    const QFileInfo info(fileName);
    const QString base = info.completeBaseName().isEmpty() ? info.fileName() : info.completeBaseName();
    const QString suffix = info.suffix();
    for (int n = 0; n < 100000; ++n) {
        const QString candidate = n == 0
            ? fileName
            : (suffix.isEmpty() ? QStringLiteral("%1.%2").arg(base).arg(n)
                                : QStringLiteral("%1.%2.%3").arg(base).arg(n).arg(suffix));
        if (!QFileInfo::exists(QDir(target.filesDir).filePath(candidate))
            && !QFileInfo::exists(QDir(target.infoDir).filePath(candidate + QStringLiteral(".trashinfo")))) {
            return candidate;
        }
    }
    return {};
}

} // namespace

RecycleCheck FreedesktopFileOperations::recycleAvailability(const QString &path, qint64 bytes) const
{
    RecycleCheck c;
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile()) {
        c.state = RecycleCheck::Unavailable;
        c.reason = QStringLiteral("目标不是可回收的普通文件");
        qWarning().noquote() << "[trash] 不可用:" << path << c.reason;
        return c;
    }

    const QStorageInfo storage(info.absolutePath());
    const QString mount = storage.rootPath().isEmpty() ? QStringLiteral("/") : storage.rootPath();
    c.volumeId = QStringLiteral("trash:") + mount;
    c.volumeLabel = mount;

    if (storage.isValid() && storage.isReadOnly()) {
        c.state = RecycleCheck::Unavailable;
        c.reason = QStringLiteral("所在文件系统只读: %1").arg(mount);
        qWarning().noquote() << "[trash]" << c.reason << "(" << path << ")";
        return c;
    }
    if (bytes > 0 && storage.isValid() && storage.bytesAvailable() >= 0
        && storage.bytesAvailable() < bytes) {
        c.state = RecycleCheck::Unavailable;
        c.reason = QStringLiteral("文件系统剩余空间不足: %1").arg(mount);
        qWarning().noquote() << "[trash]" << c.reason << "(" << path << ")";
        return c;
    }
    if (!QFileInfo(info.absolutePath()).isWritable()) {
        c.state = RecycleCheck::Unavailable;
        c.reason = QStringLiteral("文件所在目录不可写: %1").arg(info.absolutePath());
        qWarning().noquote() << "[trash]" << c.reason;
        return c;
    }

    TrashTarget target;
    QString reason;
    if (!resolveTrashTarget(path, false, &target, &reason)) {
        c.state = RecycleCheck::Unavailable;
        c.reason = reason;
        qWarning().noquote() << "[trash] 回收站不可用:" << reason << "(" << path << ")";
        return c;
    }

    c.state = RecycleCheck::Available;
    c.volumeId = target.volumeId;
    c.volumeLabel = target.volumeLabel;
    return c;
}

bool FreedesktopFileOperations::moveToRecycleBin(const QString &path, QString *error)
{
    auto fail = [&](const QString &message) {
        qWarning().noquote() << "[trash] 移入回收站失败:" << message << "文件:" << path;
        if (error)
            *error = message;
        return false;
    };

    const QFileInfo info(path);
    if (!info.exists() || !info.isFile())
        return fail(QStringLiteral("目标不是可回收的普通文件"));

    TrashTarget target;
    QString reason;
    if (!resolveTrashTarget(path, true, &target, &reason))
        return fail(reason);

    const QString name = uniqueTrashName(target, info.fileName());
    if (name.isEmpty())
        return fail(QStringLiteral("无法为回收站条目生成唯一名称"));

    const QString infoPath = QDir(target.infoDir).filePath(name + QStringLiteral(".trashinfo"));
    const QString destPath = QDir(target.filesDir).filePath(name);

    QFile infoFile(infoPath);
    if (!infoFile.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return fail(QStringLiteral("无法创建回收站信息文件 %1: %2").arg(infoPath, infoFile.errorString()));

    const QString absolute = info.absoluteFilePath();
    const QByteArray encodedPath = absolute.toUtf8().toPercentEncoding(QByteArray("/"));
    const QByteArray content = QByteArrayLiteral("[Trash Info]\nPath=") + encodedPath
                               + QByteArrayLiteral("\nDeletionDate=")
                               + QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss")).toUtf8()
                               + QByteArrayLiteral("\n");
    if (infoFile.write(content) != content.size() || !infoFile.flush()) {
        const QString err = infoFile.errorString();
        infoFile.close();
        QFile::remove(infoPath);
        return fail(QStringLiteral("写入回收站信息文件失败 %1: %2").arg(infoPath, err));
    }
    infoFile.close();

    if (!QFile::rename(absolute, destPath)) {
        QFile::remove(infoPath);
        return fail(QStringLiteral("无法移动文件到回收站目录 %1（rename 失败）").arg(destPath));
    }

    qInfo().noquote() << "[trash] 已移入回收站:" << absolute << "->" << destPath;
    return true;
}

bool FreedesktopFileOperations::removePermanently(const QString &path, QString *error)
{
    QFile f(path);
    if (f.remove()) {
        qInfo().noquote() << "[trash] 已永久删除:" << path;
        return true;
    }
    qWarning().noquote() << "[trash] 永久删除失败:" << path << f.errorString();
    if (error)
        *error = f.errorString();
    return false;
}
