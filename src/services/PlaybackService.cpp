#include "PlaybackService.h"
#include "PlaylistService.h"
#include "playback/PlaybackOrigin.h"

#include "core/EngineConfig.h"
#include "plugin/DecoderFactory.h"

#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QRandomGenerator>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

namespace {
constexpr int kSaveDebounceMs = 400;
}

PlaybackService::PlaybackService(QObject *parent)
    : QObject(parent)
{
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(kSaveDebounceMs);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { saveSession(false); });
}

qint64 PlaybackService::currentTrackId() const
{
    if (m_index < 0 || m_index >= m_queue.size())
        return -1;
    return m_queue.at(m_index).localId;
}

PlaybackTrack PlaybackService::currentTrack() const
{
    if (m_index < 0 || m_index >= m_queue.size())
        return {};
    return m_queue.at(m_index);
}

bool PlaybackService::queueCollectible() const
{
    if (m_queue.isEmpty())
        return false;
    for (const PlaybackTrack &t : m_queue) {
        if (!t.origin || t.origin->originId() != QLatin1String("library"))
            return false;
    }
    return true;
}

TrackRecord PlaybackService::displayRecord(const PlaybackTrack &t)
{
    TrackRecord rec;
    rec.id = t.localId;
    rec.path = t.paths.value(0);
    rec.title = t.title.isEmpty() ? QFileInfo(rec.path).completeBaseName() : t.title;
    rec.artist = t.artist;
    rec.album = t.album;
    rec.container = t.container;
    rec.durationMs = t.durationMs;
    rec.coverUrl = t.coverUrl;
    return rec;
}

void PlaybackService::syncQueueModel()
{
    QVector<TrackRecord> recs;
    recs.reserve(m_queue.size());
    for (const PlaybackTrack &t : m_queue)
        recs.append(displayRecord(t));
    /* 队列行的身份在不同来源间可能同号，所以整份重灌，不做按 id 的增量匹配 */
    m_queueModel.setTracks({});
    m_queueModel.setTracks(recs);
}

QVector<PlaybackTrack> PlaybackService::shuffledWithFirst(const QVector<PlaybackTrack> &tracks,
                                                           int keepFirst)
{
    if (tracks.size() < 2)
        return tracks;
    QVector<PlaybackTrack> q = tracks;
    std::shuffle(q.begin(), q.end(), *QRandomGenerator::global());
    if (keepFirst < 0)
        return q;

    const int row = qBound(0, keepFirst, int(tracks.size()) - 1);
    const PlaybackTrack &wanted = tracks.at(row);
    for (int i = 0; i < q.size(); ++i) {
        if (q[i].origin == wanted.origin && q[i].key == wanted.key) {
            q.move(i, 0);
            break;
        }
    }
    return q;
}

bool PlaybackService::start(const QVector<PlaybackTrack> &tracks, int row, StartAt at)
{
    if (tracks.isEmpty())
        return false;

    m_pendingMissing = false;
    m_queueSource = tracks;
    if (m_repeatMode == Shuffle) {
        const int keep = (at == StartAt::FromRow) ? row : -1;
        m_queue = shuffledWithFirst(tracks, keep);
        m_index = 0;
    } else {
        m_queue = tracks;
        m_index = qBound(0, row, int(tracks.size()) - 1);
    }

    syncQueueModel();
    emit queueChanged();
    return playCurrent();
}

void PlaybackService::scheduleSave()
{
    if (m_restoring)
        return;
    m_saveTimer.start();
}


void PlaybackService::prepareNextTrack()
{
    if (!m_player)
        return;
    const int next = m_index + 1;
    if (next < 0 || next >= m_queue.size()) {
        m_player->prepareNext(QString());
        return;
    }

    const PlaybackTrack nextTrack = m_queue.at(next);
    const quint64 token = ++m_nextToken;
    prepareTrack(nextTrack, [this, token](auto prepared, QString error) {
        if (token != m_nextToken)
            return;
        if (!prepared) {
            qInfo().noquote() << "[play] 下一首预载失败:" << error;
            return;
        }
        m_player->adoptNextPrepared(prepared->path, std::move(prepared->decoder),
                                    prepared->first);
    });
}

