#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

#include <optional>

class LoudnessStore;
class PlaybackOrigin;

/*! 交给播放器的一首曲目。

    歌单只向播放器提交这一种类型。音乐库歌单与独立歌单的底层存储完全不同，
    但到了这里都收敛成同一份字段：展示信息、封面地址、本地 id，以及
    按尝试顺序排列的候选绝对路径。

    播放器只认 PlaybackTrack 与 PlaybackOrigin 这张接口；
    播放插件只认 DecoderFactory 交来的文件路径，两者都不认识歌单种类。 */
struct PlaybackTrack {
    /*! 来源内的稳定身份，用于会话存档与队列内定位。
        音乐库是内容哈希；独立歌单是文件名（不使用哈希）。 */
    QString key;
    /*! 在所属来源内的本地编号，用于均衡测量等按行索引的数据。 */
    qint64 localId = -1;
    QString title;
    QString artist;
    QString album;
    QString container;
    QString coverUrl;
    qint64 durationMs = 0;
    /*! 候选文件位置，按优先级排列。音乐库可以有多条；
        独立歌单只有一条——由所在目录与文件名当场拼出，库里不存路径。 */
    QStringList paths;
    /*! 这首曲目属于哪个来源。队列里可以同时有多个来源的曲目 */
    PlaybackOrigin *origin = nullptr;
};

/*! 曲目来源接进播放器的唯一接口。

    音乐库是一份实现，每张独立歌单各是一份实现。播放器只调用这些方法：
    路径尝试的结果如何写回、存档的键怎样还原成曲目、音量均衡的数据在哪里、
    用户选定新文件后条目如何更新。每种来源内部怎么做是自己的事。 */
class PlaybackOrigin
{
public:
    virtual ~PlaybackOrigin() = default;

    /*! 来源的跨会话标识。音乐库固定为 "library"；独立歌单按歌单 id 区分。 */
    virtual QString originId() const = 0;

    /*! 这个来源对应的音量均衡上下文：音乐库为 0，独立歌单为其歌单 id。
        播放器只把曲目交回来源，AppController 据此上下文取增益。 */
    virtual int loudnessContext() const = 0;

    /*! 播放器把一次完整的路径尝试交回来。

        okPath 非空表示这个位置打开了；failed 是这一轮确认打不开的位置。
        可能在后台线程调用，实现必须自己保证线程安全。
        独立歌单只有一条路径，无需重排，直接忽略即可。 */
    virtual void reportPathAttempt(const PlaybackTrack &track, const QString &okPath,
                                   const QStringList &failed) = 0;

    /*! 恢复会话：按存档里的键取回当前仍存在的曲目，顺序与输入一致，取不到的跳过。 */
    virtual QVector<PlaybackTrack> tracksForKeys(const QStringList &keys) = 0;

    /*! 按来源内的本地编号取一首，供「下一首播放」这类按 id 点歌的入口使用。 */
    virtual QVector<PlaybackTrack> tracksForLocalIds(const QVector<qint64> &ids) = 0;

    /*! 本来源专属的均衡数据存放处。 */
    virtual LoudnessStore *loudnessStore() = 0;

    /*! 用户为找不到的曲目指定新文件：原来源是否支持更新条目。 */
    virtual bool supportsPathRepair() const { return false; }

    /*! 用用户选的新文件修复（或替换）曲目。

        成功时 updated 是修复后代表同一位置的那首曲目，可能是原来的条目，
        也可能是哈希冲突时并入的另一首；调用方据此更新队列里的快照。
        失败时 message 给出原因。 */
    virtual bool repairTrackPath(const PlaybackTrack &track, const QString &newPath,
                                 PlaybackTrack *updated, QString *message) = 0;
};
