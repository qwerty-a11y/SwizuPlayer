#include "LoudnessService.h"
#include "AppControllerInternal.h"

#include "plugin/DecoderFactory.h"

#include <QDebug>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentMap>

#include <algorithm>

namespace {
/*! 峰值天花板。恰好落在 -1 dBFS 是允许的，越过去才算削波 */
constexpr double kCeiling = -1.0;
constexpr double kEpsilon = 1e-4;
}

LoudnessService::LoudnessService(LibraryDatabase *db, QObject *parent)
    : QObject(parent)
    , m_db(db)
{
    m_audition = new AudioPlayer(this);
    connect(m_audition, &AudioPlayer::reachedEnd, this, &LoudnessService::stopAudition);
}

void LoudnessService::loadSettings()
{
    m_settings = m_db->loudnessSettings();
    rebuildRows();
    emit settingsChanged();
    emit rowsChanged();
}

LoudnessService::~LoudnessService() = default;

/* ---------------------------------------------------------------- 配置 */

double LoudnessService::targetDb() const
{
    switch (m_settings.mode) {
    case LoudnessMode::Fixed:
        return m_settings.fixedTargetDb;
    case LoudnessMode::Global:
        return m_settings.hasUpper ? m_settings.globalUpperDb + m_settings.globalDeltaDb : 0.0;
    case LoudnessMode::Off:
        break;
    }
    return 0.0;
}

void LoudnessService::persistSettings()
{
    m_settings.hasUpper = true;
    m_db->saveLoudnessSettings(m_settings);
}

void LoudnessService::setMode(int mode)
{
    const auto m = LoudnessMode(qBound(0, mode, int(LoudnessMode::Global)));
    if (m == m_settings.mode)
        return;

    /* 首次进入全局模式时补算一次上限，否则没有可用目标 */
    if (m == LoudnessMode::Global && !m_settings.hasUpper)
        recomputeUpper();
    else
        rebuildRows();

    m_settings.mode = m;
    persistSettings();

    emit settingsChanged();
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
    bool ok = false;
    const double upper = m_db->upperLoudnessBound(&ok);

    m_settings.hasUpper = ok;
    m_settings.globalUpperDb = upper;
    m_settings.computedAt = QDateTime::currentSecsSinceEpoch();
    persistSettings();

    rebuildRows();
    emit settingsChanged();
    emit rowsChanged();
    emit gainChanged();

    if (ok)
        qInfo().noquote() << QStringLiteral("[loudness] 不削波上限 %1 LUFS").arg(upper, 0, 'f', 2).arg(upper);
}

/* ---------------------------------------------------------------- 增益 */

double LoudnessService::gainFor(qint64 trackId) const
{
    if (trackId <= 0 || m_settings.mode == LoudnessMode::Off)
        return 0.0;

    const double target = targetDb();
    if (target == 0.0)
        return 0.0;

    const LoudnessRecord rec = m_db->trackLoudness(trackId);
    if (!rec.valid)
        return 0.0;

    const double lufs = (m_algorithm == int(LoudnessAlgorithm::Sparsity))
                            ? rec.lufsSparsity
                            : rec.lufsBs1770;

    /* 目标一旦确定就照办：不存在"拉不到"的曲目，越线的在列表里标出来 */
    return target - lufs + m_db->gainOffset(trackId);
}

void LoudnessService::applyTo(qint64 trackId)
{
    if (!m_player)
        return;

    const double gain = gainFor(trackId);
    qInfo().noquote() << QStringLiteral("[gain] 曲目 %1，模式 %2，增益 %3 dB")
                             .arg(trackId).arg(int(m_settings.mode))
                             .arg(gain, 0, 'f', 1);
    m_player->setStaticGainDb(gain);
}

/* ---------------------------------------------------------------- 测量 */

