#include "LibraryHealthService.h"
#include "AppControllerInternal.h"
#include "LibraryService.h"
#include "PlaybackService.h"

#include "core/EngineConfig.h"
#include "plugin/DecoderFactory.h"

#include <QDebug>
#include <QDirIterator>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHash>
#include <QUrl>
#include <QVariantMap>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

LibraryHealthService::LibraryHealthService(LibraryDatabase *db, LibraryService *library,
                                           PlaybackService *playback, QObject *parent)
    : QObject(parent)
    , m_db(db)
    , m_library(library)
    , m_playback(playback)
{
}

bool LibraryHealthService::pathUsable(const QString &path)
{
    if (path.isEmpty())
        return false;
    const QFileInfo fi(path);
    return fi.exists() && fi.isFile() && fi.isReadable();
}

void LibraryHealthService::check()
{
    if (m_checking)
        return;

    m_checking = true;
    emit checkingChanged();

    const QVector<TrackRecord> tracks = m_db->allTracks();
    QVector<PendingPathCheck> snapshot;
    snapshot.reserve(tracks.size());
    for (const TrackRecord &t : tracks) {
        PendingPathCheck p;
        p.trackId = t.id;
        p.title = t.title.isEmpty() ? QFileInfo(t.path).completeBaseName() : t.title;
        p.artist = t.artist;
        p.album = t.album;
        p.coverUrl = AppControllerDetail::coverUrlOf(t);
        p.durationMs = t.durationMs;
        p.paths = m_db->trackPaths(t.contentHash);
        if (p.paths.isEmpty() && !t.path.isEmpty())
            p.paths << t.path;
        snapshot.append(p);
    }

    auto *watcher = new QFutureWatcher<QVariantList>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        const QVariantList packed = watcher->future().result();
        watcher->deleteLater();
        finishCheck(packed);
    });
    watcher->setFuture(QtConcurrent::run([snapshot]() -> QVariantList {
        QVariantList valid;
        QVariantList invalid;
        for (const PendingPathCheck &p : snapshot) {
            QVariantList plist;
            int okCount = 0;
            for (const QString &path : p.paths) {
                const bool exists = pathUsable(path);
                if (exists)
                    ++okCount;
                QVariantMap pm;
                pm.insert(QStringLiteral("path"), path);
                pm.insert(QStringLiteral("fileName"), QFileInfo(path).fileName());
                pm.insert(QStringLiteral("directory"), QFileInfo(path).path());
                pm.insert(QStringLiteral("exists"), exists);
                plist.append(pm);
            }
            QVariantMap m;
            m.insert(QStringLiteral("trackId"), p.trackId);
            m.insert(QStringLiteral("title"), p.title);
            m.insert(QStringLiteral("artist"), p.artist);
            m.insert(QStringLiteral("album"), p.album);
            m.insert(QStringLiteral("coverPath"), p.coverUrl);
            m.insert(QStringLiteral("durationMs"), p.durationMs);
            m.insert(QStringLiteral("paths"), plist);
            m.insert(QStringLiteral("validCount"), okCount);
            m.insert(QStringLiteral("invalidCount"), int(plist.size()) - okCount);
            m.insert(QStringLiteral("totalCount"), int(plist.size()));
            if (okCount > 0)
                valid.append(m);
            else
                invalid.append(m);
        }
        QVariantList packed;
        packed << QVariant(valid) << QVariant(invalid);
        return packed;
    }));
}

void LibraryHealthService::finishCheck(const QVariantList &packed)
{
    m_valid = packed.value(0).toList();
    m_invalid = packed.value(1).toList();
    m_hasReport = true;
    m_checking = false;
    m_summary = QStringLiteral("副本可用 %1 首 · 完全缺失 %2 首")
                    .arg(m_valid.size()).arg(m_invalid.size());
    emit checkingChanged();
    emit reportChanged();
    qInfo().noquote() << QStringLiteral("[health] 检查完成：%1").arg(m_summary);
}


void LibraryHealthService::scanAndRepair(const QVariantList &urls)
{
    if (m_working)
        return;

    QStringList files;
    for (const QVariant &v : urls) {
        const QUrl url = v.canConvert<QUrl>() ? v.toUrl() : QUrl(v.toString());
        if (!url.isLocalFile())
            continue;
        const QString local = url.toLocalFile();
        const QFileInfo fi(local);
        if (fi.isDir()) {
            const QDirIterator::IteratorFlags flags = EngineConfig::instance().import.recursiveScan
                                                          ? QDirIterator::Subdirectories
                                                          : QDirIterator::NoIteratorFlags;
            QDirIterator it(local, QDir::Files, flags);
            while (it.hasNext())
                files << it.next();
        } else if (fi.isFile()) {
            files << fi.absoluteFilePath();
        }
    }
    files.removeDuplicates();
    if (files.isEmpty()) {
        emit notice(QStringLiteral("没有选择可扫描的文件或文件夹"));
        return;
    }

    m_working = true;
    emit workingChanged();

    auto *watcher = new QFutureWatcher<QVariantList>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        const QVariantList matches = watcher->future().result();
        watcher->deleteLater();
        m_working = false;
        emit workingChanged();
        applyScanMatches(matches);
    });
    watcher->setFuture(QtConcurrent::run([files]() -> QVariantList {
        QVariantList matches;
        for (const QString &path : files) {
            const QFileInfo fi(path);
            if (!fi.isFile())
                continue;
            AudioMetadata meta;
            if (!DecoderFactory::readMetadata(path, meta))
                continue;
            const QString hash = AppControllerDetail::contentHashOf(path, meta.audioDataOffset);
            if (hash.isEmpty())
                continue;
            QVariantMap m;
            m.insert(QStringLiteral("path"), fi.absoluteFilePath());
            m.insert(QStringLiteral("hash"), hash);
            matches.append(m);
        }
        return matches;
    }));
}

