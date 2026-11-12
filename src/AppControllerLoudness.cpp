#include "AppController.h"
#include "AppControllerInternal.h"
#include "audio/AudioPlayer.h"
#include "plugin/BuiltinFormatPlugins.h"
#include "plugin/FormatPluginRegistry.h"
#include "plugin/DecoderFactory.h"
#include "core/EngineConfig.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QHash>
#include <QPair>
#include <QRegularExpression>

#include <algorithm>

#include <QtConcurrent/QtConcurrentMap>
#include <QtConcurrent/QtConcurrentRun>
#include <QFutureWatcher>

#include <QCoreApplication>
#include <QStandardPaths>
#include <QDir>
#include <QFileInfo>
#include <QDirIterator>
#include <QVariantMap>
#include <QRandomGenerator>
#include <QSettings>
#include <QUrl>
#include <QDebug>
#include <QImage>
#include <QBuffer>
#include <QFile>
#include <QCryptographicHash>
#include <QStringDecoder>

using namespace AppControllerDetail;

/* ---------------------------------------------------------------- 音量均衡 */

void AppController::analyzePlaylistLoudness(qint64 playlistId)
{
    if (playlistId <= 0 || m_analyzing)
        return;

    const QVector<TrackRecord> tracks = m_db.playlistTracks(playlistId);
    if (tracks.isEmpty()) {
        emit notice(QStringLiteral("这个歌单还没有曲目"));
        return;
    }

    m_analyzing = true;
    m_loudnessData.clear();
    m_loudnessRows.clear();
    emit loudnessReady();

    /* 已经测过的直接复用：测量结果跟着内容哈希走，内容没动就不该重算 */
    const QHash<qint64, LoudnessRecord> cached = m_db.trackLoudnessOfPlaylist(playlistId);

    QVector<LoudnessRow> known;
    QVector<TrackRecord> pending;
    for (const TrackRecord &t : tracks) {
        const LoudnessRecord rec = cached.value(t.id);

        /* 版本不符的旧数据必须重测：口径一变，旧值就不能再拿来算增益 */
        if (rec.valid && rec.version == LoudnessAnalyzer::kVersion) {
            LoudnessRow row;
            row.trackId = t.id;
            row.title = t.title.isEmpty() ? QFileInfo(t.path).completeBaseName() : t.title;
            row.coverPath = coverUrlOf(t);
            row.peakDb = rec.peakDb;
            row.lufsBs1770 = rec.lufsBs1770;
            row.lufsSparsity = rec.lufsSparsity;
            row.sparsityDb = rec.sparsityDb;
            row.envelope = unpackEnvelope(rec.envelope);
            known.append(row);
        } else {
            pending.append(t);
        }
    }

    /* 全命中缓存时什么都不说：用户点开只是想看结果，不需要被告知"没算" */
    if (!pending.isEmpty())
        emit notice(QStringLiteral("正在测量 %1 首曲目的电平…").arg(pending.size()));

    if (pending.isEmpty()) {
        finishLoudness(known);
        return;
    }

    /* 整曲解码是纯 CPU 活，扔进线程池并行跑；每个任务互不相干，
       结果按输入顺序回来。 */
    m_loudnessTotal = pending.size();
    m_loudnessDone = 0;
    emit loudnessProgress();

    auto *watcher = new QFutureWatcher<LoudnessRow>(this);

    /* mapped 会把完成项数报给 watcher，直接拿来做进度，
       不必自己在每个任务里数 */
    connect(watcher, &QFutureWatcherBase::progressValueChanged, this, [this](int value) {
        m_loudnessDone = value;
        emit loudnessProgress();
    });

    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, known] {
        QVector<LoudnessRow> rows = known;
        const QList<LoudnessRow> done = watcher->future().results();
        rows.reserve(rows.size() + done.size());
        for (const LoudnessRow &r : done)
            rows.append(r);

        watcher->deleteLater();
        finishLoudness(rows);
    });

    watcher->setFuture(QtConcurrent::mapped(pending, [](const TrackRecord &t) {
        LoudnessRow row;
        row.trackId = t.id;
        row.title = t.title.isEmpty() ? QFileInfo(t.path).completeBaseName() : t.title;
        row.coverPath = coverUrlOf(t);

        TrackLoudness m;
        if (LoudnessAnalyzer::measure(t.path, m)) {
            row.peakDb = m.peakDb;
            row.lufsBs1770 = m.lufsBs1770;
            row.lufsSparsity = m.lufsSparsity;
            row.sparsityDb = m.sparsityDb;
            row.envelope = m.envelope;
        }
        return row;
    }));
}

