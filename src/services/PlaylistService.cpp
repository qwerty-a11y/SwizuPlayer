#include "PlaylistService.h"
#include "LibraryService.h"
#include "PlaybackService.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMimeDatabase>

PlaylistService::PlaylistService(LibraryDatabase *db, QObject *parent)
    : QObject(parent)
    , m_db(db)
{
}

QString PlaylistService::currentCover() const
{
    /* 没有封面就返回空，占位图归界面决定。
       这里给相对路径的话，QML 会按 AlbumArt.qml 所在目录去解析，
       文件挪了目录就会指到一个不存在的位置。 */
    if (m_currentId <= 0)
        return {};

    const PlaylistRecord p = m_db->playlist(m_currentId);
    if (p.coverHash.isEmpty())
        return {};
    return QStringLiteral("image://swizu-cover/") + p.coverHash;
}

void PlaylistService::reload()
{
    if (m_likedId <= 0)
        m_likedId = m_db->ensureLikedPlaylist();

    m_model.setPlaylists(m_db->playlists());
    if (m_currentId > 0)
        m_tracks.setTracks(m_db->playlistTracks(m_currentId));

    emit changed();
    emit currentChanged();
}

qint64 PlaylistService::create(const QString &name, const QUrl &coverPath)
{
    const QString finalName = name.trimmed().isEmpty() ? QStringLiteral("新建歌单")
                                                       : name.trimmed();

    /* 封面留空是正常情况，不因为没有封面就拒绝建歌单 */
    QString coverHash;
    QByteArray coverData;
    QString coverMime;

    if (coverPath.isLocalFile()) {
        QFile file(coverPath.toLocalFile());
        if (file.open(QIODevice::ReadOnly)) {
            coverData = file.readAll();
            if (!coverData.isEmpty()) {
                /* 与曲目封面同一套去重：内容相同的图片只存一份 */
                coverHash = QString::fromLatin1(
                    QCryptographicHash::hash(coverData, QCryptographicHash::Sha256).toHex());
                coverMime = QMimeDatabase().mimeTypeForData(coverData).name();
            }
        }
    }

    QString error;
    const qint64 id = m_db->createPlaylist(finalName, coverHash, coverData, coverMime, &error);
    if (id <= 0 && !error.isEmpty())
        emit notice(QStringLiteral("新建歌单失败：%1").arg(error));
    reload();
    return id;
}

qint64 PlaylistService::createFromFolder(const QString &name, const QUrl &folder)
{
    if (!m_library || !folder.isLocalFile())
        return -1;

    const QVariantList trackIds = m_library->importFolderTracks(folder);
    if (trackIds.isEmpty())
        return -1;

    const QString finalName = name.trimmed().isEmpty()
                                  ? QFileInfo(folder.toLocalFile()).fileName()
                                  : name.trimmed();

    const qint64 id = create(finalName, {});
    if (id <= 0)
        return -1;

    addTracks(id, trackIds);
    return id;
}

void PlaylistService::open(qint64 playlistId)
{
    m_currentId = playlistId;
    const PlaylistRecord p = m_db->playlist(playlistId);
    m_currentName = p.name;
    m_currentIsSystem = p.isSystem;
    m_tracks.setTracks(m_db->playlistTracks(playlistId));
    emit currentChanged();
}

void PlaylistService::update(qint64 playlistId, const QString &name,
                            const QUrl &coverPath, bool resetCover)
{
    LibraryDatabase::CoverAction action = LibraryDatabase::CoverAction::Keep;
    QString coverHash;
    QByteArray coverData;
    QString coverMime;

    if (coverPath.isLocalFile()) {
        QFile file(coverPath.toLocalFile());
        if (file.open(QIODevice::ReadOnly)) {
            coverData = file.readAll();
            if (!coverData.isEmpty()) {
                coverHash = QString::fromLatin1(
                    QCryptographicHash::hash(coverData, QCryptographicHash::Sha256).toHex());
                coverMime = QMimeDatabase().mimeTypeForData(coverData).name();
                action = LibraryDatabase::CoverAction::Set;
            }
        }
    } else if (resetCover) {
        action = LibraryDatabase::CoverAction::Default;
    }

    if (!m_db->updatePlaylist(playlistId, name, action, coverHash, coverData, coverMime))
        return;
    if (m_currentId == playlistId)
        m_currentName = name;
    reload();
}

void PlaylistService::remove(qint64 playlistId)
{
    if (!m_db->removePlaylist(playlistId))
        return;

    if (m_currentId == playlistId) {
        m_currentId = -1;
        m_currentName.clear();
        m_currentIsSystem = false;
        m_tracks.setTracks({});
    }
    reload();
}

void PlaylistService::removeTrack(qint64 playlistId, qint64 trackId)
{
    if (!m_db->removeTrackFromPlaylist(playlistId, trackId))
        return;

    /* 从"我喜欢的音乐"移出时同步收藏标记 */
    if (playlistId == m_likedId)
        m_db->setLiked(trackId, false);

    if (m_currentId == playlistId)
        m_tracks.setTracks(m_db->playlistTracks(playlistId));

    if (m_library)
        m_library->reload();
    reload();
}

int PlaylistService::addTracks(qint64 playlistId, const QVariantList &trackIds)
{
    int added = 0;
    for (const QVariant &v : trackIds) {
        const qint64 id = v.toLongLong();
        if (id <= 0)
            continue;
        if (m_db->addTrackToPlaylist(playlistId, id))
            ++added;
    }
    if (added > 0)
        reload();
    return added;
}

void PlaylistService::moveTrack(int from, int to)
{
    if (m_currentId <= 0 || from == to)
        return;

    const QVector<TrackRecord> before = m_tracks.tracks();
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

    if (!m_db->reorderPlaylistItems(m_currentId, ids))
        return;

    /* 界面上只挪这一行。模型发 beginMoveRows，视图据此重排，
       滚动位置不受影响。 */
    m_tracks.moveTrack(from, to);
}

bool PlaylistService::playAll()
{
    if (!m_playback)
        return false;
    return m_playback->start(m_tracks.tracks(), 0,
                             PlaybackService::StartAt::Anywhere);
}

bool PlaylistService::playTrack(int row)
{
    if (!m_playback)
        return false;
    return m_playback->start(m_tracks.tracks(), row,
                             PlaybackService::StartAt::FromRow);
}

void PlaylistService::toggleLike(qint64 trackId)
{
    if (m_likedId <= 0)
        m_likedId = m_db->ensureLikedPlaylist();
    if (m_likedId <= 0)
        return;

    if (m_db->isTrackInPlaylist(m_likedId, trackId)) {
        m_db->removeTrackFromPlaylist(m_likedId, trackId);
        m_db->setLiked(trackId, false);
    } else {
        m_db->addTrackToPlaylist(m_likedId, trackId);
        m_db->setLiked(trackId, true);
    }

    if (m_library)
        m_library->reload();
    reload();
}

bool PlaylistService::isLiked(qint64 trackId) const
{
    if (m_likedId <= 0)
        return false;
    return m_db->isTrackInPlaylist(m_likedId, trackId);
}