void LibraryHealthService::applyScanMatches(const QVariantList &matches)
{
    int addedPaths = 0;
    int fulfilled = 0;
    QVector<qint64> touched;

    for (const QVariant &v : matches) {
        const QVariantMap m = v.toMap();
        const QString path = m.value(QStringLiteral("path")).toString();
        const QString hash = m.value(QStringLiteral("hash")).toString();
        const TrackRecord track = m_db->trackByHash(hash);
        if (track.id <= 0)
            continue;   // 不属于音乐库的文件不在这里导入

        const QStringList before = m_db->trackPaths(hash);
        bool wasValid = false;
        for (const QString &p : before) {
            if (pathUsable(p)) {
                wasValid = true;
                break;
            }
        }
        if (before.contains(path))
            continue;
        if (!m_db->addTrackPath(hash, path))
            continue;
        m_db->reorderTrackPaths(hash, path, {});
        ++addedPaths;
        touched.append(track.id);
        if (!wasValid)
            ++fulfilled;
    }

    std::sort(touched.begin(), touched.end());
    touched.erase(std::unique(touched.begin(), touched.end()), touched.end());
    if (!touched.isEmpty()) {
        m_library->reload();
        if (m_playback)
            m_playback->refreshOriginTracks(static_cast<PlaybackOrigin *>(m_library), touched);
    }
    m_summary = QStringLiteral("已扫描 %1 个音频文件：新增 %2 条路径，补齐 %3 首缺失曲目")
                    .arg(matches.size()).arg(addedPaths).arg(fulfilled);
    emit notice(m_summary);
    check();
}

bool LibraryHealthService::updateEntry(qint64 trackId, const QUrl &file)
{
    if (!file.isLocalFile()) {
        emit notice(QStringLiteral("请选择一个本地音频文件"));
        return false;
    }
    qint64 resultId = -1;
    QString message;
    const bool ok = m_library->repairTrackWithFile(trackId, file.toLocalFile(), &resultId, &message);
    if (!ok) {
        emit notice(message.isEmpty() ? QStringLiteral("更新条目失败") : message);
        return false;
    }
    emit notice(message.isEmpty() ? QStringLiteral("已更新条目") : message);
    check();
    return true;
}

int LibraryHealthService::removeInvalidPathsForTrack(qint64 trackId)
{
    const TrackRecord t = m_db->track(trackId);
    if (t.id <= 0)
        return 0;
    const QStringList paths = m_db->trackPaths(t.contentHash);
    int validCount = 0;
    QStringList dead;
    for (const QString &p : paths) {
        if (pathUsable(p))
            ++validCount;
        else
            dead << p;
    }
    /* 只能对仍有可用副本的条目移除失效路径；全部失效的条目走「移除曲目」或「更新」 */
    if (validCount == 0 || dead.isEmpty())
        return 0;

    int removed = 0;
    for (const QString &p : dead) {
        if (m_db->removeTrackPath(t.contentHash, p))
            ++removed;
    }
    if (removed > 0) {
        m_library->reload();
        if (m_playback)
            m_playback->refreshOriginTracks(static_cast<PlaybackOrigin *>(m_library), {trackId});
        emit notice(QStringLiteral("已移除 %1 条无效路径").arg(removed));
        check();
    }
    return removed;
}

int LibraryHealthService::removeAllInvalidPaths()
{
    int removed = 0;
    QVector<qint64> touched;
    const QVector<TrackRecord> tracks = m_db->allTracks();
    for (const TrackRecord &t : tracks) {
        const QStringList paths = m_db->trackPaths(t.contentHash);
        int validCount = 0;
        QStringList dead;
        for (const QString &p : paths) {
            if (pathUsable(p))
                ++validCount;
            else
                dead << p;
        }
        if (validCount == 0 || dead.isEmpty())
            continue;
        for (const QString &p : dead) {
            if (m_db->removeTrackPath(t.contentHash, p)) {
                ++removed;
                touched.append(t.id);
            }
        }
    }
    std::sort(touched.begin(), touched.end());
    touched.erase(std::unique(touched.begin(), touched.end()), touched.end());
    if (removed > 0) {
        m_library->reload();
        if (m_playback)
            m_playback->refreshOriginTracks(static_cast<PlaybackOrigin *>(m_library), touched);
        emit notice(QStringLiteral("已移除 %1 条无效路径").arg(removed));
        check();
    } else {
        emit notice(QStringLiteral("没有可移除的无效路径"));
    }
    return removed;
}

int LibraryHealthService::removeAllInvalidTracks()
{
    QVariantList toRemove;
    const QVector<TrackRecord> tracks = m_db->allTracks();
    for (const TrackRecord &t : tracks) {
        const QStringList paths = m_db->trackPaths(t.contentHash);
        bool any = false;
        for (const QString &p : paths) {
            if (pathUsable(p)) {
                any = true;
                break;
            }
        }
        if (!any)
            toRemove.append(t.id);
    }
    if (toRemove.isEmpty()) {
        emit notice(QStringLiteral("没有不可用曲目"));
        return 0;
    }
    const int removed = m_library->removeTracks(toRemove);
    emit notice(QStringLiteral("已从音乐库移除 %1 首不可用曲目").arg(removed));
    check();
    return removed;
}
