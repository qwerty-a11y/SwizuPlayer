#pragma once

#include "audio/FingerprintAnalyzer.h"
#include "library/DuplicateStore.h"
#include "platform/FileOperations.h"

#include <QFutureWatcher>
#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <QPair>
#include <QMutex>
#include <QQueue>
#include <QThreadPool>

#include <atomic>
#include <memory>

class LibraryDatabase;
class LibraryService;
class PlaybackService;

/*! 音乐特征查重。

    可选功能：总开关默认关闭。开启后一个后台线程按序分析缺失指纹、再做全库
    候选比对；不自动删除、不修改原音频，也不改写 tracks/track_paths 的语义。
    结果按严格的整曲相似关系分组，清理始终由用户点击触发。 */
class DuplicateService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY stateChanged)
    Q_PROPERTY(QString stage READ stage NOTIFY stateChanged)
    Q_PROPERTY(qint64 analyzed READ analyzed NOTIFY progressChanged)
    Q_PROPERTY(qint64 analyzeTotal READ analyzeTotal NOTIFY progressChanged)
    Q_PROPERTY(qint64 compared READ compared NOTIFY progressChanged)
    Q_PROPERTY(qint64 compareTotal READ compareTotal NOTIFY progressChanged)
    Q_PROPERTY(QVariantList groups READ groups NOTIFY groupsChanged)
    Q_PROPERTY(QVariantList directoryPriority READ directoryPriority NOTIFY directoryPriorityChanged)
    Q_PROPERTY(bool cleanupRunning READ cleanupRunning NOTIFY cleanupChanged)
    Q_PROPERTY(QVariantMap pendingVolume READ pendingVolume NOTIFY pendingVolumeChanged)
    Q_PROPERTY(QString lastCleanupSummary READ lastCleanupSummary NOTIFY cleanupChanged)
    Q_PROPERTY(QVariantList appTrashEntries READ appTrashEntries NOTIFY appTrashChanged)
    Q_PROPERTY(QVariantList mismatches READ mismatches NOTIFY mismatchesChanged)
    Q_PROPERTY(bool importMerging READ importMerging NOTIFY importProgressChanged)
    Q_PROPERTY(int importDone READ importDone NOTIFY importProgressChanged)
    Q_PROPERTY(int importTotal READ importTotal NOTIFY importProgressChanged)
    Q_PROPERTY(QString importCurrent READ importCurrent NOTIFY importProgressChanged)
    Q_PROPERTY(int fingerprintFailureCount READ fingerprintFailureCount NOTIFY fingerprintFailuresChanged)
    Q_PROPERTY(QVariantList fingerprintFailures READ fingerprintFailures NOTIFY fingerprintFailuresChanged)
public:
    struct ImportMatch {
        qint64 trackId = -1;
        QString trackKey;
    };

    DuplicateService(LibraryDatabase *db, LibraryService *library,
                     PlaybackService *playback, QObject *parent = nullptr);
    ~DuplicateService() override;

    /*! 数据库打开后调用一次。若开关已开启则继续未完成的任务。 */
    void initialize();

    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    bool busy() const { return m_scanRunning || m_cleanupRunning || m_importMerging; }
    bool scanning() const { return m_scanRunning; }
    QString stage() const { return m_stage; }
    qint64 analyzed() const { return m_analyzed; }
    qint64 analyzeTotal() const { return m_analyzeTotal; }
    qint64 compared() const { return m_compared; }
    qint64 compareTotal() const { return m_compareTotal; }
    QVariantList groups() const { return m_groupsVariant; }
    QVariantList directoryPriority() const;
    bool cleanupRunning() const { return m_cleanupRunning; }
    QVariantMap pendingVolume() const { return m_pendingVolume; }
    QString lastCleanupSummary() const { return m_lastCleanupSummary; }
    QVariantList appTrashEntries() const { return m_appTrashEntries; }
    QVariantList mismatches() const { return m_mismatches; }
    bool importMerging() const { return m_importMerging; }
    int importDone() const { return m_importDone; }
    int importTotal() const { return m_importTotal.load(); }
    QString importCurrent() const { return m_importCurrent; }
    int fingerprintFailureCount() const { return m_fingerprintFailures.size(); }
    QVariantList fingerprintFailures() const { return m_fingerprintFailures; }

    Q_INVOKABLE void startScan();
    Q_INVOKABLE void cancelScan();
    Q_INVOKABLE void clearFingerprintCache();

    Q_INVOKABLE void addPriorityDirectory(const QUrl &dir);
    Q_INVOKABLE void removePriorityDirectory(int index);
    Q_INVOKABLE void movePriorityDirectory(int index, int delta);

    Q_INVOKABLE void setKeeper(const QString &groupId, const QString &memberPath);
    Q_INVOKABLE void clearKeeper(const QString &groupId);
    Q_INVOKABLE void ignoreGroup(const QString &groupId);
    Q_INVOKABLE void restoreIgnoredGroups();

    /*! 预检并开始“一键移入回收站”。不支持的卷先逐个询问。 */
    Q_INVOKABLE void requestCleanup();
    /*! choice: 0 存入应用回收站，1 彻底删除，2 跳过。默认/关闭按存入处理。 */
    Q_INVOKABLE void chooseCleanupMode(int choice);
    Q_INVOKABLE void cancelCleanupDecision();

    Q_INVOKABLE void openAppTrashFolder();
    Q_INVOKABLE void refreshAppTrash();
    Q_INVOKABLE bool restoreAppTrashEntry(const QString &entryId, const QString &targetPath = {});

    /*! 功能开启时在导入阶段调用：分析文件、按路径保存指纹并和库内逐个严格比对。 */
    ImportMatch matchImportedAudio(const QString &path, const QString &contentHash);
    /*! 导入完成后排队到后台逐首提取指纹、和库内比对并合并；不阻塞 GUI。 */
    void enqueueImportTask(qint64 trackId, const QString &path, const QString &contentHash,
                           const QString &title, bool tryMerge);
    /*! 音乐库路径/曲目变化后刷新重复列表。 */
    Q_INVOKABLE void notifyLibraryChanged();
    /*! 用户明确要求重试：清掉失败标记，下次扫描/导入会重新分析这些路径。 */
    Q_INVOKABLE void retryFailedFingerprints();

