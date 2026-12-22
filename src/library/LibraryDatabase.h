#pragma once

#include <QMutex>
#include <QObject>
#include <QRecursiveMutex>
#include <QSqlDatabase>
#include <QVector>
#include <QString>
#include <QHash>
#include <QJsonObject>

#include "LoudnessStore.h"

/*! 曲目记录：数据库中的一行，也是播放器与界面之间传递的载体 */
struct TrackRecord {
    qint64 id = -1;
    QString path;
    QString contentHash;      // 音频区段前 1 MiB 的 SHA-256
    QString container;        // 由文件头识别出的真实容器格式
    QString codec;            // 音频编码名
    QString title;
    QString artist;
    QString album;
    qint64 durationMs = 0;
    int sampleRate = 0;
    int channels = 0;
    int bitDepth = 0;
    qint64 fileSize = 0;
    qint64 addedAt = 0;
    QString coverPath;         // 旧列兼容，供图统一使用 contentHash
    bool liked = false;        // 收藏标记

    /* ---- 展示层的临时字段，不落库 ----
       独立歌单的曲目同样用这个结构呈现，但不属于音乐库：
       contentHash 为空，封面地址由独立数据库按文件名给出。 */
    QString coverUrl;          // 已算好的封面地址；空则按 contentHash 拼
    bool available = true;     // 独立歌单条目当前是否可用
    bool removed = false;      // 用户手动移出独立歌单；自动同步不复活
    /*! 独立歌单里登记的音乐库曲目 id；未加入音乐库或关联已失效时为 -1。
        独立歌单自己的行 id 仍是 id，两者不是同一个编号空间。 */
    qint64 libraryId = -1;

    /*! 格式相关的扩展数据，原样以 JSON 存进 extra 列。
        格式特有的元信息（例如 MIDI 的音色库与合成规格）都放这里，
        不必为每种格式在表结构上加一个专用列。 */
    QJsonObject extra;

    QVariantMap toVariantMap() const;
};


struct PlaylistRecord {
    qint64 id = -1;
    QString name;
    qint64 coverTrackId = -1;
    int trackCount = 0;
    bool isSystem = false;     // 系统歌单不可删除
    QString coverHash;         // 歌单首曲的 contentHash，用于取封面
    qint64 createdAt = 0;      // 创建时刻（秒），按创建顺序排时用
    /* ---- 两类歌单 ---- */
    bool independent = false;  // 独立歌单：曲目来自文件夹内的独立数据库
    QString folder;            // 独立歌单的源目录（数据库中不记录曲目的路径）
    QString coverUrl;          // 展示层给出的封面地址（独立歌单首曲）
};

/*! 本地音乐库数据库（SQLite）。
    曲目按内容哈希唯一；歌单只保存对曲目的引用，同一首曲目出现在多个歌单里不重复占用空间。 */
class LibraryDatabase : public QObject, public LoudnessStore
{
    Q_OBJECT
public:
    explicit LibraryDatabase(QObject *parent = nullptr);
    ~LibraryDatabase() override;

    bool open(const QString &filePath, QString *error = nullptr);
    void close();
    QString filePath() const { return m_path; }
    /*! 用 SQLite 的一致性快照把当前数据库写到另一个文件（VACUUM INTO），
        供整体备份导出使用；不会改动当前连接的数据库。 */
    bool backupTo(const QString &destPath, QString *error = nullptr);

    /* 曲目 */
    /*! 按内容哈希查重。

        单靠音频区段的哈希会在「同一段音频被重新编码成等长片段」时误判，
        所以时长也要对上——两个都一致才当成同一首。 */
    qint64 trackIdByHash(const QString &contentHash, qint64 durationMs) const;
    TrackRecord trackByPath(const QString &path) const;

    /*! 按内容哈希找曲目。内容才是这首音乐的身份，id 是库自己的编号。 */
    TrackRecord trackByHash(const QString &contentHash) const;
    qint64 insertTrack(const TrackRecord &rec, QString *error = nullptr);
    bool updateTrackMetadata(qint64 id, const TrackRecord &rec);
    /*! 用导入数据覆盖一首已存在曲目的整个元数据包（含封面、歌词），
        保留当前路径、内容哈希、文件大小与收藏标记。 */
    bool applyImportedMetadata(qint64 id, const TrackRecord &rec,
                               const QByteArray &cover, const QString &coverMime,
                               const QString &lyricsFormat, const QString &lyrics);
    /*! 用重新探测到的结果整行覆盖（含 content_hash 与时长） */
    bool refreshTrack(qint64 id, const TrackRecord &rec);
    /*! 记下一首曲目的测量结果，下次均衡直接复用 */
    /*! 内容变了之后把封面缓存搬到新哈希名下 */
    bool renameCover(const QString &oldHash, const QString &newHash);
    QVector<TrackRecord> allTracks() const;
    TrackRecord track(qint64 id) const;
    bool removeTrack(qint64 id);
    bool setLiked(qint64 id, bool liked);
    bool removeCover(const QString &contentHash);

