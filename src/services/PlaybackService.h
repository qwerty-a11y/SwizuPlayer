#pragma once

#include "audio/AudioPlayer.h"
#include "models/TrackModels.h"
#include "plugin/DecoderFactory.h"

#include <QObject>
#include <QSet>
#include <QTimer>
#include <QVector>

#include <functional>
#include <optional>



class LibraryDatabase;

/*! 播放队列与走带。

    拥有"接下来放什么"这件事的全部状态：队列内容、当前索引、循环模式。
    不认识界面，也不认识歌单页——换队列由调用方把曲目列表和来源歌单 id
    一起交进来。切曲后通过 trackChanged 通知外部去更新歌词与增益。

    曲目可能存在于多个位置。挑选「这次从哪个文件读」也在这里：
    它不是一次独立查询，而是播放准备的一部分，跟打开、预载是同一件事。 */
class PlaybackService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(TrackListModel *queue READ queue CONSTANT)
    Q_PROPERTY(int queueIndex READ queueIndex NOTIFY queueChanged)
    Q_PROPERTY(int queueCount READ queueCount NOTIFY queueChanged)
    Q_PROPERTY(RepeatMode repeatMode READ repeatMode WRITE setRepeatMode NOTIFY repeatModeChanged)
    Q_PROPERTY(QString repeatIcon READ repeatIcon NOTIFY repeatModeChanged)
public:
    /*! 播放模式：三态互斥 */
    enum RepeatMode {
        RepeatAll = 0,   //!< 列表循环
        RepeatOne = 1,   //!< 单曲循环
        Shuffle = 2      //!< 随机播放
    };
    Q_ENUM(RepeatMode)

    PlaybackService(LibraryDatabase *db, QObject *parent = nullptr);

    /*! 主播放器由外部创建，这里只持有引用 */
    void setPlayer(AudioPlayer *player) { m_player = player; }

    TrackListModel *queue() { return &m_queueModel; }
    int queueIndex() const { return m_index; }
    int queueCount() const { return m_queueModel.count(); }
    /*! 当前曲目 id，队列为空时为 -1 */
    qint64 currentTrackId() const;

    RepeatMode repeatMode() const { return m_repeatMode; }
    void setRepeatMode(RepeatMode mode);
    Q_INVOKABLE void cycleRepeatMode();
    /*! 当前播放模式对应的图标名 */
    QString repeatIcon() const;

    /*! 起播位置。

        随机模式下这两种语义不一样，所以要分开说清楚：
          FromRow  —— 用户点了某一首，这首必须先播，其余打乱
          Anywhere —— 用户说「播放全部」，随机下一首即可，不必从头 */
    enum class StartAt {
        FromRow,
        Anywhere,
    };

    /*! 用一批曲目接管队列并起播。

        随机模式下整批立刻打乱；第一首播哪个由 at 决定。 */
    bool start(const QVector<TrackRecord> &tracks, int row,
               StartAt at = StartAt::FromRow);

    Q_INVOKABLE void playQueueAt(int row);
    Q_INVOKABLE void playNext();
    Q_INVOKABLE void playPrevious();

    /*! 从队列移除指定行（不弹确认） */
    Q_INVOKABLE void removeFromQueue(int row);
    /*! 清空整个播放队列，并停止当前播放 */
    Q_INVOKABLE void clearQueue();
    /*! 插到当前曲目之后立即播放 */
    Q_INVOKABLE void enqueueNext(qint64 trackId);

    /*! 队列里全部曲目的 id，按当前顺序。

        界面要「把整个队列收藏起来」时用它，不必在 QML 里逐行问模型——
        那既慢又容易和队列变动错位。 */
    Q_INVOKABLE QVariantList queueTrackIds() const;

    /*! 曲目在库中被删除后，把它们从队列里摘掉并纠正索引 */
    void dropTracks(const QSet<qint64> &deletedIds);

    /*! 曲目换了内容哈希：队列存的是快照，封面地址要跟着更新 */
    void patchHashes(const QHash<qint64, QString> &rehashed);

    /*! 曲目换了首选路径：队列快照里的 path 要跟着更新，
        否则「当前播放」那一行按路径比对会高亮不上 */
    void patchPaths(const QHash<qint64, QString> &repathed);

    /*! includePosition=false 时不写进度（切歌时的快照），
        非正常退出后恢复会从曲目开头起播 */
    void saveSession(bool includePosition);
    /*! 启动时恢复队列与播放位置。恢复完通知外部去接增益与歌词 */
    void restoreSession();

signals:
    void queueChanged();
    /*! 需要告诉用户的一句话。目前只有「这首的所有路径都不可用」会用到 */
    void notice(const QString &text);
    void repeatModeChanged();
    /*! 当前曲目换了（索引变化或队列内容变化），带上新曲目 id */
    void trackChanged(qint64 trackId);

private:
    bool playCurrent();
    void prepareNextTrack();
    /*! 状态类改动（音量、播放模式等）延迟落盘，避免拖动时高频写 */
    void scheduleSave();

    LibraryDatabase *m_db = nullptr;
    AudioPlayer *m_player = nullptr;

    /*! 打乱一批曲目，并让 keepFirst 指定的那首留在队首。

        随机播放的两处（进入随机模式、整批替换队列）都要这一下，
        所以提出来只写一份：任何一处忘了打乱，用户看到的就是
        「随机没生效」。 */
    static QVector<TrackRecord> shuffledWithFirst(const QVector<TrackRecord> &tracks,
                                                  int keepFirst);

    /*! 这首曲目记着的全部存放位置，按优先级升序。

        库里没有路径记录时退回 tracks.path——早先的曲目只有一条路径，
        迁移会补上，但这里留一手不至于因为缺记录就播不了。 */
    QStringList pathCandidates(const TrackRecord &rec) const;

    /*! 准备一首曲目的可播源。

        取库里记的全部位置，逐个交给解码器工厂，第一个解得开的胜出。
        结果写回库：能用的置顶，这次打不开的整段挪到末尾，下次直接从
        可用的那个开始。

        尝试在后台线程做——解码可能很慢（MIDI 首次要解析音色库），
        不能占着界面。完成后回主线程回调。

        一首歌有几个位置、哪个坏了、试了几次，全在这个函数里面，
        调用方拿到的只有「一个可播的源」或「空」。

        回调在主线程执行。prepared 为空时 error 是最后一次失败的原因。 */
    void prepareTrack(const TrackRecord &track,
                      std::function<void(std::optional<DecoderFactory::PreparedSource> prepared,
                                         QString error)> done);

    TrackListModel m_queueModel;
    QVector<TrackRecord> m_queueSource;   // 用于随机播放的原始顺序
    int m_index = -1;
    RepeatMode m_repeatMode = RepeatAll;

    QTimer m_saveTimer;

    /*! 正在读档。读档过程中会触发 volumeChanged 之类的信号，
        那些回调若把当时还是空的队列写回去，存档就被自己覆盖了。 */
    bool m_restoring = false;

    /*! 加载任务的世代号：新请求会作废尚未完成的旧请求 */
    quint64 m_loadToken = 0;
    quint64 m_nextToken = 0;
};
