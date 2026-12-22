#pragma once

#include "audio/AudioTypes.h"
#include "library/LibraryDatabase.h"
#include "models/TrackModels.h"
#include "playback/PlaybackOrigin.h"

#include <QObject>
#include <QVariantList>

#include <memory>

class PlaybackService;
class DuplicateService;

/*! 音乐库：曲目清单、分组浏览、搜索、导入、元数据维护。

    拥有库的展示模型与分组状态。只管"库里有什么、怎么归类"，
    播放交给 PlaybackService，歌单交给 PlaylistService。 */
class FileRevealer;

class LibraryService : public QObject, public PlaybackOrigin
{
    Q_OBJECT
    Q_PROPERTY(TrackListModel *tracks READ tracks CONSTANT)
    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(Group group READ group WRITE setGroup NOTIFY groupChanged)
    Q_PROPERTY(bool groupOpened READ groupOpened NOTIFY groupChanged)
    Q_PROPERTY(QString groupKey READ groupKey NOTIFY groupChanged)
    Q_PROPERTY(QString groupTitle READ groupTitle NOTIFY groupChanged)
    Q_PROPERTY(QVariantList groups READ groups NOTIFY changed)
    Q_PROPERTY(QString lastImportSummary READ lastImportSummary NOTIFY changed)
public:
    /*! 音乐库的查看维度。切换维度只改变聚合方式，不影响库里有什么。 */
    enum Group {
        GroupNone = 0,     //!< 平铺全部曲目
        GroupArtist = 1,
        GroupAlbum = 2,
        GroupFolder = 3
    };
    Q_ENUM(Group)

    explicit LibraryService(LibraryDatabase *db, QObject *parent = nullptr);
    ~LibraryService() override;

    /*! 播放服务：曲目被删时要通知它把死条目摘掉 */
    void setPlayback(PlaybackService *playback) { m_playback = playback; }
    void setDuplicates(DuplicateService *duplicates) { m_duplicates = duplicates; }

    TrackListModel *tracks() { return &m_model; }
    const QVector<TrackRecord> &records() const { return m_model.tracks(); }
    int count() const { return m_model.count(); }

    Group group() const { return m_group; }
    void setGroup(Group g);
    bool groupOpened() const { return m_groupOpened; }
    QString groupKey() const { return m_groupKey; }
    QString groupTitle() const;
    QVariantList groups() const { return m_groups; }
    QString lastImportSummary() const { return m_importSummary; }

    Q_INVOKABLE void openGroup(const QString &key);
    Q_INVOKABLE void closeGroup();
    Q_INVOKABLE void setSearchFilter(const QString &text);

    /*! 导入文件；按内容哈希去重，重复的跳过 */
    Q_INVOKABLE int importFiles(const QList<QUrl> &urls);
    Q_INVOKABLE int importFolder(const QUrl &folder);

    /*! 找同目录下的同名歌词文件并读出内容。

        扩展名按 .lrc / .LRC 认，文件名取音频文件去扩展名后的主干。
        编码用与歌词解码相同的一套（UTF-8 优先，不成就按 GB18030）。

        返回空表示没有这个文件。静态的，导入与刷新两条路都能直接用。 */
    static QString externalLyricFor(const QString &audioPath);

    /*! 导入一个文件夹，返回本轮涉及的曲目 id（新入库的与已存在的都在内）。

        和 importFolder 的差别只在返回值：那边只回新增数量，够界面上报一句；
        这边要把 id 交出去，让调用方把它们装进新建的歌单。 */
    Q_INVOKABLE QVariantList importFolderTracks(const QUrl &folder);

    Q_INVOKABLE QVariantMap trackMeta(qint64 trackId) const;
    /*! 按音乐库 id 取完整记录，供其他来源读取音乐库元数据。 */
    TrackRecord trackRecord(qint64 trackId) const;
    /*! 把单个文件加入音乐库（按内容哈希去重），返回音乐库曲目 id；无法识别返回 -1。
        added 非空时告知这次是新入库还是只给已有曲目补了一条路径。 */
    qint64 importFileToLibrary(const QString &path, bool *added = nullptr);
    /*! 独立歌单转为常规歌单时导入单个文件：先只按内容哈希查库，已有同哈希曲目就
        复用库中那一条（元数据、封面等一律以音乐库为准，不拿独立歌单缓存覆盖）；
        没有同哈希才按普通流程入库。matchedExisting 告知是否命中了库中已有条目。
        不在这里刷新模型，调用方处理完整批后统一 reload()。 */
    qint64 importFileForPlaylistConversion(const QString &path, bool *matchedExisting = nullptr);
    Q_INVOKABLE bool updateTrackMeta(qint64 trackId, const QString &title,
                                     const QString &artist, const QString &album);
    Q_INVOKABLE bool updateTrackCover(qint64 trackId, const QUrl &imageUrl);
    /*! 应用在线检索到的曲目信息；空字段表示保留原值。封面字节与歌词直接写入资料库缓存。 */
    bool applyOnlineMetadata(qint64 trackId, const QString &title, const QString &artist,
                             const QString &album, const QByteArray &coverData,
                             const QString &coverMime, const QString &lyrics,
                             QString *error = nullptr);

