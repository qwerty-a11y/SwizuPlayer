#include "LoudnessService.h"
#include "AppControllerInternal.h"
#include "PlaylistService.h"
#include "library/IndependentDatabase.h"

#include "plugin/DecoderFactory.h"

#include <QDebug>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentMap>

#include <algorithm>

namespace {
constexpr double kCeiling = -1.0;
constexpr double kEpsilon = 1e-4;
}

LoudnessService::LoudnessService(LibraryDatabase *db, QObject *parent)
    : QObject(parent)
    , m_library(db)
{
    m_audition = new AudioPlayer(this);
    connect(m_audition, &AudioPlayer::reachedEnd, this, &LoudnessService::stopAudition);
}

void LoudnessService::loadSettings()
{
    m_context = 0;
    m_settings = m_library->loudnessSettings();
    rebuildRows();
    emit contextChanged();
    emit settingsChanged();
    emit rowsChanged();
}

LoudnessService::~LoudnessService() = default;

LoudnessStore *LoudnessService::storeFor(int contextId) const
{
    if (contextId <= 0)
        return m_library;
    return m_playlists ? static_cast<LoudnessStore *>(m_playlists->independentDatabase(contextId))
                       : nullptr;
}

QVector<TrackRecord> LoudnessService::tracksFor(int contextId) const
{
    if (contextId <= 0)
        return m_library->allTracks();
    const IndependentDatabase *db = m_playlists ? m_playlists->independentDatabase(contextId)
                                                : nullptr;
    return db ? db->availableTracks() : QVector<TrackRecord>();
}

TrackRecord LoudnessService::trackFor(int contextId, qint64 trackId) const
{
    if (contextId <= 0)
        return m_library->track(trackId);
    const IndependentDatabase *db = m_playlists ? m_playlists->independentDatabase(contextId)
                                                : nullptr;
    return db ? db->track(trackId) : TrackRecord();
}

void LoudnessService::activate(int contextId)
{
    if (contextId < 0)
        return;
    if (contextId > 0 && !storeFor(contextId)) {
        emit notice(QStringLiteral("未找到该独立歌单的数据库"));
        return;
    }
    m_context = contextId;
    m_settings = store()->loudnessSettings();
    rebuildRows();
    emit contextChanged();
    emit settingsChanged();
    emit rowsChanged();
    emit gainChanged();
    /* analyzing 是「当前上下文是否在测算」，切上下文后进度可见性也要更新 */
    emit progress();
}

/* ---------------------------------------------------------------- 配置 */

double LoudnessService::targetOf(const LoudnessSettings &cfg)
{
    switch (cfg.mode) {
    case LoudnessMode::Fixed:
        return cfg.fixedTargetDb;
    case LoudnessMode::Global:
        return cfg.hasUpper ? cfg.globalUpperDb + cfg.globalDeltaDb : 0.0;
    case LoudnessMode::Off:
        break;
    }
    return 0.0;
}

double LoudnessService::targetDb() const
{
    return targetFor(m_context, m_settings);
}

double LoudnessService::targetFor(int contextId, const LoudnessSettings &cfg) const
{
    if (contextId > 0 && cfg.followGlobal) {
        const LoudnessSettings global = m_library->loudnessSettings();
        if (global.mode == LoudnessMode::Off)
            return 0.0;
        return targetOf(global);
    }
    if (cfg.mode == LoudnessMode::Off)
        return 0.0;
    return targetOf(cfg);
}

bool LoudnessService::globalActive() const
{
    const LoudnessSettings global = m_library->loudnessSettings();
    return global.mode != LoudnessMode::Off && targetOf(global) != 0.0;
}

void LoudnessService::setFollowGlobal(bool on)
{
    if (m_context <= 0 || m_settings.followGlobal == on)
        return;
    m_settings.followGlobal = on;
    persistSettings();
    rebuildRows();
    emit settingsChanged();
    emit rowsChanged();
    emit gainChanged();
}

void LoudnessService::persistSettings()
{
    if (LoudnessStore *s = store())
        s->saveLoudnessSettings(m_settings);
}

