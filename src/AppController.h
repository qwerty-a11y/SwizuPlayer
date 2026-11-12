#pragma once

#include "library/LibraryDatabase.h"
#include "models/TrackModels.h"
#include "audio/AudioPlayer.h"
#include "audio/LoudnessAnalyzer.h"
#include "core/EngineConfig.h"
#include "SwizuFormatPlugin.h"

#include <QObject>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QUrl>

/*! 界面唯一入口：音乐库、歌单、导入、播放器全部从这里取 */
class AppController : public QObject
{
    Q_OBJECT

public:
    /*! 播放模式：三态互斥 */
    enum RepeatMode {
        RepeatAll = 0,   //!< 列表循环
        RepeatOne = 1,   //!< 单曲循环
        Shuffle = 2      //!< 随机播放
    };
    Q_ENUM(RepeatMode)

    /*! 音乐库的查看维度。切换维度只改变聚合方式，不影响库里有什么。 */
    enum LibraryGroup {
        GroupNone = 0,     //!< 平铺全部曲目
        GroupArtist = 1,
        GroupAlbum = 2,
        GroupFolder = 3
    };
    Q_ENUM(LibraryGroup)

    Q_PROPERTY(TrackListModel *libraryTracks READ libraryTracks CONSTANT)
    Q_PROPERTY(PlaylistListModel *playlists READ playlists CONSTANT)
    Q_PROPERTY(TrackListModel *playlistTracks READ playlistTracks CONSTANT)
    Q_PROPERTY(AudioPlayer *player READ player CONSTANT)
    Q_PROPERTY(TrackListModel *queue READ queue CONSTANT)
    Q_PROPERTY(int queueIndex READ queueIndex NOTIFY queueChanged)
    Q_PROPERTY(int queueCount READ queueCount NOTIFY queueChanged)
    Q_PROPERTY(RepeatMode repeatMode READ repeatMode WRITE setRepeatMode NOTIFY repeatModeChanged)
    Q_PROPERTY(bool recursiveScan READ recursiveScan WRITE setRecursiveScan NOTIFY recursiveScanChanged)
    Q_PROPERTY(QString repeatIcon READ repeatIcon NOTIFY repeatModeChanged)
    Q_PROPERTY(qint64 likedPlaylistId READ likedPlaylistId NOTIFY playlistsReloaded)
    Q_PROPERTY(QString currentPlaylistCover READ currentPlaylistCover NOTIFY currentPlaylistChanged)
    Q_PROPERTY(bool currentPlaylistIsSystem READ currentPlaylistIsSystem NOTIFY currentPlaylistChanged)

    Q_PROPERTY(LibraryGroup libraryGroup READ libraryGroup WRITE setLibraryGroup NOTIFY libraryGroupChanged)
    Q_PROPERTY(bool libraryGroupOpened READ libraryGroupOpened NOTIFY libraryGroupChanged)
    Q_PROPERTY(QString libraryGroupKey READ libraryGroupKey NOTIFY libraryGroupChanged)
    Q_PROPERTY(QString libraryGroupTitle READ libraryGroupTitle NOTIFY libraryGroupChanged)
    Q_PROPERTY(QVariantList libraryGroups READ libraryGroups NOTIFY libraryChanged)

    /* ---- 歌单音量均衡 ---- */
    Q_PROPERTY(QVariantList loudnessRows READ loudnessRows NOTIFY loudnessReady)
    Q_PROPERTY(double suggestedLufs READ suggestedLufs NOTIFY loudnessReady)
    Q_PROPERTY(bool analyzingLoudness READ analyzingLoudness NOTIFY loudnessReady)
    /*! 已测完的曲目数与总数，界面据此显示进度 */
    Q_PROPERTY(int loudnessDone READ loudnessDone NOTIFY loudnessProgress)
    Q_PROPERTY(int loudnessTotal READ loudnessTotal NOTIFY loudnessProgress)
    /*! 正在试听的曲目 id，-1 表示没有。界面据此把试听按钮切成中止 */
    Q_PROPERTY(qint64 auditionTrackId READ auditionTrackId NOTIFY auditionChanged)
    /*! 当前使用的响度口径，取值同 LoudnessAlgorithm */
    Q_PROPERTY(int loudnessAlgorithm READ loudnessAlgorithm WRITE setLoudnessAlgorithm
               NOTIFY loudnessAlgorithmChanged)

    /*! 均衡列表的排序方式 */
    enum LoudnessSort {
        SortClippedFirst = 0,   //!< 默认：削波置顶，其余保持歌单顺序
        SortByPeak = 1,         //!< 峰值从高到低
        SortByLufs = 2          //!< 平均响度从高到低
    };
    Q_ENUM(LoudnessSort)