void AppController::finishLoudness(const QVector<LoudnessRow> &rows)
{
    /* 新测到的写回库：下次打开这个歌单，这些曲目直接取记录，不再解码 */
    for (const LoudnessRow &r : rows) {
        if (r.lufsBs1770 <= -199.0)
            continue;

        LoudnessRecord rec;
        rec.peakDb = r.peakDb;
        rec.lufsBs1770 = r.lufsBs1770;
        rec.lufsSparsity = r.lufsSparsity;
        rec.sparsityDb = r.sparsityDb;
        rec.envelope = packEnvelope(r.envelope);
        rec.version = LoudnessAnalyzer::kVersion;
        rec.valid = true;
        m_db.saveTrackLoudness(r.trackId, rec);
    }

    m_loudnessData = rows;
    m_analyzing = false;
    m_loudnessDone = m_loudnessTotal;
    /* 传一个不可能的值表示"给我建议值" */
    rebuildLoudnessRows(-999.0);
    emit loudnessReady();

    qInfo().noquote() << QStringLiteral("[loudness] %1 首，建议目标 %2 LUFS，削波 %3 首")
                             .arg(rows.size())
                             .arg(m_suggestedLufs, 0, 'f', 1)
                             .arg(std::count_if(m_loudnessData.cbegin(), m_loudnessData.cend(),
                                                [](const LoudnessRow &r) { return r.clipped; }));
}

void AppController::rebuildLoudnessRows(double targetLufs)
{
    constexpr double kCeiling = -1.0;
    /* 恰好落在 -1 dB 上是允许的，只有真的越过去才算削波。
       留 0.0001 dB 的余量吸收浮点误差，否则 -1.0 会被判成 -0.9999999。 */
    constexpr double kClipMargin = 1e-4;

    /* 先按当前口径把每首的取值填好：后面的中位数、增益、削波判断全都读 r.lufs */
    for (LoudnessRow &r : m_loudnessData) {
        r.lufs = (m_loudnessAlgorithm == int(LoudnessAlgorithm::Sparsity))
                     ? r.lufsSparsity
                     : r.lufsBs1770;
    }

    /* 各曲响度的中位数：中位数比均值抗离群，一两首特别响的不会把整张带偏 */
    QVector<double> levels;
    levels.reserve(m_loudnessData.size());
    for (const LoudnessRow &r : m_loudnessData) {
        if (r.lufs > -199.0)
            levels.append(r.lufs);
    }
    if (levels.isEmpty())
        return;

    std::sort(levels.begin(), levels.end());
    const double median = levels.at(levels.size() / 2);

    /* 峰值给出的上界：谁最"尖"（峰均比最大），就由谁决定整张能抬多高。
       把它的响度抬到 target，峰会落在 target + (peak - lufs)，不得超过 kCeiling。 */
    double headroom = median;
    bool first = true;
    for (const LoudnessRow &r : m_loudnessData) {
        if (r.lufs <= -199.0)
            continue;
        const double limit = kCeiling - (r.peakDb - r.lufs);
        if (first || limit < headroom) {
            headroom = limit;
            first = false;
        }
    }

    /* 建议值：抬到中位数，但不超过任何一首的可行上界 */
    m_suggestedLufs = qMin(median, headroom);

    /* 小于 -199 表示让本函数自己决定；否则就是用户手动指定的值，
       哪怕会削波也照算——削波的曲目会在下面被标出来。 */
    const double target = (targetLufs < -199.0) ? m_suggestedLufs : targetLufs;

    m_loudnessRows.clear();
    m_loudnessRows.reserve(m_loudnessData.size());

    for (LoudnessRow &r : m_loudnessData) {
        if (r.lufs <= -199.0) {
            r.gainDb = 0.0;
            r.clipped = false;
        } else {
            r.gainDb = target - r.lufs;
            r.clipped = (r.peakDb + r.gainDb) > kCeiling + kClipMargin;
        }

        QVariantMap m;
        m.insert(QStringLiteral("trackId"), r.trackId);
        m.insert(QStringLiteral("title"), r.title);
        m.insert(QStringLiteral("coverPath"), r.coverPath);
        m.insert(QStringLiteral("peakDb"), r.peakDb);
        m.insert(QStringLiteral("sparsityDb"), r.sparsityDb);
        m.insert(QStringLiteral("lufs"), r.lufs);
        m.insert(QStringLiteral("lufsBs1770"), r.lufsBs1770);
        m.insert(QStringLiteral("lufsSparsity"), r.lufsSparsity);
        m.insert(QStringLiteral("gainDb"), r.gainDb);
        m.insert(QStringLiteral("clipped"), r.clipped);

        QVariantList env;
        env.reserve(r.envelope.size());
        for (float v : r.envelope)
            env.append(double(v));
        m.insert(QStringLiteral("envelope"), env);

        m_loudnessRows.append(m);
    }

    sortLoudnessRows();
}