void LoudnessService::setMode(int mode)
{
    const auto m = LoudnessMode(qBound(0, mode, int(LoudnessMode::Global)));
    if (m == m_settings.mode)
        return;

    if (m == LoudnessMode::Global && !m_settings.hasUpper) {
        /* 首次进入全局模式时补算一次上限，否则没有可用目标。
           补算可能改变设置，之后再写入最终值。 */
        bool ok = false;
        const double upper = store()->upperLoudnessBound(&ok);
        if (ok) {
            m_settings.hasUpper = true;
            m_settings.globalUpperDb = upper;
            m_settings.computedAt = QDateTime::currentSecsSinceEpoch();
        }
    }
    m_settings.mode = m;
    persistSettings();
    rebuildRows();
    emit settingsChanged();
    emit rowsChanged();
    emit gainChanged();
}

void LoudnessService::setFixedTargetDb(double db)
{
    if (qFuzzyCompare(m_settings.fixedTargetDb, db))
        return;
    m_settings.fixedTargetDb = db;
    persistSettings();
    rebuildRows();
    emit settingsChanged();
    emit gainChanged();
}

void LoudnessService::setGlobalDeltaDb(double db)
{
    if (qFuzzyCompare(m_settings.globalDeltaDb, db))
        return;
    m_settings.globalDeltaDb = db;
    persistSettings();
    rebuildRows();
    emit settingsChanged();
    emit gainChanged();
}

void LoudnessService::setAlgorithm(int algo)
{
    const int clamped = qBound(int(LoudnessAlgorithm::Bs1770),
                               algo, int(LoudnessAlgorithm::Sparsity));
    if (clamped == m_algorithm)
        return;
    m_algorithm = clamped;
    rebuildRows();
    emit algorithmChanged();
    emit rowsChanged();
    emit gainChanged();
}

void LoudnessService::setSort(int mode)
{
    const int clamped = qBound(int(SortDefault), mode, int(SortByGain));
    if (clamped == m_sort)
        return;
    m_sort = clamped;
    sortRows();
    emit rowsChanged();
}

void LoudnessService::recomputeUpper()
{
    if (!store())
        return;
    if (m_analyzing) {
        emit notice(QStringLiteral("正在测算其他歌单，稍后会自动开始"));
        return;
    }

    /* “重新推算”不是只看缓存：重新扫描整个当前音乐库，把所有缺失/过期
       测量数据的曲目补齐；补完后强制按全库数据重算不削波上限。 */
    m_recomputeUpperContext = m_context;
    qInfo().noquote() << QStringLiteral("[loudness] 重新推算上下文 %1：检查全库缺失数据")
                             .arg(m_context);
    beginAnalysis(m_context, {}, QString());
    if (!m_analyzing) {
        /* 没有缺失数据，直接按现有全库数据重算上界。 */
        m_recomputeUpperContext = -1;
        computeUpperAndPersist(m_context);
        rebuildRows();
        emit settingsChanged();
        emit rowsChanged();
        emit gainChanged();
    }
}

bool LoudnessService::computeUpperAndPersist(int contextId)
{
    LoudnessStore *s = storeFor(contextId);
    if (!s)
        return false;
    bool ok = false;
    const double upper = s->upperLoudnessBound(&ok);
    LoudnessSettings cfg = s->loudnessSettings();
    cfg.hasUpper = ok;
    if (ok)
        cfg.globalUpperDb = upper;
    cfg.computedAt = QDateTime::currentSecsSinceEpoch();
    s->saveLoudnessSettings(cfg);
    if (m_context == contextId)
        m_settings = cfg;
    if (ok)
        qInfo().noquote() << QStringLiteral("[loudness] 上下文 %1 不削波上限 %2 LUFS")
                                 .arg(contextId).arg(upper, 0, 'f', 2);
    else
        qWarning().noquote() << QStringLiteral("[loudness] 上下文 %1 没有有效测量数据，无法推算上限")
                                    .arg(contextId);
    return ok;
}

