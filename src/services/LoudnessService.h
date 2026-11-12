#pragma once

#include "audio/AudioPlayer.h"
#include "audio/LoudnessAnalyzer.h"
#include "library/LibraryDatabase.h"

#include <QHash>
#include <QObject>
#include <QVariantList>
#include <QVector>

/*! 全局音量均衡。

    不改动音频文件：给每首曲目算一个固定增益，播放时叠在后处理上。
    增益只由「曲目」和「配置」决定——音频从哪个歌单来、还是从库直接播，
    结果都一样。这是跨来源听感一致的唯一做法。

    不削波上限（upper）是一份冻结的决策快照：库变了它不动，
    只有用户手动重新推算才刷新。否则导一首动态大的曲子，
    整库音量会在谁都没操作的情况下静下来。 */
class LoudnessService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int mode READ mode WRITE setMode NOTIFY settingsChanged)
    Q_PROPERTY(double fixedTargetDb READ fixedTargetDb WRITE setFixedTargetDb
               NOTIFY settingsChanged)
    Q_PROPERTY(double globalDeltaDb READ globalDeltaDb WRITE setGlobalDeltaDb
               NOTIFY settingsChanged)
    Q_PROPERTY(double globalUpperDb READ globalUpperDb NOTIFY settingsChanged)
    Q_PROPERTY(bool hasUpper READ hasUpper NOTIFY settingsChanged)
    Q_PROPERTY(qint64 computedAt READ computedAt NOTIFY settingsChanged)
    /*! 当前配置下真正生效的目标响度；关闭或无法推算时为 0 */
    Q_PROPERTY(double targetDb READ targetDb NOTIFY settingsChanged)
    /*! 当前目标下会越过 -1 dBFS 的曲目数 */
    Q_PROPERTY(int clipCount READ clipCount NOTIFY rowsChanged)
    /*! 库内已测曲目的响度中位。只用于显示，不参与任何计算 */
    Q_PROPERTY(double materialLufs READ materialLufs NOTIFY rowsChanged)

    Q_PROPERTY(QVariantList rows READ rows NOTIFY rowsChanged)
    Q_PROPERTY(bool analyzing READ analyzing NOTIFY progress)
    Q_PROPERTY(int done READ done NOTIFY progress)
    Q_PROPERTY(int total READ total NOTIFY progress)
    Q_PROPERTY(qint64 auditionTrackId READ auditionTrackId NOTIFY auditionChanged)
    Q_PROPERTY(int algorithm READ algorithm WRITE setAlgorithm NOTIFY algorithmChanged)
public:
    /*! 均衡列表的排序方式 */
    enum Sort {
        SortDefault = 0,     //!< 保持库顺序
        SortByPeak = 1,
        SortByLufs = 2,
        SortByGain = 3       //!< 实际增益从高到低
    };
    Q_ENUM(Sort)

    explicit LoudnessService(LibraryDatabase *db, QObject *parent = nullptr);
    ~LoudnessService() override;

    void setPlayer(AudioPlayer *player) { m_player = player; }

    /*! 库打开之后调一次：构造时库还没开，读不到配置 */
    void loadSettings();

    int mode() const { return int(m_settings.mode); }
    void setMode(int mode);
    double fixedTargetDb() const { return m_settings.fixedTargetDb; }
    void setFixedTargetDb(double db);
    double globalDeltaDb() const { return m_settings.globalDeltaDb; }
    void setGlobalDeltaDb(double db);
    double globalUpperDb() const { return m_settings.globalUpperDb; }
    bool hasUpper() const { return m_settings.hasUpper; }
    qint64 computedAt() const { return m_settings.computedAt; }
    double targetDb() const;

    int clipCount() const { return m_clipCount; }
    double materialLufs() const { return m_materialLufs; }
    QVariantList rows() const { return m_rows; }
    bool analyzing() const { return m_analyzing; }
    int done() const { return m_done; }
    int total() const { return m_total; }
    qint64 auditionTrackId() const { return m_auditionTrackId; }

    int algorithm() const { return m_algorithm; }
    void setAlgorithm(int algo);

    /*! 播放时取该曲目应当叠加的增益。未测量或关闭时给 0 */
    double gainFor(qint64 trackId) const;
    /*! 切曲后把当前曲目的增益推给播放器 */
    void applyTo(qint64 trackId);

    /*! 测量一批曲目；已有的结果直接复用。ids 为空表示全库。 */
    Q_INVOKABLE void analyze(const QVariantList &trackIds = {});
    /*! 重新推算冻结的不削波上限 */
    Q_INVOKABLE void recomputeUpper();

    Q_INVOKABLE void setSort(int mode);

    /*! 逐曲手动偏移：存的是与自动增益的差值 */
    Q_INVOKABLE void setOffset(qint64 trackId, double deltaDb);
    Q_INVOKABLE void resetOffset(qint64 trackId);
    /*! 清空偏移；传了 ids 就只清这些 */
    Q_INVOKABLE void resetAllOffsets(const QVariantList &trackIds = {});

    Q_INVOKABLE void audition(qint64 trackId);
    Q_INVOKABLE void stopAudition();

signals:
    void settingsChanged();
    void rowsChanged();
    void progress();
    void algorithmChanged();
    void auditionChanged();
    /*! 配置或偏移变了，当前曲目的增益需要重推 */
    void gainChanged();
    void notice(const QString &text);

private:
    /*! 一次测量的结果，供线程池返回 */
    struct MeasureOutcome {
        qint64 trackId = -1;
        double peakDb = -200.0;
        double lufsBs1770 = -200.0;
        double lufsSparsity = -200.0;
        double sparsityDb = 0.0;
        QVector<float> envelope;
        bool ok = false;
    };
    void applyMeasurements(const QVector<MeasureOutcome> &outcomes);
    void persistSettings();
    void rebuildRows();
    void sortRows();
    /*! 只刷新一行：拖滑块时每格都全量重建三张表太重 */
    void refreshRow(qint64 trackId);
    /*! 依据当前配置算出一行的各项数值 */
    QVariantMap buildRow(const TrackRecord &t) const;

    LibraryDatabase *m_db = nullptr;
    AudioPlayer *m_player = nullptr;
    AudioPlayer *m_audition = nullptr;
    qint64 m_auditionTrackId = -1;

    LoudnessSettings m_settings;
    QVector<TrackRecord> m_tracks;
    QVariantList m_rows;
    int m_clipCount = 0;
    double m_materialLufs = 0.0;
    int m_sort = SortDefault;

    bool m_analyzing = false;
    int m_done = 0;
    int m_total = 0;
    int m_algorithm = int(LoudnessAlgorithm::Sparsity);
};
