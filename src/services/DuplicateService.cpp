#include "DuplicateService.h"

#include "audio/FingerprintAnalyzer.h"
#include "library/LibraryDatabase.h"
#include "services/LibraryService.h"
#include "services/PlaybackService.h"
#include "platform/AppTrash.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QSet>
#include <QSettings>
#include <QUuid>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <functional>
#include <limits>

namespace {
constexpr int kTrackTimeoutMs = 60000;
constexpr int kModeRecycle = 0;
constexpr int kModeAppTrash = 1;
constexpr int kModePermanent = 2;
constexpr int kModeSkip = 3;
constexpr int kUnlistedRank = 1000000;
} // namespace

DuplicateService::DuplicateService(LibraryDatabase *db, LibraryService *library,
                                   PlaybackService *playback, QObject *parent)
    : QObject(parent)
    , m_db(db)
    , m_library(library)
    , m_playback(playback)
    , m_fileOps(FileOperations::create())
    , m_trashRoot(AppTrash::defaultRoot())
{
    /* 查重扫描、导入比对合并、清理共用单线程池：任意时刻最多一个解码/比对工作者。 */
    m_pool = new QThreadPool(this);
    m_pool->setMaxThreadCount(1);
}

DuplicateService::~DuplicateService()
{
    m_cancelScan.store(true);
    m_cancelCleanup.store(true);
    m_cancelImport.store(true);
    {
        QMutexLocker lock(&m_importMutex);
        m_importQueue.clear();
    }
    if (m_pool)
        m_pool->waitForDone();
    if (m_scanWatcher && m_scanWatcher->isRunning())
        m_scanWatcher->waitForFinished();
    if (m_cleanupWatcher && m_cleanupWatcher->isRunning())
        m_cleanupWatcher->waitForFinished();
    if (m_store)
        m_store->close();
}

void DuplicateService::initialize()
{
    if (m_initialized)
        return;
    m_initialized = true;
    m_dbPath = m_db ? m_db->filePath() : QString();
    if (m_dbPath.isEmpty()) {
        qWarning() << "[duplicates] library database path unavailable";
        return;
    }
    m_store = std::make_unique<DuplicateStore>(
        m_dbPath, QStringLiteral("swizu_duplicates_main_%1")
                      .arg(QUuid::createUuid().toString(QUuid::WithoutBraces)));
    QString error;
    if (!m_store->open(&error)) {
        qWarning().noquote() << "[duplicates] 打开派生表失败:" << error;
        m_store.reset();
        return;
    }
    loadSettings();
    reloadGroups();
    refreshAppTrash();
    if (m_enabled)
        beginScan(false);
}

void DuplicateService::loadSettings()
{
    QSettings s;
    s.beginGroup(QStringLiteral("duplicate"));
    m_enabled = s.value(QStringLiteral("enabled"), false).toBool();
    m_priorityDirs = s.value(QStringLiteral("directories")).toStringList();
    m_keeperChoices = s.value(QStringLiteral("keeperChoices")).toMap();
    m_ignoredGroups = s.value(QStringLiteral("ignoredGroups")).toStringList();
    s.endGroup();
}

void DuplicateService::saveSettings(const QString &key, const QVariant &value)
{
    QSettings s;
    s.beginGroup(QStringLiteral("duplicate"));
    s.setValue(key, value);
    s.endGroup();
}

void DuplicateService::setStage(const QString &stage)
{
    if (m_stage == stage)
        return;
    m_stage = stage;
    emit stateChanged();
}

void DuplicateService::setEnabled(bool on)
{
    if (m_enabled == on)
        return;
    m_enabled = on;
    saveSettings(QStringLiteral("enabled"), on);
    emit enabledChanged();
    if (on) {
        m_cancelImport.store(false);
        beginScan(true);
    } else {
        m_cancelScan.store(true);
        m_cancelImport.store(true);
        {
            QMutexLocker lock(&m_importMutex);
            m_importQueue.clear();
        }
        setStage(m_scanRunning ? QStringLiteral("cancelling") : QStringLiteral("idle"));
        reloadGroups();
    }
}

void DuplicateService::startScan()
{
    beginScan(true);
}

void DuplicateService::beginScan(bool announce)
{
    if (!m_store || m_scanRunning || m_cleanupRunning)
        return;
    m_cancelScan.store(false);
    m_scanAnnounce = announce;
    m_scanOutcome.store(0);
    m_workerError.clear();
    m_analyzed = 0;
    m_analyzeTotal = 0;
    m_compared = 0;
    m_compareTotal = 0;
    m_scanRunning = true;
    m_stage = QStringLiteral("analyzing");
    emit stateChanged();
    emit progressChanged();

    auto *watcher = new QFutureWatcher<void>(this);
    m_scanWatcher = watcher;
    connect(watcher, &QFutureWatcher<void>::finished, this, [this, watcher] {
        if (m_scanWatcher == watcher)
            m_scanWatcher = nullptr;
        watcher->deleteLater();
        finishScan();
    });
    watcher->setFuture(QtConcurrent::run(m_pool, [this] { runScanWorker(); }));
}

void DuplicateService::cancelScan()
{
    if (m_scanRunning) {
        m_cancelScan.store(true);
        setStage(QStringLiteral("cancelling"));
    }
}

void DuplicateService::reportAnalysis(qint64 done, qint64 total)
{
    m_analyzed = done;
    m_analyzeTotal = total;
    emit progressChanged();
}

void DuplicateService::reportCompare(qint64 done, qint64 total)
{
    m_compared = done;
    m_compareTotal = total;
    emit progressChanged();
}