    Q_PROPERTY(qint64 currentTrackId READ currentTrackId NOTIFY queueChanged)
    Q_PROPERTY(QString currentLyric READ currentLyric NOTIFY currentLyricChanged)
    Q_PROPERTY(bool lyricsAvailable READ lyricsAvailable NOTIFY currentLyricChanged)
    Q_PROPERTY(int currentLyricIndex READ currentLyricIndex NOTIFY currentLyricChanged)
    Q_PROPERTY(int libraryCount READ libraryCount NOTIFY libraryChanged)
    Q_PROPERTY(QString currentPlaylistName READ currentPlaylistName NOTIFY currentPlaylistChanged)
    Q_PROPERTY(QString lastImportSummary READ lastImportSummary NOTIFY libraryChanged)

public:
    explicit AppController(QObject *parent = nullptr);
    ~AppController() override;

    TrackListModel *libraryTracks() { return &m_libraryModel; }
    PlaylistListModel *playlists() { return &m_playlistModel; }
    TrackListModel *playlistTracks() { return &m_playlistModel_tracks; }
    AudioPlayer *player() const { return m_player; }
    TrackListModel *queue() { return &m_queueModel; }
    int queueIndex() const { return m_queueIndex; }
    int queueCount() const { return m_queueModel.count(); }
    /*! 当前曲目 id，队列为空时为 -1 */
    qint64 currentTrackId() const;

    RepeatMode repeatMode() const { return m_repeatMode; }
    void setRepeatMode(RepeatMode mode);
    Q_INVOKABLE void cycleRepeatMode();

    /*! 当前播放模式对应的图标名与激活态，供界面直接绑定 */
    QString repeatIcon() const;

    int libraryCount() const;

    /* ---- 音乐库分类查看 ---- */

    LibraryGroup libraryGroup() const { return m_libraryGroup; }
    void setLibraryGroup(LibraryGroup group);
    /*! 是否已经点进某个分组。用独立开关而不是"键是否为空"来表示，
        因为"未知歌手"本身就是一个合法分组，它的键就是空串。 */
    bool libraryGroupOpened() const { return m_groupOpened; }
    QString libraryGroupKey() const { return m_libraryGroupKey; }
    /*! 当前维度的分组清单：[{ key, label, count }]，顺序已排好 */
    QVariantList libraryGroups() const { return m_libraryGroups; }
    /*! 分组视图的标题；未进入分组时为空 */
    QString libraryGroupTitle() const;

    Q_INVOKABLE void openLibraryGroup(const QString &key);
    Q_INVOKABLE void closeLibraryGroup();

    /*! 把歌单里第 from 首挪到第 to 首。曲目顺序只存在于库里的 position 上，
        没有别的表达方式，所以改完要整份重读。 */
    /*! 把歌单里第 from 首挪到第 to 首。松手时调一次。 */
    Q_INVOKABLE void movePlaylistTrack(int from, int to);

    /* ---- 歌单音量均衡 ----

        不改动音频文件：整张歌单量一遍电平，算出一组固定增益存进库里，
        从该歌单起播时叠加在后处理上。目标响度要同时满足两件事——
        各曲平均响度拉到同一个值，且抬升之后谁的峰都不能越过 -1 dBFS。 */

    /*! 一首曲目在均衡里的状态，界面直接吃这个 */
    struct LoudnessRow {
        qint64 trackId = -1;
        QString title;
        double peakDb = -200.0;

        /*! 两种口径各存一份，界面把它们都列出来供对照 */
        double lufsBs1770 = -200.0;
        double lufsSparsity = -200.0;

        /*! 短窗响度分布宽度，稀疏素材显著偏大。界面用它提示补偿了多少 */
        double sparsityDb = 0.0;

        /*! 按当前选定口径取出的值，增益就是拿它算的 */
        double lufs = -200.0;

        double gainDb = 0.0;
        bool clipped = false;
        QVector<float> envelope;
        /*! 封面图源，取不到时为空 */
        QString coverPath;
    };

    QVariantList loudnessRows() const { return m_loudnessRows; }
    double suggestedLufs() const { return m_suggestedLufs; }
    bool analyzingLoudness() const { return m_analyzing; }
    int loudnessDone() const { return m_loudnessDone; }
    int loudnessTotal() const { return m_loudnessTotal; }
    qint64 auditionTrackId() const { return m_auditionTrackId; }