bool PlaybackService::playCurrent()
{
    if (!m_player)
        return false;

    const PlaybackTrack t = currentTrack();
    if (t.localId < 0 || t.key.isEmpty())
        return false;

    const quint64 token = ++m_loadToken;
    const QString firstPath = t.paths.value(0);
    const QString displayName = t.title.isEmpty() ? QFileInfo(firstPath).completeBaseName()
                                                  : t.title;

    m_player->pause();
    m_player->announceSource(firstPath, displayName, t.artist, t.coverUrl, t.durationMs);
    emit trackChanged(t.localId);
    emit queueChanged();

    prepareTrack(t, [this, token, displayName](auto prepared, QString error) {
        if (token != m_loadToken)
            return;
        if (!prepared) {
            qWarning().noquote() << "[play] 所有位置都打不开:" << displayName << error;
            const PlaybackTrack cur = currentTrack();
            m_pendingMissing = true;
            m_missingTrack = cur;
            emit notice(QStringLiteral("文件缺失：%1").arg(displayName));
            emit fileMissing(displayName, cur.origin && cur.origin->supportsPathRepair());
            return;
        }

        QString adoptError;
        if (!m_player->adoptPrepared(prepared->path, std::move(prepared->decoder),
                                     prepared->first, &adoptError)) {
            qWarning() << "[play] 接管失败:" << adoptError;
            return;
        }
        m_player->play();
        prepareNextTrack();
        emit queueChanged();
        saveSession(false);
    });
    return true;
}

void PlaybackService::prepareTrack(
    const PlaybackTrack &track,
    std::function<void(std::optional<DecoderFactory::PreparedSource>, QString)> done)
{
    const QStringList candidates = track.paths;
    if (candidates.isEmpty()) {
        done(std::nullopt, QStringLiteral("没有记录任何文件位置"));
        return;
    }

    QtConcurrent::run([this, track, candidates, done = std::move(done)]() mutable {
        QString error;
        auto prepared = DecoderFactory::prepareFromAny(candidates, &error);

        /* 写回路径顺序由来源接口负责：音乐库会重排路径表，独立歌单忽略。
           不管哪个来源，调用方都拿同一份结果。 */
        PlaybackOrigin *origin = track.origin;
        if (origin) {
            if (prepared)
                origin->reportPathAttempt(track, prepared->path, {});
            else
                origin->reportPathAttempt(track, {}, candidates);
        }

        const QString used = prepared ? prepared->path : QString();
        QMetaObject::invokeMethod(
            this,
            [this, track, used, prepared = std::move(prepared), error,
             done = std::move(done)]() mutable {
                if (!used.isEmpty() && !track.paths.isEmpty() && track.paths.first() != used) {
                    PlaybackTrack updated = track;
                    updated.paths.removeAll(used);
                    updated.paths.prepend(used);
                    replaceOriginTrack(track.origin, track.key, updated);
                }
                done(std::move(prepared), error);
            },
            Qt::QueuedConnection);
    });
}

void PlaybackService::playQueueAt(int row)
{
    if (row < 0 || row >= m_queue.size())
        return;
    m_index = row;
    playCurrent();
}

void PlaybackService::playNext()
{
    const int count = m_queue.size();
    if (count == 0)
        return;
    int next = m_index + 1;
    if (next >= count) {
        if (m_repeatMode == Shuffle) {
            const PlaybackTrack finished = m_queue.at(m_index);
            QVector<PlaybackTrack> q = m_queue;
            std::shuffle(q.begin(), q.end(), *QRandomGenerator::global());
            if (q.size() > 1 && finished.origin == q.first().origin && finished.key == q.first().key) {
                const int other = 1 + QRandomGenerator::global()->bounded(int(q.size()) - 1);
                q.swapItemsAt(0, other);
            }
            m_queueSource = q;
            m_queue = q;
            syncQueueModel();
        }
        next = 0;
    }
    m_index = next;
    playCurrent();
}

void PlaybackService::playPrevious()
{
    const int count = m_queue.size();
    if (count == 0 || !m_player)
        return;
    if (m_player->position() > EngineConfig::instance().playback.previousRestartThresholdMs) {
        m_player->seek(0);
        return;
    }
    int prev = m_index - 1;
    if (prev < 0)
        prev = count - 1;
    m_index = prev;
    playCurrent();
}

void PlaybackService::setRepeatMode(RepeatMode mode)
{
    if (m_repeatMode == mode)
        return;
    const bool enteringShuffle = (mode == Shuffle && m_repeatMode != Shuffle);
    m_repeatMode = mode;
    if (enteringShuffle && m_queue.size() > 1) {
        QVector<PlaybackTrack> q = shuffledWithFirst(m_queue, m_index);
        m_queueSource = q;
        m_queue = q;
        m_index = 0;
        syncQueueModel();
        prepareNextTrack();
        emit queueChanged();
    }
    emit repeatModeChanged();
    scheduleSave();
}

