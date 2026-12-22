#pragma once

#include "audio/AudioPlayer.h"
#include "audio/LoudnessAnalyzer.h"
#include "library/LibraryDatabase.h"
#include "library/LoudnessStore.h"

#include <QHash>
#include <QObject>
#include <QQueue>
#include <QVariantList>
#include <QVector>

class PlaylistService;

/*! 音量均衡。

    数据按「均衡上下文」隔离：上下文 0 是音乐库，大于 0 是独立歌单的编号。
    音乐库的配置、测量、逐曲偏移存在主库；每张独立歌单另有一份存在自己的
    数据库文件里，两者互不读取。界面属性反映当前上下文（active context），
    播放时则按曲目所属来源的上下文取增益，不受界面正在看哪一份影响。

    播放器只从 AppController 收到一个静态增益；它不知道歌单种类。 */
class LoudnessService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int context READ context NOTIFY contextChanged)
    /*! 独立歌单当前均衡是否跟随音乐库的全局目标；音乐库上下文恒为 false */
    Q_PROPERTY(bool followGlobal READ followGlobal WRITE setFollowGlobal NOTIFY settingsChanged)
    /*! 全局（音乐库）均衡当前是否启用并给出了有效目标，供跟随提示判断 */
    Q_PROPERTY(bool globalActive READ globalActive NOTIFY settingsChanged)
    Q_PROPERTY(int mode READ mode WRITE setMode NOTIFY settingsChanged)
    Q_PROPERTY(double fixedTargetDb READ fixedTargetDb WRITE setFixedTargetDb
               NOTIFY settingsChanged)
    Q_PROPERTY(double globalDeltaDb READ globalDeltaDb WRITE setGlobalDeltaDb
               NOTIFY settingsChanged)
    Q_PROPERTY(double globalUpperDb READ globalUpperDb NOTIFY settingsChanged)
    Q_PROPERTY(bool hasUpper READ hasUpper NOTIFY settingsChanged)
    Q_PROPERTY(qint64 computedAt READ computedAt NOTIFY settingsChanged)
    Q_PROPERTY(double targetDb READ targetDb NOTIFY settingsChanged)
    Q_PROPERTY(int clipCount READ clipCount NOTIFY rowsChanged)
    Q_PROPERTY(QVariantList rows READ rows NOTIFY rowsChanged)
    Q_PROPERTY(bool analyzing READ analyzing NOTIFY progress)
    Q_PROPERTY(int done READ done NOTIFY progress)
    Q_PROPERTY(int total READ total NOTIFY progress)
    Q_PROPERTY(qint64 auditionTrackId READ auditionTrackId NOTIFY auditionChanged)
    Q_PROPERTY(int algorithm READ algorithm WRITE setAlgorithm NOTIFY algorithmChanged)
