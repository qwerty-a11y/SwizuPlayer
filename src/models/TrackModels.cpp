#include "TrackModels.h"

#include <QFileInfo>

TrackListModel::TrackListModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int TrackListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_tracks.size());
}

QVariant TrackListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_tracks.size())
        return {};

    const TrackRecord &t = m_tracks.at(index.row());
    switch (role) {
    case IdRole:          return t.id;
    case PathRole:        return t.path;
    case TitleRole:       return t.title.isEmpty() ? QFileInfo(t.path).completeBaseName() : t.title;
    case ArtistRole:      return t.artist;
    case AlbumRole:       return t.album;
    case DurationMsRole:  return t.durationMs;
    case DurationRole: {
        const qint64 secs = t.durationMs / 1000;
        return QStringLiteral("%1:%2").arg(secs / 60).arg(secs % 60, 2, 10, QLatin1Char('0'));
    }
    case CodecRole:       return t.codec;
    case ContainerRole:   return t.container;
    case SampleRateRole:  return t.sampleRate;
    case ChannelsRole:    return t.channels;
    case BitDepthRole:    return t.bitDepth;
    case ContentHashRole: return t.contentHash;
    case LikedRole:       return t.liked;
    case LibraryIdRole:   return t.libraryId;
    case CoverRole:       return !t.coverUrl.isEmpty()
                                ? t.coverUrl
                                : (t.contentHash.isEmpty()
                                       ? QString()
                                       : QStringLiteral("image://swizu-cover/") + t.contentHash);
    default:              return {};
    }
}

QHash<int, QByteArray> TrackListModel::roleNames() const
{
    return {
        {IdRole, "trackId"},
        {PathRole, "path"},
        {TitleRole, "title"},
        {ArtistRole, "artist"},
        {AlbumRole, "album"},
        {DurationRole, "duration"},
        {DurationMsRole, "durationMs"},
        {CodecRole, "codec"},
        {ContainerRole, "container"},
        {SampleRateRole, "sampleRate"},
        {ChannelsRole, "channels"},
        {BitDepthRole, "bitDepth"},
        {CoverRole, "coverPath"},
        {ContentHashRole, "contentHash"},
        {LikedRole, "liked"},
        {LibraryIdRole, "libraryId"}
    };
}

TrackRecord TrackListModel::trackAt(int row) const
{
    if (row < 0 || row >= m_tracks.size())
        return {};
    return m_tracks.at(row);
}

QVariantMap TrackListModel::trackAtRow(int row) const
{
    const TrackRecord t = trackAt(row);
    if (t.id <= 0)
        return {};
    QVariantMap m = t.toVariantMap();
    m.insert(QStringLiteral("trackId"), t.id);
    m.insert(QStringLiteral("contentHash"), t.contentHash);
    return m;
}

void TrackListModel::moveTrack(int from, int to)
{
    if (from == to || from < 0 || to < 0
        || from >= m_tracks.size() || to >= m_tracks.size())
        return;

    /* 目标行在源之后时，插入点要落在它后面一格。
       beginMoveRows 的 destinationChild 语义是「插入到该行之前」，
       直接传 to 会让行停在目标的前一位。 */
    const int destination = (to > from) ? to + 1 : to;

    if (!beginMoveRows(QModelIndex(), from, from, QModelIndex(), destination))
        return;

    m_tracks.move(from, to);
    endMoveRows();
}

void TrackListModel::setTracks(const QVector<TrackRecord> &tracks)
{
    /* 仅当新列表是旧列表的「按序子序列」时才走增量移除：
       直接 reset 会让视图回滚到顶部，连续删除时体验很差。
       但若只满足集合子集而顺序不同（例如"下一首播放"把曲目移到前面），
       增量路径不会重排，必须走 reset。 */
    if (!tracks.isEmpty() && tracks.size() <= m_tracks.size()) {
        int j = 0;
        for (int i = 0; i < m_tracks.size() && j < tracks.size(); ++i) {
            if (m_tracks.at(i).id == tracks.at(j).id)
                ++j;
        }
        const bool orderedSubset = (j == tracks.size());

        if (orderedSubset) {
            for (int i = int(m_tracks.size()) - 1; i >= 0; --i) {
                bool stillThere = false;
                for (const TrackRecord &t : tracks) {
                    if (t.id == m_tracks.at(i).id) { stillThere = true; break; }
                }
                if (!stillThere) {
                    beginRemoveRows(QModelIndex(), i, i);
                    m_tracks.removeAt(i);
                    endRemoveRows();
                }
            }

            /* 同步剩余项可能变化的数据（标题、收藏等） */
            for (int i = 0; i < m_tracks.size(); ++i) {
                for (const TrackRecord &t : tracks) {
                    if (t.id == m_tracks.at(i).id) { m_tracks[i] = t; break; }
                }
            }
            if (!m_tracks.isEmpty())
                emit dataChanged(index(0), index(int(m_tracks.size()) - 1));

            emit countChanged();
            return;
        }
    }

    beginResetModel();
    m_tracks = tracks;
    endResetModel();
    emit countChanged();
}

PlaylistListModel::PlaylistListModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int PlaylistListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_playlists.size());
}

QVariant PlaylistListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_playlists.size())
        return {};

    const PlaylistRecord &p = m_playlists.at(index.row());
    switch (role) {
    case IdRole:           return p.id;
    case NameRole:         return p.name;
    case TrackCountRole:   return p.trackCount;
    case CoverTrackIdRole: return p.coverTrackId;
    case IsSystemRole:     return p.isSystem;
    case IndependentRole:  return p.independent;
    case FolderRole:       return p.folder;
    case CoverRole:        return !p.coverUrl.isEmpty()
                                ? p.coverUrl
                                : (p.coverHash.isEmpty()
                                       ? QString()
                                       : QStringLiteral("image://swizu-cover/") + p.coverHash);
    default:               return {};
    }
}

QHash<int, QByteArray> PlaylistListModel::roleNames() const
{
    return {
        {IdRole, "playlistId"},
        {NameRole, "name"},
        {TrackCountRole, "trackCount"},
        {CoverTrackIdRole, "coverTrackId"},
        {CoverRole, "coverPath"},
        {IsSystemRole, "isSystem"},
        {IndependentRole, "independent"},
        {FolderRole, "folder"}
    };
}

QVariantMap PlaylistListModel::playlistAtRow(int row) const
{
    if (row < 0 || row >= m_playlists.size())
        return {};
    const PlaylistRecord &p = m_playlists.at(row);
    QVariantMap m;
    m.insert(QStringLiteral("playlistId"), p.id);
    m.insert(QStringLiteral("name"), p.name);
    m.insert(QStringLiteral("trackCount"), p.trackCount);
    m.insert(QStringLiteral("coverHash"), p.coverHash);
    m.insert(QStringLiteral("isSystem"), p.isSystem);
    m.insert(QStringLiteral("independent"), p.independent);
    m.insert(QStringLiteral("folder"), p.folder);
    m.insert(QStringLiteral("coverPath"), p.coverUrl);
    return m;
}

void PlaylistListModel::setPlaylists(const QVector<PlaylistRecord> &playlists)
{
    beginResetModel();
    m_playlists = playlists;
    endResetModel();
    emit countChanged();
}
