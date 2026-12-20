#pragma once

#include <QByteArray>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QString>

/*! 封面缓存版本与 URL 生成。

    QML 图片按 URL 缓存，同一个 contentHash / 文件名重新写入封面后必须换 URL，
    否则界面仍拿旧图。每次写入或移除封面时递增对应版本，URL 末尾带 @v<版本>；
    图片提供器按 @ 拆分 id，只使用前面的真实键。版本只在本次进程内有效，
    重启后图片缓存自然清空，从零开始即可。 */
namespace CoverCache {

inline QMutex &mutex()
{
    static QMutex m;
    return m;
}

inline QHash<QString, quint64> &versions()
{
    static QHash<QString, quint64> map;
    return map;
}

inline QString libraryKey(const QString &hash)
{
    return QStringLiteral("lib:") + hash;
}

inline QString independentKey(qint64 playlistId, const QString &filename)
{
    return QStringLiteral("ind:%1:%2").arg(playlistId).arg(filename);
}

inline void bumpKey(const QString &key)
{
    QMutexLocker locker(&mutex());
    ++versions()[key];
}

inline quint64 revision(const QString &key)
{
    QMutexLocker locker(&mutex());
    return versions().value(key, 0);
}

inline void bumpLibrary(const QString &hash)
{
    if (!hash.isEmpty())
        bumpKey(libraryKey(hash));
}

inline void bumpIndependent(qint64 playlistId, const QString &filename)
{
    if (playlistId > 0 && !filename.isEmpty())
        bumpKey(independentKey(playlistId, filename));
}

inline QString libraryUrl(const QString &hash)
{
    if (hash.isEmpty())
        return {};
    const quint64 rev = revision(libraryKey(hash));
    QString url = QStringLiteral("image://swizu-cover/") + hash;
    if (rev > 0)
        url += QStringLiteral("@v%1").arg(rev);
    return url;
}

inline QString independentUrl(qint64 playlistId, const QString &filename)
{
    if (playlistId <= 0 || filename.isEmpty())
        return {};
    const QByteArray encoded = filename.toUtf8().toBase64(
        QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    QString url = QStringLiteral("image://swizu-indep/%1/%2")
                      .arg(playlistId)
                      .arg(QString::fromLatin1(encoded));
    const quint64 rev = revision(independentKey(playlistId, filename));
    if (rev > 0)
        url += QStringLiteral("@v%1").arg(rev);
    return url;
}

} // namespace CoverCache