void DuplicateService::runScanWorker()
{
    auto post = [this](std::function<void()> fn) {
        QMetaObject::invokeMethod(this, std::move(fn), Qt::QueuedConnection);
    };

    const QString conn = QStringLiteral("swizu_dup_scan_%1")
                             .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    auto store = std::make_unique<DuplicateStore>(m_dbPath, conn);
    QString error;
    if (!store->open(&error)) {
        m_scanOutcome.store(2);
        post([this, error] { m_workerError = error; });
        post([this] { finishScan(); });
        return;
    }

    const QVector<LibraryTrackInfo> tracks = store->libraryTracks();
    const auto existing = store->fingerprints();
    const auto failures = store->fingerprintFailures();
    const auto identities = store->pathIdentities();
    struct PathJob { QString path; QString contentHash; };
    QVector<PathJob> todo;
    QHash<QString, QString> pathToTrack;
    for (const LibraryTrackInfo &t : tracks) {
        for (const QString &p : t.paths) {
            if (m_cancelScan.load())
                break;
            pathToTrack.insert(p, t.contentHash);
            const QFileInfo fi(p);
            if (!fi.exists() || !fi.isFile())
                continue;
            const auto it = existing.constFind(p);
            const bool stale = it == existing.cend()
                || it->algoVersion != FingerprintAnalyzer::kSchemaVersion
                || it->frameCount < FingerprintComparator::kMinFrames
                || it->fileSize != fi.size()
                || it->mtimeMs != fi.lastModified().toMSecsSinceEpoch();
            if (stale) {
                const auto fit = failures.constFind(p);
                if (fit != failures.cend()
                    && fit->algoVersion == FingerprintAnalyzer::kSchemaVersion
                    && fit->fileSize == fi.size()
                    && fit->mtimeMs == fi.lastModified().toMSecsSinceEpoch())
                    continue; // 上次已明确失败/不可用，同一文件同一算法版本不重复解码
            }
            if (stale) {
                const QString own = identities.value(p, t.contentHash);
                todo.append(PathJob{p, own});
            }
        }
    }

    post([this, n = qint64(todo.size())] { reportAnalysis(0, n); });
    qint64 analyzed = 0;
    for (const PathJob &job : todo) {
        if (m_cancelScan.load())
            break;
        const FingerprintResult r = FingerprintAnalyzer::analyze(job.path, kTrackTimeoutMs, m_cancelScan);
        if (!m_cancelScan.load()) {
            if (r.ok)
                store->saveFingerprint(job.path, job.contentHash, r);
            else if (!r.cancelled)
                store->saveFingerprintFailure(job.path, job.contentHash, r);
        }
        ++analyzed;
        post([this, analyzed, total = qint64(todo.size())] { reportAnalysis(analyzed, total); });
    }

    if (m_cancelScan.load()) {
        m_scanOutcome.store(0);
        post([this] { finishScan(); });
        return;
    }

    store->removeOrphanFingerprints();
    post([this] { setStage(QStringLiteral("comparing")); });

    auto fpMap = store->fingerprints();
    QVector<StoredFingerprintInfo> fps;
    fps.reserve(fpMap.size());
    for (const StoredFingerprintInfo &info : fpMap) {
        if (info.algoVersion == FingerprintAnalyzer::kSchemaVersion
            && info.frameCount >= FingerprintComparator::kMinFrames
            && pathToTrack.contains(info.path))
            fps.append(info);
    }
    std::sort(fps.begin(), fps.end(), [](const StoredFingerprintInfo &a, const StoredFingerprintInfo &b) {
        if (a.durationMs != b.durationMs)
            return a.durationMs < b.durationMs;
        return a.path < b.path;
    });

    qint64 totalPairs = 0;
    for (int i = 0; i < fps.size(); ++i) {
        for (int j = i + 1; j < fps.size(); ++j) {
            const qint64 d = fps[j].durationMs - fps[i].durationMs;
            if (d >= FingerprintAnalyzer::kMaxDurationDeltaMs)
                break;
            if (pathToTrack.value(fps[i].path) == pathToTrack.value(fps[j].path))
                continue;
            ++totalPairs;
        }
    }
    post([this, totalPairs] { reportCompare(0, totalPairs); });

    QVector<StoredPair> matches;
    qint64 donePairs = 0;
    QVector<quint32> rawA;
    for (int i = 0; i < fps.size(); ++i) {
        if (m_cancelScan.load())
            break;
        const QByteArray blobA = store->fingerprintBlob(fps[i].path);
        if (!FingerprintComparator::decode(blobA, &rawA))
            continue;
        for (int j = i + 1; j < fps.size(); ++j) {
            if (m_cancelScan.load())
                break;
            const qint64 diff = fps[j].durationMs - fps[i].durationMs;
            if (diff >= FingerprintAnalyzer::kMaxDurationDeltaMs)
                break;
            /* 同一曲目条目的多条路径天然是同一音乐，只做内部一致性提醒，不当作跨条目候选。 */
            if (pathToTrack.value(fps[i].path) == pathToTrack.value(fps[j].path))
                continue;
            ++donePairs;
            if ((donePairs % 64) == 0) {
                const qint64 doneNow = donePairs;
                post([this, doneNow, totalPairs] { reportCompare(doneNow, totalPairs); });
            }
            QVector<quint32> rawB;
            const QByteArray blobB = store->fingerprintBlob(fps[j].path);
            if (!FingerprintComparator::decode(blobB, &rawB))
                continue;
            const FingerprintMatchMetrics m = FingerprintComparator::compare(
                rawA, rawB, fps[i].durationMs, fps[j].durationMs);
            if (!m.passed)
                continue;
            QString a = fps[i].path;
            QString b = fps[j].path;
            if (b < a)
                std::swap(a, b);
            StoredPair p;
            p.aPath = a;
            p.bPath = b;
            p.wholeSimilarity = m.wholeSimilarity;
            p.worstWindowSimilarity = m.worstWindowSimilarity;
            p.coverage = m.coverage;
            p.offsetFrames = m.offsetFrames;
            p.durationAMs = fps[i].durationMs;
            p.durationBMs = fps[j].durationMs;
            matches.append(p);
        }
        const qint64 doneNow = donePairs;
        post([this, doneNow, totalPairs] { reportCompare(doneNow, totalPairs); });
    }

    if (m_cancelScan.load()) {
        m_scanOutcome.store(0);
        post([this] { finishScan(); });
        return;
    }

    if (!store->replacePairs(FingerprintAnalyzer::kSchemaVersion, matches)) {
        m_scanOutcome.store(2);
        post([this] { m_workerError = QStringLiteral("写入查重结果失败"); });
    } else {
        m_scanOutcome.store(1);
    }
    post([this] { finishScan(); });
}

void DuplicateService::finishScan()
{
    if (!m_scanRunning)
        return;
    m_scanRunning = false;
    m_stage = QStringLiteral("idle");
    const int outcome = m_scanOutcome.load();
    emit stateChanged();
    if (outcome == 2) {
        if (!m_workerError.isEmpty())
            emit notice(QStringLiteral("查重失败：%1").arg(m_workerError));
        return;
    }
    if (outcome != 1)
        return;
    if (m_store) {
        m_store->removeOrphanFingerprints();
        m_store->removePairsForMissingTracks();
    }
    reloadGroups();
    emit scanCompleted(m_groups.size(), m_scanAnnounce);
    QString doneMessage = m_groups.isEmpty()
                              ? QStringLiteral("全盘查重完成，没有发现达到严格阈值的重复音乐")
                              : QStringLiteral("全盘查重完成：发现 %1 组重复音乐").arg(m_groups.size());
    if (!m_fingerprintFailures.isEmpty()) {
        const QVariantMap first = m_fingerprintFailures.first().toMap();
        doneMessage += QStringLiteral("；%1 条音频无法分析特征，已跳过（%2）")
                           .arg(m_fingerprintFailures.size())
                           .arg(first.value(QStringLiteral("reason")).toString());
    }
    emit notice(doneMessage);
}

void DuplicateService::clearFingerprintCache()
{
    if (busy()) {
        emit notice(QStringLiteral("请先等待当前查重任务结束"));
        return;
    }
    if (m_store) {
        m_store->clearDerived();
        reloadGroups();
        emit notice(QStringLiteral("已清除查重指纹和比对结果"));
    }
}

QVariantList DuplicateService::directoryPriority() const
{
    QVariantList out;
    for (const QString &d : m_priorityDirs)
        out.append(d);
    return out;
}

void DuplicateService::addPriorityDirectory(const QUrl &dir)
{
    QString path = dir.isLocalFile() ? dir.toLocalFile() : dir.toString();
    if (path.isEmpty())
        return;
    path = QDir::cleanPath(QDir(path).absolutePath());
    if (path.isEmpty() || m_priorityDirs.contains(path))
        return;
    m_priorityDirs.append(path);
    saveSettings(QStringLiteral("directories"), m_priorityDirs);
    emit directoryPriorityChanged();
    reloadGroups();
}