    /* ---- 文件体检与修复用到的写入 ----
       都带写锁。 */
    /*! 删除一首曲目的某条存放路径，并把首选同步到剩下的第一条 */
    bool removeTrackPath(const QString &contentHash, const QString &path);
    /*! 删除某首音乐名下登记的全部路径 */
    bool removeTrackPaths(const QString &contentHash);
    /*! 曲目内容变了：整行换成新哈希/新元数据/新首选路径，并重建路径表。

        原曲目 id 不变，歌单里对它的引用因此继续成立。 */
    bool replaceTrackContent(qint64 id, const TrackRecord &rec, const QString &oldHash);
    /*! 哈希冲突合并：把 fromId 的所有引用改指向 toId，再删掉 fromId 这一行。

        歌单里若同时有两首，重复的那条顺其自然只留一首。 */
    bool mergeTrackReferences(qint64 fromId, qint64 toId);
    /* ---- 多路径 ----

       同一首音乐的多个存放路径，按 priority 升序就是尝试顺序。
       tracks.path 是当前首选路径的缓存（priority 最小那条的副本），
       读取路径的地方不必都改成列表查询。

       键是内容哈希而不是曲目 id：内容才是这首音乐的身份。
       id 是库自己给的编号，重导入一次就变；哈希不变。 */

    /*! 给一首曲目增加一条存放路径，排在末尾。

        这个文件已经在库里（内容哈希相同）或这条路径已被登记过都返回 false。 */
    bool addTrackPath(const QString &contentHash, const QString &path);

    /*! 把另一份同一音乐的音频并入已有条目的路径列表，同时记录该路径自己的
        内容哈希与时长。允许不同编码的存储位置挂在同一曲目条目下。 */
    bool addTrackPathAs(const QString &trackKey, const QString &path,
                        const QString &pathHash, qint64 durationMs);

    /*! 按路径自己的内容身份找所属曲目。字节级重复在功能关闭时也能并回原条目。 */
    qint64 trackIdByPathIdentity(const QString &pathHash, qint64 durationMs) const;
    QString pathContentHash(const QString &path) const;

    /*! 该曲目的全部路径，按 priority 升序 */
    QStringList trackPaths(const QString &contentHash) const;

    /*! 按一次加载的结果重排路径，一次写库。

        okPath 是这次打开成功的那个，提到最前并成为 tracks.path；
        failed 是这一轮确认打不开的，整段挪到末尾；其余保持相对顺序。
        okPath 为空表示一个都没成功，首选维持原样。 */
    bool reorderTrackPaths(const QString &contentHash, const QString &okPath,
                           const QStringList &failed);

    /* 歌单 */
    /*! 建歌单。coverHash 非空时把封面图片先存进 cover_cache 再挂上去，
        这样封面图和曲目封面走同一条取图链路。 */
    qint64 createPlaylist(const QString &name, const QString &coverHash = {},
                          const QByteArray &coverData = {}, const QString &coverMime = {},
                          QString *error = nullptr);

    /* ---- 独立歌单的目录登记 ----
       歌单本身仍在 playlists 表里，便于侧栏统一列出；
       是否独立、源目录与缓存计数放独立的附表，不动 playlists 的列。 */
    bool markPlaylistIndependent(qint64 playlistId, const QString &folder);
    bool updateIndependentFolder(qint64 playlistId, const QString &folder);
    bool setIndependentTrackCount(qint64 playlistId, int count);
    /*! 独立歌单转为常规歌单：一个事务里用给定的音乐库曲目（按顺序去重后的 id）
        重写 playlist_items，并移除独立歌单登记。歌单 id、名字、封面保持不变；
        源目录与独立数据库文件完全不动。 */
    bool convertPlaylistToRegular(qint64 playlistId, const QVector<qint64> &trackIds,
                                  QString *error = nullptr);

    /*! 改歌单的名字与封面。

        coverAction 说明封面怎么处理：
          Keep    —— 保持现状
          Set     —— 换成给出的这张图
          Default —— 清掉指定封面，退回用歌单首曲的封面

        名字与封面一次改完：用户在一个对话框里点了确定，就不该只生效一半。 */
    enum class CoverAction { Keep, Set, Default };
    bool updatePlaylist(qint64 id, const QString &name, CoverAction coverAction,
                        const QString &coverHash = {}, const QByteArray &coverData = {},
                        const QString &coverMime = {});
    bool removePlaylist(qint64 id);

    /*! 确保"我喜欢的音乐"存在，返回其 id */
    qint64 ensureLikedPlaylist();
    QVector<PlaylistRecord> playlists() const;
    PlaylistRecord playlist(qint64 id) const;