/* ---------------------------------------------------------------- 增益 */

double LoudnessService::gainFor(int contextId, qint64 trackId) const
{
    if (trackId <= 0)
        return 0.0;
    LoudnessStore *s = storeFor(contextId);
    if (!s)
        return 0.0;

    const LoudnessSettings cfg = s->loudnessSettings();
    const double target = targetFor(contextId, cfg);
    if (target == 0.0)
        return 0.0;

    const LoudnessRecord rec = s->trackLoudness(trackId);
    if (!rec.valid || rec.version != LoudnessAnalyzer::kVersion)
        return 0.0;

    const double lufs = (m_algorithm == int(LoudnessAlgorithm::Sparsity))
                            ? rec.lufsSparsity
                            : rec.lufsBs1770;
    return target - lufs + s->gainOffset(trackId);
}

void LoudnessService::applyTo(int contextId, qint64 trackId)
{
    if (!m_player)
        return;
    const double gain = gainFor(contextId, trackId);
    qInfo().noquote() << QStringLiteral("[gain] 上下文 %1 曲目 %2，增益 %3 dB")
                             .arg(contextId).arg(trackId).arg(gain, 0, 'f', 1);
    m_player->setStaticGainDb(gain);
}

/* ---------------------------------------------------------------- 测量 */

void LoudnessService::analyze(const QVariantList &trackIds)
{
    if (m_analyzing)
        return;
    beginAnalysis(m_context, trackIds, QString());
}

void LoudnessService::analyzeIndependentPlaylist(int contextId, const QString &displayName)
{
    if (contextId <= 0 || !storeFor(contextId))
        return;

    /* 打开独立歌单即把界面均衡上下文切到它，并自动开始测算未缓存的数据 */
    activate(contextId);

    if (m_analyzing) {
        if (m_analyzeContext == contextId)
            return;
        for (int i = 0; i < m_pendingAnalyze.size(); ++i) {
            if (m_pendingAnalyze.at(i).contextId == contextId) {
                m_pendingAnalyze[i].label = displayName;
                return;
            }
        }
        PendingAnalysis pending;
        pending.contextId = contextId;
        pending.label = displayName;
        m_pendingAnalyze.enqueue(pending);
        emit notice(QStringLiteral("《%1》的音量均衡数据已排队，将在当前测算完成后自动开始…")
                        .arg(displayName));
        return;
    }
    beginAnalysis(contextId, {}, displayName);
}

void LoudnessService::startNextPendingAnalysis()
{
    if (m_analyzing || m_pendingAnalyze.isEmpty())
        return;
    const PendingAnalysis pending = m_pendingAnalyze.dequeue();
    beginAnalysis(pending.contextId, pending.trackIds, pending.label);
}