void DuplicateService::removePriorityDirectory(int index)
{
    if (index < 0 || index >= m_priorityDirs.size())
        return;
    m_priorityDirs.removeAt(index);
    saveSettings(QStringLiteral("directories"), m_priorityDirs);
    emit directoryPriorityChanged();
    reloadGroups();
}

void DuplicateService::movePriorityDirectory(int index, int delta)
{
    const int target = index + delta;
    if (index < 0 || index >= m_priorityDirs.size() || target < 0 || target >= m_priorityDirs.size())
        return;
    m_priorityDirs.swapItemsAt(index, target);
    saveSettings(QStringLiteral("directories"), m_priorityDirs);
    emit directoryPriorityChanged();
    reloadGroups();
}

int DuplicateService::directoryRankForPath(const QString &path) const
{
    QString normalized = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
#ifdef Q_OS_WIN
    normalized = normalized.toLower();
#endif
    for (int i = 0; i < m_priorityDirs.size(); ++i) {
        QString dir = QDir::cleanPath(m_priorityDirs.at(i));
#ifdef Q_OS_WIN
        dir = dir.toLower();
#endif
        if (normalized == dir || normalized.startsWith(dir + QLatin1Char('/')))
            return i;
    }
    return -1;
}

int DuplicateService::directoryRankForTrack(const QStringList &paths) const
{
    int best = -1;
    for (const QString &p : paths) {
        const int r = directoryRankForPath(p);
        if (r >= 0 && (best < 0 || r < best))
            best = r;
    }
    return best;
}

QString DuplicateService::groupSignature(QStringList hashes)
{
    std::sort(hashes.begin(), hashes.end());
    return QString::fromLatin1(QCryptographicHash::hash(hashes.join(QLatin1Char('\n')).toUtf8(),
                                                         QCryptographicHash::Sha1).toHex());
}

bool DuplicateService::qualityUsable(const AudioQualitySnapshot &q)
{
    if (!q.valid || q.sampleRate <= 0)
        return false;
    if (q.lossless)
        return q.bitDepth > 0;
    return q.bitRate > 0;
}

int DuplicateService::compareQuality(const AudioQualitySnapshot &a, const AudioQualitySnapshot &b)
{
    if (a.lossless != b.lossless)
        return a.lossless ? 1 : -1;
    if (a.lossless) {
        if (a.bitDepth != b.bitDepth)
            return a.bitDepth > b.bitDepth ? 1 : -1;
        if (a.sampleRate != b.sampleRate)
            return a.sampleRate > b.sampleRate ? 1 : -1;
    } else {
        if (a.bitRate != b.bitRate)
            return a.bitRate > b.bitRate ? 1 : -1;
        if (a.sampleRate != b.sampleRate)
            return a.sampleRate > b.sampleRate ? 1 : -1;
    }
    return 0;
}

QString DuplicateService::qualityLabel(const AudioQualitySnapshot &q)
{
    if (!qualityUsable(q))
        return QStringLiteral("音质未知");
    const QString codec = q.codec.toUpper();
    if (q.lossless)
        return QStringLiteral("无损 · %1 bit / %2 Hz · %3").arg(q.bitDepth).arg(q.sampleRate).arg(codec);
    return QStringLiteral("有损 · %1 kbps · %2 Hz · %3")
        .arg(q.bitRate / 1000)
        .arg(q.sampleRate)
        .arg(codec);
}

QVariantMap DuplicateService::memberToVariant(const GroupMember &m, const QString &keeperPath) const
{
    QVariantMap v;
    v.insert(QStringLiteral("path"), m.path);
    v.insert(QStringLiteral("trackKey"), m.trackKey);
    v.insert(QStringLiteral("contentHash"), m.contentHash);
    v.insert(QStringLiteral("trackId"), m.trackId);
    v.insert(QStringLiteral("title"), m.title.isEmpty() ? QFileInfo(m.path).completeBaseName() : m.title);
    v.insert(QStringLiteral("artist"), m.artist);
    v.insert(QStringLiteral("durationMs"), m.durationMs);
    v.insert(QStringLiteral("durationText"), QStringLiteral("%1:%2")
                                               .arg(m.durationMs / 60000)
                                               .arg((m.durationMs / 1000) % 60, 2, 10, QLatin1Char('0')));
    v.insert(QStringLiteral("qualityLabel"), qualityLabel(m.quality));
    v.insert(QStringLiteral("lossless"), m.quality.lossless);
    v.insert(QStringLiteral("bitDepth"), m.quality.bitDepth);
    v.insert(QStringLiteral("sampleRate"), m.quality.sampleRate);
    v.insert(QStringLiteral("bitRate"), m.quality.bitRate);
    v.insert(QStringLiteral("codec"), m.quality.codec);
    v.insert(QStringLiteral("dirRank"), m.dirRank);
    v.insert(QStringLiteral("dirLabel"), m.dirRank >= 0
                                              ? QStringLiteral("目录优先级 %1").arg(m.dirRank + 1)
                                              : QStringLiteral("其他目录"));
    v.insert(QStringLiteral("paths"), QStringList{m.path});
    v.insert(QStringLiteral("available"), m.available);
    v.insert(QStringLiteral("keeper"), !keeperPath.isEmpty() && m.path == keeperPath);
    return v;
}

