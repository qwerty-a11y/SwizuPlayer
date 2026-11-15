#pragma once

#include "library/LibraryDatabase.h"
#include "models/TrackModels.h"

#include <QObject>
#include <QUrl>
#include <QVariantList>

class LibraryService;
class PlaybackService;

/*! 歌单：清单、内容、增删改、喜欢的收藏。

    歌单里存的只是对曲目的引用，顺序由库里的 position 决定。
    "我喜欢的音乐"是一个系统歌单，喜欢操作也归这里。 */
class PlaylistService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(PlaylistListModel *all READ all CONSTANT)
    Q_PROPERTY(TrackListModel *tracks READ tracks CONSTANT)
    Q_PROPERTY(qint64 currentId READ currentId NOTIFY currentChanged)
    Q_PROPERTY(bool currentIsSystem READ currentIsSystem NOTIFY currentChanged)
    Q_PROPERTY(QString currentName READ currentName NOTIFY currentChanged)
    Q_PROPERTY(QString currentCover READ currentCover NOTIFY currentChanged)
    Q_PROPERTY(qint64 likedId READ likedId NOTIFY changed)
public:
    explicit PlaylistService(LibraryDatabase *db, QObject *parent = nullptr);

    void setLibrary(LibraryService *library) { m_library = library; }
    void setPlayback(PlaybackService *playback) { m_playback = playback; }

    PlaylistListModel *all() { return &m_model; }
    TrackListModel *tracks() { return &m_tracks; }
    const QVector<TrackRecord> &currentTracks() const { return m_tracks.tracks(); }

    qint64 currentId() const { return m_currentId; }
    bool currentIsSystem() const { return m_currentIsSystem; }
    QString currentName() const { return m_currentName; }
    QString currentCover() const;
    qint64 likedId() const { return m_likedId; }

    /*! 建歌单。coverPath 为本地图片路径，空表示不指定封面。
        图片内容与曲目封面走同一条缓存与取图链路。 */
    Q_INVOKABLE qint64 create(const QString &name, const QUrl &coverPath = {});
    Q_INVOKABLE void open(qint64 playlistId);
    /*! 改歌单的名字与封面，对应「编辑歌单」对话框。

        coverPath 非空 → 换成这张图；resetCover 为真 → 清掉指定封面、
        退回用首曲封面；都没有 → 保持现有封面不动。 */
    Q_INVOKABLE void update(qint64 playlistId, const QString &name,
                            const QUrl &coverPath = {}, bool resetCover = false);
    Q_INVOKABLE void remove(qint64 playlistId);
    Q_INVOKABLE void removeTrack(qint64 playlistId, qint64 trackId);
    Q_INVOKABLE int addTracks(qint64 playlistId, const QVariantList &trackIds);

    /*! 从一个文件夹新建歌单：导入整个目录进音乐库，再把它们装进新歌单。

        名字为空时用目录名。返回新歌单 id，失败返回 -1。
        已经在库里的曲目不会重复入库——它只是多一条路径，同时被加进这张歌单。 */
    Q_INVOKABLE qint64 createFromFolder(const QString &name, const QUrl &folder);

    /*! 把歌单里第 from 首挪到第 to 首。松手时调一次。 */
    Q_INVOKABLE void moveTrack(int from, int to);

    /*! 以当前歌单为队列起播第 row 首。均衡的增益挂在这个歌单上 */
    /*! 从某一行起播：用户点的是哪首，就先播哪首 */
    Q_INVOKABLE bool playTrack(int row);

    /*! 播放整张歌单，不指定从哪首开始。

        随机模式下这一句就是「随便挑一首开始」，而不是每次都从第一首——
        用户说的是「播放全部」，没有说「从第一首播」。 */
    Q_INVOKABLE bool playAll();

    Q_INVOKABLE void toggleLike(qint64 trackId);
    Q_INVOKABLE bool isLiked(qint64 trackId) const;

    /*! 从库里重读歌单清单与当前歌单内容 */
    void reload();

signals:
    void changed();
    void currentChanged();
    void notice(const QString &text);

private:
    LibraryDatabase *m_db = nullptr;
    LibraryService *m_library = nullptr;
    PlaybackService *m_playback = nullptr;

    PlaylistListModel m_model;
    TrackListModel m_tracks;

    qint64 m_currentId = -1;
    qint64 m_likedId = -1;
    bool m_currentIsSystem = false;
    QString m_currentName;
};
