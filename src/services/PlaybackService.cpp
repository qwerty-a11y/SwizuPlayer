#include "PlaybackService.h"
#include "AppControllerInternal.h"

#include "core/EngineConfig.h"
#include "library/LibraryDatabase.h"
#include "plugin/DecoderFactory.h"

#include <QDebug>
#include <QFileInfo>
#include <QSettings>
#include <QRandomGenerator>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

namespace {
constexpr int kSaveDebounceMs = 400;
}

PlaybackService::PlaybackService(LibraryDatabase *db, QObject *parent)
    : QObject(parent)
    , m_db(db)
{
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(kSaveDebounceMs);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { saveSession(false); });
}

qint64 PlaybackService::currentTrackId() const
{
    if (m_index < 0 || m_index >= m_queueModel.count())
        return -1;
    return m_queueModel.trackAt(m_index).id;
}

bool PlaybackService::start(const QVector<TrackRecord> &tracks, int row)
{
    if (tracks.isEmpty())
        return false;

    m_queueSource = tracks;
    m_queueModel.setTracks(tracks);
    m_index = qBound(0, row, int(tracks.size()) - 1);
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
    const QString path = (next >= 0 && next < m_queueModel.count())
                             ? m_queueModel.trackAt(next).path
                             : QString();

    if (path.isEmpty()) {
        m_player->prepareNext(QString());
        return;
    }

    const quint64 token = ++m_nextToken;

    /* 预载同样要解析音色库，不能占着界面线程 */
    QtConcurrent::run([this, path, token] {
        auto decoder = DecoderFactory::create(path);
        QString error;
        AudioFrame first;
        if (!decoder || !decoder->open(path, &error) || !decoder->readFrame(first))
            return;

        QMetaObject::invokeMethod(
            this,
            [this, path, token, decoder = std::move(decoder), first]() mutable {
                if (token != m_nextToken)
                    return;
                m_player->adoptNextPrepared(path, std::move(decoder), first);
            },
            Qt::QueuedConnection);
    });
}