    /*! 一首曲目的完整属性，供属性窗口显示。

        比 trackMeta 多的是只读的说明性信息：文件大小、码率、全部存放路径。
        码率不存库——它是文件大小与时长算出来的，存下来只会和真相脱节。 */
    Q_INVOKABLE QVariantMap trackProperties(qint64 trackId) const;

    /*! 在文件管理器里定位某条路径。路径无效或文件不在时返回 false。 */
    Q_INVOKABLE bool revealPath(const QString &path);

    Q_INVOKABLE void removeTrack(qint64 trackId);
    /*! 批量移除，返回实际删除条数 */
    Q_INVOKABLE int removeTracks(const QVariantList &trackIds);
    /*! 重新读取元数据：文件可能被重新编码、补了标签、整段换掉 */
    Q_INVOKABLE void refreshTracks(const QVariantList &trackIds);
    /*! 将条目的某条路径拆成独立曲目。仅从“待试听核实”由用户确认后调用，不删除文件。 */
    Q_INVOKABLE bool splitTrackPath(qint64 trackId, const QString &path);

    /*! 从库里重读一遍当前维度 */
    void reload();

    /*! 以当前列表为队列起播第 row 首。库不属于任何歌单，均衡不生效 */
    /*! 从某一行起播 */
    Q_INVOKABLE bool playTrack(int row);

    /* ---- 音乐库作为播放来源：播放器只通过这些方法取数据、收回调 ---- */
    QString originId() const override { return QStringLiteral("library"); }
    int loudnessContext() const override { return 0; }
    void reportPathAttempt(const PlaybackTrack &track, const QString &okPath,
                           const QStringList &failed) override;
    QVector<PlaybackTrack> tracksForKeys(const QStringList &keys) override;
    QVector<PlaybackTrack> tracksForLocalIds(const QVector<qint64> &ids) override;
    LoudnessStore *loudnessStore() override;
    bool supportsPathRepair() const override { return true; }
    bool repairTrackPath(const PlaybackTrack &track, const QString &newPath,
                         PlaybackTrack *updated, QString *message) override;

    /*! 把音乐库曲目转成统一播放描述。歌单提交给播放器的都是这个类型。 */
    PlaybackTrack playbackTrackFor(const TrackRecord &t);
    QVector<PlaybackTrack> playbackTracks(const QVector<TrackRecord> &tracks);

    /*! 用指定文件更新/替换某首曲目（缺失弹窗与体检的「更新条目」共用）。

        哈希相同：给这首加一条可用路径并置顶；
        哈希变了且不冲突：原地更新条目的哈希、元数据、 与首选路径，引用它的地方 id 不变；
        哈希与其他曲目冲突：把引用全部并到已有的那首，旧条目删除。
        返回是否成功，resultId 给出更新后代表该位置的曲目 id。 */
    bool repairTrackWithFile(qint64 trackId, const QString &newPath,
                             qint64 *resultId = nullptr, QString *message = nullptr);

signals:
    void changed();
    void groupChanged();
    void notice(const QString &text);

private:
    /*! 一条曲目在某个维度下归入哪个键；空串表示该字段没填 */
    static QString keyOf(const TrackRecord &t, Group g);
    /*! 键对应的显示名，空键给出"未知…" */
    static QString labelOf(const QString &key, Group g);
    void rebuildGroups(const QVector<TrackRecord> &tracks);

    /*! recognized 用于区分「不是音频」和「音频但没读进来」：
        前者在文件夹扫描里是常态，不该计入失败。 */
    qint64 importOneFile(const QString &path, bool *wasDuplicate, bool *recognized = nullptr,
                         bool matchAnyHash = false);

    /*! 一轮重读在后台算出的结果，回到主线程才落库 */
    struct RefreshOutcome {
        qint64 id = -1;
        QString path;
        QString newHash;
        AudioMetadata meta;
        bool ok = false;
    };
    void applyRefresh(const QVector<RefreshOutcome> &outcomes);

    /*! 在文件管理器里定位文件。按平台造，构造时确定一次即可 */
    std::unique_ptr<FileRevealer> m_revealer;

    LibraryDatabase *m_db = nullptr;
    PlaybackService *m_playback = nullptr;
    DuplicateService *m_duplicates = nullptr;
    TrackListModel m_model;

    Group m_group = GroupNone;
    bool m_groupOpened = false;
    QString m_groupKey;
    QVariantList m_groups;
    QString m_searchFilter;
    QString m_importSummary;
};
