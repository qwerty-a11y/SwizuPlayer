#pragma once

#include "library/LibraryDatabase.h"
#include "playback/PlaybackOrigin.h"
#include "models/TrackModels.h"

#include <QHash>
#include <QObject>
#include <QStringList>
#include <QUrl>
#include <QVariantList>

class IndependentDatabase;
class LibraryService;
class PlaybackService;
struct PlaybackTrack;

/*! 歌单：清单、内容、增删改、喜欢的收藏。

    有两类歌单：库内歌单只保存对音乐库曲目的引用；独立歌单的曲目来自其目录下
    独立的 SQLite 文件，不进入音乐库、不用哈希、不存路径列。
    两者向播放器提交同一套 PlaybackTrack（携带各自 PlaybackOrigin 实现），
    播放器与格式插件不区分歌单种类。 */
class PlaylistService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(PlaylistListModel *all READ all CONSTANT)
    Q_PROPERTY(TrackListModel *tracks READ tracks CONSTANT)
    Q_PROPERTY(qint64 currentId READ currentId NOTIFY currentChanged)
    Q_PROPERTY(bool currentIsSystem READ currentIsSystem NOTIFY currentChanged)
    Q_PROPERTY(bool currentIsIndependent READ currentIsIndependent NOTIFY currentChanged)
    Q_PROPERTY(QString currentName READ currentName NOTIFY currentChanged)
    Q_PROPERTY(QString currentCover READ currentCover NOTIFY currentChanged)
    Q_PROPERTY(QString currentFolder READ currentFolder NOTIFY currentChanged)
    Q_PROPERTY(int currentUnavailableCount READ currentUnavailableCount NOTIFY currentChanged)
    Q_PROPERTY(qint64 likedId READ likedId NOTIFY changed)