void LoudnessService::beginAnalysis(int contextId, const QVariantList &trackIds,
                                    const QString &label)
{
    LoudnessStore *s = storeFor(contextId);
    if (!s)
        return;

    QVector<TrackRecord> pending;
    if (trackIds.isEmpty()) {
        pending = tracksFor(contextId);
    } else {
        pending.reserve(trackIds.size());
        for (const QVariant &v : trackIds) {
            const TrackRecord t = trackFor(contextId, v.toLongLong());
            if (t.id > 0)
                pending.append(t);
        }
    }

    if (pending.isEmpty()) {
        if (contextId == m_context)
            emit notice(QStringLiteral("没有可测量的曲目"));
        return;
    }

    const QHash<qint64, LoudnessRecord> cached = s->allTrackLoudness();
    QVector<TrackRecord> todo;
    todo.reserve(pending.size());
    for (const TrackRecord &t : pending) {
        const LoudnessRecord rec = cached.value(t.id);
        if (!(rec.valid && rec.version == LoudnessAnalyzer::kVersion))
            todo.append(t);
    }

    if (todo.isEmpty()) {
        qInfo().noquote() << QStringLiteral("[loudness] 上下文 %1 全部命中缓存，无需重测").arg(contextId);
        if (contextId == m_context) {
            rebuildRows();
            emit rowsChanged();
        }
        return;
    }

    m_analyzing = true;
    m_analyzeContext = contextId;
    m_analyzeLabel = label;
    m_total = todo.size();
    m_done = 0;

    /* GUI 提醒：独立歌单一打开就开始测算，不让用户对着一排 -200 猜发生了什么 */
    if (contextId > 0) {
        if (!label.isEmpty())
            emit notice(QStringLiteral("正在测算《%1》的音量均衡数据（共 %2 首）…")
                            .arg(label).arg(todo.size()));
        else
            emit notice(QStringLiteral("正在测算独立歌单的音量均衡数据（共 %1 首）…").arg(todo.size()));
    }
    emit progress();

    auto *watcher = new QFutureWatcher<MeasureOutcome>(this);
    connect(watcher, &QFutureWatcherBase::progressValueChanged, this, [this](int value) {
        m_done = value;
        emit progress();
    });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        QVector<MeasureOutcome> outcomes;
        const QList<MeasureOutcome> done = watcher->future().results();
        outcomes.reserve(done.size());
        for (const MeasureOutcome &o : done)
            outcomes.append(o);
        watcher->deleteLater();
        applyMeasurements(outcomes);
    });

    watcher->setFuture(QtConcurrent::mapped(todo, [](const TrackRecord &t) {
        MeasureOutcome o;
        o.trackId = t.id;
        TrackLoudness m;
        if (LoudnessAnalyzer::measure(t.path, m)) {
            o.peakDb = m.peakDb;
            o.lufsBs1770 = m.lufsBs1770;
            o.lufsSparsity = m.lufsSparsity;
            o.sparsityDb = m.sparsityDb;
            o.envelope = m.envelope;
            o.ok = true;
        }
        return o;
    }));
}

void LoudnessService::applyMeasurements(const QVector<MeasureOutcome> &outcomes)
{
    const int analyzedContext = m_analyzeContext;
    const QString analyzedLabel = m_analyzeLabel;
    const int attemptedTotal = m_total;
    /* 测量可能跑了很久；结束时重新按上下文找存储，歌单已被删除或转换时
       不再往已经销毁的对象里写结果。 */
    LoudnessStore *s = storeFor(analyzedContext);
    int measured = 0;
    if (s) {
        for (const MeasureOutcome &o : outcomes) {
            if (!o.ok)
                continue;
            LoudnessRecord rec;
            rec.peakDb = o.peakDb;
            rec.lufsBs1770 = o.lufsBs1770;
            rec.lufsSparsity = o.lufsSparsity;
            rec.sparsityDb = o.sparsityDb;
            rec.envelope = AppControllerDetail::packEnvelope(o.envelope);
            rec.version = LoudnessAnalyzer::kVersion;
            rec.valid = true;
            s->saveTrackLoudness(o.trackId, rec);
            ++measured;
        }

        /* 新测完就有更尖的曲目了；重新推算请求或尚未有上限时，按全库数据重算。 */
        LoudnessSettings cfg = s->loudnessSettings();
        if (!cfg.hasUpper || m_recomputeUpperContext == analyzedContext)
            computeUpperAndPersist(analyzedContext);
    }

    m_analyzing = false;
    m_recomputeUpperContext = -1;
    m_done = m_total;

    if (m_context == analyzedContext)
        rebuildRows();

    emit progress();
    emit settingsChanged();
    emit rowsChanged();
    emit gainChanged();

    qInfo().noquote() << QStringLiteral("[loudness] 上下文 %1 测量完成 %2 首").arg(analyzedContext).arg(measured);

    /* 独立歌单的自动测算在 GUI 里给出一条明确的完成提醒 */
    if (analyzedContext > 0 && s) {
        const QString who = analyzedLabel.isEmpty()
                                ? QStringLiteral("独立歌单")
                                : QStringLiteral("《%1》").arg(analyzedLabel);
        if (measured == attemptedTotal && measured > 0) {
            emit notice(QStringLiteral("%1的音量均衡数据测算完成（%2 首）").arg(who).arg(measured));
        } else if (measured > 0) {
            emit notice(QStringLiteral("%1的音量均衡数据已测算 %2 首，另有 %3 首读取失败")
                            .arg(who).arg(measured).arg(attemptedTotal - measured));
        } else if (attemptedTotal > 0) {
            emit notice(QStringLiteral("%1的音量均衡数据测算失败：%2 首均未能读取")
                            .arg(who).arg(attemptedTotal));
        }
    }

    /* 打开另一张独立歌单时若正在测算，排队的那份在这里自动接上 */
    startNextPendingAnalysis();
}

