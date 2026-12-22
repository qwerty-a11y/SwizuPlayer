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
}

DuplicateService::~DuplicateService()
{
    m_cancelScan.store(true);
    m_cancelCleanup.store(true);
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
        startScan();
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
        startScan();
    } else {
        m_cancelScan.store(true);
        setStage(m_scanRunning ? QStringLiteral("cancelling") : QStringLiteral("idle"));
    }
}

void DuplicateService::startScan()
{
    if (!m_store || m_scanRunning || m_cleanupRunning)
        return;
    m_cancelScan.store(false);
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
    watcher->setFuture(QtConcurrent::run([this] { runScanWorker(); }));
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
    QVector<LibraryTrackInfo> todo;
    for (const LibraryTrackInfo &t : tracks) {
        if (m_cancelScan.load())
            break;
        const auto it = existing.constFind(t.contentHash);
        if (it == existing.cend() || it->algoVersion != FingerprintAnalyzer::kSchemaVersion
            || it->frameCount < FingerprintComparator::kMinFrames) {
            todo.append(t);
        }
    }

    post([this, n = qint64(todo.size())] { reportAnalysis(0, n); });
    qint64 analyzed = 0;
    for (const LibraryTrackInfo &t : todo) {
        if (m_cancelScan.load())
            break;
        QString chosen;
        for (const QString &p : t.paths) {
            if (QFileInfo::exists(p)) {
                chosen = p;
                break;
            }
        }
        if (!chosen.isEmpty()) {
            const FingerprintResult r = FingerprintAnalyzer::analyze(chosen, kTrackTimeoutMs, m_cancelScan);
            if (r.ok && !m_cancelScan.load())
                store->saveFingerprint(t.contentHash, r);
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
            && info.frameCount >= FingerprintComparator::kMinFrames)
            fps.append(info);
    }
    std::sort(fps.begin(), fps.end(), [](const StoredFingerprintInfo &a, const StoredFingerprintInfo &b) {
        if (a.durationMs != b.durationMs)
            return a.durationMs < b.durationMs;
        return a.contentHash < b.contentHash;
    });

    qint64 totalPairs = 0;
    for (int i = 0; i < fps.size(); ++i) {
        for (int j = i + 1; j < fps.size(); ++j) {
            const qint64 d = fps[j].durationMs - fps[i].durationMs;
            if (d >= FingerprintAnalyzer::kMaxDurationDeltaMs)
                break;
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
        const QByteArray blobA = store->fingerprintBlob(fps[i].contentHash);
        if (!FingerprintComparator::decode(blobA, &rawA))
            continue;
        for (int j = i + 1; j < fps.size(); ++j) {
            if (m_cancelScan.load())
                break;
            const qint64 diff = fps[j].durationMs - fps[i].durationMs;
            if (diff >= FingerprintAnalyzer::kMaxDurationDeltaMs)
                break;
            ++donePairs;
            if ((donePairs % 64) == 0) {
                const qint64 doneNow = donePairs;
                post([this, doneNow, totalPairs] { reportCompare(doneNow, totalPairs); });
            }
            QVector<quint32> rawB;
            const QByteArray blobB = store->fingerprintBlob(fps[j].contentHash);
            if (!FingerprintComparator::decode(blobB, &rawB))
                continue;
            const FingerprintMatchMetrics m = FingerprintComparator::compare(
                rawA, rawB, fps[i].durationMs, fps[j].durationMs);
            if (!m.passed)
                continue;
            QString a = fps[i].contentHash;
            QString b = fps[j].contentHash;
            if (b < a)
                std::swap(a, b);
            StoredPair p;
            p.aHash = a;
            p.bHash = b;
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
    emit scanCompleted(m_groups.size());
    emit notice(m_groups.isEmpty()
                    ? QStringLiteral("全盘查重完成，没有发现达到严格阈值的重复音乐")
                    : QStringLiteral("全盘查重完成：发现 %1 组重复音乐").arg(m_groups.size()));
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

QVariantMap DuplicateService::memberToVariant(const GroupMember &m, const QString &keeperHash) const
{
    QVariantMap v;
    v.insert(QStringLiteral("hash"), m.hash);
    v.insert(QStringLiteral("trackId"), m.trackId);
    v.insert(QStringLiteral("title"), m.title.isEmpty() ? QFileInfo(m.paths.value(0)).completeBaseName() : m.title);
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
    v.insert(QStringLiteral("paths"), m.paths);
    v.insert(QStringLiteral("path"), m.paths.value(0));
    v.insert(QStringLiteral("available"), m.available);
    v.insert(QStringLiteral("keeper"), !keeperHash.isEmpty() && m.hash == keeperHash);
    return v;
}

void DuplicateService::reloadGroups()
{
    m_groups.clear();
    m_groupsVariant.clear();
    if (!m_store || !m_store->isOpen()) {
        emit groupsChanged();
        return;
    }
    m_tracks = m_store->libraryTracks();
    m_trackByHash.clear();
    for (const LibraryTrackInfo &t : m_tracks)
        m_trackByHash.insert(t.contentHash, t);

    const auto fps = m_store->fingerprints();
    const QVector<StoredPair> pairs = m_store->pairs(FingerprintAnalyzer::kSchemaVersion);
    QHash<QString, QSet<QString>> adj;
    for (const StoredPair &p : pairs) {
        if (!m_trackByHash.contains(p.aHash) || !m_trackByHash.contains(p.bHash))
            continue;
        if (!fps.contains(p.aHash) || !fps.contains(p.bHash))
            continue;
        adj[p.aHash].insert(p.bHash);
        adj[p.bHash].insert(p.aHash);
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
        std::sort(component.begin(), component.end(), [&](const QString &a, const QString &b) {
            const QString ta = m_trackByHash.value(a).title;
            const QString tb = m_trackByHash.value(b).title;
            if (ta != tb)
                return ta < tb;
            return a < b;
        });
        QStringList hashes;
        for (const QString &h : component)
            hashes.append(h);
        const QString id = groupSignature(hashes);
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

        for (const QString &hash : component) {
            const LibraryTrackInfo t = m_trackByHash.value(hash);
            const StoredFingerprintInfo f = fps.value(hash);
            GroupMember m;
            m.hash = hash;
            m.trackId = t.id;
            m.title = t.title;
            m.artist = t.artist;
            m.paths = t.paths;
            if (m.paths.isEmpty() && !t.path.isEmpty())
                m.paths.append(t.path);
            m.durationMs = f.durationMs;
            m.quality = f.quality;
            m.qualityUsable = qualityUsable(f.quality);
            m.dirRank = directoryRankForTrack(m.paths);
            for (const QString &p : m.paths) {
                if (QFileInfo::exists(p)) {
                    m.available = true;
                    break;
                }
            }
            g.members.append(m);
        }

        const QString manual = m_keeperChoices.value(id).toString();
        bool manualValid = false;
        for (const GroupMember &m : g.members)
            if (!manual.isEmpty() && m.hash == manual)
                manualValid = true;
        if (manualValid) {
            g.keeperHash = manual;
        } else if (!g.clique) {
            g.needsChoice = true;
            g.reason = QStringLiteral("成员之间并非全部达到严格相似阈值，需要手动选择保留项");
        } else {
            bool allUsable = true;
            for (const GroupMember &m : g.members)
                if (!m.qualityUsable)
                    allUsable = false;
            if (!allUsable) {
                g.needsChoice = true;
                g.reason = QStringLiteral("部分成员音质信息不完整，不自动选择");
            } else {
                int bestIdx = 0;
                for (int i = 1; i < g.members.size(); ++i)
                    if (compareQuality(g.members[i].quality, g.members[bestIdx].quality) > 0)
                        bestIdx = i;
                QVector<int> top;
                for (int i = 0; i < g.members.size(); ++i)
                    if (compareQuality(g.members[i].quality, g.members[bestIdx].quality) == 0)
                        top.append(i);
                int bestRank = kUnlistedRank;
                for (int idx : top) {
                    const int r = g.members[idx].dirRank >= 0 ? g.members[idx].dirRank : kUnlistedRank;
                    if (r < bestRank)
                        bestRank = r;
                }
                QVector<int> winners;
                for (int idx : top) {
                    const int r = g.members[idx].dirRank >= 0 ? g.members[idx].dirRank : kUnlistedRank;
                    if (r == bestRank)
                        winners.append(idx);
                }
                if (winners.size() == 1) {
                    g.keeperHash = g.members[winners.first()].hash;
                } else {
                    g.needsChoice = true;
                    g.reason = QStringLiteral("音质与目录优先级相同，无法自动决定保留项");
                }
            }
        }
        m_groups.append(g);
    }

    /* 需要用户确认的组排前面，便于处理。 */
    std::sort(m_groups.begin(), m_groups.end(), [](const DuplicateGroup &a, const DuplicateGroup &b) {
        if (a.needsChoice != b.needsChoice)
            return a.needsChoice;
        if (a.members.size() != b.members.size())
            return a.members.size() > b.members.size();
        return a.id < b.id;
    });
    updateGroupVariant();
    emit groupsChanged();
}

void DuplicateService::updateGroupVariant()
{
    m_groupsVariant.clear();
    for (const DuplicateGroup &g : m_groups) {
        QVariantMap gm;
        gm.insert(QStringLiteral("id"), g.id);
        gm.insert(QStringLiteral("keeperHash"), g.keeperHash);
        gm.insert(QStringLiteral("needsChoice"), g.needsChoice);
        gm.insert(QStringLiteral("reason"), g.reason);
        gm.insert(QStringLiteral("memberCount"), g.members.size());
        QVariantList members;
        for (const GroupMember &m : g.members)
            members.append(memberToVariant(m, g.keeperHash));
        gm.insert(QStringLiteral("members"), members);
        m_groupsVariant.append(gm);
    }
}

void DuplicateService::setKeeper(const QString &groupId, const QString &contentHash)
{
    bool valid = false;
    for (const DuplicateGroup &g : m_groups) {
        if (g.id != groupId)
            continue;
        for (const GroupMember &m : g.members)
            if (m.hash == contentHash)
                valid = true;
        break;
    }
    if (!valid)
        return;
    m_keeperChoices.insert(groupId, contentHash);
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
        if (g.needsChoice || g.keeperHash.isEmpty())
            continue;
        const GroupMember *keeper = nullptr;
        for (const GroupMember &m : g.members) {
            if (m.hash == g.keeperHash)
                keeper = &m;
        }
        if (!keeper || !keeper->available) {
            ++preSkipped;
            continue;
        }
        for (const GroupMember &m : g.members) {
            if (m.hash == g.keeperHash)
                continue;
            for (const QString &path : m.paths) {
                const QFileInfo fi(path);
                if (!fi.exists() || !fi.isFile())
                    continue;
                if (playing.contains(fi.absoluteFilePath())) {
                    ++preSkipped;
                    continue;
                }
                CleanupItem item;
                item.groupId = g.id;
                item.hash = m.hash;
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
    watcher->setFuture(QtConcurrent::run([this, plan] { return runCleanupWorker(plan); }));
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
            s.insert(QStringLiteral("hash"), original.hash);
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
        successfulPathsByHash[m.value(QStringLiteral("hash")).toString()].append(m.value(QStringLiteral("path")).toString());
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