QString PlaybackService::repeatIcon() const
{
    switch (m_repeatMode) {
    case RepeatAll: return QStringLiteral("repeat");
    case RepeatOne: return QStringLiteral("repeatOne");
    case Shuffle:   return QStringLiteral("shuffle");
    }
    return QStringLiteral("repeat");
}

void PlaybackService::cycleRepeatMode()
{
    switch (m_repeatMode) {
    case RepeatAll: setRepeatMode(RepeatOne); break;
    case RepeatOne: setRepeatMode(Shuffle); break;
    case Shuffle:   setRepeatMode(RepeatAll); break;
    }
}


void PlaybackService::dropTracks(const PlaybackOrigin *origin, const QSet<qint64> &deletedIds)
{
    if (!origin || deletedIds.isEmpty())
        return;

    const QVector<PlaybackTrack> before = m_queue;
    QVector<PlaybackTrack> after;
    after.reserve(before.size());
    bool currentRemoved = false;
    int newIndex = -1;
    for (int i = 0; i < before.size(); ++i) {
        const bool gone = before.at(i).origin == origin && deletedIds.contains(before.at(i).localId);
        if (gone) {
            if (i == m_index)
                currentRemoved = true;
            continue;
        }
        if (i == m_index)
            newIndex = int(after.size());
        after.append(before.at(i));
    }
    if (after.size() == before.size())
        return;

    if (currentRemoved)
        newIndex = qMin(m_index, int(after.size()) - 1);
    else if (newIndex < 0)
        newIndex = qBound(-1, m_index, int(after.size()) - 1);

    m_queue = after;
    m_index = newIndex;

    QVector<PlaybackTrack> source;
    source.reserve(m_queueSource.size());
    for (const PlaybackTrack &t : m_queueSource) {
        if (!(t.origin == origin && deletedIds.contains(t.localId)))
            source.append(t);
    }
    m_queueSource = source;
    syncQueueModel();
    prepareNextTrack();
    emit queueChanged();
}

void PlaybackService::refreshOriginTracks(PlaybackOrigin *origin, const QVector<qint64> &localIds)
{
    if (!origin || localIds.isEmpty())
        return;
    const QVector<PlaybackTrack> fresh = origin->tracksForLocalIds(localIds);
    QHash<qint64, PlaybackTrack> byId;
    for (const PlaybackTrack &t : fresh)
        byId.insert(t.localId, t);
    if (byId.isEmpty())
        return;

    bool touchedCurrent = false;
    const qint64 curLocal = currentTrackId();
    for (PlaybackTrack &t : m_queue) {
        if (t.origin != origin)
            continue;
        const auto it = byId.constFind(t.localId);
        if (it == byId.constEnd())
            continue;
        if (localIds.contains(t.localId) && t.localId == curLocal)
            touchedCurrent = true;
        t = it.value();
    }
    for (PlaybackTrack &t : m_queueSource) {
        if (t.origin != origin)
            continue;
        const auto it = byId.constFind(t.localId);
        if (it != byId.constEnd())
            t = it.value();
    }
    syncQueueModel();
    emit queueChanged();

    if (touchedCurrent && m_player) {
        const PlaybackTrack cur = currentTrack();
        m_player->announceSource(cur.paths.value(0), cur.title, cur.artist, cur.coverUrl, cur.durationMs);
    }
}

void PlaybackService::replaceOriginTrack(PlaybackOrigin *origin, const QString &oldKey,
                                         const PlaybackTrack &updated)
{
    if (!origin || oldKey.isEmpty())
        return;
    bool changed = false;
    for (PlaybackTrack &t : m_queue) {
        if (t.origin == origin && t.key == oldKey) {
            t = updated;
            changed = true;
        }
    }
    for (PlaybackTrack &t : m_queueSource) {
        if (t.origin == origin && t.key == oldKey) {
            t = updated;
            changed = true;
        }
    }
    if (!changed)
        return;
    syncQueueModel();
    emit queueChanged();
}