/* ---------------------------------------------------------------- 列表 */

QVariantMap LoudnessService::buildRow(const TrackRecord &t) const
{
    const LoudnessStore *s = store();
    const LoudnessRecord rec = s->trackLoudness(t.id);
    const bool measured = rec.valid && rec.version == LoudnessAnalyzer::kVersion;
    const double offset = s->gainOffset(t.id);
    const double target = targetDb();
    const bool active = target != 0.0;

    QVariantMap m;
    m.insert(QStringLiteral("trackId"), t.id);
    m.insert(QStringLiteral("title"),
             t.title.isEmpty() ? QFileInfo(t.path).completeBaseName() : t.title);
    /* 搜索按标题/作者/专辑名进行，列表行需要带上这两列 */
    m.insert(QStringLiteral("artist"), t.artist);
    m.insert(QStringLiteral("album"), t.album);
    m.insert(QStringLiteral("coverPath"), AppControllerDetail::coverUrlOf(t));
    m.insert(QStringLiteral("measured"), measured);
    m.insert(QStringLiteral("offsetDb"), offset);

    if (!measured) {
        m.insert(QStringLiteral("peakDb"), -200.0);
        m.insert(QStringLiteral("lufsBs1770"), -200.0);
        m.insert(QStringLiteral("lufsSparsity"), -200.0);
        m.insert(QStringLiteral("lufs"), -200.0);
        m.insert(QStringLiteral("sparsityDb"), 0.0);
        m.insert(QStringLiteral("gainDb"), 0.0);
        m.insert(QStringLiteral("effectiveDb"), 0.0);
        m.insert(QStringLiteral("clipped"), false);
        m.insert(QStringLiteral("envelope"), QVariantList());
        return m;
    }

    const double lufs = (m_algorithm == int(LoudnessAlgorithm::Sparsity))
                            ? rec.lufsSparsity
                            : rec.lufsBs1770;
    const double base = active ? (target - lufs) : 0.0;
    const double effective = base + offset;
    const bool clipped = active && (rec.peakDb + effective) > kCeiling + kEpsilon;

    m.insert(QStringLiteral("peakDb"), rec.peakDb);
    m.insert(QStringLiteral("lufsBs1770"), rec.lufsBs1770);
    m.insert(QStringLiteral("lufsSparsity"), rec.lufsSparsity);
    m.insert(QStringLiteral("lufs"), lufs);
    m.insert(QStringLiteral("sparsityDb"), rec.sparsityDb);
    m.insert(QStringLiteral("gainDb"), base);
    m.insert(QStringLiteral("effectiveDb"), effective);
    m.insert(QStringLiteral("clipped"), clipped);

    QVariantList env;
    const QVector<float> floats = AppControllerDetail::unpackEnvelope(rec.envelope);
    env.reserve(floats.size());
    for (float v : floats)
        env.append(double(v));
    m.insert(QStringLiteral("envelope"), env);
    return m;
}

void LoudnessService::rebuildRows()
{
    const LoudnessStore *s = store();
    m_tracks = tracksFor(m_context);
    m_rows.clear();
    m_rows.reserve(m_tracks.size());
    m_clipCount = 0;
    if (!s)
        return;
    for (const TrackRecord &t : m_tracks) {
        const QVariantMap m = buildRow(t);
        if (m.value(QStringLiteral("clipped")).toBool())
            ++m_clipCount;
        m_rows.append(m);
    }
    sortRows();
}