    /*! 后台把整张歌单量一遍，完成后 loudnessReady 带出结果 */
    Q_INVOKABLE void analyzePlaylistLoudness(qint64 playlistId);
    /*! 用新的目标响度重算一遍增益，只在界面拖动时调用 */
    Q_INVOKABLE void previewLoudness(double targetLufs);
    /*! 换一种排序方式。只重排现有结果，不重算增益 */
    Q_INVOKABLE void setLoudnessSort(int mode);

    /*! 换一种响度口径。已测的数据里两种值都存着，切换后不必重测 */
    int loudnessAlgorithm() const { return m_loudnessAlgorithm; }
    void setLoudnessAlgorithm(int algo);
    /*! 按待确认的增益试听某一首。

        走独立的播放器与输出，不碰主播放器的曲目、进度和队列——
        试听不该把正在听的歌顶掉。 */
    Q_INVOKABLE void auditionTrack(qint64 trackId, double gainDb);
    /*! 结束试听。对话框关掉时必须调用，否则声音会一直响 */
    Q_INVOKABLE void stopAudition();
    /*! 按用户确认的目标响度与逐曲微调写入数据库 */
    Q_INVOKABLE bool commitPlaylistLoudness(qint64 playlistId, double targetLufs,
                                             const QVariantList &rows);
    Q_INVOKABLE bool playlistLoudnessEnabled(qint64 playlistId) const;
    Q_INVOKABLE void setPlaylistLoudnessEnabled(qint64 playlistId, bool on);
    /*! 抹掉这个歌单的全部均衡设置，回到没做过均衡的状态 */
    Q_INVOKABLE bool clearPlaylistLoudness(qint64 playlistId);
    QString currentPlaylistName() const { return m_currentPlaylistName; }
    QString lastImportSummary() const { return m_importSummary; }
    LibraryDatabase *database() { return &m_db; }

public slots:
    void initialize();

    /*! 导入文件；按内容哈希去重，重复的跳过 */
    int importFiles(const QList<QUrl> &urls);
    int importFolder(const QUrl &folder);

    /*! 播放 */
    void playPlaylistTrack(int row);
    bool playLibraryTrack(int row);

    /*! 歌单 */
    qint64 createPlaylist(const QString &name);
    void openPlaylist(qint64 playlistId);
    void renamePlaylist(qint64 playlistId, const QString &name);
    void deletePlaylist(qint64 playlistId);
    void removeTrackFromPlaylist(qint64 playlistId, qint64 trackId);

    void reloadLibrary();
    void reloadPlaylists();

    /*! 退出时保存 / 启动时恢复：队列、当前曲目、进度、音量、播放模式 */
    void saveSession();
    void restoreSession();

    /*! 音乐库搜索过滤（空串恢复全部） */
    void setSearchFilter(const QString &text);

    /*! 队列控制 */
    void playNext();
    void playPrevious();
    void playQueueAt(int row);

    /*! 编辑曲目元数据 */
    bool updateTrackMeta(qint64 trackId, const QString &title,
                         const QString &artist, const QString &album);
    void removeTrack(qint64 trackId);

    /*! 批量移除，返回实际删除条数 */
    int removeTracks(const QVariantList &trackIds);
    /*! 批量加入歌单 */
    int addTracksToPlaylist(qint64 playlistId, const QVariantList &trackIds);
    void toggleLike(qint64 trackId);

    /*! 插到当前曲目之后立即播放 */
    void enqueueNext(qint64 trackId);

    /*! 从播放队列移除指定行（不弹确认） */
    void removeFromQueue(int row);
    /*! 清空整个播放队列，并停止当前播放 */
    Q_INVOKABLE void clearQueue();

    /*! "我喜欢的音乐"歌单 id */
    qint64 likedPlaylistId() const { return m_likedPlaylistId; }
    QString currentPlaylistCover() const;
    bool currentPlaylistIsSystem() const { return m_currentPlaylistIsSystem; }
    bool isLiked(qint64 trackId) const;

    /*! 用指定图片替换某曲目的封面 */
    bool updateTrackCover(qint64 trackId, const QUrl &imageUrl);

    /*! 导入时是否递归子目录 */
    /*! 界面设置的通用持久化读写（存在 ui/ 分组下） */
    Q_INVOKABLE QVariant setting(const QString &key, const QVariant &defaultValue = QVariant()) const;
    Q_INVOKABLE void setSetting(const QString &key, const QVariant &value);

    bool recursiveScan() const;
    void setRecursiveScan(bool on);

    QVariantMap trackMeta(qint64 trackId) const;


    /*! 该曲目当前格式声明了哪些上下文操作。宿主只负责显示，不理解其含义。 */
    Q_INVOKABLE QVariantList trackActions(qint64 trackId);
    /*! 执行该曲目上的某个上下文操作 */
    Q_INVOKABLE bool runTrackAction(qint64 trackId, const QString &actionId);