    /* 歌单内容（仅引用） */
    bool addTrackToPlaylist(qint64 playlistId, qint64 trackId);
    bool isTrackInPlaylist(qint64 playlistId, qint64 trackId) const;
    bool removeTrackFromPlaylist(qint64 playlistId, qint64 trackId);
    QVector<TrackRecord> playlistTracks(qint64 playlistId) const;

    /*! 把歌单里的第 from 项挪到第 to 项。

        顺序存在 playlist_items.position 上，没有别的表达方式，
        所以整段重写一遍。歌单量级是几百首，一次事务足够。 */
    /*! 按给定顺序整份重写 position。

        拖动过程中界面已经按新顺序排好了，落库只需要把这份顺序誊进去；
        逐条 move 反而会把中间态也写一遍。 */
    bool reorderPlaylistItems(qint64 playlistId, const QVector<qint64> &orderedIds);

    /* ---- 曲目电平测量 ---- */
    LoudnessRecord trackLoudness(qint64 trackId) const override;
    /*! 某个歌单下所有曲目的测量记录，键是 track id */
    QHash<qint64, LoudnessRecord> trackLoudnessOfPlaylist(qint64 playlistId) const;
    bool saveTrackLoudness(qint64 trackId, const LoudnessRecord &rec) override;
    bool dropTrackLoudness(qint64 trackId) override;

    /* ---- 全局音量均衡 ---- */
    LoudnessSettings loudnessSettings() const override;
    bool saveLoudnessSettings(const LoudnessSettings &cfg) override;

    /*! 全库已测曲目的测量记录，键是 track id */
    QHash<qint64, LoudnessRecord> allTrackLoudness() const override;
    /*! 不削波上限 = min over 已测 (-1 - (peak - lufs))。
        没有测量记录时 hasUpper 为 false。 */
    double upperLoudnessBound(bool *ok = nullptr) const override;

    /*! 逐曲手动偏移（相对自动增益的差值），键是 track id。
        只返回非零项。 */
    QHash<qint64, double> gainOffsets() const override;
    double gainOffset(qint64 trackId) const override;
    bool setGainOffset(qint64 trackId, double deltaDb) override;
    /*! 清零给定的偏移；ids 为空表示全部 */
    bool clearGainOffsets(const QVector<qint64> &trackIds = {}) override;
    /*! 调节过均衡的曲目 id */
    QVector<qint64> tracksWithGainOffset() const override;

    QString lastError() const { return m_lastError; }

    /* ---- 封面缓存 ----
       缩略图与原始图都以 BLOB 存在 cover_cache 表：
       SQLite 对 100 KB 以内的 BLOB 读取开销低于文件系统往返。 */
    bool saveCover(const QString &contentHash, const QByteArray &full, const QString &mime);
    QByteArray coverFull(const QString &contentHash) const;
    bool hasCover(const QString &contentHash) const;

    /* ---- 歌词 ----
       存原文与格式标识（lrc / 纯文本），解析交给上层：时间轴格式以后
       还可能扩展（逐字、双语），存储层不该被它绑住。 */
    bool saveLyrics(qint64 trackId, const QString &format, const QString &content);
    bool lyricsOf(qint64 trackId, QString *format, QString *content) const;
    bool hasLyrics(qint64 trackId) const;
    bool removeLyrics(qint64 trackId);

signals:
    void libraryChanged();
    void playlistsChanged();

private:
    bool ensureSchema(QString *error);
    void setError(const QString &e);

    /*! 当前线程该用的连接。

        QSqlDatabase 不是线程安全的，一条连接只能被创建它的线程使用。
        所以每个线程各开一条，连到同一个库文件：SQLite 允许这样并发，
        WAL 模式下读也不会被写挡住。

        调用方不必关心自己在哪个线程——用 db() 就行。 */
    QSqlDatabase db() const;

    /*! 写操作的串行化。

        多线程各持一条连接时，SQLite 层面允许多读单写；两个线程同时写
        会撞 SQLITE_BUSY。与其让调用方去重试，不如在这里排队。
        读操作不加锁：WAL 让读看的是一致快照。 */
    class WriteLock
    {
    public:
        explicit WriteLock(const LibraryDatabase *db);
        ~WriteLock();

        WriteLock(const WriteLock &) = delete;
        WriteLock &operator=(const WriteLock &) = delete;

    private:
        const LibraryDatabase *m_owner;
    };

    QSqlDatabase m_db;      //!< 主线程的连接，open() 时建立
    QString m_path;
    QString m_connection;
    QString m_lastError;

    /*! 各线程的连接，键是线程 id。首次用到某个线程时才建。 */
    mutable QHash<Qt::HANDLE, QSqlDatabase> m_threadDb;
    mutable QMutex m_threadDbLock;

    mutable QRecursiveMutex m_writeLock;
};