void LoudnessService::refreshRow(qint64 trackId)
{
    for (int i = 0; i < m_rows.size(); ++i) {
        QVariantMap m = m_rows.at(i).toMap();
        if (m.value(QStringLiteral("trackId")).toLongLong() != trackId)
            continue;
        const TrackRecord t = trackFor(m_context, trackId);
        if (t.id <= 0)
            return;
        m_rows.replace(i, buildRow(t));
        return;
    }
}

void LoudnessService::sortRows()
{
    if (m_rows.isEmpty())
        return;
    switch (m_sort) {
    case SortByPeak:
        std::stable_sort(m_rows.begin(), m_rows.end(), [](const QVariant &a, const QVariant &b) {
            return a.toMap().value(QStringLiteral("peakDb")).toDouble()
                   > b.toMap().value(QStringLiteral("peakDb")).toDouble();
        });
        break;
    case SortByLufs:
        std::stable_sort(m_rows.begin(), m_rows.end(), [](const QVariant &a, const QVariant &b) {
            return a.toMap().value(QStringLiteral("lufs")).toDouble()
                   > b.toMap().value(QStringLiteral("lufs")).toDouble();
        });
        break;
    case SortByGain:
        std::stable_sort(m_rows.begin(), m_rows.end(), [](const QVariant &a, const QVariant &b) {
            return a.toMap().value(QStringLiteral("effectiveDb")).toDouble()
                   > b.toMap().value(QStringLiteral("effectiveDb")).toDouble();
        });
        break;
    default:
        break;
    }
}

/* ---------------------------------------------------------------- 逐曲偏移 */

void LoudnessService::setOffset(qint64 trackId, double deltaDb)
{
    if (!store()->setGainOffset(trackId, deltaDb))
        return;
    refreshRow(trackId);
    emit rowsChanged();
    emit gainChanged();
}

void LoudnessService::resetOffset(qint64 trackId)
{
    setOffset(trackId, 0.0);
}

void LoudnessService::resetAllOffsets(const QVariantList &trackIds)
{
    QVector<qint64> ids;
    ids.reserve(trackIds.size());
    for (const QVariant &v : trackIds)
        ids.append(v.toLongLong());
    if (!store()->clearGainOffsets(ids))
        return;
    rebuildRows();
    emit rowsChanged();
    emit gainChanged();
}

/* ---------------------------------------------------------------- 试听 */

void LoudnessService::audition(qint64 trackId)
{
    const TrackRecord t = trackFor(m_context, trackId);
    if (t.id <= 0 || !m_audition || !m_player)
        return;

    if (m_auditionTrackId == t.id && m_audition->isPlaying()) {
        stopAudition();
        return;
    }

    if (m_player->isPlaying())
        m_player->pause();

    m_audition->setStaticGainDb(gainFor(m_context, t.id));
    m_audition->setVolume(m_player->volume());

    QString error;
    if (!m_audition->load(t.path, &error)) {
        emit notice(QStringLiteral("试听失败：%1").arg(error));
        return;
    }
    m_audition->play();
    m_auditionTrackId = t.id;
    emit auditionChanged();
}

void LoudnessService::stopAudition()
{
    if (!m_audition)
        return;
    m_audition->stop();
    m_audition->unload();
    if (m_auditionTrackId != -1) {
        m_auditionTrackId = -1;
        emit auditionChanged();
    }
}

void LoudnessService::auditionPath(const QString &path)
{
    if (!m_audition || !m_player || path.isEmpty() || !QFileInfo::exists(path))
        return;
    AudioPlayer *player = m_audition;
    if (player->isPlaying())
        player->stop();
    if (m_player->isPlaying())
        m_player->pause();
    player->setStaticGainDb(0.0);
    player->setVolume(m_player->volume());
    QString error;
    if (!player->load(path, &error)) {
        emit notice(QStringLiteral("试听失败：%1").arg(error));
        return;
    }
    player->play();
    m_auditionTrackId = -2;
    emit auditionChanged();
}
