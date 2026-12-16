#pragma once

#include "../library/LibraryDatabase.h"

#include <QAbstractListModel>
#include <QVector>

/*! 曲目列表模型：音乐库与歌单详情共用，数据由外部 setTracks 灌入 */
class TrackListModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        PathRole, TitleRole, ArtistRole, AlbumRole,
        DurationRole, DurationMsRole, CodecRole, ContainerRole,
        SampleRateRole, ChannelsRole, BitDepthRole, CoverRole, ContentHashRole, LikedRole, LibraryIdRole
    };

    explicit TrackListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(m_tracks.size()); }
    const QVector<TrackRecord> &tracks() const { return m_tracks; }
    TrackRecord trackAt(int row) const;

    /*! QML 侧取行数据（返回 QVariantMap，避免结构体类型暴露） */
    Q_INVOKABLE QVariantMap trackAtRow(int row) const;

    void setTracks(const QVector<TrackRecord> &tracks);

    /*! 把第 from 行挪到第 to 行。

        用 beginMoveRows 而不是整份重灌：重置模型会让视图丢掉滚动位置，
        用户拖完一行列表就跳回顶部了。移动通知只描述这一行的位移，
        视图自己会保持位置并播对应的动画。 */
    void moveTrack(int from, int to);

signals:
    void countChanged();

private:
    QVector<TrackRecord> m_tracks;
};

/*! 歌单列表模型 */
class PlaylistListModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        NameRole, TrackCountRole, CoverTrackIdRole, CoverRole, IsSystemRole, IndependentRole, FolderRole
    };

    explicit PlaylistListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return int(m_playlists.size()); }
    void setPlaylists(const QVector<PlaylistRecord> &playlists);

    /*! QML 侧按行取歌单信息 */
    Q_INVOKABLE QVariantMap playlistAtRow(int row) const;

signals:
    void countChanged();

private:
    QVector<PlaylistRecord> m_playlists;
};