void PlaybackService::removeFromQueue(int row)
{
    if (row < 0 || row >= m_queue.size() || !m_player)
        return;

    QVector<PlaybackTrack> q = m_queue;
    const bool removingCurrent = (row == m_index);
    const bool wasPlaying = m_player->isPlaying();
    q.removeAt(row);

    if (q.isEmpty()) {
        m_queueSource.clear();
        m_queue.clear();
        m_index = -1;
        m_pendingMissing = false;
        syncQueueModel();
        m_player->unload();
        prepareNextTrack();
        emit queueChanged();
        saveSession(false);
        return;
    }

    m_queueSource = q;
    m_queue = q;

    if (removingCurrent) {
        m_index = qBound(0, row, int(q.size()) - 1);
        const PlaybackTrack next = q.at(m_index);
        const quint64 token = ++m_loadToken;
        emit trackChanged(next.localId);
        if (next.origin) {
            prepareTrack(next, [this, token, wasPlaying, next](auto prepared, QString error) {
                if (token != m_loadToken)
                    return;
                if (!prepared) {
                    qWarning() << "[queue] 删除当前曲目后加载失败:" << error;
                    m_pendingMissing = true;
                    m_missingTrack = next;
                    emit fileMissing(next.title, next.origin && next.origin->supportsPathRepair());
                    return;
                }
                if (!m_player->adoptPrepared(prepared->path, std::move(prepared->decoder),
                                             prepared->first, &error)) {
                    qWarning() << "[queue] 删除当前曲目后接管失败:" << error;
                    return;
                }
                if (wasPlaying)
                    m_player->play();
            });
        }
    } else if (row < m_index) {
        --m_index;
    }

    syncQueueModel();
    prepareNextTrack();
    emit queueChanged();
    saveSession(false);
}

void PlaybackService::clearQueue()
{
    if (m_queue.isEmpty() || !m_player)
        return;
    m_player->stop();
    m_player->unload();
    m_queueSource.clear();
    m_queue.clear();
    m_index = -1;
    m_pendingMissing = false;
    syncQueueModel();
    prepareNextTrack();
    emit queueChanged();
    saveSession(false);
}

QVariantList PlaybackService::queueTrackIds() const
{
    QVariantList out;
    out.reserve(m_queue.size());
    for (const PlaybackTrack &t : m_queue)
        out.append(t.localId);
    return out;
}

void PlaybackService::enqueueNext(qint64 trackId)
{
    if (!m_origins)
        return;
    PlaybackOrigin *library = m_origins->originForId(QStringLiteral("library"));
    enqueueNextFrom(library, trackId);
}

void PlaybackService::enqueueNextFrom(PlaybackOrigin *origin, qint64 localId)
{
    if (!origin)
        return;
    const QVector<PlaybackTrack> got = origin->tracksForLocalIds({localId});
    if (got.isEmpty())
        return;
    const PlaybackTrack t = got.first();

    const PlaybackTrack current = currentTrack();
    if (!m_queue.isEmpty() && current.origin == t.origin && current.key == t.key)
        return;

    if (m_queue.isEmpty()) {
        m_queueSource = {t};
        m_queue = {t};
        m_index = 0;
        syncQueueModel();
        emit queueChanged();
        playCurrent();
        return;
    }

    QVector<PlaybackTrack> q = m_queue;
    int currentPos = m_index;
    for (int i = int(q.size()) - 1; i >= 0; --i) {
        if (q.at(i).origin == t.origin && q.at(i).key == t.key) {
            q.removeAt(i);
            if (i < currentPos)
                --currentPos;
        }
    }
    const int insertAt = qBound(0, currentPos + 1, int(q.size()));
    q.insert(insertAt, t);
    m_queueSource = q;
    m_queue = q;
    m_index = currentPos;
    syncQueueModel();
    prepareNextTrack();
    emit queueChanged();
}

void PlaybackService::pauseOnMissing()
{
    if (!m_pendingMissing)
        return;
    m_pendingMissing = false;
    if (m_player)
        m_player->pause();
    emit notice(QStringLiteral("已暂停"));
}

void PlaybackService::skipMissing()
{
    if (!m_pendingMissing)
        return;
    m_pendingMissing = false;
    if (m_queue.size() <= 1) {
        if (m_player)
            m_player->pause();
        emit notice(QStringLiteral("队列里没有其他曲目"));
        return;
    }
    playNext();
}

bool PlaybackService::chooseNewPathForMissing(const QUrl &file)
{
    if (!m_pendingMissing || !m_missingTrack.origin || !file.isLocalFile())
        return false;
    const QString newPath = QFileInfo(file.toLocalFile()).absoluteFilePath();
    PlaybackTrack updated;
    QString message;
    if (!m_missingTrack.origin->repairTrackPath(m_missingTrack, newPath, &updated, &message)) {
        emit notice(message.isEmpty() ? QStringLiteral("无法用这个文件修复条目") : message);
        return false;
    }
    m_pendingMissing = false;
    replaceOriginTrack(m_missingTrack.origin, m_missingTrack.key, updated);
    playCurrent();
    return true;
}