bool PlaybackService::playCurrent()
{
    if (!m_player)
        return false;

    const TrackRecord t = m_queueModel.trackAt(m_index);
    if (t.id <= 0)
        return false;

    const quint64 token = ++m_loadToken;
    const QString displayName = t.title.isEmpty() ? QFileInfo(t.path).completeBaseName()
                                                  : t.title;

    /* 这首音乐可能记着好几个存放位置。挑哪个能读，是播放准备的一部分，
       交给解码器工厂去做——它本来就是「按类型创建解码器」的唯一入口，
       多条路径只是让它在失败时换一个再问一次。

       候选顺序先从库里取好：数据库只能在主线程碰。 */
    const QStringList candidates = pathCandidates(t.id);

    /* 先停掉当前输出，避免加载期间还在播上一首 */
    m_player->pause();

    /* 队列已经切到这首了，界面立刻跟上：标题、封面、时长先到位。
       路径暂用库里记的首选，真正用上哪个要等后台试完再补正。 */
    m_player->announceSource(
        t.path,
        displayName,
        t.artist,
        AppControllerDetail::coverUrlOf(t),
        t.durationMs);
    emit trackChanged(t.id);
    emit queueChanged();

    /* 打开文件、解析音色库这些重活都在后台做，界面线程只负责接管结果 */
    QtConcurrent::run([this, trackId = t.id, candidates, token] {
        QString error;
        auto prepared = DecoderFactory::prepareFromAny(candidates, &error);

        QMetaObject::invokeMethod(
            this,
            [this, trackId, candidates, token, prepared = std::move(prepared),
             error]() mutable {
                if (token != m_loadToken)
                    return;   // 已被更新的播放请求取代

                if (!prepared) {
                    /* 一个都打不开：把试过的挪到末尾，下次仍从头试 */
                    m_db->reorderTrackPaths(trackId, {}, candidates);

                    const TrackRecord rec = m_db->track(trackId);
                    const QString name = rec.title.isEmpty()
                                             ? QFileInfo(rec.path).completeBaseName()
                                             : rec.title;
                    qWarning().noquote() << "[play] 所有位置都打不开:" << name << error;
                    emit notice(QStringLiteral("文件缺失：%1").arg(name));
                    return;
                }

                /* 换过位置就把它提为首选，并把队列快照同步——
                   那一行的高亮比的是路径。 */
                if (prepared->path != candidates.first()) {
                    QStringList missed = candidates;
                    missed.removeAll(prepared->path);
                    if (m_db->reorderTrackPaths(trackId, prepared->path, missed))
                        patchPaths({ { trackId, prepared->path } });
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

                /* 每次切歌落一次快照，异常退出也不会丢队列与播放位置 */
                saveSession(false);
            },
            Qt::QueuedConnection);
    });

    return true;
}

QStringList PlaybackService::pathCandidates(qint64 trackId) const
{
    QStringList paths = m_db->trackPaths(trackId);
    if (paths.isEmpty()) {
        const TrackRecord rec = m_db->track(trackId);
        if (!rec.path.isEmpty())
            paths << rec.path;
    }
    return paths;
}

void PlaybackService::playQueueAt(int row)
{
    if (row < 0 || row >= m_queueModel.count())
        return;
    m_index = row;
    playCurrent();
}

void PlaybackService::playNext()
{
    const int count = m_queueModel.count();
    if (count == 0)
        return;

    int next = m_index + 1;

    if (next >= count) {
        if (m_repeatMode == Shuffle) {
            /* 一轮放完，重新洗牌。要避免新一轮首位正好是刚结束的那首，
               否则听起来像是重复播放。 */
            const TrackRecord finished = m_queueModel.trackAt(m_index);

            QVector<TrackRecord> q = m_queueModel.tracks();
            std::shuffle(q.begin(), q.end(), *QRandomGenerator::global());

            if (q.size() > 1 && finished.id > 0 && q.first().id == finished.id) {
                const int other = 1 + QRandomGenerator::global()->bounded(int(q.size()) - 1);
                q.swapItemsAt(0, other);
            }

            m_queueSource = q;
            m_queueModel.setTracks(q);
        }
        next = 0;
    }

    m_index = next;
    playCurrent();
}

void PlaybackService::playPrevious()
{
    const int count = m_queueModel.count();
    if (count == 0 || !m_player)
        return;

    /* 已播放超过阈值时，先回到本曲开头 */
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

    /* 进入随机：把实际队列打乱，当前曲目留在首位。
       之后所有编辑（含"下一首播放"）都作用于这份顺序，才会真正生效。 */
    if (enteringShuffle && m_queueModel.count() > 1) {
        QVector<TrackRecord> q = m_queueModel.tracks();
        const TrackRecord current = m_queueModel.trackAt(m_index);

        std::shuffle(q.begin(), q.end(), *QRandomGenerator::global());

        if (current.id > 0) {
            for (int i = 0; i < q.size(); ++i) {
                if (q[i].id == current.id) {
                    q.move(i, 0);
                    break;
                }
            }
        }

        m_queueSource = q;
        m_queueModel.setTracks(q);
        m_index = 0;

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

void PlaybackService::dropTracks(const QSet<qint64> &deletedIds)
{
    if (deletedIds.isEmpty())
        return;

    const QVector<TrackRecord> before = m_queueModel.tracks();

    QVector<TrackRecord> after;
    after.reserve(before.size());

    bool currentRemoved = false;
    int newIndex = -1;

    for (int i = 0; i < before.size(); ++i) {
        if (deletedIds.contains(before.at(i).id)) {
            if (i == m_index)
                currentRemoved = true;
            continue;
        }
        /* 记下当前曲目移除后落到了第几位 */
        if (i == m_index)
            newIndex = int(after.size());
        after.append(before.at(i));
    }

    if (after.size() == before.size())
        return;                 // 队列里本来就没有这些曲目，不必惊动播放

    if (currentRemoved)
        newIndex = qMin(m_index, int(after.size()) - 1);
    else if (newIndex < 0)
        newIndex = qBound(-1, m_index, int(after.size()) - 1);

    m_queueModel.setTracks(after);
    m_index = newIndex;

    /* 随机播放的原始顺序也要跟着瘦身，否则切回列表模式会捞回已删条目 */
    QVector<TrackRecord> source;
    source.reserve(m_queueSource.size());
    for (const TrackRecord &t : m_queueSource) {
        if (!deletedIds.contains(t.id))
            source.append(t);
    }
    m_queueSource = source;

    /* 预载的是下一首，队列一动它就可能失效 */
    prepareNextTrack();

    emit queueChanged();
}

void PlaybackService::patchPaths(const QHash<qint64, QString> &repathed)
{
    if (repathed.isEmpty())
        return;

    /* 队列存的是曲目快照。换了可用路径之后，快照里的 path 若不同步，
       「当前播放」那一行的高亮就对不上——它比的是路径。 */
    QVector<TrackRecord> q = m_queueModel.tracks();
    bool touched = false;
    for (TrackRecord &t : q) {
        const auto it = repathed.constFind(t.id);
        if (it == repathed.constEnd() || t.path == it.value())
            continue;
        t.path = it.value();
        touched = true;
    }
    if (!touched)
        return;

    m_queueModel.setTracks(q);
    emit queueChanged();
}

void PlaybackService::patchHashes(const QHash<qint64, QString> &rehashed)
{
    if (rehashed.isEmpty())
        return;

    /* 队列里存的是曲目快照，哈希变了封面还指着旧地址 */
    QVector<TrackRecord> q = m_queueModel.tracks();
    bool touched = false;
    for (TrackRecord &t : q) {
        const auto it = rehashed.constFind(t.id);
        if (it == rehashed.constEnd())
            continue;
        t.contentHash = it.value();
        touched = true;
    }
    if (!touched)
        return;

    m_queueModel.setTracks(q);
    for (TrackRecord &t : m_queueSource) {
        const auto it = rehashed.constFind(t.id);
        if (it != rehashed.constEnd())
            t.contentHash = it.value();
    }
    emit queueChanged();

    /* 正在播的那首如果换了身份，把封面地址重新告诉播放器 */
    const qint64 currentId = currentTrackId();
    if (currentId > 0 && rehashed.contains(currentId) && m_player) {
        const TrackRecord t = m_db->track(currentId);
        m_player->announceSource(
            t.path,
            t.title.isEmpty() ? QFileInfo(t.path).completeBaseName() : t.title,
            t.artist,
            AppControllerDetail::coverUrlOf(t),
            t.durationMs);
    }
}

void PlaybackService::removeFromQueue(int row)
{
    if (row < 0 || row >= m_queueModel.count() || !m_player)
        return;

    QVector<TrackRecord> q = m_queueModel.tracks();
    const bool removingCurrent = (row == m_index);

    /* 删除前的播放状态，切歌后原样还原 */
    const bool wasPlaying = m_player->isPlaying();

    q.removeAt(row);

    if (q.isEmpty()) {
        m_queueSource.clear();
        m_queueModel.setTracks({});
        m_index = -1;
        m_player->unload();
        prepareNextTrack();
        emit queueChanged();
        saveSession(false);
        return;
    }

    m_queueSource = q;
    m_queueModel.setTracks(q);

    if (removingCurrent) {
        /* 下一首顶到当前位置；若删的是末尾，则回退到新的末尾 */
        m_index = qBound(0, row, int(q.size()) - 1);

        const TrackRecord next = q.at(m_index);
        QString error;
        auto prepared = DecoderFactory::prepareFromAny(pathCandidates(next.id), &error);
        if (prepared
            && m_player->adoptPrepared(prepared->path, std::move(prepared->decoder),
                                       prepared->first, &error)) {
            if (wasPlaying)
                m_player->play();       // 原先在播就继续播，否则保持暂停
        } else {
            qWarning() << "[queue] 删除当前曲目后加载失败:" << error;
        }
    } else if (row < m_index) {
        --m_index;
    }

    prepareNextTrack();
    emit queueChanged();
    saveSession(false);
}

void PlaybackService::clearQueue()
{
    if (m_queueModel.count() == 0 || !m_player)
        return;

    /* 先把声音停掉再拆队列：否则解码器还在往输出里塞数据，
       队列已经空了，回调里取不到当前曲目 */
    m_player->stop();
    m_player->unload();

    m_queueSource.clear();
    m_queueModel.setTracks({});
    m_index = -1;

    prepareNextTrack();
    emit queueChanged();
    saveSession(false);
}

QVariantList PlaybackService::queueTrackIds() const
{
    QVariantList out;
    out.reserve(m_queueModel.count());
    for (const TrackRecord &t : m_queueModel.tracks())
        out.append(t.id);
    return out;
}

void PlaybackService::enqueueNext(qint64 trackId)
{
    const TrackRecord t = m_db->track(trackId);
    if (t.id <= 0)
        return;

    /* 对当前正在播放的曲目无意义 */
    const TrackRecord current = m_queueModel.trackAt(m_index);
    if (current.id == trackId)
        return;

    /* 队列为空时直接作为首项 */
    if (m_queueModel.count() == 0) {
        m_queueSource = {t};
        m_queueModel.setTracks(m_queueSource);
        m_index = 0;
        emit queueChanged();
        playCurrent();
        return;
    }

    QVector<TrackRecord> q = m_queueModel.tracks();
    int currentPos = m_index;

    /* 去重：已存在则先摘掉原位置，后续歌曲自然顺延 */
    for (int i = int(q.size()) - 1; i >= 0; --i) {
        if (q.at(i).id == trackId) {
            q.removeAt(i);
            if (i < currentPos)
                --currentPos;
        }
    }

    const int insertAt = qBound(0, currentPos + 1, int(q.size()));
    q.insert(insertAt, t);

    m_queueSource = q;
    m_queueModel.setTracks(q);
    m_index = currentPos;

    prepareNextTrack();
    emit queueChanged();
}

void PlaybackService::saveSession(bool includePosition)
{
    /* 读档途中禁止回写：此时队列尚未建好，写出去就是空存档 */
    if (!m_player || m_restoring)
        return;

    QSettings s;
    s.beginGroup(QStringLiteral("session"));

    QStringList paths;
    const auto tracks = m_queueModel.tracks();
    paths.reserve(tracks.size());
    for (const TrackRecord &t : tracks)
        paths << t.path;

    s.setValue(QStringLiteral("queue"), paths);
    s.setValue(QStringLiteral("queueIndex"), m_index);
    s.setValue(QStringLiteral("volume"), double(m_player->volume()));
    s.setValue(QStringLiteral("repeatMode"), int(m_repeatMode));

    if (includePosition)
        s.setValue(QStringLiteral("positionMs"), m_player->position());
    else
        s.setValue(QStringLiteral("positionMs"), qint64(0));   // 切歌快照：进度作废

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

    const QStringList paths = s.value(QStringLiteral("queue")).toStringList();
    const int savedIndex = s.value(QStringLiteral("queueIndex"), -1).toInt();
    const qint64 savedPos = s.value(QStringLiteral("positionMs"), 0).toLongLong();
    s.endGroup();

    qInfo().noquote() << "[session] 恢复队列" << paths.size() << "项，索引" << savedIndex;

    if (paths.isEmpty()) {
        m_restoring = false;
        return;
    }

    /* 重建队列：曲目可能已被删除或被移动，按路径逐个校验 */
    QVector<TrackRecord> queue;
    queue.reserve(paths.size());
    int newIndex = 0;
    for (int i = 0; i < paths.size(); ++i) {
        const TrackRecord t = m_db->trackByPath(paths.at(i));
        if (t.id <= 0)
            continue;
        if (i <= savedIndex)
            newIndex = int(queue.size());
        queue.append(t);
    }

    qInfo().noquote() << "[session] 有效曲目" << queue.size() << "首，将加载" << newIndex;

    if (queue.isEmpty()) {
        m_restoring = false;
        return;
    }

    m_queueSource = queue;
    m_queueModel.setTracks(queue);
    m_index = qBound(0, newIndex, int(queue.size()) - 1);
    emit queueChanged();
    m_restoring = false;

    /* 载入但不自动播放，进度恢复到上次位置。

       这里同样不能同步加载：启动瞬间界面还没画出来，解析音色库会把
       窗口冻住。放到后台准备，准备好再接管。 */
    const TrackRecord current = queue.at(m_index);
    const QString path = current.path;
    const QStringList candidates = pathCandidates(current.id);
    const quint64 token = ++m_loadToken;

    /* 标题、封面这些立刻到位，不必等音色库解析完 */
    m_player->announceSource(
        current.path,
        current.title.isEmpty() ? QFileInfo(current.path).completeBaseName() : current.title,
        current.artist,
        AppControllerDetail::coverUrlOf(current),
        current.durationMs);
    emit trackChanged(current.id);

    QtConcurrent::run([this, candidates, token, savedPos] {
        QString error;
        auto prepared = DecoderFactory::prepareFromAny(candidates, &error);
        if (!prepared) {
            qWarning() << "[session] 恢复曲目失败:" << error;
            return;
        }

        QMetaObject::invokeMethod(
            this,
            [this, token, savedPos, prepared = std::move(prepared)]() mutable {
                if (token != m_loadToken)
                    return;
                QString adoptError;
                if (!m_player->adoptPrepared(prepared->path, std::move(prepared->decoder),
                                             prepared->first, &adoptError)) {
                    qWarning() << "[session] 接管失败:" << adoptError;
                    return;
                }
                /* 恢复后按当前曲目重新取一次增益 */
                emit trackChanged(currentTrackId());
                if (savedPos > 0)
                    m_player->seek(savedPos);
            },
            Qt::QueuedConnection);
    });
}