void DuplicateService::reloadGroups()
{
    m_groups.clear();
    m_groupsVariant.clear();
    m_mismatches.clear();
    m_fingerprintFailures.clear();
    if (!m_store || !m_store->isOpen()) {
        emit groupsChanged();
        emit mismatchesChanged();
        emit fingerprintFailuresChanged();
        return;
    }
    m_tracks = m_store->libraryTracks();
    m_trackByHash.clear();
    for (const LibraryTrackInfo &t : m_tracks)
        m_trackByHash.insert(t.contentHash, t);

    const auto fps = m_store->fingerprints();
    const auto identities = m_store->pathIdentities();
    const bool featureOn = m_enabled;

    struct Node {
        QString path;
        QString trackKey;
        QString contentHash;
        QString title;
        QString artist;
        qint64 trackId = -1;
        qint64 durationMs = 0;
        AudioQualitySnapshot quality;
        bool hasFingerprint = false;
        bool qualityUsable = false;
        bool available = false;
        bool fromBackup = false;
        int dirRank = -1;
    };
    QHash<QString, Node> allNodes;
    const QString importedDir = QDir::cleanPath(QDir(QFileInfo(m_dbPath).absolutePath())
                                                    .filePath(QStringLiteral("imported-media")))
#ifdef Q_OS_WIN
                                    .toLower()
#endif
        ;
    for (const LibraryTrackInfo &t : m_tracks) {
        for (const QString &p : t.paths) {
            Node n;
            n.path = p;
            n.trackKey = t.contentHash;
            n.contentHash = identities.value(p, t.contentHash);
            n.title = t.title;
            n.artist = t.artist;
            n.trackId = t.id;
            n.dirRank = directoryRankForPath(p);
            n.available = QFileInfo::exists(p);
            QString absP = QDir::cleanPath(QFileInfo(p).absoluteFilePath());
#ifdef Q_OS_WIN
            absP = absP.toLower();
#endif
            n.fromBackup = absP.startsWith(importedDir + QLatin1Char('/'));
            const auto fit = fps.constFind(p);
            if (fit != fps.cend() && fit->algoVersion == FingerprintAnalyzer::kSchemaVersion) {
                n.hasFingerprint = true;
                n.durationMs = fit->durationMs;
                n.quality = fit->quality;
                n.qualityUsable = qualityUsable(fit->quality);
            } else {
                n.durationMs = t.durationMs;
            }
            allNodes.insert(p, n);
        }
    }

    /* 先找条目内部的不一致。它们只进入“待试听核实”，不参与自动选择或清理。 */
    QSet<QString> mismatchPaths;
    if (featureOn) {
        for (const LibraryTrackInfo &t : m_tracks) {
            if (t.paths.size() < 2)
                continue;
            QString reference;
            if (t.paths.contains(t.path) && fps.contains(t.path))
                reference = t.path;
            if (reference.isEmpty()) {
                for (const QString &p : t.paths) {
                    if (fps.contains(p)) {
                        reference = p;
                        break;
                    }
                }
            }
            if (reference.isEmpty())
                continue;
            const StoredFingerprintInfo refInfo = fps.value(reference);
            QVector<quint32> rawRef;
            const bool refDecoded = FingerprintComparator::decode(m_store->fingerprintBlob(reference), &rawRef);
            if (!refDecoded)
                continue;
            const Node refNode = allNodes.value(reference);
            for (const QString &p : t.paths) {
                if (p == reference || !fps.contains(p))
                    continue;
                const Node node = allNodes.value(p);
                if (node.contentHash == refNode.contentHash)
                    continue; // 字节/内容身份相同，不做声学猜测
                QVector<quint32> raw;
                if (!FingerprintComparator::decode(m_store->fingerprintBlob(p), &raw))
                    continue;
                const StoredFingerprintInfo info = fps.value(p);
                const FingerprintMatchMetrics m = FingerprintComparator::compare(
                    rawRef, raw, refInfo.durationMs, info.durationMs);
                if (m.passed)
                    continue;
                mismatchPaths.insert(p);
                QVariantMap mm;
                mm.insert(QStringLiteral("trackId"), t.id);
                mm.insert(QStringLiteral("trackKey"), t.contentHash);
                mm.insert(QStringLiteral("title"), t.title.isEmpty() ? QFileInfo(p).completeBaseName() : t.title);
                mm.insert(QStringLiteral("artist"), t.artist);
                mm.insert(QStringLiteral("path"), p);
                mm.insert(QStringLiteral("referencePath"), reference);
                mm.insert(QStringLiteral("qualityLabel"), qualityLabel(info.quality));
                mm.insert(QStringLiteral("referenceQualityLabel"), qualityLabel(refInfo.quality));
                mm.insert(QStringLiteral("durationMs"), info.durationMs);
                mm.insert(QStringLiteral("referenceDurationMs"), refInfo.durationMs);
                QString why;
                if (!m.durationOk)
                    why = QStringLiteral("时长与条目基准路径相差达到 2 秒");
                else
                    why = QStringLiteral("整曲或局部窗口特征未达到严格相似阈值");
                mm.insert(QStringLiteral("reason"), why);
                m_mismatches.append(mm);
            }
        }
    }

    QHash<QString, Node> nodes;
    for (auto it = allNodes.constBegin(); it != allNodes.constEnd(); ++it) {
        if (featureOn && mismatchPaths.contains(it.key()))
            continue;
        nodes.insert(it.key(), it.value());
    }

    QHash<QString, QSet<QString>> adj;
    auto addEdge = [&adj](const QString &a, const QString &b) {
        if (a == b)
            return;
        adj[a].insert(b);
        adj[b].insert(a);
    };
    /* 字节级相同：无论功能开关都可用，也是功能关闭时唯一的分组依据。 */
    QHash<QString, QStringList> byHash;
    for (auto it = nodes.constBegin(); it != nodes.constEnd(); ++it)
        byHash[it->contentHash].append(it.key());
    for (auto it = byHash.constBegin(); it != byHash.constEnd(); ++it) {
        const QStringList &ps = it.value();
        for (int i = 0; i < ps.size(); ++i)
            for (int j = i + 1; j < ps.size(); ++j)
                addEdge(ps[i], ps[j]);
    }
    if (featureOn) {
        /* 同一条目的所有路径语义上就是同一音乐的不同存储位置。 */
        for (const LibraryTrackInfo &t : m_tracks)
            for (int i = 0; i < t.paths.size(); ++i)
                for (int j = i + 1; j < t.paths.size(); ++j)
                    if (nodes.contains(t.paths[i]) && nodes.contains(t.paths[j]))
                        addEdge(t.paths[i], t.paths[j]);
        /* 跨条目：只使用严格全曲比较通过的指纹配对。 */
        const QVector<StoredPair> pairs = m_store->pairs(FingerprintAnalyzer::kSchemaVersion);
        for (const StoredPair &p : pairs) {
            if (!nodes.contains(p.aPath) || !nodes.contains(p.bPath))
                continue;
            if (nodes.value(p.aPath).trackKey != nodes.value(p.bPath).trackKey)
                addEdge(p.aPath, p.bPath);
        }
    }

    QSet<QString> visited;
    for (auto it = adj.constBegin(); it != adj.constEnd(); ++it) {
        if (visited.contains(it.key()))
            continue;
        QVector<QString> component;
        QList<QString> queue;
        queue.append(it.key());
        visited.insert(it.key());
        while (!queue.isEmpty()) {
            const QString u = queue.takeFirst();
            component.append(u);
            for (const QString &v : adj.value(u)) {
                if (!visited.contains(v)) {
                    visited.insert(v);
                    queue.append(v);
                }
            }
        }
        if (component.size() < 2)
            continue;
        std::sort(component.begin(), component.end());
        const QString id = groupSignature(component);
        if (m_ignoredGroups.contains(id))
            continue;

        DuplicateGroup g;
        g.id = id;
        g.clique = true;
        for (int i = 0; i < component.size() && g.clique; ++i)
            for (int j = i + 1; j < component.size(); ++j)
                if (!adj.value(component[i]).contains(component[j])) {
                    g.clique = false;
                    break;
                }
        bool byteIdentical = true;
        const QString firstHash = nodes.value(component.first()).contentHash;
        for (const QString &p : component) {
            const Node n = nodes.value(p);
            if (n.contentHash != firstHash)
                byteIdentical = false;
            GroupMember m;
            m.path = p;
            m.trackKey = n.trackKey;
            m.contentHash = n.contentHash;
            m.trackId = n.trackId;
            m.title = n.title;
            m.artist = n.artist;
            m.durationMs = n.durationMs;
            m.quality = n.quality;
            m.qualityUsable = n.qualityUsable;
            m.dirRank = n.dirRank;
            m.available = n.available;
            g.members.append(m);
        }

        const QString manual = m_keeperChoices.value(id).toString();
        bool manualValid = false;
        for (const GroupMember &m : g.members)
            if (!manual.isEmpty() && m.path == manual)
                manualValid = true;
        if (manualValid) {
            g.keeperPath = manual;
        } else if (featureOn && !g.clique) {
            g.needsChoice = true;
            g.reason = QStringLiteral("成员之间并非全部达到严格相似阈值，需要手动选择保留项");
        } else {
            bool allUsable = byteIdentical || !featureOn;
            if (!allUsable) {
                allUsable = true;
                for (const GroupMember &m : g.members)
                    if (!m.qualityUsable)
                        allUsable = false;
            }
            if (!allUsable) {
                g.needsChoice = true;
                g.reason = QStringLiteral("部分成员音质信息不完整，不自动选择");
            } else {
                QVector<int> top;
                if (byteIdentical || !featureOn) {
                    for (int i = 0; i < g.members.size(); ++i)
                        top.append(i);
                } else {
                    int bestIdx = 0;
                    for (int i = 1; i < g.members.size(); ++i)
                        if (compareQuality(g.members[i].quality, g.members[bestIdx].quality) > 0)
                            bestIdx = i;
                    for (int i = 0; i < g.members.size(); ++i)
                        if (compareQuality(g.members[i].quality, g.members[bestIdx].quality) == 0)
                            top.append(i);
                }
                int bestRank = kUnlistedRank;
                /* 备份导入的优先级：高音质 > 音乐库原有内容 > 压缩包内音频；
                   同一来源内再按仅服务于重复保留的目录优先级。 */
                int bestSource = 1;
                for (int idx : top) {
                    const int s = g.members[idx].path.startsWith(importedDir, Qt::CaseInsensitive) ? 1 : 0;
                    if (s < bestSource) bestSource = s;
                }
                for (int idx : top) {
                    const int s = g.members[idx].path.startsWith(importedDir, Qt::CaseInsensitive) ? 1 : 0;
                    if (s != bestSource) continue;
                    const int r = g.members[idx].dirRank >= 0 ? g.members[idx].dirRank : kUnlistedRank;
                    if (r < bestRank)
                        bestRank = r;
                }
                QVector<int> winners;
                for (int idx : top) {
                    const int s = g.members[idx].path.startsWith(importedDir, Qt::CaseInsensitive) ? 1 : 0;
                    if (s != bestSource) continue;
                    const int r = g.members[idx].dirRank >= 0 ? g.members[idx].dirRank : kUnlistedRank;
                    if (r == bestRank)
                        winners.append(idx);
                }
                if (winners.size() == 1) {
                    g.keeperPath = g.members[winners.first()].path;
                } else {
                    g.needsChoice = true;
                    g.reason = QStringLiteral("音质与目录优先级相同，无法自动决定保留项");
                }
            }
        }
        m_groups.append(g);
    }

    std::sort(m_groups.begin(), m_groups.end(), [](const DuplicateGroup &a, const DuplicateGroup &b) {
        if (a.needsChoice != b.needsChoice)
            return a.needsChoice;
        if (a.members.size() != b.members.size())
            return a.members.size() > b.members.size();
        return a.id < b.id;
    });
    updateGroupVariant();
    const auto failed = m_store->fingerprintFailures();
    for (auto it = failed.constBegin(); it != failed.constEnd(); ++it) {
        QVariantMap fm;
        fm.insert(QStringLiteral("path"), it->path);
        fm.insert(QStringLiteral("reason"), it->reason.isEmpty() ? QStringLiteral("无法提取音频特征") : it->reason);
        fm.insert(QStringLiteral("timedOut"), it->timedOut);
        fm.insert(QStringLiteral("title"), QFileInfo(it->path).completeBaseName());
        for (const LibraryTrackInfo &t : m_tracks) {
            if (t.paths.contains(it->path)) {
                if (!t.title.isEmpty()) fm.insert(QStringLiteral("title"), t.title);
                fm.insert(QStringLiteral("trackId"), t.id);
                break;
            }
        }
        m_fingerprintFailures.append(fm);
    }
    emit groupsChanged();
    emit mismatchesChanged();
    emit fingerprintFailuresChanged();
}