    /*! 供格式插件回调：它改变了自身状态，界面可据此刷新 */
    void notifyFormatStateChanged() { emit formatStateChanged(); }

    /* ---- 歌词 ---- */

    QString currentLyric() const { return m_currentLyric; }
    bool lyricsAvailable() const { return !m_lyrics.isEmpty(); }

    /*! 从文件导入歌词：LRC 或整篇纯文本，编码自动识别 */
    Q_INVOKABLE bool importLyrics(qint64 trackId, const QUrl &file);
    /*! 从音频文件内嵌标签里取歌词（ID3v2 USLT / Vorbis LYRICS / APE Lyrics） */
    Q_INVOKABLE bool importEmbeddedLyrics(qint64 trackId);
    /*! 该曲目在库里是否已有歌词 */
    Q_INVOKABLE bool trackHasLyrics(qint64 trackId) const;

    /* ---- 重新读取元数据 ----

        文件可能被重新编码、补了标签、整段换掉。重读之后：
         · 元数据整行覆盖；
         · 内容哈希变了就把库里对它的引用一起搬过去（歌单存的是 id，
           不受影响；播放队列存的是快照，要跟着换）；
         · 新身份若与另一首现存曲目相同，这一首不动，两首一起报给用户，
           由他决定删哪个。 */
    Q_INVOKABLE void refreshTracks(const QVariantList &trackIds);
    /*! 删除该曲目的歌词 */
    Q_INVOKABLE void clearLyrics(qint64 trackId);
    /*! 整份歌词，供详情页滚动展示：[{ time, text }] */
    Q_INVOKABLE QVariantList lyricLines() const;
    /*! 当前播放到第几行，未开始为 -1。
        做成属性而不是 Q_INVOKABLE：界面要用绑定跟随它，而方法调用不会
        因为内部状态变化而重新求值，高亮和居中都会停在那里不动。 */
    int currentLyricIndex() const { return m_lyricIndex; }

    /* ---- 插件声明的设置页 ---- */

    Q_INVOKABLE QStringList pluginSettingOwners() const;
    Q_INVOKABLE QString pluginDisplayName(const QString &pluginId) const;
    Q_INVOKABLE QVariantList pluginSettings(const QString &pluginId) const;
    Q_INVOKABLE void setPluginSetting(const QString &pluginId, const QString &key,
                                      const QVariant &value);
    Q_INVOKABLE void setPluginSettingFromUrl(const QString &pluginId, const QString &key,
                                             const QUrl &url);


signals:
    void libraryChanged();
    void queueChanged();
    void repeatModeChanged();
    void recursiveScanChanged();
    void playlistsReloaded();
    void currentPlaylistChanged();
    /*! 某个插件的设置被改动，界面可据此刷新 */
    void pluginSettingsChanged(const QString &pluginId);
    /*! 当前歌词行或可用性发生变化 */
    void currentLyricChanged();
    /*! 歌词被替换（换曲、导入、清除），界面据此刷新 */
    void lyricsChanged();
    /*! 电平分析有进展或完成 */
    void loudnessReady();
    /*! 进度推进（每测完一首） */
    void loudnessProgress();
    /*! 换了响度口径 */
    void loudnessAlgorithmChanged();

    /*! 开始或结束了试听 */
    void auditionChanged();
    /*! 分组维度、是否展开、当前分组任一变化 */
    void libraryGroupChanged();
    /*! 某个格式插件改变了自身状态，界面可据此刷新 */
    void formatStateChanged();
    /*! 需要让用户看到的一句话结果 */
    void notice(const QString &text);

private:
    /*! recognized 用于区分「不是音频」和「音频但没读进来」：
        前者在文件夹扫描里是常态，不该计入失败。 */
    qint64 importOneFile(const QString &path, bool *wasDuplicate, bool *recognized = nullptr);
    bool startQueue(const QVector<TrackRecord> &tracks, int row);
    bool playQueueItem();
    void prepareNextTrack();

    /*! includePosition=false 时不写进度（切歌时的快照），
        非正常退出后恢复会从曲目开头起播 */
    void saveSessionState(bool includePosition);

    /*! 状态类改动（音量、播放模式等）延迟落盘，避免拖动时高频写 */
    void scheduleSessionSave();

