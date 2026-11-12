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

/* ---------------------------------------------------------------- 歌单与曲目 */

void AppController::reloadPlaylists()
{
    m_playlistModel.setPlaylists(m_db.playlists());
    if (m_currentPlaylistId > 0)
        m_playlistModel_tracks.setTracks(m_db.playlistTracks(m_currentPlaylistId));
    emit currentPlaylistChanged();
}

void AppController::movePlaylistTrack(int from, int to)
{
    if (m_currentPlaylistId <= 0 || from == to)
        return;

    const QVector<TrackRecord> before = m_playlistModel_tracks.tracks();
    if (from < 0 || to < 0 || from >= before.size() || to >= before.size())
        return;

    /* 库里的 position 是唯一的顺序来源，整份写回最省事：
       一次事务，不用关心中间态。 */
    QVector<TrackRecord> after = before;
    after.move(from, to);

    QVector<qint64> ids;
    ids.reserve(after.size());
    for (const TrackRecord &t : after)
        ids.append(t.id);

    if (!m_db.reorderPlaylistItems(m_currentPlaylistId, ids))
        return;

    /* 界面上只挪这一行。模型发 beginMoveRows，视图据此重排，
       滚动位置不受影响。 */
    m_playlistModel_tracks.moveTrack(from, to);
}

qint64 AppController::createPlaylist(const QString &name)
{
    QString error;
    const qint64 id = m_db.createPlaylist(name.isEmpty() ? QStringLiteral("新建歌单") : name, &error);
    reloadPlaylists();
    return id;
}

QString AppController::currentPlaylistCover() const
{
    if (m_currentPlaylistId <= 0)
        return QStringLiteral("covers/cover_placeholder.png");

    const PlaylistRecord p = m_db.playlist(m_currentPlaylistId);
    if (p.coverHash.isEmpty())
        return QStringLiteral("covers/cover_placeholder.png");
    return QStringLiteral("image://swizu-cover/") + p.coverHash;
}

void AppController::removeTrackFromPlaylist(qint64 playlistId, qint64 trackId)
{
    if (!m_db.removeTrackFromPlaylist(playlistId, trackId))
        return;

    /* 从"我喜欢的音乐"移出时同步收藏标记 */
    if (playlistId == m_likedPlaylistId)
        m_db.setLiked(trackId, false);

    reloadLibrary();
    reloadPlaylists();
    if (m_currentPlaylistId == playlistId)
        m_playlistModel_tracks.setTracks(m_db.playlistTracks(playlistId));
}

void AppController::renamePlaylist(qint64 playlistId, const QString &name)
{
    if (m_db.renamePlaylist(playlistId, name)) {
        if (m_currentPlaylistId == playlistId)
            m_currentPlaylistName = name;
        reloadPlaylists();
        emit currentPlaylistChanged();
    }
}

void AppController::deletePlaylist(qint64 playlistId)
{
    if (!m_db.removePlaylist(playlistId))
        return;
    if (m_currentPlaylistId == playlistId) {
        m_currentPlaylistId = -1;
        m_currentPlaylistName.clear();
        m_currentPlaylistIsSystem = false;
        m_playlistModel_tracks.setTracks({});
    }
    reloadPlaylists();
    emit currentPlaylistChanged();
}

void AppController::openPlaylist(qint64 playlistId)
{
    m_currentPlaylistId = playlistId;
    const PlaylistRecord p = m_db.playlist(playlistId);
    m_currentPlaylistName = p.name;
    m_currentPlaylistIsSystem = p.isSystem;
    m_playlistModel_tracks.setTracks(m_db.playlistTracks(playlistId));
    emit currentPlaylistChanged();
}

QVariantMap AppController::trackMeta(qint64 trackId) const
{
    const TrackRecord t = m_db.track(trackId);
    QVariantMap m;
    m.insert(QStringLiteral("id"), t.id);
    m.insert(QStringLiteral("path"), t.path);
    m.insert(QStringLiteral("title"), t.title);
    m.insert(QStringLiteral("artist"), t.artist);
    m.insert(QStringLiteral("album"), t.album);
    /* 容器名由格式自己给出，已经是可以直接显示的形式，主程序不再二次翻译 */
    m.insert(QStringLiteral("container"), t.container);
    m.insert(QStringLiteral("codec"), t.codec);
    m.insert(QStringLiteral("sampleRate"), t.sampleRate);
    m.insert(QStringLiteral("bitDepth"), t.bitDepth);
    m.insert(QStringLiteral("durationMs"), t.durationMs);
    return m;
}