void DuplicateService::updateGroupVariant()
{
    m_groupsVariant.clear();
    for (const DuplicateGroup &g : m_groups) {
        QVariantMap gm;
        gm.insert(QStringLiteral("id"), g.id);
        gm.insert(QStringLiteral("keeperPath"), g.keeperPath);
        gm.insert(QStringLiteral("needsChoice"), g.needsChoice);
        gm.insert(QStringLiteral("reason"), g.reason);
        gm.insert(QStringLiteral("memberCount"), g.members.size());
        QVariantList members;
        for (const GroupMember &m : g.members)
            members.append(memberToVariant(m, g.keeperPath));
        gm.insert(QStringLiteral("members"), members);
        m_groupsVariant.append(gm);
    }
}

void DuplicateService::setKeeper(const QString &groupId, const QString &memberPath)
{
    bool valid = false;
    for (const DuplicateGroup &g : m_groups) {
        if (g.id != groupId)
            continue;
        for (const GroupMember &m : g.members)
            if (m.path == memberPath)
                valid = true;
        break;
    }
    if (!valid)
        return;
    m_keeperChoices.insert(groupId, memberPath);
    saveSettings(QStringLiteral("keeperChoices"), m_keeperChoices);
    reloadGroups();
}

void DuplicateService::clearKeeper(const QString &groupId)
{
    if (!m_keeperChoices.contains(groupId))
        return;
    m_keeperChoices.remove(groupId);
    saveSettings(QStringLiteral("keeperChoices"), m_keeperChoices);
    reloadGroups();
}

void DuplicateService::ignoreGroup(const QString &groupId)
{
    if (m_ignoredGroups.contains(groupId))
        return;
    m_ignoredGroups.append(groupId);
    saveSettings(QStringLiteral("ignoredGroups"), m_ignoredGroups);
    reloadGroups();
}

void DuplicateService::restoreIgnoredGroups()
{
    if (m_ignoredGroups.isEmpty())
        return;
    m_ignoredGroups.clear();
    saveSettings(QStringLiteral("ignoredGroups"), m_ignoredGroups);
    reloadGroups();
}