signals:
    void enabledChanged();
    void stateChanged();
    void progressChanged();
    void groupsChanged();
    void directoryPriorityChanged();
    void cleanupChanged();
    void pendingVolumeChanged();
    void appTrashChanged();
    void mismatchesChanged();
    void importProgressChanged();
    void fingerprintFailuresChanged();
    void importTracksMerged(qint64 sourceTrackId, qint64 targetTrackId);
    void scanCompleted(int groups, bool presentWindow);
    void cleanupCompleted(const QString &summary);
    void notice(const QString &text);

private:
    struct GroupMember {
        QString path;
        QString trackKey;
        QString contentHash;
        qint64 trackId = -1;
        QString title;
        QString artist;
        qint64 durationMs = 0;
        AudioQualitySnapshot quality;
        int dirRank = -1;
        bool available = false;
        bool qualityUsable = false;
    };
    struct DuplicateGroup {
        QString id;
        QVector<GroupMember> members;
        QString keeperPath;
        bool needsChoice = false;
        QString reason;
        bool clique = true;
    };
    struct CleanupItem {
        QString groupId;
        QString trackKey;
        qint64 trackId = -1;
        QString title;
        QString path;
        QString volumeKey;
        int mode = 0;   // 0 系统回收站，1 应用回收站，2 彻底删除，3 跳过
    };
    struct CleanupPlan {
        QVector<CleanupItem> items;
        QHash<QString, int> volumeModes;
        QHash<QString, QVariantMap> volumeInfo;
        QStringList decisionQueue;
    };

    void loadSettings();
    void saveSettings(const QString &key, const QVariant &value);
    void reloadGroups();
    void updateGroupVariant();
    int directoryRankForPath(const QString &path) const;
    int directoryRankForTrack(const QStringList &paths) const;
    static QString groupSignature(QStringList hashes);
    static bool qualityUsable(const AudioQualitySnapshot &q);
    static int compareQuality(const AudioQualitySnapshot &a, const AudioQualitySnapshot &b);
    static QString qualityLabel(const AudioQualitySnapshot &q);
    QVariantMap memberToVariant(const GroupMember &m, const QString &keeperPath) const;

    void runScanWorker();
    void finishScan();
    void reportAnalysis(qint64 done, qint64 total);
    void reportCompare(qint64 done, qint64 total);
    void launchCleanup(std::shared_ptr<CleanupPlan> plan);
    QVariantMap runCleanupWorker(std::shared_ptr<CleanupPlan> plan);
    void finishCleanup(const QVariantMap &result);
    void setStage(const QString &stage);
    void beginScan(bool announce);
    struct ImportTask { qint64 trackId = -1; QString path; QString contentHash; QString title; bool tryMerge = false; };
    void runImportWorker(int generation);
    void finishImportWorker(int totalDone, int mergedCount);

    LibraryDatabase *m_db = nullptr;
    LibraryService *m_library = nullptr;
    PlaybackService *m_playback = nullptr;

    std::unique_ptr<DuplicateStore> m_store;
    std::unique_ptr<FileOperations> m_fileOps;
    QString m_dbPath;
    QString m_trashRoot;

    bool m_enabled = false;
    bool m_scanRunning = false;
    bool m_cleanupRunning = false;
    bool m_initialized = false;
    QString m_stage;
    qint64 m_analyzed = 0;
    qint64 m_analyzeTotal = 0;
    qint64 m_compared = 0;
    qint64 m_compareTotal = 0;
    QString m_workerError;

    QStringList m_priorityDirs;
    QVariantMap m_keeperChoices;
    QStringList m_ignoredGroups;

    QVector<DuplicateGroup> m_groups;
    QVariantList m_groupsVariant;
    QVector<LibraryTrackInfo> m_tracks;
    QHash<QString, LibraryTrackInfo> m_trackByHash;

    std::atomic_bool m_cancelScan{false};
    std::atomic_bool m_cancelCleanup{false};
    std::atomic<int> m_scanOutcome{0};
    std::atomic_bool m_cancelImport{false};
    std::atomic_bool m_importWorkerActive{false};
    QFutureWatcher<void> *m_scanWatcher = nullptr;
    QFutureWatcher<QVariantMap> *m_cleanupWatcher = nullptr;

    std::shared_ptr<CleanupPlan> m_pendingPlan;
    int m_pendingPos = 0;
    QVariantMap m_pendingVolume;
    int m_preSkipped = 0;
    QString m_lastCleanupSummary;
    QVariantList m_appTrashEntries;
    QVariantList m_mismatches;
    QVariantList m_fingerprintFailures;
    QThreadPool *m_pool = nullptr;
    QMutex m_importMutex;
    QQueue<ImportTask> m_importQueue;
    std::atomic<int> m_importTotal{0};
    bool m_importMerging = false;
    int m_importDone = 0;
    QString m_importCurrent;
    int m_importGeneration = 0;
    bool m_scanAnnounce = false;
};