bool AppController::updateTrackMeta(qint64 trackId, const QString &title,
                                    const QString &artist, const QString &album)
{
    TrackRecord t = m_db.track(trackId);
    if (t.id <= 0)
        return false;

    t.title = title;
    t.artist = artist;
    t.album = album;

    const bool ok = m_db.updateTrackMetadata(trackId, t);
    if (ok)
        reloadLibrary();
    return ok;
}

bool AppController::updateTrackCover(qint64 trackId, const QUrl &imageUrl)
{
    const TrackRecord t = m_db.track(trackId);
    if (t.id <= 0 || t.contentHash.isEmpty() || !imageUrl.isLocalFile())
        return false;

    QFile file(imageUrl.toLocalFile());
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray raw = file.readAll();
    file.close();

    QImage cover;
    if (!cover.loadFromData(raw))
        return false;

    const bool ok = m_db.saveCover(t.contentHash, raw, QStringLiteral("jpg"));
    if (ok)
        reloadLibrary();
    return ok;
}

int AppController::removeTracks(const QVariantList &trackIds)
{
    int removed = 0;
    QSet<qint64> deleted;

    for (const QVariant &v : trackIds) {
        const qint64 id = v.toLongLong();
        const TrackRecord t = m_db.track(id);
        if (t.id <= 0)
            continue;

        if (m_player->sourceFile() == t.path)
            m_player->stop();

        m_db.removeTrack(id);
        m_db.removeCover(t.contentHash);
        deleted.insert(id);
        ++removed;
    }

    if (removed > 0) {
        dropFromQueue(deleted);
        reloadLibrary();
        reloadPlaylists();
    }
    return removed;
}

int AppController::addTracksToPlaylist(qint64 playlistId, const QVariantList &trackIds)
{
    int added = 0;
    for (const QVariant &v : trackIds) {
        const qint64 id = v.toLongLong();
        if (id <= 0)
            continue;
        if (m_db.addTrackToPlaylist(playlistId, id))
            ++added;
    }
    if (added > 0)
        reloadPlaylists();
    return added;
}

bool AppController::isLiked(qint64 trackId) const
{
    if (m_likedPlaylistId <= 0)
        return false;
    return m_db.isTrackInPlaylist(m_likedPlaylistId, trackId);
}

void AppController::toggleLike(qint64 trackId)
{
    if (m_likedPlaylistId <= 0)
        m_likedPlaylistId = m_db.ensureLikedPlaylist();
    if (m_likedPlaylistId <= 0)
        return;

    if (m_db.isTrackInPlaylist(m_likedPlaylistId, trackId)) {
        m_db.removeTrackFromPlaylist(m_likedPlaylistId, trackId);
        m_db.setLiked(trackId, false);
    } else {
        m_db.addTrackToPlaylist(m_likedPlaylistId, trackId);
        m_db.setLiked(trackId, true);
    }

    reloadLibrary();
    reloadPlaylists();
}

void AppController::removeTrack(qint64 trackId)
{
    const TrackRecord t = m_db.track(trackId);
    if (t.id <= 0)
        return;

    /* 正在播放的曲目被移除时停止播放 */
    if (m_player->sourceFile() == t.path)
        m_player->stop();

    m_db.removeTrack(trackId);
    m_db.removeCover(t.contentHash);

    dropFromQueue({trackId});
    reloadLibrary();
    reloadPlaylists();
}

void AppController::refreshTracks(const QVariantList &trackIds)
{
    /* 库对象只能在主线程碰，这里先把要处理的记录取出来 */
    QVector<TrackRecord> pending;
    pending.reserve(trackIds.size());
    for (const QVariant &v : trackIds) {
        const TrackRecord t = m_db.track(v.toLongLong());
        if (t.id > 0)
            pending.append(t);
    }
    if (pending.isEmpty())
        return;

    emit notice(QStringLiteral("正在重新读取 %1 首曲目的元数据…").arg(pending.size()));

    /* 打开文件、解析标签都是慢活，不能占着界面线程 */
    QtConcurrent::run([this, pending] {
        QVector<RefreshOutcome> outcomes;
        outcomes.reserve(pending.size());

        for (const TrackRecord &t : pending) {
            RefreshOutcome o;
            o.id = t.id;
            o.path = t.path;

            if (!DecoderFactory::readMetadata(t.path, o.meta)) {
                outcomes.append(o);
                continue;
            }

            o.newHash = contentHashOf(t.path, o.meta.audioDataOffset);
            o.ok = !o.newHash.isEmpty();
            outcomes.append(o);
        }

        QMetaObject::invokeMethod(this, [this, outcomes] { applyRefresh(outcomes); },
                                  Qt::QueuedConnection);
    });
}

