#pragma once

#include "audio/AudioPlayer.h"
#include "audio/LoudnessAnalyzer.h"
#include "library/LibraryDatabase.h"

#include <QObject>
#include <QHash>
#include <QVariantList>
#include <QVector>

/*! 歌单音量均衡。

    不改动音频文件：整张歌单量一遍电平，算出一组固定增益存进库里，
    从该歌单起播时叠加在后处理上。目标响度要同时满足两件事——
    各曲平均响度拉到同一个值，且抬升之后谁的峰都不能越过 -1 dBFS。

    只认识「歌单 id / 曲目 id / 一个播放器」，不认识队列也不认识界面。
    当前该不该加增益，由调用方通过 setQueueSource() 告诉它。 */
class LoudnessService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList rows READ rows NOTIFY ready)
    Q_PROPERTY(double suggestedLufs READ suggestedLufs NOTIFY ready)
    Q_PROPERTY(bool analyzing READ analyzing NOTIFY ready)
    Q_PROPERTY(int done READ done NOTIFY progress)
    Q_PROPERTY(int total READ total NOTIFY progress)
    Q_PROPERTY(qint64 auditionTrackId READ auditionTrackId NOTIFY auditionChanged)
    Q_PROPERTY(int algorithm READ algorithm WRITE setAlgorithm NOTIFY algorithmChanged)
public:
    /*! 均衡列表的排序方式 */
    enum Sort {
        SortClippedFirst = 0,   //!< 默认：削波置顶，其余保持歌单顺序
        SortByPeak = 1,         //!< 峰值从高到低
        SortByLufs = 2          //!< 平均响度从高到低
    };
    Q_ENUM(Sort)

    /*! 一首曲目在均衡里的状态，界面直接吃这个 */
    struct Row {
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

    LoudnessService(LibraryDatabase *db, QObject *parent = nullptr);
    ~LoudnessService() override;

    /*! 主播放器。增益叠加在它上面，试听时借用它的音量 */
    void setPlayer(AudioPlayer *player) { m_player = player; }

    /*! 队列换来源时调用。playlistId <= 0 表示不启用均衡 */
    void setQueueSource(qint64 playlistId);
    qint64 queueSource() const { return m_queuePlaylistId; }

    /*! 切曲后把当前曲目的增益推给播放器 */
    void applyTo(qint64 trackId);
    /*! 正从这个歌单播时，立刻切到新增益；否则什么也不做 */
    void refreshIfActive(qint64 playlistId);

    QVariantList rows() const { return m_rows; }
    double suggestedLufs() const { return m_suggestedLufs; }
    bool analyzing() const { return m_analyzing; }
    int done() const { return m_done; }
    int total() const { return m_total; }
    qint64 auditionTrackId() const { return m_auditionTrackId; }

    int algorithm() const { return m_algorithm; }
    void setAlgorithm(int algo);

    /*! 后台把整张歌单量一遍，完成后 ready 带出结果 */
    Q_INVOKABLE void analyze(qint64 playlistId);
    /*! 用新的目标响度重算一遍增益，只在界面拖动时调用 */
    Q_INVOKABLE void preview(double targetLufs);
    /*! 换一种排序方式。只重排现有结果，不重算增益 */
    Q_INVOKABLE void setSort(int mode);

    /*! 按待确认的增益试听某一首。

        走独立的播放器与输出，不碰主播放器的曲目、进度和队列——
        试听不该把正在听的歌顶掉。 */
    Q_INVOKABLE void audition(qint64 trackId, double gainDb);
    /*! 结束试听。对话框关掉时必须调用，否则声音会一直响 */
    Q_INVOKABLE void stopAudition();

    /*! 按用户确认的目标响度与逐曲微调写入数据库 */
    Q_INVOKABLE bool commit(qint64 playlistId, double targetLufs, const QVariantList &rows);
    Q_INVOKABLE bool enabled(qint64 playlistId) const;
    Q_INVOKABLE void setEnabled(qint64 playlistId, bool on);
    /*! 抹掉这个歌单的全部均衡设置，回到没做过均衡的状态 */
    Q_INVOKABLE bool clear(qint64 playlistId);

signals:
    void ready();
    void progress();
    void algorithmChanged();
    void auditionChanged();
    void notice(const QString &text);

private:
    /*! 由测量结果推出目标响度，并算出每首的增益与削波标记 */
    void rebuildRows(double targetLufs);
    /*! 测量收尾：结果写回库，再交给界面 */
    void finish(const QVector<Row> &rows);
    /*! 按当前排序方式重排结果表 */
    void sortRows();

    LibraryDatabase *m_db = nullptr;
    AudioPlayer *m_player = nullptr;
    /*! 试听专用实例。与主播放器各自持有一套解码器与输出，互不干扰 */
    AudioPlayer *m_audition = nullptr;
    qint64 m_auditionTrackId = -1;

    QVector<Row> m_data;
    QVariantList m_rows;
    double m_suggestedLufs = -18.0;
    bool m_analyzing = false;
    int m_done = 0;
    int m_total = 0;
    int m_sort = SortClippedFirst;
    /*! 默认走稀疏补偿口径：它对密集素材与标准值完全一致，只在能量集中到
        时间轴上少数几个点时才会不同，也就是标准口径真正偏低的那类素材。 */
    int m_algorithm = int(LoudnessAlgorithm::Sparsity);

    /*! 当前队列是从哪个歌单起播的；-1 表示不是从歌单来的 */
    qint64 m_queuePlaylistId = -1;
    /*! 该歌单的逐曲增益，起播时载入，切歌时查表 */
    QHash<qint64, double> m_gains;
};
