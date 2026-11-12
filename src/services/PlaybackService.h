#pragma once

#include "audio/AudioPlayer.h"
#include "models/TrackModels.h"

#include <QObject>
#include <QSet>
#include <QTimer>
#include <QVector>

class LibraryDatabase;

/*! 播放队列与走带。

    拥有"接下来放什么"这件事的全部状态：队列内容、当前索引、循环模式。
    不认识界面，也不认识歌单页——换队列由调用方把曲目列表和来源歌单 id
    一起交进来。切曲后通过 trackChanged 通知外部去更新歌词与增益。 */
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

    /*! 用一批曲目接管队列并从 row 起播。sourcePlaylistId < 0 表示不是歌单来的 */
    bool start(const QVector<TrackRecord> &tracks, int row, qint64 sourcePlaylistId);

    Q_INVOKABLE void playQueueAt(int row);
    Q_INVOKABLE void playNext();
    Q_INVOKABLE void playPrevious();

    /*! 从队列移除指定行（不弹确认） */
    Q_INVOKABLE void removeFromQueue(int row);
    /*! 清空整个播放队列，并停止当前播放 */
    Q_INVOKABLE void clearQueue();
    /*! 插到当前曲目之后立即播放 */
    Q_INVOKABLE void enqueueNext(qint64 trackId);

    /*! 曲目在库中被删除后，把它们从队列里摘掉并纠正索引 */
    void dropTracks(const QSet<qint64> &deletedIds);

    /*! 曲目换了内容哈希：队列存的是快照，封面地址要跟着更新 */
    void patchHashes(const QHash<qint64, QString> &rehashed);

    /*! 队列来源歌单；-1 表示不是从歌单起播的 */
    qint64 sourcePlaylist() const { return m_sourcePlaylistId; }

    /*! includePosition=false 时不写进度（切歌时的快照），
        非正常退出后恢复会从曲目开头起播 */
    void saveSession(bool includePosition);
    /*! 启动时恢复队列与播放位置。恢复完通知外部去接增益与歌词 */
    void restoreSession();

signals:
    void queueChanged();
    void repeatModeChanged();
    /*! 当前曲目换了（索引变化或队列内容变化），带上新曲目 id */
    void trackChanged(qint64 trackId);
    /*! 队列来源歌单换了 */
    void sourceChanged(qint64 playlistId);

private:
    bool playCurrent();
    void prepareNextTrack();
    /*! 状态类改动（音量、播放模式等）延迟落盘，避免拖动时高频写 */
    void scheduleSave();

    LibraryDatabase *m_db = nullptr;
    AudioPlayer *m_player = nullptr;

    TrackListModel m_queueModel;
    QVector<TrackRecord> m_queueSource;   // 用于随机播放的原始顺序
    int m_index = -1;
    RepeatMode m_repeatMode = RepeatAll;
    qint64 m_sourcePlaylistId = -1;

    QTimer m_saveTimer;

    /*! 正在读档。读档过程中会触发 volumeChanged 之类的信号，
        那些回调若把当时还是空的队列写回去，存档就被自己覆盖了。 */
    bool m_restoring = false;

    /*! 加载任务的世代号：新请求会作废尚未完成的旧请求 */
    quint64 m_loadToken = 0;
    quint64 m_nextToken = 0;
};