void PlaybackService::saveSession(bool includePosition)
{
    if (!m_player || m_restoring)
        return;

    QSettings s;
    s.beginGroup(QStringLiteral("session"));

    /* 每项存「来源标识 + 来源内的键」。音乐库的键是内容哈希，
       独立歌单的键是文件名；播放器只负责原样保存，不认识它们的含义。 */
    QStringList keys;
    QStringList origins;
    keys.reserve(m_queue.size());
    origins.reserve(m_queue.size());
    for (const PlaybackTrack &t : m_queue) {
        keys << t.key;
        origins << (t.origin ? t.origin->originId() : QString());
    }

    s.setValue(QStringLiteral("queue"), keys);
    s.setValue(QStringLiteral("queueOrigins"), origins);
    s.setValue(QStringLiteral("queueIndex"), m_index);
    s.setValue(QStringLiteral("volume"), double(m_player->volume()));
    s.setValue(QStringLiteral("repeatMode"), int(m_repeatMode));
    if (includePosition)
        s.setValue(QStringLiteral("positionMs"), m_player->position());
    else
        s.setValue(QStringLiteral("positionMs"), qint64(0));
    s.endGroup();
}

void PlaybackService::restoreSession()
{
    if (!m_player)
        return;

    m_restoring = true;
    QSettings s;
    s.beginGroup(QStringLiteral("session"));
    m_player->setVolume(qreal(s.value(QStringLiteral("volume"), 1.0).toDouble()));

    const QStringList keys = s.value(QStringLiteral("queue")).toStringList();
    QStringList origins = s.value(QStringLiteral("queueOrigins")).toStringList();
    const int savedIndex = s.value(QStringLiteral("queueIndex"), -1).toInt();
    const qint64 savedPos = s.value(QStringLiteral("positionMs"), 0).toLongLong();
    s.endGroup();

    qInfo().noquote() << "[session] 恢复队列" << keys.size() << "项，索引" << savedIndex;
    if (keys.isEmpty()) {
        m_restoring = false;
        return;
    }

    /* 旧存档没有来源列表，全部是音乐库的内容哈希 */
    while (origins.size() < keys.size())
        origins << QStringLiteral("library");

    QVector<PlaybackTrack> queue;
    queue.reserve(keys.size());
    int newIndex = 0;
    for (int i = 0; i < keys.size(); ++i) {
        PlaybackOrigin *origin = m_origins ? m_origins->originForId(origins.at(i)) : nullptr;
        if (!origin)
            continue;
        const QVector<PlaybackTrack> got = origin->tracksForKeys({keys.at(i)});
        if (got.isEmpty())
            continue;
        if (i <= savedIndex)
            newIndex = int(queue.size());
        queue.append(got.first());
    }
    qInfo().noquote() << "[session] 有效曲目" << queue.size() << "首，将加载" << newIndex;

    if (queue.isEmpty()) {
        m_restoring = false;
        return;
    }

    m_queueSource = queue;
    m_queue = queue;
    m_index = qBound(0, newIndex, int(queue.size()) - 1);
    syncQueueModel();
    emit queueChanged();
    m_restoring = false;

    const PlaybackTrack current = m_queue.at(m_index);
    const quint64 token = ++m_loadToken;
    m_player->announceSource(
        current.paths.value(0),
        current.title.isEmpty() ? QFileInfo(current.paths.value(0)).completeBaseName() : current.title,
        current.artist, current.coverUrl, current.durationMs);
    emit trackChanged(current.localId);

    prepareTrack(current, [this, token, savedPos, current](auto prepared, QString error) {
        if (token != m_loadToken)
            return;
        if (!prepared) {
            qWarning() << "[session] 恢复曲目失败:" << error;
            m_pendingMissing = true;
            m_missingTrack = current;
            emit fileMissing(current.title, current.origin && current.origin->supportsPathRepair());
            return;
        }
        QString adoptError;
        if (!m_player->adoptPrepared(prepared->path, std::move(prepared->decoder),
                                     prepared->first, &adoptError)) {
            qWarning() << "[session] 接管失败:" << adoptError;
            return;
        }
        emit trackChanged(currentTrackId());
        if (savedPos > 0)
            m_player->seek(savedPos);
    });
}

void PlaybackService::clearQueueForOrigin(const PlaybackOrigin *origin)
{
    bool has = false;
    for (const PlaybackTrack &t : m_queue) {
        if (t.origin == origin) {
            has = true;
            break;
        }
    }
    if (!has)
        return;
    clearQueue();
}
