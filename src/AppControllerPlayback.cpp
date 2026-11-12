#include "AppController.h"
#include "AppControllerInternal.h"
#include "audio/AudioPlayer.h"
#include "plugin/BuiltinFormatPlugins.h"
#include "plugin/FormatPluginRegistry.h"
#include "plugin/DecoderFactory.h"
#include "core/EngineConfig.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QHash>
#include <QPair>
#include <QRegularExpression>

#include <algorithm>

#include <QtConcurrent/QtConcurrentMap>
#include <QtConcurrent/QtConcurrentRun>
#include <QFutureWatcher>

#include <QCoreApplication>
#include <QStandardPaths>
#include <QDir>
#include <QFileInfo>
#include <QDirIterator>
#include <QVariantMap>
#include <QRandomGenerator>
#include <QSettings>
#include <QUrl>
#include <QDebug>
#include <QImage>
#include <QBuffer>
#include <QFile>
#include <QCryptographicHash>
#include <QStringDecoder>

using namespace AppControllerDetail;

/* ---------------------------------------------------------------- 播放队列 */

qint64 AppController::currentTrackId() const
{
    if (m_queueIndex < 0 || m_queueIndex >= m_queueModel.count())
        return -1;
    return m_queueModel.trackAt(m_queueIndex).id;
}

bool AppController::startQueue(const QVector<TrackRecord> &tracks, int row)
{
    if (tracks.isEmpty())
        return false;
    m_queueSource = tracks;
    m_queueModel.setTracks(tracks);
    m_queueIndex = qBound(0, row, int(tracks.size()) - 1);
    emit queueChanged();
    return playQueueItem();
}