void AppController::applyRefresh(const QVector<RefreshOutcome> &outcomes)
{
    int updated = 0;
    QStringList duplicates;
    QHash<qint64, QString> rehashed;

    for (const RefreshOutcome &o : outcomes) {
        if (!o.ok)
            continue;

        /* 新身份与另一首现存曲目重合：这一首先不动，把两首一起交给用户 */
        const qint64 clash = m_db.trackIdByHash(o.newHash, o.meta.durationMs);
        if (clash > 0 && clash != o.id) {
            const TrackRecord other = m_db.track(clash);
            const QString otherName = other.title.isEmpty() ? other.path : other.title;
            const QString thisName = o.meta.title.isEmpty() ? o.path : o.meta.title;
            duplicates << QStringLiteral("《%1》与《%2》").arg(thisName, otherName);
            continue;
        }

        TrackRecord rec = m_db.track(o.id);
        if (rec.id <= 0)
            continue;

        const QString oldHash = rec.contentHash;

        rec.contentHash = o.newHash;
        rec.container = o.meta.container;
        rec.codec = o.meta.codec;
        /* 文件里没有标题就保留库里原有的，不拿空串覆盖用户改过的值 */
        if (!o.meta.title.isEmpty())
            rec.title = o.meta.title;
        rec.artist = o.meta.artist;
        rec.album = o.meta.album;
        rec.durationMs = o.meta.durationMs;
        rec.sampleRate = o.meta.sampleRate;
        rec.channels = o.meta.channels;
        rec.bitDepth = o.meta.bitDepth;
        rec.fileSize = QFileInfo(o.path).size();

        /* content_hash 上的 UNIQUE 约束会挡住撞车，写失败就当作冲突 */
        if (!m_db.refreshTrack(o.id, rec)) {
            duplicates << QStringLiteral("《%1》").arg(rec.title.isEmpty() ? rec.path : rec.title);
            continue;
        }

        /* 内容换了，之前的电平测量对这段新数据不再成立，整条作废重测 */
        if (oldHash != o.newHash)
            m_db.dropTrackLoudness(o.id);

        /* 封面跟着哈希搬家：新文件带了封面就用新的，否则把旧封面挪过去 */
        if (oldHash != o.newHash) {
            if (!o.meta.coverData.isEmpty())
                m_db.saveCover(o.newHash, o.meta.coverData, o.meta.coverExtension);
            else
                m_db.renameCover(oldHash, o.newHash);
            m_db.removeCover(oldHash);
        } else if (!o.meta.coverData.isEmpty()) {
            m_db.saveCover(o.newHash, o.meta.coverData, o.meta.coverExtension);
        }

        /* 文件里有歌词而库里没有时补进去；已有的不覆盖，那可能是用户导入的 */
        if (!o.meta.lyrics.isEmpty() && !m_db.hasLyrics(o.id))
            m_db.saveLyrics(o.id, lyricsFormatOf(o.meta.lyrics), o.meta.lyrics);

        rehashed.insert(o.id, o.newHash);
        ++updated;
    }

    if (!rehashed.isEmpty()) {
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
        if (touched) {
            m_queueModel.setTracks(q);
            for (TrackRecord &t : m_queueSource) {
                const auto it = rehashed.constFind(t.id);
                if (it != rehashed.constEnd())
                    t.contentHash = it.value();
            }
            emit queueChanged();
        }

        /* 正在播的那首如果换了身份，把封面地址重新告诉播放器 */
        const qint64 currentId = currentTrackId();
        if (currentId > 0 && rehashed.contains(currentId)) {
            const TrackRecord t = m_db.track(currentId);
            m_player->announceSource(
                t.path,
                t.title.isEmpty() ? QFileInfo(t.path).completeBaseName() : t.title,
                t.artist,
                t.contentHash.isEmpty() ? QString()
                                        : QStringLiteral("image://swizu-cover/") + t.contentHash,
                t.durationMs);
        }
    }

    reloadLibrary();
    reloadPlaylists();

    if (duplicates.isEmpty()) {
        emit notice(QStringLiteral("已重新读取 %1 首曲目的元数据").arg(updated));
    } else {
        emit notice(QStringLiteral("已更新 %1 首；%2 与库中已有曲目重复，未更新，请删掉其中一个：%3")
                        .arg(updated).arg(duplicates.size())
                        .arg(duplicates.join(QStringLiteral("、"))));
    }
}

