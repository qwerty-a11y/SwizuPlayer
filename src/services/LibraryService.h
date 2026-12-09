#pragma once

#include "audio/AudioTypes.h"
#include "library/LibraryDatabase.h"
#include "models/TrackModels.h"

#include <QObject>
#include <QVariantList>

#include <memory>

class PlaybackService;

/*! 音乐库：曲目清单、分组浏览、搜索、导入、元数据维护。

    拥有库的展示模型与分组状态。只管"库里有什么、怎么归类"，
    播放交给 PlaybackService，歌单交给 PlaylistService。 */
class FileRevealer;

class LibraryService : public QObject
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
    /*! 音乐库的查看维度。切换维度只改变聚合方式，不影响库里有什么。
        Adjusted 不是聚合维度，而是"只列出调过均衡的曲目"的筛选视图。 */
    enum Group {
        GroupNone = 0,     //!< 平铺全部曲目
        GroupArtist = 1,
        GroupAlbum = 2,
        GroupFolder = 3,
        GroupAdjusted = 4  //!< 只列出手动调过均衡的曲目
    };
    Q_ENUM(Group)

    explicit LibraryService(LibraryDatabase *db, QObject *parent = nullptr);
    ~LibraryService() override;

    /*! 播放服务：曲目被删时要通知它把死条目摘掉 */
    void setPlayback(PlaybackService *playback) { m_playback = playback; }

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
    Q_INVOKABLE bool updateTrackMeta(qint64 trackId, const QString &title,
                                     const QString &artist, const QString &album);
    Q_INVOKABLE bool updateTrackCover(qint64 trackId, const QUrl &imageUrl);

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

    /*! 从库里重读一遍当前维度 */
    void reload();

    /*! 以当前列表为队列起播第 row 首。库不属于任何歌单，均衡不生效 */
    /*! 从某一行起播 */
    Q_INVOKABLE bool playTrack(int row);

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
    qint64 importOneFile(const QString &path, bool *wasDuplicate, bool *recognized = nullptr);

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
    TrackListModel m_model;

    Group m_group = GroupNone;
    bool m_groupOpened = false;
    QString m_groupKey;
    QVariantList m_groups;
    QString m_searchFilter;
    QString m_importSummary;
};