void LoudnessService::analyze(const QVariantList &trackIds)
{
    if (m_analyzing)
        return;

    QVector<TrackRecord> pending;
    if (trackIds.isEmpty()) {
        pending = m_db->allTracks();
    } else {
        pending.reserve(trackIds.size());
        for (const QVariant &v : trackIds) {
            const TrackRecord t = m_db->track(v.toLongLong());
            if (t.id > 0)
                pending.append(t);
        }
    }

    if (pending.isEmpty()) {
        emit notice(QStringLiteral("没有可测量的曲目"));
        return;
    }

    /* 已有测量结果且口径版本一致的直接复用，只测缺的和过期的 */
    const QHash<qint64, LoudnessRecord> cached = m_db->allTrackLoudness();
    QVector<TrackRecord> todo;
    todo.reserve(pending.size());
    for (const TrackRecord &t : pending) {
        const LoudnessRecord rec = cached.value(t.id);
        if (!(rec.valid && rec.version == LoudnessAnalyzer::kVersion))
            todo.append(t);
    }

    if (todo.isEmpty()) {
        qInfo().noquote() << QStringLiteral("[loudness] 全部命中缓存，无需重测");
        rebuildRows();
        emit rowsChanged();
        return;
    }

    m_analyzing = true;
    m_total = todo.size();
    m_done = 0;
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
    int measured = 0;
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
        m_db->saveTrackLoudness(o.trackId, rec);
        ++measured;
    }

    m_analyzing = false;
    m_done = m_total;

    /* 新测完就有更尖的曲目了，上限可能要变；但只在用户没设过时才自动补 */
    if (!m_settings.hasUpper) {
        bool ok = false;
        const double upper = m_db->upperLoudnessBound(&ok);
        if (ok) {
            m_settings.hasUpper = true;
            m_settings.globalUpperDb = upper;
            m_settings.computedAt = QDateTime::currentSecsSinceEpoch();
            persistSettings();
        }
    }

    rebuildRows();
    emit progress();
    emit settingsChanged();
    emit rowsChanged();
    emit gainChanged();

    qInfo().noquote() << QStringLiteral("[loudness] 测量完成 %1 首").arg(measured);
}

/* ---------------------------------------------------------------- 列表 */

QVariantMap LoudnessService::buildRow(const TrackRecord &t) const
{
    const LoudnessRecord rec = m_db->trackLoudness(t.id);
    const bool measured = rec.valid && rec.version == LoudnessAnalyzer::kVersion;
    const double offset = m_db->gainOffset(t.id);
    const double target = targetDb();
    const bool active = m_settings.mode != LoudnessMode::Off && target != 0.0;

    QVariantMap m;
    m.insert(QStringLiteral("trackId"), t.id);
    m.insert(QStringLiteral("title"),
             t.title.isEmpty() ? QFileInfo(t.path).completeBaseName() : t.title);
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
    m_tracks = m_db->allTracks();

    m_rows.clear();
    m_rows.reserve(m_tracks.size());
    m_clipCount = 0;

    QVector<double> levels;
    levels.reserve(m_tracks.size());

    for (const TrackRecord &t : m_tracks) {
        const QVariantMap m = buildRow(t);
        if (m.value(QStringLiteral("clipped")).toBool())
            ++m_clipCount;
        if (m.value(QStringLiteral("measured")).toBool())
            levels.append(m.value(QStringLiteral("lufs")).toDouble());
        m_rows.append(m);
    }

    /* 素材本身的响度中位。只拿来和目标并排显示，让两者的差看得见 */
    if (levels.isEmpty()) {
        m_materialLufs = 0.0;
    } else {
        std::sort(levels.begin(), levels.end());
        m_materialLufs = levels.at(levels.size() / 2);
    }

    sortRows();
}

void LoudnessService::refreshRow(qint64 trackId)
{
    for (int i = 0; i < m_rows.size(); ++i) {
        QVariantMap m = m_rows.at(i).toMap();
        if (m.value(QStringLiteral("trackId")).toLongLong() != trackId)
            continue;

        const TrackRecord t = m_db->track(trackId);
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
        std::stable_sort(m_rows.begin(), m_rows.end(),
                         [](const QVariant &a, const QVariant &b) {
                             return a.toMap().value(QStringLiteral("peakDb")).toDouble()
                                    > b.toMap().value(QStringLiteral("peakDb")).toDouble();
                         });
        break;
    case SortByLufs:
        std::stable_sort(m_rows.begin(), m_rows.end(),
                         [](const QVariant &a, const QVariant &b) {
                             return a.toMap().value(QStringLiteral("lufs")).toDouble()
                                    > b.toMap().value(QStringLiteral("lufs")).toDouble();
                         });
        break;
    case SortByGain:
        std::stable_sort(m_rows.begin(), m_rows.end(),
                         [](const QVariant &a, const QVariant &b) {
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
    if (!m_db->setGainOffset(trackId, deltaDb))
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

    if (!m_db->clearGainOffsets(ids))
        return;
    rebuildRows();
    emit rowsChanged();
    emit gainChanged();
}

/* ---------------------------------------------------------------- 试听 */

void LoudnessService::audition(qint64 trackId)
{
    const TrackRecord t = m_db->track(trackId);
    if (t.id <= 0 || !m_audition || !m_player)
        return;

    /* 再点同一首就是中止 */
    if (m_auditionTrackId == t.id && m_audition->isPlaying()) {
        stopAudition();
        return;
    }

    /* 试听要独占耳朵：主播放器先停，否则两段声音叠在一起比不出高低 */
    if (m_player->isPlaying())
        m_player->pause();

    m_audition->setStaticGainDb(gainFor(t.id));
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