public:
    explicit PlaylistService(LibraryDatabase *db, QObject *parent = nullptr);
    ~PlaylistService() override;

    void setLibrary(LibraryService *library);
    void setPlayback(PlaybackService *playback) { m_playback = playback; }

    PlaylistListModel *all() { return &m_model; }
    TrackListModel *tracks() { return &m_tracks; }
    const QVector<TrackRecord> &currentTracks() const { return m_tracks.tracks(); }

    qint64 currentId() const { return m_currentId; }
    bool currentIsSystem() const { return m_currentIsSystem; }
    bool currentIsIndependent() const { return m_currentIsIndependent; }
    QString currentName() const { return m_currentName; }
    QString currentCover() const;
    QString currentFolder() const { return m_currentFolder; }
    int currentUnavailableCount() const { return m_currentUnavailableCount; }
    qint64 likedId() const { return m_likedId; }

    /*! 建库内歌单。coverPath 为本地图片路径，空表示不指定封面。 */
    Q_INVOKABLE qint64 create(const QString &name, const QUrl &coverPath = {});
    /*! 新建独立歌单：绑定指定目录，在其下建立独立数据库，只扫直接文件、不递归、不入库。 */
    Q_INVOKABLE qint64 createIndependent(const QString &name, const QUrl &folder,
                                         const QUrl &coverPath = {});
    Q_INVOKABLE void open(qint64 playlistId);
    Q_INVOKABLE void update(qint64 playlistId, const QString &name,
                            const QUrl &coverPath = {}, bool resetCover = false);
    Q_INVOKABLE void remove(qint64 playlistId);
    /*! 独立歌单目录不存在时的补救：换一个新目录并重新扫描同步 */
    Q_INVOKABLE bool relocate(qint64 playlistId, const QUrl &folder);
    Q_INVOKABLE void removeTrack(qint64 playlistId, qint64 trackId);
    Q_INVOKABLE int addTracks(qint64 playlistId, const QVariantList &trackIds);

    Q_INVOKABLE qint64 createFromFolder(const QString &name, const QUrl &folder);
    Q_INVOKABLE void moveTrack(int from, int to);

    Q_INVOKABLE bool playTrack(int row);
    Q_INVOKABLE bool playAll();
    /*! 把当前歌单里的某首（按歌单内曲目 id）插到播放队列当前曲目的下一首 */
    Q_INVOKABLE void enqueueNext(qint64 localId);
    Q_INVOKABLE void toggleLike(qint64 trackId);
    Q_INVOKABLE bool isLiked(qint64 trackId) const;

    /*! 当前歌单（独立歌单）某一行的完整属性；普通歌单转给音乐库。
        已加入音乐库的独立曲目显示音乐库的元数据与属性，文件位置仍是本歌单目录下的文件。 */
    Q_INVOKABLE QVariantMap trackProperties(qint64 localId);
    /*! 把独立歌单里的一行对应的文件加入音乐库，并在独立库里登记音乐库曲目 id。
        成功返回音乐库曲目 id；文件不可用、无法识别或写入失败返回 -1。 */
    Q_INVOKABLE qint64 addTrackToLibrary(qint64 localId);
    /*! 将在线检索结果应用到某张独立歌单的曲目；已关联音乐库的曲目转交音乐库更新。 */
    bool applyOnlineMetadata(qint64 playlistId, qint64 trackId, const QString &title,
                             const QString &artist, const QString &album,
                             const QByteArray &coverData, const QString &coverMime,
                             const QString &lyrics, QString *error = nullptr);

    /*! 清理当前独立歌单数据库里全部不可用行（包括手动移除的与文件缺失的），
        返回删除行数。只动数据库缓存，不碰目录里的音频文件。 */
    Q_INVOKABLE int cleanCurrentUnavailable();

    /*! 把整张独立歌单导入为常规歌单：把目录里的可用音频按哈希导入/复用到音乐库，
        按原顺序建立库内歌单引用，并移除独立歌单登记，歌单 id、名字与封面不变。
        遇到哈希相同的条目以音乐库中的元数据为准；独立目录、音频、歌词与独立数据库
        都原样保留。返回是否转换成功。 */
    Q_INVOKABLE bool importIndependentAsRegular(qint64 playlistId);
    /*! 处理独立歌单转常规歌单时发现的元数据冲突：choices[i] 为 true 表示
        第 i 个冲突采用导入元数据，false 表示保留音乐库当前元数据。 */
    Q_INVOKABLE void resolveImportConflicts(const QVariantList &choices);
    Q_INVOKABLE void cancelImportConflicts();
    /*! 把一张常规歌单按独立歌单的数据结构导出到指定目录：复制音乐库音频并生成
        独立数据库；只在目标目录写入文件，不在播放器里新增歌单。返回是否成功。 */
    Q_INVOKABLE bool exportAsIndependent(qint64 playlistId, const QUrl &folder);

    /*! 取某张独立歌单的数据库对象；需要时按主库登记的目录打开。不存在或目录没了返回空。 */
    IndependentDatabase *independentDatabase(qint64 playlistId);
    /*! 播放器恢复会话时按来源标识找回来源：library 或 independent:<歌单号> */
    PlaybackOrigin *originForId(const QString &originId);

    void reload();

signals:
    void changed();
    void currentChanged();
    void notice(const QString &text);
    /*! 访问到一张独立歌单，但其源目录不存在。界面弹窗提供「选择新目录」或「删除歌单」。 */
    void directoryMissing(qint64 playlistId, const QString &name, const QString &folder);
    /*! 一张独立歌单被打开（含换目录后恢复）：曲目已同步完，交给上层启动均衡测算 */
    void independentPlaylistOpened(qint64 playlistId, const QString &name, int trackCount);
    /*! 独立歌单导入遇到与音乐库已有曲目的元数据冲突，交给界面让用户逐项决定 */
    void metadataConflictsRequested(const QVariantList &conflicts);

private:
    bool finishIndependentImport(qint64 playlistId, const QHash<QString, bool> &useImportedMetadata);
    IndependentDatabase *ensureIndependent(qint64 playlistId);
    bool syncIndependent(qint64 playlistId, IndependentDatabase *db);
    void refreshCurrentIndependent();
    static bool isOwnDatabaseFile(const QString &fileName);
    void enrichPlaylists(QVector<PlaylistRecord> &list);

    LibraryDatabase *m_db = nullptr;
    LibraryService *m_library = nullptr;
    PlaybackService *m_playback = nullptr;
    QHash<qint64, IndependentDatabase *> m_independent;
    qint64 m_pendingImportPlaylist = -1;
    QStringList m_pendingImportKeys;

    PlaylistListModel m_model;
    TrackListModel m_tracks;

    qint64 m_currentId = -1;
    qint64 m_likedId = -1;
    bool m_currentIsSystem = false;
    bool m_currentIsIndependent = false;
    QString m_currentName;
    QString m_currentFolder;
    int m_currentUnavailableCount = 0;
};