void DuplicateService::requestCleanup()
{
    if (busy()) {
        emit notice(QStringLiteral("查重或清理任务正在进行"));
        return;
    }
    if (!m_store) {
        emit notice(QStringLiteral("查重数据尚未就绪"));
        return;
    }
    QStringList playing;
    if (m_playback) {
        const PlaybackTrack cur = m_playback->currentTrack();
        playing = cur.paths;
    }

    auto plan = std::make_shared<CleanupPlan>();
    int preSkipped = 0;
    QHash<QString, int> counts;
    QHash<QString, qint64> bytesByVolume;
    for (const DuplicateGroup &g : m_groups) {
        if (g.needsChoice || g.keeperPath.isEmpty())
            continue;
        const GroupMember *keeper = nullptr;
        for (const GroupMember &m : g.members) {
            if (m.path == g.keeperPath)
                keeper = &m;
        }
        if (!keeper || !keeper->available) {
            ++preSkipped;
            continue;
        }
        for (const GroupMember &m : g.members) {
            if (m.path == g.keeperPath)
                continue;
            {
                const QFileInfo fi(m.path);
                if (!fi.exists() || !fi.isFile())
                    continue;
                if (playing.contains(fi.absoluteFilePath())) {
                    ++preSkipped;
                    continue;
                }
                CleanupItem item;
                item.groupId = g.id;
                item.trackKey = m.trackKey;
                item.trackId = m.trackId;
                item.title = m.title;
                item.path = fi.absoluteFilePath();
                const RecycleCheck check = m_fileOps->recycleAvailability(item.path, fi.size());
                QString key = check.volumeId;
                if (key.isEmpty())
                    key = check.volumeLabel.isEmpty() ? QStringLiteral("unknown") : check.volumeLabel;
                item.volumeKey = key;
                if (check.available()) {
                    item.mode = kModeRecycle;
                } else {
                    item.mode = kModeSkip;
                    if (!plan->volumeInfo.contains(key)) {
                        QVariantMap info;
                        info.insert(QStringLiteral("id"), key);
                        info.insert(QStringLiteral("label"), check.volumeLabel.isEmpty() ? key : check.volumeLabel);
                        info.insert(QStringLiteral("reason"), check.reason.isEmpty() ? QStringLiteral("无法确认回收站可用") : check.reason);
                        info.insert(QStringLiteral("count"), 0);
                        info.insert(QStringLiteral("bytes"), 0.0);
                        plan->volumeInfo.insert(key, info);
                    }
                    QVariantMap info = plan->volumeInfo.value(key);
                    info.insert(QStringLiteral("count"), info.value(QStringLiteral("count")).toInt() + 1);
                    info.insert(QStringLiteral("bytes"), info.value(QStringLiteral("bytes")).toDouble() + double(fi.size()));
                    plan->volumeInfo.insert(key, info);
                }
                plan->items.append(item);
            }
        }
    }

    if (plan->items.isEmpty()) {
        m_preSkipped = preSkipped;
        m_lastCleanupSummary = preSkipped > 0
                                   ? QStringLiteral("没有可清理的文件：%1 个因保留项不可用或正在播放而跳过").arg(preSkipped)
                                   : QStringLiteral("没有可一键清理的重复文件；请先处理需要确认的组");
        emit cleanupChanged();
        emit notice(m_lastCleanupSummary);
        return;
    }

    /* 同一卷上只要有一个文件无法确认可回收，整卷都按待询问处理，
       避免用户对某卷选择“彻底删除”时，同卷较小文件却走了回收站。 */
    for (CleanupItem &item : plan->items) {
        if (plan->volumeInfo.contains(item.volumeKey))
            item.mode = kModeSkip;
    }

    plan->decisionQueue.clear();
    for (auto it = plan->volumeInfo.constBegin(); it != plan->volumeInfo.constEnd(); ++it) {
        plan->volumeModes.insert(it.key(), kModeSkip);
        plan->decisionQueue.append(it.key());
    }
    plan->decisionQueue.sort();
    m_preSkipped = preSkipped;
    m_pendingPlan = plan;
    m_pendingPos = 0;
    if (!plan->decisionQueue.isEmpty()) {
        const QString id = plan->decisionQueue.first();
        m_pendingVolume = plan->volumeInfo.value(id);
        m_pendingVolume.insert(QStringLiteral("index"), 1);
        m_pendingVolume.insert(QStringLiteral("total"), plan->decisionQueue.size());
        emit pendingVolumeChanged();
        return;
    }
    launchCleanup(plan);
}

void DuplicateService::chooseCleanupMode(int choice)
{
    if (!m_pendingPlan || m_pendingVolume.isEmpty())
        return;
    const QString id = m_pendingVolume.value(QStringLiteral("id")).toString();
    const int mode = choice == 1 ? kModePermanent : (choice == 2 ? kModeSkip : kModeAppTrash);
    auto plan = m_pendingPlan;
    plan->volumeModes.insert(id, mode);
    ++m_pendingPos;
    if (m_pendingPos < plan->decisionQueue.size()) {
        const QString next = plan->decisionQueue.at(m_pendingPos);
        QVariantMap info = plan->volumeInfo.value(next);
        info.insert(QStringLiteral("index"), m_pendingPos + 1);
        info.insert(QStringLiteral("total"), plan->decisionQueue.size());
        m_pendingVolume = info;
        emit pendingVolumeChanged();
        return;
    }
    m_pendingPlan.reset();
    m_pendingVolume.clear();
    emit pendingVolumeChanged();
    launchCleanup(plan);
}

void DuplicateService::cancelCleanupDecision()
{
    if (m_pendingPlan) {
        m_pendingPlan.reset();
        m_pendingVolume.clear();
        m_pendingPos = 0;
        emit pendingVolumeChanged();
        emit notice(QStringLiteral("已取消清理，没有文件被改动"));
    }
}

void DuplicateService::launchCleanup(std::shared_ptr<CleanupPlan> plan)
{
    if (m_cleanupRunning)
        return;
    m_cancelCleanup.store(false);
    m_cleanupRunning = true;
    emit cleanupChanged();
    emit stateChanged();

    auto *watcher = new QFutureWatcher<QVariantMap>(this);
    m_cleanupWatcher = watcher;
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this, [this, watcher] {
        if (m_cleanupWatcher == watcher)
            m_cleanupWatcher = nullptr;
        const QVariantMap result = watcher->result();
        watcher->deleteLater();
        finishCleanup(result);
    });
    watcher->setFuture(QtConcurrent::run(m_pool, [this, plan] { return runCleanupWorker(plan); }));
}

QVariantMap DuplicateService::runCleanupWorker(std::shared_ptr<CleanupPlan> plan)
{
    auto ops = FileOperations::create();
    AppTrash trash(m_trashRoot);
    QVariantList succeeded;
    QVariantList failed;
    int permanentCount = 0;
    int recycledCount = 0;
    int appTrashCount = 0;
    int skippedCount = 0;
    bool cancelled = false;

    for (const CleanupItem &original : plan->items) {
        if (m_cancelCleanup.load()) {
            cancelled = true;
            break;
        }
        int mode = original.mode;
        if (mode == kModeSkip) {
            /* 不支持的卷在预检时先记为跳过，等这里用用户对该卷的选择覆盖。 */
            if (plan->volumeModes.contains(original.volumeKey))
                mode = plan->volumeModes.value(original.volumeKey);
        }
        const QFileInfo fi(original.path);

        if (mode == kModeSkip) {
            ++skippedCount;
            continue;
        }
        if (!fi.exists() || !fi.isFile()) {
            QVariantMap f;
            f.insert(QStringLiteral("path"), original.path);
            f.insert(QStringLiteral("title"), original.title);
            f.insert(QStringLiteral("error"), QStringLiteral("文件已不存在或被移动"));
            failed.append(f);
            continue;
        }
        QString error;
        bool ok = false;
        if (mode == kModePermanent) {
            /* 只可能来自用户对“不支持回收站的卷”明确点选。 */
            ok = ops->removePermanently(original.path, &error);
        } else if (mode == kModeAppTrash) {
            QString entryId;
            ok = trash.moveIn(original.path, original.groupId, &entryId, &error);
            if (ok)
                ++appTrashCount;
        } else {
            ok = ops->moveToRecycleBin(original.path, &error);
            if (ok)
                ++recycledCount;
        }
        if (ok) {
            if (mode == kModePermanent)
                ++permanentCount;
            QVariantMap s;
            s.insert(QStringLiteral("groupId"), original.groupId);
            s.insert(QStringLiteral("trackKey"), original.trackKey);
            s.insert(QStringLiteral("trackId"), original.trackId);
            s.insert(QStringLiteral("title"), original.title);
            s.insert(QStringLiteral("path"), original.path);
            s.insert(QStringLiteral("mode"), mode);
            succeeded.append(s);
        } else {
            QVariantMap f;
            f.insert(QStringLiteral("path"), original.path);
            f.insert(QStringLiteral("title"), original.title);
            f.insert(QStringLiteral("error"), error);
            failed.append(f);
        }
    }

    QVariantMap result;
    result.insert(QStringLiteral("succeeded"), succeeded);
    result.insert(QStringLiteral("failed"), failed);
    result.insert(QStringLiteral("recycled"), recycledCount);
    result.insert(QStringLiteral("appTrash"), appTrashCount);
    result.insert(QStringLiteral("permanent"), permanentCount);
    result.insert(QStringLiteral("skipped"), skippedCount);
    result.insert(QStringLiteral("cancelled"), cancelled);
    return result;
}