    LibraryDatabase m_db;
    TrackListModel m_libraryModel;
    PlaylistListModel m_playlistModel;
    TrackListModel m_playlistModel_tracks;
    AudioPlayer *m_player = nullptr;
    /*! 试听专用实例。与主播放器各自持有一套解码器与输出，互不干扰 */
    AudioPlayer *m_audition = nullptr;
    /*! 正在试听的曲目，-1 表示没有 */
    qint64 m_auditionTrackId = -1;


    qint64 m_currentPlaylistId = -1;
    qint64 m_likedPlaylistId = -1;
    bool m_currentPlaylistIsSystem = false;
    QString m_currentPlaylistName;
    QString m_importSummary;
    QString m_searchFilter;
    QTimer m_sessionSaveTimer;

    LibraryGroup m_libraryGroup = GroupNone;
    bool m_groupOpened = false;
    QString m_libraryGroupKey;
    QVariantList m_libraryGroups;

    /* ---- 音量均衡 ---- */
    QVector<LoudnessRow> m_loudnessData;
    QVariantList m_loudnessRows;
    double m_suggestedLufs = -18.0;
    bool m_analyzing = false;
    int m_loudnessDone = 0;
    int m_loudnessTotal = 0;
    int m_loudnessSort = SortClippedFirst;
    /*! 默认走稀疏补偿口径：它对密集素材与标准值完全一致，只在能量集中到
        时间轴上少数几个点时才会不同，也就是标准口径真正偏低的那类素材。 */
    int m_loudnessAlgorithm = int(LoudnessAlgorithm::Sparsity);
    /*! 当前队列是从哪个歌单起播的；-1 表示不是从歌单来的 */
    qint64 m_queuePlaylistId = -1;
    /*! 该歌单的逐曲增益，起播时载入，切歌时查表 */
    QHash<qint64, double> m_playlistGains;

    /*! 由测量结果推出目标响度，并算出每首的增益与削波标记 */
    void rebuildLoudnessRows(double targetLufs);
    /*! 测量收尾：结果写回库，再交给界面 */
    void finishLoudness(const QVector<LoudnessRow> &rows);
    /*! 按当前排序方式重排结果表 */
    void sortLoudnessRows();
    /*! 把当前增益应用到播放器的后处理上 */
    void applyQueueGain();

    /*! 一条曲目在某个维度下归入哪个键；空串表示该字段没填 */
    static QString groupKeyOf(const TrackRecord &t, LibraryGroup group);
    /*! 键对应的显示名，空键给出"未知…" */
    static QString groupLabelOf(const QString &key, LibraryGroup group);
    /*! 按当前维度重新聚合分组清单 */
    void rebuildGroups(const QVector<TrackRecord> &tracks);

    TrackListModel m_queueModel;
    QVector<TrackRecord> m_queueSource;   // 用于随机播放的原始顺序
    int m_queueIndex = -1;
    RepeatMode m_repeatMode = RepeatAll;

    /*! 交给格式插件使用的宿主能力表 */
    SwizuHost m_host{};

    /*! 一个时间点的歌词。

        同一时刻可以有多条——翻译歌词就是这么排的：原文和译文的行首
        时间戳完全一致。按时间点归组之后，它们共享同一行高亮。 */
    struct LyricLine {
        qint64 timeMs = 0;
        QStringList texts;
    };

    /*! 一轮重读在后台算出的结果，回到主线程才落库 */
    struct RefreshOutcome {
        qint64 id = -1;
        QString path;
        QString newHash;
        AudioMetadata meta;
        bool ok = false;
    };

    /*! 把后台结果写进库，并同步播放队列 */
    void applyRefresh(const QVector<RefreshOutcome> &outcomes);

    /*! 把已从库里删掉的曲目从播放队列中摘除，并纠正当前索引。

        队列是「接下来要放什么」的清单。库里没有的曲目留在上面就是死条目：
        播到它会直接失败，预载也会指向一个不存在的文件。 */
    void dropFromQueue(const QSet<qint64> &deletedIds);

    /*! 换曲时重新载入该曲目的歌词 */
    void loadLyricsFor(qint64 trackId);
    /*! 按播放位置刷新当前行 */
    void updateCurrentLyric();
    static QVector<LyricLine> parseLrc(const QString &content);
    /*! 无时间轴的整篇歌词，时间一律取 -1 */
    static QVector<LyricLine> parsePlain(const QString &content);
    /*! 按内容判定歌词格式标识，供落库与日后再解析 */
    static QString lyricsFormatOf(const QString &content);

    QVector<LyricLine> m_lyrics;
    int m_lyricIndex = -1;
    QString m_currentLyric;

    /*! 加载任务的世代号：新请求会作废尚未完成的旧请求 */
    quint64 m_loadToken = 0;
    quint64 m_nextToken = 0;
};