public:
    enum Sort {
        SortDefault = 0,
        SortByPeak = 1,
        SortByLufs = 2,
        SortByGain = 3
    };
    Q_ENUM(Sort)

    explicit LoudnessService(LibraryDatabase *db, QObject *parent = nullptr);
    ~LoudnessService() override;

    void setPlayer(AudioPlayer *player) { m_player = player; }
    void setPlaylists(PlaylistService *playlists) { m_playlists = playlists; }

    /*! 库打开之后调一次 */
    void loadSettings();

    /*! 界面当前查看的均衡上下文。0 = 音乐库；>0 = 该 id 的独立歌单 */
    int context() const { return m_context; }
    /*! 切换界面上下文并加载该上下文自己的配置与曲目行 */
    Q_INVOKABLE void activate(int contextId);

    int mode() const { return int(m_settings.mode); }
    void setMode(int mode);
    bool followGlobal() const { return m_context > 0 && m_settings.followGlobal; }
    void setFollowGlobal(bool on);
    bool globalActive() const;
    double fixedTargetDb() const { return m_settings.fixedTargetDb; }
    void setFixedTargetDb(double db);
    double globalDeltaDb() const { return m_settings.globalDeltaDb; }
    void setGlobalDeltaDb(double db);
    double globalUpperDb() const { return m_settings.globalUpperDb; }
    bool hasUpper() const { return m_settings.hasUpper; }
    qint64 computedAt() const { return m_settings.computedAt; }
    double targetDb() const;

    int clipCount() const { return m_clipCount; }
    QVariantList rows() const { return m_rows; }
    /*! 当前界面上下文是否正在测算；别的上下文在后台测算时不打扰这一份的界面 */
    bool analyzing() const { return m_analyzing && m_context == m_analyzeContext; }
    int done() const { return m_done; }
    int total() const { return m_total; }
    qint64 auditionTrackId() const { return m_auditionTrackId; }

    int algorithm() const { return m_algorithm; }
    void setAlgorithm(int algo);

    /*! 播放时按曲目所属来源的上下文取应叠加的增益。关闭或未测量时给 0。
        contextId 为 0 是音乐库，大于 0 是独立歌单 id。 */
    double gainFor(int contextId, qint64 trackId) const;
    /*! 切曲后把当前曲目的增益推给播放器（明确指定来源上下文） */
    void applyTo(int contextId, qint64 trackId);

    /*! 测量当前上下文的一批曲目；已有结果直接复用。ids 为空表示全部。 */
    Q_INVOKABLE void analyze(const QVariantList &trackIds = {});
    /*! 打开独立歌单时调用：切到它的均衡上下文并在后台自动测算未缓存的数据。
        正在测算另一份数据时排队，轮到时自动开始；界面与提示由本服务统一发出。 */
    void analyzeIndependentPlaylist(int contextId, const QString &displayName);
    Q_INVOKABLE void recomputeUpper();
    Q_INVOKABLE void setSort(int mode);

    /*! 以下操作都作用于当前界面上下文 */
    Q_INVOKABLE void setOffset(qint64 trackId, double deltaDb);
    Q_INVOKABLE void resetOffset(qint64 trackId);
    Q_INVOKABLE void resetAllOffsets(const QVariantList &trackIds = {});

    Q_INVOKABLE void audition(qint64 trackId);
    /*! 试听任意一个实际文件路径；用于查重待核实路径，不改变当前曲目/上下文。 */
    Q_INVOKABLE void auditionPath(const QString &path);
    Q_INVOKABLE void stopAudition();

signals:
    void contextChanged();
    void settingsChanged();
    void rowsChanged();
    void progress();
    void algorithmChanged();
    void auditionChanged();
    /*! 配置或偏移变了（当前播放曲目的增益需要重推） */
    void gainChanged();
    void notice(const QString &text);

private:
    struct MeasureOutcome {
        qint64 trackId = -1;
        double peakDb = -200.0;
        double lufsBs1770 = -200.0;
        double lufsSparsity = -200.0;
        double sparsityDb = 0.0;
        QVector<float> envelope;
        bool ok = false;
    };
    LoudnessStore *storeFor(int contextId) const;
    LoudnessStore *store() const { return storeFor(m_context); }
    QVector<TrackRecord> tracksFor(int contextId) const;
    TrackRecord trackFor(int contextId, qint64 trackId) const;

    struct PendingAnalysis {
        int contextId = -1;
        QString label;
        QVariantList trackIds;
    };
    void beginAnalysis(int contextId, const QVariantList &trackIds, const QString &label);
    void startNextPendingAnalysis();
    void applyMeasurements(const QVector<MeasureOutcome> &outcomes);
    void persistSettings();
    bool computeUpperAndPersist(int contextId);
    void rebuildRows();
    void sortRows();
    void refreshRow(qint64 trackId);
    QVariantMap buildRow(const TrackRecord &t) const;
    static double targetOf(const LoudnessSettings &cfg);
    /*! 某个上下文生效的目标：独立歌单跟随全局时用音乐库的配置，否则用自身配置 */
    double targetFor(int contextId, const LoudnessSettings &cfg) const;

    LibraryDatabase *m_library = nullptr;
    PlaylistService *m_playlists = nullptr;
    AudioPlayer *m_player = nullptr;
    AudioPlayer *m_audition = nullptr;
    qint64 m_auditionTrackId = -1;

    int m_context = 0;
    int m_analyzeContext = 0;
    QString m_analyzeLabel;
    QQueue<PendingAnalysis> m_pendingAnalyze;

    LoudnessSettings m_settings;
    QVector<TrackRecord> m_tracks;
    QVariantList m_rows;
    int m_clipCount = 0;
    int m_sort = SortDefault;

    bool m_analyzing = false;
    int m_recomputeUpperContext = -1;
    int m_done = 0;
    int m_total = 0;
    int m_algorithm = int(LoudnessAlgorithm::Sparsity);
};
