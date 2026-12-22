#include "AppTrash.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

namespace {
constexpr int kBufferSize = 1024 * 1024;

bool writeAll(QFile &out, const char *data, qsizetype size, QString *error)
{
    qsizetype written = 0;
    while (written < size) {
        const qint64 n = out.write(data + written, size - written);
        if (n <= 0) {
            if (error)
                *error = out.errorString();
            return false;
        }
        written += n;
    }
    return true;
}
} // namespace

AppTrash::AppTrash(QString rootPath)
    : m_root(rootPath.isEmpty() ? defaultRoot() : std::move(rootPath))
{
}

QString AppTrash::defaultRoot()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
           + QStringLiteral("/duplicate-trash");
}

bool AppTrash::ensureRoot(QString *error) const
{
    if (QDir().mkpath(m_root))
        return true;
    if (error)
        *error = QStringLiteral("无法创建应用回收站目录：%1").arg(m_root);
    return false;
}

QByteArray AppTrash::sha256OfFile(const QString &path, bool *ok)
{
    QFile f(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!f.open(QIODevice::ReadOnly)) {
        if (ok)
            *ok = false;
        return {};
    }
    QByteArray buf(kBufferSize, Qt::Uninitialized);
    while (true) {
        const qint64 n = f.read(buf.data(), buf.size());
        if (n < 0) {
            if (ok)
                *ok = false;
            return {};
        }
        if (n == 0)
            break;
        hash.addData(QByteArrayView(buf.constData(), n));
    }
    if (ok)
        *ok = true;
    return hash.result();
}

bool AppTrash::moveIn(const QString &sourcePath, const QString &groupId,
                      QString *entryId, QString *error)
{
    const QFileInfo sourceInfo(sourcePath);
    if (!sourceInfo.exists() || !sourceInfo.isFile()) {
        if (error)
            *error = QStringLiteral("源文件不存在或不是普通文件");
        return false;
    }
    if (!ensureRoot(error))
        return false;

    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString entryDir = m_root + QLatin1Char('/') + id;
    if (!QDir().mkpath(entryDir)) {
        if (error)
            *error = QStringLiteral("无法创建回收站条目目录");
        return false;
    }

    const QString partialPath = entryDir + QStringLiteral("/payload.part");
    const QString payloadPath = entryDir + QStringLiteral("/payload");
    const qint64 sourceSize = sourceInfo.size();
    QString failure;

    QFile input(sourcePath);
    QFile output(partialPath);
    QCryptographicHash sourceHash(QCryptographicHash::Sha256);
    bool copied = input.open(QIODevice::ReadOnly) && output.open(QIODevice::WriteOnly | QIODevice::Truncate);
    if (!copied) {
        failure = QStringLiteral("无法打开文件进行复制：%1")
                      .arg(!input.isOpen() ? input.errorString() : output.errorString());
    }
    QByteArray buffer(kBufferSize, Qt::Uninitialized);
    qint64 total = 0;
    while (copied) {
        const qint64 n = input.read(buffer.data(), buffer.size());
        if (n < 0) {
            failure = input.errorString();
            copied = false;
            break;
        }
        if (n == 0)
            break;
        sourceHash.addData(QByteArrayView(buffer.constData(), n));
        if (!writeAll(output, buffer.constData(), n, &failure)) {
            copied = false;
            break;
        }
        total += n;
    }
    if (copied && (total != sourceSize || !output.flush())) {
        failure = output.errorString().isEmpty() ? QStringLiteral("复制大小不一致") : output.errorString();
        copied = false;
    }
    if (output.isOpen())
        output.close();
    input.close();

    if (!copied) {
        QFile::remove(partialPath);
        QDir().rmdir(entryDir);
        if (error)
            *error = failure.isEmpty() ? QStringLiteral("复制到应用回收站失败") : failure;
        return false;
    }

    const QByteArray sourceDigest = sourceHash.result();
    bool digestOk = false;
    const QByteArray destDigest = sha256OfFile(partialPath, &digestOk);
    if (!digestOk || destDigest != sourceDigest || QFileInfo(partialPath).size() != sourceSize) {
        QFile::remove(partialPath);
        QDir().rmdir(entryDir);
        if (error)
            *error = QStringLiteral("副本完整性校验失败，原文件未改动");
        return false;
    }

    if (!QFile::rename(partialPath, payloadPath)) {
        QFile::remove(partialPath);
        QDir().rmdir(entryDir);
        if (error)
            *error = QStringLiteral("无法完成回收站副本落盘，原文件未改动");
        return false;
    }

    QJsonObject manifest;
    manifest.insert(QStringLiteral("id"), id);
    manifest.insert(QStringLiteral("originalPath"), sourceInfo.absoluteFilePath());
    manifest.insert(QStringLiteral("originalName"), sourceInfo.fileName());
    manifest.insert(QStringLiteral("size"), double(sourceSize));
    manifest.insert(QStringLiteral("sha256"), QString::fromLatin1(sourceDigest.toHex()));
    manifest.insert(QStringLiteral("lastModifiedMs"), double(sourceInfo.lastModified().toMSecsSinceEpoch()));
    manifest.insert(QStringLiteral("movedAtMs"), double(QDateTime::currentMSecsSinceEpoch()));
    manifest.insert(QStringLiteral("groupId"), groupId);

    QSaveFile mf(entryDir + QStringLiteral("/manifest.json"));
    if (!mf.open(QIODevice::WriteOnly)
        || mf.write(QJsonDocument(manifest).toJson(QJsonDocument::Indented)) < 0
        || !mf.commit()) {
        QFile::remove(payloadPath);
        QDir().rmdir(entryDir);
        if (error)
            *error = QStringLiteral("无法写入回收站清单，原文件未改动");
        return false;
    }

    QFile original(sourcePath);
    if (!original.remove()) {
        const QString why = original.errorString();
        QFile::remove(payloadPath);
        QFile::remove(entryDir + QStringLiteral("/manifest.json"));
        QDir().rmdir(entryDir);
        if (error)
            *error = QStringLiteral("副本已校验，但原路径无法移除：%1").arg(why);
        return false;
    }

    if (entryId)
        *entryId = id;
    return true;
}

