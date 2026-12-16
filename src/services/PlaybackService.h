#pragma once

#include "audio/AudioPlayer.h"
#include "models/TrackModels.h"
#include "playback/PlaybackOrigin.h"
#include "plugin/DecoderFactory.h"

#include <QObject>
#include <QSet>
#include <QUrl>
#include <QTimer>
#include <QVector>

#include <functional>
#include <optional>

class PlaylistService;

/*! 播放队列与走带。

    播放器只认识两样东西：统一的提交类型 PlaybackTrack，以及每首曲目自带的
    PlaybackOrigin 接口。音乐库歌单、独立歌单、音乐库列表都提交同样的数据，
    路径写回、存档还原、新文件修复都经接口完成；这里没有任何歌单种类分支，
    也不链接任何数据库。解码插件拿到的仍然只是文件路径。 */
class PlaybackService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(TrackListModel *queue READ queue CONSTANT)
    Q_PROPERTY(int queueIndex READ queueIndex NOTIFY queueChanged)
    Q_PROPERTY(int queueCount READ queueCount NOTIFY queueChanged)
    Q_PROPERTY(bool queueCollectible READ queueCollectible NOTIFY queueChanged)
    Q_PROPERTY(RepeatMode repeatMode READ repeatMode WRITE setRepeatMode NOTIFY repeatModeChanged)
    Q_PROPERTY(QString repeatIcon READ repeatIcon NOTIFY repeatModeChanged)
    /*! 当前播放曲目所属的均衡上下文：0 音乐库，>0 独立歌单 id */
    Q_PROPERTY(int currentContext READ currentContext NOTIFY trackChanged)
public:
    enum RepeatMode {
        RepeatAll = 0,
        RepeatOne = 1,
        Shuffle = 2
    };
    Q_ENUM(RepeatMode)

    explicit PlaybackService(QObject *parent = nullptr);

    void setPlayer(AudioPlayer *player) { m_player = player; }
    /*! 来源登记处：按 originId 找回来源，用于恢复会话与按 id 点歌 */
    void setOrigins(PlaylistService *origins) { m_origins = origins; }

    TrackListModel *queue() { return &m_queueModel; }
    int queueIndex() const { return m_index; }
    int queueCount() const { return int(m_queue.size()); }
    /*! 当前曲目在所属来源内的本地编号，队列为空时为 -1 */
    qint64 currentTrackId() const;
    /*! 当前曲目的统一描述，含所属来源 */
    PlaybackTrack currentTrack() const;
    int currentContext() const { const PlaybackTrack t = currentTrack(); return t.origin ? t.origin->loudnessContext() : 0; }
    /*! 整个队列是否都来自音乐库，可被收藏进库内歌单 */
    bool queueCollectible() const;

    RepeatMode repeatMode() const { return m_repeatMode; }
    void setRepeatMode(RepeatMode mode);
    Q_INVOKABLE void cycleRepeatMode();
    QString repeatIcon() const;

    enum class StartAt {
        FromRow,
        Anywhere,
    };

    /*! 用一批统一曲目接管队列并起播。曲目各自携带来源，播放器不区分种类。 */
    bool start(const QVector<PlaybackTrack> &tracks, int row,
               StartAt at = StartAt::FromRow);

    Q_INVOKABLE void playQueueAt(int row);
    Q_INVOKABLE void playNext();
    Q_INVOKABLE void playPrevious();

    Q_INVOKABLE void removeFromQueue(int row);
    Q_INVOKABLE void clearQueue();
    /*! 从音乐库按本地 id 取一首插到当前之后立即播放 */
    Q_INVOKABLE void enqueueNext(qint64 trackId);
    /*! 从指定来源按来源内本地 id 取一首插到当前之后立即播放。
        来源可以是音乐库，也可以是任意一张独立歌单。 */
    void enqueueNextFrom(PlaybackOrigin *origin, qint64 localId);

    Q_INVOKABLE QVariantList queueTrackIds() const;

    /* ---- 缺失文件弹窗的后续动作 ---- */
    /*! 暂停：留在当前队列位置，不继续尝试 */
    Q_INVOKABLE void pauseOnMissing();
    /*! 跳过本首：继续放下一首 */
    Q_INVOKABLE void skipMissing();
    /*! 为缺失的曲目指定新文件。来源负责哈希核对与条目更新，成功后重试本首 */
    Q_INVOKABLE bool chooseNewPathForMissing(const QUrl &file);

    /* ---- 来源通知播放器的队列维护接口（均按来源限定，不按歌单种类） ---- */
    /*! 某来源的曲目被删除：只摘掉属于该来源的这些本地 id，不影响其他来源里同号的曲目 */
    void dropTracks(const PlaybackOrigin *origin, const QSet<qint64> &deletedIds);
    /*! 某来源即将销毁（如独立歌单被删除）：队列里有它的曲目就整队停下并清空，避免悬空指针 */
    void clearQueueForOrigin(const PlaybackOrigin *origin);
    /*! 某来源的曲目元数据/身份/首选路径变了：按本地 id 从来源取回最新描述并更新队列快照 */
    void refreshOriginTracks(PlaybackOrigin *origin, const QVector<qint64> &localIds);
    /*! 某来源的曲目被替换为 updated（可能换了 key，例如哈希冲突合并） */
    void replaceOriginTrack(PlaybackOrigin *origin, const QString &oldKey,
                            const PlaybackTrack &updated);

    void saveSession(bool includePosition);
    void restoreSession();

signals:
    void queueChanged();
    void notice(const QString &text);
    void repeatModeChanged();
    /*! 当前曲目换了，参数是来源内本地 id；具体来源看 currentTrack() */
    void trackChanged(qint64 trackId);
    /*! 打开某个音乐文件时确认找不到：弹窗给用户选择。canRepair 表示来源支持另选新文件 */
    void fileMissing(const QString &title, bool canRepair);

private:
    bool playCurrent();
    void prepareNextTrack();
    void scheduleSave();
    void syncQueueModel();
    static QVector<PlaybackTrack> shuffledWithFirst(const QVector<PlaybackTrack> &tracks,
                                                   int keepFirst);
    static TrackRecord displayRecord(const PlaybackTrack &t);

    void prepareTrack(const PlaybackTrack &track,
                      std::function<void(std::optional<DecoderFactory::PreparedSource> prepared,
                                         QString error)> done);

    QVector<PlaybackTrack> m_queue;
    QVector<PlaybackTrack> m_queueSource;
    TrackListModel m_queueModel;
    int m_index = -1;
    RepeatMode m_repeatMode = RepeatAll;

    PlaylistService *m_origins = nullptr;
    AudioPlayer *m_player = nullptr;

    bool m_pendingMissing = false;
    PlaybackTrack m_missingTrack;

    QTimer m_saveTimer;
    bool m_restoring = false;
    quint64 m_loadToken = 0;
    quint64 m_nextToken = 0;
};