void AppController::sortLoudnessRows()
{
    if (m_loudnessRows.isEmpty())
        return;

    switch (m_loudnessSort) {
    case SortByPeak:
        std::stable_sort(m_loudnessRows.begin(), m_loudnessRows.end(),
                         [](const QVariant &a, const QVariant &b) {
                             return a.toMap().value(QStringLiteral("peakDb")).toDouble()
                                    > b.toMap().value(QStringLiteral("peakDb")).toDouble();
                         });
        break;

    case SortByLufs:
        std::stable_sort(m_loudnessRows.begin(), m_loudnessRows.end(),
                         [](const QVariant &a, const QVariant &b) {
                             return a.toMap().value(QStringLiteral("lufs")).toDouble()
                                    > b.toMap().value(QStringLiteral("lufs")).toDouble();
                         });
        break;

    default:
        /* 默认：会削波的置顶，用户一眼看到要先处理的那几首 */
        std::stable_sort(m_loudnessRows.begin(), m_loudnessRows.end(),
                         [](const QVariant &a, const QVariant &b) {
                             return a.toMap().value(QStringLiteral("clipped")).toBool()
                                    && !b.toMap().value(QStringLiteral("clipped")).toBool();
                         });
        break;
    }
}

void AppController::setLoudnessAlgorithm(int algo)
{
    const int clamped = qBound(int(LoudnessAlgorithm::Bs1770),
                               algo, int(LoudnessAlgorithm::Sparsity));
    if (clamped == m_loudnessAlgorithm)
        return;

    m_loudnessAlgorithm = clamped;

    /* 两种值测量时都已经算好存下了，切换口径只要重新取一次，不必重测 */
    if (!m_loudnessData.isEmpty())
        rebuildLoudnessRows(-999.0);

    emit loudnessAlgorithmChanged();
    emit loudnessReady();
}

void AppController::setLoudnessSort(int mode)
{
    const int clamped = qBound(int(SortClippedFirst), mode, int(SortByLufs));
    if (clamped == m_loudnessSort)
        return;

    m_loudnessSort = clamped;
    /* 只重排，不重算——手动微调过的增益必须原样保留 */
    sortLoudnessRows();
    emit loudnessReady();
}