QVariantList AppTrash::entries() const
{
    QVariantList out;
    QDir dir(m_root);
    const QStringList ids = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &id : ids) {
        const QString entryDir = m_root + QLatin1Char('/') + id;
        QFile mf(entryDir + QStringLiteral("/manifest.json"));
        if (!mf.open(QIODevice::ReadOnly))
            continue;
        const QJsonDocument doc = QJsonDocument::fromJson(mf.readAll());
        if (!doc.isObject())
            continue;
        const QJsonObject o = doc.object();
        const QString payload = entryDir + QStringLiteral("/payload");
        if (!QFileInfo::exists(payload))
            continue;
        QVariantMap m = o.toVariantMap();
        m.insert(QStringLiteral("entryId"), id);
        m.insert(QStringLiteral("payloadPath"), payload);
        m.insert(QStringLiteral("originalName"), o.value(QStringLiteral("originalName")).toString());
        m.insert(QStringLiteral("originalPath"), o.value(QStringLiteral("originalPath")).toString());
        m.insert(QStringLiteral("size"), qint64(o.value(QStringLiteral("size")).toDouble()));
        out.append(m);
    }
    return out;
}

bool AppTrash::restore(const QString &entryId, const QString &targetPath, QString *error)
{
    if (entryId.isEmpty() || entryId.contains(QLatin1Char('/')) || entryId.contains(QLatin1Char('\\'))) {
        if (error)
            *error = QStringLiteral("无效的回收站条目");
        return false;
    }
    const QString entryDir = m_root + QLatin1Char('/') + entryId;
    QFile mf(entryDir + QStringLiteral("/manifest.json"));
    if (!mf.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("找不到回收站条目清单");
        return false;
    }
    const QJsonObject o = QJsonDocument::fromJson(mf.readAll()).object();
    const QString payload = entryDir + QStringLiteral("/payload");
    const QString destination = targetPath.isEmpty() ? o.value(QStringLiteral("originalPath")).toString() : targetPath;
    if (destination.isEmpty()) {
        if (error)
            *error = QStringLiteral("清单没有可还原的路径");
        return false;
    }
    if (QFileInfo::exists(destination)) {
        if (error)
            *error = QStringLiteral("目标路径已有文件，未覆盖");
        return false;
    }
    const QByteArray expected = QByteArray::fromHex(o.value(QStringLiteral("sha256")).toString().toLatin1());
    const QByteArray actual = sha256OfFile(payload);
    const qint64 expectedSize = qint64(o.value(QStringLiteral("size")).toDouble());
    if (actual.isEmpty() || actual != expected || QFileInfo(payload).size() != expectedSize) {
        if (error)
            *error = QStringLiteral("回收站副本完整性校验失败");
        return false;
    }
    if (!QDir().mkpath(QFileInfo(destination).absolutePath())) {
        if (error)
            *error = QStringLiteral("无法创建还原目录");
        return false;
    }

    const QString partial = destination + QStringLiteral(".swizu-restore.part");
    QFile::remove(partial);
    if (!QFile::copy(payload, partial)) {
        if (error)
            *error = QStringLiteral("复制到还原位置失败");
        return false;
    }
    const QByteArray check = sha256OfFile(partial);
    if (check.isEmpty() || check != expected || QFileInfo(partial).size() != expectedSize) {
        QFile::remove(partial);
        if (error)
            *error = QStringLiteral("还原副本校验失败，回收站条目保留");
        return false;
    }
    if (QFileInfo::exists(destination) || !QFile::rename(partial, destination)) {
        QFile::remove(partial);
        if (error)
            *error = QStringLiteral("无法把还原文件放到目标位置");
        return false;
    }
    QFile restored(destination);
    if (restored.open(QIODevice::ReadWrite)) {
        restored.setFileTime(QDateTime::fromMSecsSinceEpoch(
                                 qint64(o.value(QStringLiteral("lastModifiedMs")).toDouble())),
                             QFileDevice::FileModificationTime);
        restored.close();
    }
    QFile::remove(payload);
    QFile::remove(entryDir + QStringLiteral("/manifest.json"));
    QDir().rmdir(entryDir);
    return true;
}

qint64 AppTrash::totalBytes() const
{
    qint64 total = 0;
    for (const QVariant &v : entries())
        total += v.toMap().value(QStringLiteral("size")).toLongLong();
    return total;
}