void DuplicateService::finishCleanup(const QVariantMap &result)
{
    m_cleanupRunning = false;
    emit cleanupChanged();
    emit stateChanged();
    const QVariantList succeeded = result.value(QStringLiteral("succeeded")).toList();
    const QVariantList failed = result.value(QStringLiteral("failed")).toList();

    QVector<qint64> fullyRemovedIds;
    QHash<QString, QStringList> successfulPathsByHash;
    for (const QVariant &v : succeeded) {
        const QVariantMap m = v.toMap();
        successfulPathsByHash[m.value(QStringLiteral("trackKey")).toString()].append(m.value(QStringLiteral("path")).toString());
    }
    for (auto it = successfulPathsByHash.constBegin(); it != successfulPathsByHash.constEnd(); ++it) {
        const QString hash = it.key();
        const TrackRecord rec = m_db ? m_db->trackByHash(hash) : TrackRecord{};
        if (rec.id <= 0)
            continue;
        /* 曲目还剩未处理的现有路径则保留曲目，只摘掉已经移走的路径。 */
        bool anyRemaining = false;
        for (const QString &p : m_db->trackPaths(hash)) {
            if (!it.value().contains(p) && QFileInfo::exists(p)) {
                anyRemaining = true;
                break;
            }
        }
        if (anyRemaining) {
            for (const QString &p : it.value())
                m_db->removeTrackPath(hash, p);
        } else {
            fullyRemovedIds.append(rec.id);
        }
    }
    if (m_library) {
        if (!fullyRemovedIds.isEmpty()) {
            QVariantList ids;
            for (qint64 id : fullyRemovedIds)
                ids.append(id);
            m_library->removeTracks(ids);
        }
        m_library->reload();
    }
    if (m_store) {
        m_store->removeOrphanFingerprints();
        m_store->removePairsForMissingTracks();
    }
    reloadGroups();
    refreshAppTrash();

    const int recycl = result.value(QStringLiteral("recycled")).toInt();
    const int app = result.value(QStringLiteral("appTrash")).toInt();
    const int perm = result.value(QStringLiteral("permanent")).toInt();
    QStringList parts;
    parts << QStringLiteral("系统回收站 %1 个").arg(recycl);
    parts << QStringLiteral("应用回收站 %1 个").arg(app);
    if (perm > 0)
        parts << QStringLiteral("按你的明确选择彻底删除 %1 个").arg(perm);
    if (!failed.isEmpty())
        parts << QStringLiteral("失败 %1 个（原文件未改动）").arg(failed.size());
    if (m_preSkipped > 0)
        parts << QStringLiteral("预先跳过 %1 个").arg(m_preSkipped);
    if (result.value(QStringLiteral("cancelled")).toBool())
        parts << QStringLiteral("任务被中断，剩余文件未处理");
    m_lastCleanupSummary = QStringLiteral("清理结果：") + parts.join(QStringLiteral("；"));
    if (!failed.isEmpty()) {
        const QVariantMap first = failed.first().toMap();
        m_lastCleanupSummary += QStringLiteral("。首个失败：%1（%2）")
                                    .arg(first.value(QStringLiteral("error")).toString(),
                                         first.value(QStringLiteral("path")).toString());
    }
    emit cleanupCompleted(m_lastCleanupSummary);
    emit notice(m_lastCleanupSummary);
}

void DuplicateService::refreshAppTrash()
{
    AppTrash trash(m_trashRoot);
    m_appTrashEntries = trash.entries();
    emit appTrashChanged();
}

void DuplicateService::openAppTrashFolder()
{
    AppTrash trash(m_trashRoot);
    QString error;
    trash.ensureRoot(&error);
    QDesktopServices::openUrl(QUrl::fromLocalFile(m_trashRoot));
}

bool DuplicateService::restoreAppTrashEntry(const QString &entryId, const QString &targetPath)
{
    QString destination = targetPath;
    if (destination.isEmpty()) {
        for (const QVariant &v : m_appTrashEntries) {
            const QVariantMap m = v.toMap();
            if (m.value(QStringLiteral("entryId")).toString() == entryId) {
                destination = m.value(QStringLiteral("originalPath")).toString();
                break;
            }
        }
    }
    AppTrash trash(m_trashRoot);
    QString error;
    if (!trash.restore(entryId, destination, &error)) {
        emit notice(QStringLiteral("还原失败：%1").arg(error));
        return false;
    }
    refreshAppTrash();
    if (m_library) {
        m_library->importFileToLibrary(destination);
        m_library->reload();
    }
    emit notice(QStringLiteral("已还原到：%1").arg(destination));
    return true;
}

void DuplicateService::notifyLibraryChanged()
{
    if (m_initialized && m_store && m_store->isOpen())
        reloadGroups();
}

void DuplicateService::retryFailedFingerprints()
{
    if (!m_store || !m_store->isOpen() || busy())
        return;
    m_store->clearFingerprintFailures();
    reloadGroups();
    if (m_enabled) {
        emit notice(QStringLiteral("将重新尝试分析之前失败的音频…"));
        beginScan(true);
    }
}