void AppController::previewLoudness(double targetLufs)
{
    if (m_loudnessData.isEmpty())
        return;
    rebuildLoudnessRows(targetLufs);
    emit loudnessReady();
}

void AppController::auditionTrack(qint64 trackId, double gainDb)
{
    const TrackRecord t = m_db.track(trackId);
    if (t.id <= 0 || !m_audition)
        return;

    /* 再点同一首就是中止——按钮当下显示的就是这个意思 */
    if (m_auditionTrackId == t.id && m_audition->isPlaying()) {
        stopAudition();
        return;
    }

    /* 试听要独占耳朵：主播放器先停下来，否则两段声音叠在一起比不出高低。
       结束后不自动恢复，由用户自己决定接不接着放。 */
    if (m_player->isPlaying())
        m_player->pause();

    /* 用的是对话框里待确认的增益，不是库里已经存下的那个 */
    m_audition->setStaticGainDb(gainDb);
    /* 音量跟随主播放器，否则试听和实际播放差一截，比不出来 */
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

void AppController::stopAudition()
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

bool AppController::commitPlaylistLoudness(qint64 playlistId, double targetLufs,
                                           const QVariantList &rows)
{
    if (playlistId <= 0)
        return false;

    QHash<qint64, double> gains;
    for (const QVariant &v : rows) {
        const QVariantMap m = v.toMap();
        const qint64 id = m.value(QStringLiteral("trackId")).toLongLong();
        if (id > 0)
            gains.insert(id, m.value(QStringLiteral("gainDb")).toDouble());
    }

    PlaylistLoudness cfg;
    cfg.enabled = true;
    cfg.targetDb = targetLufs;

    if (!m_db.saveGains(playlistId, gains) || !m_db.saveLoudness(playlistId, cfg)) {
        emit notice(QStringLiteral("音量均衡写入失败"));
        return false;
    }

    /* 如果正从这个歌单播放，立刻按新增益走 */
    if (m_queuePlaylistId == playlistId) {
        m_playlistGains = gains;
        applyQueueGain();
    }

    emit notice(QStringLiteral("音量均衡已保存，共 %1 首").arg(gains.size()));
    return true;
}

bool AppController::playlistLoudnessEnabled(qint64 playlistId) const
{
    return m_db.loudnessOf(playlistId).enabled;
}

void AppController::setPlaylistLoudnessEnabled(qint64 playlistId, bool on)
{
    PlaylistLoudness cfg = m_db.loudnessOf(playlistId);
    cfg.enabled = on;
    m_db.saveLoudness(playlistId, cfg);

    if (m_queuePlaylistId == playlistId) {
        m_playlistGains = on ? m_db.gainsOf(playlistId) : QHash<qint64, double>();
        applyQueueGain();
    }
}

bool AppController::clearPlaylistLoudness(qint64 playlistId)
{
    if (playlistId <= 0)
        return false;

    if (!m_db.clearLoudness(playlistId)) {
        emit notice(QStringLiteral("清除音量均衡失败"));
        return false;
    }

    /* 正从这个歌单播的话，立刻回到原始音量 */
    if (m_queuePlaylistId == playlistId) {
        m_playlistGains.clear();
        applyQueueGain();
    }

    emit notice(QStringLiteral("已清除该歌单的音量均衡"));
    return true;
}

void AppController::applyQueueGain()
{
    const qint64 id = currentTrackId();
    const double gain = (m_queuePlaylistId > 0 && id > 0)
                            ? m_playlistGains.value(id, 0.0)
                            : 0.0;

    qInfo().noquote() << QStringLiteral("[gain] 曲目 %1，歌单 %2，增益 %3 dB（表内 %4 条）")
                             .arg(id).arg(m_queuePlaylistId)
                             .arg(gain, 0, 'f', 1).arg(m_playlistGains.size());

    m_player->setStaticGainDb(gain);
}
