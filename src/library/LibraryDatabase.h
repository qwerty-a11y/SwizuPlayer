#pragma once

#include <QMutex>
#include <QObject>
#include <QRecursiveMutex>
#include <QSqlDatabase>
#include <QVector>
#include <QString>
#include <QHash>
#include <QJsonObject>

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
};

/*! 一首曲目的电平测量记录。

    单独成表而不是挂在 tracks 上：它是「对某一段具体内容的一次测量」，
    内容一变（哈希变化）整条作废，和曲目本身的元数据是两回事。
    两种口径各占一列，用哪种由用户在对话框里选。 */
struct LoudnessRecord {
    double peakDb = -200.0;
    double lufsBs1770 = -200.0;
    /*! 短窗响度的分布宽度，稀疏度补偿的依据 */
    double sparsityDb = 0.0;
    /*! 补偿后的响度 */
    double lufsSparsity = -200.0;
    QByteArray envelope;
    /*! 与 LoudnessAnalyzer::kVersion 不符就作废重测 */
    int version = 0;
    bool valid = false;
};

/*! 全局音量均衡配置。只有一行。

    均衡不改动音频文件，只给每首曲目算一个固定增益叠在后处理上。
    作用是跨歌单、跨库播放时响度一致——增益只由曲目和这份配置决定，
    不依赖音频从哪来。 */
enum class LoudnessMode {
    Off = 0,      //!< 不处理
    Fixed = 1,    //!< 固定目标，用户直接给一个 LUFS
    Global = 2    //!< 全局：目标 = 冻结的不削波上限 + 全局偏移
};

struct LoudnessSettings {
    LoudnessMode mode = LoudnessMode::Off;
    double fixedTargetDb = -16.0;
    /*! 不削波上限：把全库拉到同一响度时，最尖那首刚好不碰天花板的目标。
        冻结保存，库变了也不动，只有用户手动重新推算才刷新。 */
    double globalUpperDb = 0.0;
    bool hasUpper = false;
    double globalDeltaDb = 0.0;
    qint64 computedAt = 0;     //!< 上限的推算时刻
};

/*! 本地音乐库数据库（SQLite）。
    曲目按内容哈希唯一；歌单只保存对曲目的引用，同一首曲目出现在多个歌单里不重复占用空间。 */
class LibraryDatabase : public QObject
{
    Q_OBJECT
public:
    explicit LibraryDatabase(QObject *parent = nullptr);
    ~LibraryDatabase() override;

    bool open(const QString &filePath, QString *error = nullptr);
    void close();
    QString filePath() const { return m_path; }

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

    /* ---- 多路径 ----

       同一首音乐的多个存放路径，按 priority 升序就是尝试顺序。
       tracks.path 是当前首选路径的缓存（priority 最小那条的副本），
       读取路径的地方不必都改成列表查询。

       键是内容哈希而不是曲目 id：内容才是这首音乐的身份。
       id 是库自己给的编号，重导入一次就变；哈希不变。 */

    /*! 给一首曲目增加一条存放路径，排在末尾。

        这个文件已经在库里（内容哈希相同）或这条路径已被登记过都返回 false。 */
    bool addTrackPath(const QString &contentHash, const QString &path);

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
    LoudnessRecord trackLoudness(qint64 trackId) const;
    /*! 某个歌单下所有曲目的测量记录，键是 track id */
    QHash<qint64, LoudnessRecord> trackLoudnessOfPlaylist(qint64 playlistId) const;
    bool saveTrackLoudness(qint64 trackId, const LoudnessRecord &rec);
    bool dropTrackLoudness(qint64 trackId);

    /* ---- 全局音量均衡 ---- */
    LoudnessSettings loudnessSettings() const;
    bool saveLoudnessSettings(const LoudnessSettings &cfg);

    /*! 全库已测曲目的测量记录，键是 track id */
    QHash<qint64, LoudnessRecord> allTrackLoudness() const;
    /*! 不削波上限 = min over 已测 (-1 - (peak - lufs))。
        没有测量记录时 hasUpper 为 false。 */
    double upperLoudnessBound(bool *ok = nullptr) const;

    /*! 逐曲手动偏移（相对自动增益的差值），键是 track id。
        只返回非零项。 */
    QHash<qint64, double> gainOffsets() const;
    double gainOffset(qint64 trackId) const;
    bool setGainOffset(qint64 trackId, double deltaDb);
    /*! 清零给定的偏移；ids 为空表示全部 */
    bool clearGainOffsets(const QVector<qint64> &trackIds = {});
    /*! 调节过均衡的曲目 id */
    QVector<qint64> tracksWithGainOffset() const;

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