DuplicateService::ImportMatch DuplicateService::matchImportedAudio(const QString &path,
                                                                   const QString &contentHash)
{
    ImportMatch out;
    if (!m_enabled || !m_store || !m_store->isOpen() || path.isEmpty() || contentHash.isEmpty())
        return out;
    std::atomic_bool cancel{false};
    const FingerprintResult incoming = FingerprintAnalyzer::analyze(path, kTrackTimeoutMs, cancel);
    if (!incoming.ok) {
        if (!incoming.cancelled)
            m_store->saveFingerprintFailure(path, contentHash, incoming);
        return out;
    }
    m_store->saveFingerprint(path, contentHash, incoming);
    QVector<quint32> incomingRaw;
    if (!FingerprintComparator::decode(incoming.compressed, &incomingRaw))
        return out;

    struct Owner { qint64 id = -1; QString key; };
    QHash<QString, Owner> owners;
    const QVector<LibraryTrackInfo> tracks = m_store->libraryTracks();
    for (const LibraryTrackInfo &t : tracks)
        for (const QString &p : t.paths)
            owners.insert(p, Owner{t.id, t.contentHash});

    const auto fps = m_store->fingerprints();
    double best = -1.0;
    for (auto it = fps.constBegin(); it != fps.constEnd(); ++it) {
        if (it.key() == path || it->algoVersion != FingerprintAnalyzer::kSchemaVersion)
            continue;
        const auto ownerIt = owners.constFind(it.key());
        if (ownerIt == owners.cend())
            continue;
        QVector<quint32> raw;
        if (!FingerprintComparator::decode(m_store->fingerprintBlob(it.key()), &raw))
            continue;
        const FingerprintMatchMetrics m = FingerprintComparator::compare(
            incomingRaw, raw, incoming.durationMs, it->durationMs);
        if (!m.passed)
            continue;
        if (m.wholeSimilarity > best) {
            best = m.wholeSimilarity;
            out.trackId = ownerIt->id;
            out.trackKey = ownerIt->key;
        }
    }
    return out;
}

void DuplicateService::enqueueImportTask(qint64 trackId, const QString &path,
                                         const QString &contentHash, const QString &title,
                                         bool tryMerge)
{
    if (!m_enabled || !m_store || !m_store->isOpen() || path.isEmpty() || contentHash.isEmpty())
        return;
    bool start = false;
    int generation = 0;
    {
        QMutexLocker lock(&m_importMutex);
        if (!m_importMerging) {
            m_importMerging = true;
            m_importDone = 0;
            m_importTotal.store(0);
            m_importCurrent.clear();
            ++m_importGeneration;
        }
        m_importQueue.enqueue(ImportTask{trackId, path, contentHash, title, tryMerge});
        m_importTotal.fetch_add(1);
        if (!m_importWorkerActive.exchange(true)) {
            start = true;
            generation = m_importGeneration;
        }
    }
    emit importProgressChanged();
    if (start) {
        const int gen = generation;
        (void)QtConcurrent::run(m_pool, [this, gen] { runImportWorker(gen); });
    }
}

void DuplicateService::runImportWorker(int generation)
{
    const QString conn = QStringLiteral("swizu_dup_import_%1")
                             .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    auto store = std::make_unique<DuplicateStore>(m_dbPath, conn);
    QString openError;
    if (!store->open(&openError)) {
        QMetaObject::invokeMethod(this, [this] { emit notice(QStringLiteral("导入查重初始化失败")); },
                                  Qt::QueuedConnection);
    }
    int done = 0;
    int merged = 0;
    while (true) {
        ImportTask task;
        {
            QMutexLocker lock(&m_importMutex);
            if (m_cancelImport.load()) {
                m_importQueue.clear();
                m_importWorkerActive.store(false);
                break;
            }
            if (m_importQueue.isEmpty()) {
                m_importWorkerActive.store(false);
                break;
            }
            task = m_importQueue.dequeue();
        }
        const int currentDone = done + 1;
        QMetaObject::invokeMethod(this, [this, generation, currentDone, task] {
            if (generation != m_importGeneration)
                return;
            m_importDone = currentDone;
            m_importCurrent = task.title;
            emit importProgressChanged();
        }, Qt::QueuedConnection);

        if (store->isOpen() && !m_cancelImport.load()) {
            const FingerprintResult result = FingerprintAnalyzer::analyze(task.path, kTrackTimeoutMs, m_cancelImport);
            if (result.ok && !m_cancelImport.load()) {
                store->saveFingerprint(task.path, task.contentHash, result);
                if (task.tryMerge) {
                    QVector<quint32> incomingRaw;
                    if (FingerprintComparator::decode(result.compressed, &incomingRaw)) {
                        const QVector<LibraryTrackInfo> tracks = store->libraryTracks();
                        QHash<QString, qint64> ownerOfPath;
                        QSet<QString> sourcePaths;
                        for (const LibraryTrackInfo &t : tracks) {
                            for (const QString &p : t.paths) {
                                ownerOfPath.insert(p, t.id);
                                if (p == task.path)
                                    for (const QString &sp : t.paths)
                                        sourcePaths.insert(sp);
                            }
                        }
                        const qint64 sourceId = ownerOfPath.value(task.path, -1);
                        if (sourceId > 0) {
                            const auto fps = store->fingerprints();
                            qint64 bestTarget = -1;
                            double best = -1.0;
                            for (auto it = fps.constBegin(); it != fps.constEnd(); ++it) {
                                if (it->algoVersion != FingerprintAnalyzer::kSchemaVersion)
                                    continue;
                                if (sourcePaths.contains(it.key()) || !ownerOfPath.contains(it.key()))
                                    continue;
                                QVector<quint32> raw;
                                if (!FingerprintComparator::decode(store->fingerprintBlob(it.key()), &raw))
                                    continue;
                                const FingerprintMatchMetrics m = FingerprintComparator::compare(
                                    incomingRaw, raw, result.durationMs, it->durationMs);
                                if (!m.passed)
                                    continue;
                                if (m.wholeSimilarity > best) {
                                    best = m.wholeSimilarity;
                                    bestTarget = ownerOfPath.value(it.key(), -1);
                                }
                            }
                            if (bestTarget > 0 && bestTarget != sourceId
                                && store->mergeTrackIntoTrack(sourceId, bestTarget)) {
                                ++merged;
                                QMetaObject::invokeMethod(this, [this, sourceId, bestTarget] {
                                    emit importTracksMerged(sourceId, bestTarget);
                                }, Qt::QueuedConnection);
                            }
                        }
                    }
                }
            } else if (!result.ok && !result.cancelled && !m_cancelImport.load()) {
                store->saveFingerprintFailure(task.path, task.contentHash, result);
            }
        }
        ++done;
    }
    QMetaObject::invokeMethod(this, [this, generation, done, merged] {
        if (generation == m_importGeneration && !m_importWorkerActive.load())
            finishImportWorker(done, merged);
    }, Qt::QueuedConnection);
}

void DuplicateService::finishImportWorker(int totalDone, int mergedCount)
{
    m_importMerging = false;
    m_importDone = totalDone;
    m_importCurrent.clear();
    reloadGroups();
    emit importProgressChanged();
    QString doneMessage;
    if (mergedCount > 0)
        doneMessage = QStringLiteral("导入查重完成：已合并 %1 首重复音乐").arg(mergedCount);
    if (!m_fingerprintFailures.isEmpty()) {
        if (!doneMessage.isEmpty()) doneMessage += QStringLiteral("；");
        doneMessage += QStringLiteral("%1 条音频无法分析特征，已跳过（%2）")
                           .arg(m_fingerprintFailures.size())
                           .arg(m_fingerprintFailures.first().toMap().value(QStringLiteral("reason")).toString());
    }
    if (!doneMessage.isEmpty()) emit notice(doneMessage);
}