void AppController::prepareNextTrack()
{
    const int next = m_queueIndex + 1;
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

bool AppController::playQueueItem()
{
    const TrackRecord t = m_queueModel.trackAt(m_queueIndex);
    if (t.id <= 0)
        return false;

    const QString path = t.path;
    const quint64 token = ++m_loadToken;

    /* 先停掉当前输出，避免加载期间还在播上一首 */
    m_player->pause();

    /* 队列已经切到这首了，界面立刻跟上：高亮、标题、封面、时长都先到位，
       不必等后台把音色库解析完。 */
    m_player->announceSource(
        t.path,
        t.title.isEmpty() ? QFileInfo(t.path).completeBaseName() : t.title,
        t.artist,
        coverUrlOf(t),
        t.durationMs);
    loadLyricsFor(t.id);
    applyQueueGain();
    emit queueChanged();

    /* 打开文件、解析音色库这些重活都在后台做，界面线程只负责接管结果 */
    QtConcurrent::run([this, path, token] {
        auto decoder = DecoderFactory::create(path);
        QString error;
        AudioFrame first;
        bool ok = false;
        if (decoder && decoder->open(path, &error) && decoder->readFrame(first))
            ok = true;

        QMetaObject::invokeMethod(
            this,
            [this, path, token, decoder = std::move(decoder), first, ok, error]() mutable {
                if (token != m_loadToken)
                    return;   // 已被更新的播放请求取代

                if (!ok) {
                    qWarning() << "[play] 无法加载:" << path << error;
                    return;
                }

                QString adoptError;
                if (!m_player->adoptPrepared(path, std::move(decoder), first, &adoptError)) {
                    qWarning() << "[play] 接管失败:" << adoptError;
                    return;
                }

                m_player->play();
                prepareNextTrack();
                emit queueChanged();

                /* 每次切歌落一次快照，异常退出也不会丢队列与播放位置 */
                saveSessionState(false);
            },
            Qt::QueuedConnection);
    });

    return true;
}

bool AppController::playLibraryTrack(int row)
{
    /* 从音乐库直接播，不属于任何歌单的均衡 */
    m_queuePlaylistId = -1;
    m_playlistGains.clear();
    return startQueue(m_libraryModel.tracks(), row);
}

void AppController::playPlaylistTrack(int row)
{
    /* 记下来源歌单：均衡的增益就挂在这一层，之后切歌都要用 */
    m_queuePlaylistId = m_currentPlaylistId;
    m_playlistGains = (m_queuePlaylistId > 0 && m_db.loudnessOf(m_queuePlaylistId).enabled)
                          ? m_db.gainsOf(m_queuePlaylistId)
                          : QHash<qint64, double>();
    startQueue(m_playlistModel_tracks.tracks(), row);
}

void AppController::playQueueAt(int row)
{
    if (row < 0 || row >= m_queueModel.count())
        return;
    m_queueIndex = row;
    playQueueItem();
}

void AppController::playNext()
{
    const int count = m_queueModel.count();
    if (count == 0)
        return;

    int next = m_queueIndex + 1;

    if (next >= count) {
        if (m_repeatMode == Shuffle) {
            /* 一轮放完，重新洗牌。要避免新一轮首位正好是刚结束的那首，
               否则听起来像是重复播放。 */
            const TrackRecord finished = m_queueModel.trackAt(m_queueIndex);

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

    m_queueIndex = next;
    playQueueItem();
}

void AppController::playPrevious()
{
    const int count = m_queueModel.count();
    if (count == 0)
        return;

    /* 已播放超过阈值时，先回到本曲开头 */
    if (m_player->position() > EngineConfig::instance().playback.previousRestartThresholdMs) {
        m_player->seek(0);
        return;
    }

    int prev = m_queueIndex - 1;
    if (prev < 0)
        prev = count - 1;
    m_queueIndex = prev;
    playQueueItem();
}

void AppController::setRepeatMode(RepeatMode mode)
{
    if (m_repeatMode == mode)
        return;

    const bool enteringShuffle = (mode == Shuffle && m_repeatMode != Shuffle);
    m_repeatMode = mode;

    /* 进入随机：把实际队列打乱，当前曲目留在首位。
       之后所有编辑（含"下一首播放"）都作用于这份顺序，才会真正生效。 */
    if (enteringShuffle && m_queueModel.count() > 1) {
        QVector<TrackRecord> q = m_queueModel.tracks();
        const TrackRecord current = m_queueModel.trackAt(m_queueIndex);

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
        m_queueIndex = 0;

        prepareNextTrack();
        emit queueChanged();
    }

    emit repeatModeChanged();
}

QString AppController::repeatIcon() const
{
    switch (m_repeatMode) {
    case RepeatAll: return QStringLiteral("repeat");
    case RepeatOne: return QStringLiteral("repeatOne");
    case Shuffle:   return QStringLiteral("shuffle");
    }
    return QStringLiteral("repeat");
}

void AppController::cycleRepeatMode()
{
    switch (m_repeatMode) {
    case RepeatAll: setRepeatMode(RepeatOne); break;
    case RepeatOne: setRepeatMode(Shuffle); break;
    case Shuffle:   setRepeatMode(RepeatAll); break;
    }
}

void AppController::dropFromQueue(const QSet<qint64> &deletedIds)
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
            if (i == m_queueIndex)
                currentRemoved = true;
            continue;
        }
        /* 记下当前曲目移除后落到了第几位 */
        if (i == m_queueIndex)
            newIndex = int(after.size());
        after.append(before.at(i));
    }

    if (after.size() == before.size())
        return;                 // 队列里本来就没有这些曲目，不必惊动播放

    if (currentRemoved)
        newIndex = qMin(m_queueIndex, int(after.size()) - 1);
    else if (newIndex < 0)
        newIndex = qBound(-1, m_queueIndex, int(after.size()) - 1);

    m_queueModel.setTracks(after);
    m_queueIndex = newIndex;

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

void AppController::removeFromQueue(int row)
{
    if (row < 0 || row >= m_queueModel.count())
        return;

    QVector<TrackRecord> q = m_queueModel.tracks();
    const bool removingCurrent = (row == m_queueIndex);

    /* 删除前的播放状态，切歌后原样还原 */
    const bool wasPlaying = m_player->isPlaying();

    q.removeAt(row);

    if (q.isEmpty()) {
        m_queueSource.clear();
        m_queueModel.setTracks({});
        m_queueIndex = -1;
        m_player->unload();
        prepareNextTrack();
        emit queueChanged();
        saveSessionState(false);
        return;
    }

    m_queueSource = q;
    m_queueModel.setTracks(q);

    if (removingCurrent) {
        /* 下一首顶到当前位置；若删的是末尾，则回退到新的末尾 */
        m_queueIndex = qBound(0, row, int(q.size()) - 1);

        QString error;
        if (m_player->load(q.at(m_queueIndex).path, &error)) {
            if (wasPlaying)
                m_player->play();       // 原先在播就继续播，否则保持暂停
        } else {
            qWarning() << "[queue] 删除当前曲目后加载失败:" << error;
        }
    } else if (row < m_queueIndex) {
        --m_queueIndex;
    }

    prepareNextTrack();
    emit queueChanged();
    saveSessionState(false);
}

void AppController::clearQueue()
{
    if (m_queueModel.count() == 0)
        return;

    /* 先把声音停掉再拆队列：否则解码器还在往输出里塞数据，
       队列已经空了，回调里取不到当前曲目 */
    m_player->stop();
    m_player->unload();

    m_queueSource.clear();
    m_queueModel.setTracks({});
    m_queueIndex = -1;
    m_queuePlaylistId = -1;
    m_playlistGains.clear();

    prepareNextTrack();
    emit queueChanged();
    saveSessionState(false);
}

void AppController::enqueueNext(qint64 trackId)
{
    const TrackRecord t = m_db.track(trackId);
    if (t.id <= 0)
        return;

    /* 对当前正在播放的曲目无意义 */
    const TrackRecord current = m_queueModel.trackAt(m_queueIndex);
    if (current.id == trackId)
        return;

    /* 队列为空时直接作为首项 */
    if (m_queueModel.count() == 0) {
        m_queueSource = {t};
        m_queueModel.setTracks(m_queueSource);
        m_queueIndex = 0;
        emit queueChanged();
        playQueueItem();
        return;
    }

    QVector<TrackRecord> q = m_queueModel.tracks();
    int currentPos = m_queueIndex;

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
    m_queueIndex = currentPos;

    prepareNextTrack();
    emit queueChanged();
}
