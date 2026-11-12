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

/* ---------------------------------------------------------------- 歌词 */

QVector<AppController::LyricLine> AppController::parseLrc(const QString &content)
{
    static const QRegularExpression stamp(QStringLiteral("\\[(\\d+):(\\d+)(?:[.:](\\d+))?\\]"));

    /* 时间戳相同的行归到一组：翻译歌词的原文与译文用的是同一个时间 */
    QMap<qint64, QStringList> byTime;
    const QStringList lines = content.split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        QRegularExpressionMatchIterator it = stamp.globalMatch(raw);
        QVector<qint64> times;
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            const qint64 minutes = m.captured(1).toLongLong();
            const qint64 seconds = m.captured(2).toLongLong();
            qint64 fraction = 0;
            if (!m.captured(3).isEmpty()) {
                QString ms = m.captured(3);
                while (ms.size() < 3)
                    ms.append(QLatin1Char('0'));
                fraction = ms.left(3).toLongLong();
            }
            times.append(minutes * 60000 + seconds * 1000 + fraction);
        }
        if (times.isEmpty())
            continue;

        const QString text = raw.mid(raw.lastIndexOf(QLatin1Char(']')) + 1).trimmed();
        if (text.isEmpty())
            continue;
        for (qint64 t : times)
            byTime[t].append(text);
    }

    /* QMap 的键天然有序，不必再排一次 */
    QVector<LyricLine> out;
    out.reserve(byTime.size());
    for (auto it = byTime.constBegin(); it != byTime.constEnd(); ++it) {
        LyricLine line;
        line.timeMs = it.key();
        line.texts = it.value();
        out.append(line);
    }
    return out;
}

QVector<AppController::LyricLine> AppController::parsePlain(const QString &content)
{
    QVector<LyricLine> out;
    const QStringList lines = content.split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        const QString text = raw.trimmed();
        if (text.isEmpty())
            continue;
        LyricLine line;
        line.timeMs = -1;          // 没有时间轴
        line.texts = { text };
        out.append(line);
    }
    return out;
}

QString AppController::lyricsFormatOf(const QString &content)
{
    return parseLrc(content).isEmpty() ? QStringLiteral("plain") : QStringLiteral("lrc");
}

void AppController::loadLyricsFor(qint64 trackId)
{
    m_lyrics.clear();
    m_lyricIndex = -1;
    m_currentLyric.clear();

    QString content;
    if (trackId > 0 && m_db.lyricsOf(trackId, nullptr, &content) && !content.isEmpty()) {
        /* 一律以内容为准：带时间戳的走 LRC 解析，否则当整篇文本 */
        m_lyrics = parseLrc(content);
        if (m_lyrics.isEmpty())
            m_lyrics = parsePlain(content);
    }

    emit lyricsChanged();
    emit currentLyricChanged();
}

bool AppController::trackHasLyrics(qint64 trackId) const
{
    return trackId > 0 && m_db.hasLyrics(trackId);
}

void AppController::updateCurrentLyric()
{
    /* 纯文本歌词没有时间轴，不参与滚动定位 */
    if (m_lyrics.isEmpty() || m_lyrics.first().timeMs < 0)
        return;

    const qint64 pos = m_player->position();

    int lo = 0;
    int hi = int(m_lyrics.size()) - 1;
    int found = -1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        if (m_lyrics.at(mid).timeMs <= pos) {
            found = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }

    if (found == m_lyricIndex)
        return;

    m_lyricIndex = found;
    m_currentLyric = (found >= 0) ? m_lyrics.at(found).texts.join(QStringLiteral(" / "))
                                  : QString();
    emit currentLyricChanged();
}

QVariantList AppController::lyricLines() const
{
    QVariantList out;
    for (const LyricLine &line : m_lyrics) {
        QVariantMap m;
        m.insert(QStringLiteral("time"), line.timeMs);
        /* 一个时间点可能有原文和译文两条，交给界面逐条渲染 */
        m.insert(QStringLiteral("texts"), QVariant::fromValue(line.texts));
        out.append(m);
    }
    return out;
}

bool AppController::importLyrics(qint64 trackId, const QUrl &file)
{
    if (trackId <= 0 || !file.isLocalFile())
        return false;

    QFile f(file.toLocalFile());
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QString content = decodeLyricText(f.readAll());
    f.close();

    if (content.trimmed().isEmpty())
        return false;

    const bool ok = m_db.saveLyrics(trackId, lyricsFormatOf(content), content);
    if (!ok) {
        emit notice(QStringLiteral("歌词写入失败"));
        return false;
    }

    /* 只有正在放的那首才需要换显示，否则会把别人的歌词顶掉 */
    if (trackId == currentTrackId())
        loadLyricsFor(trackId);
    else
        emit lyricsChanged();
    emit notice(QStringLiteral("歌词已导入"));
    return true;
}

bool AppController::importEmbeddedLyrics(qint64 trackId)
{
    const TrackRecord t = m_db.track(trackId);
    if (t.id <= 0)
        return false;

    AudioMetadata meta;
    if (!DecoderFactory::readMetadata(t.path, meta) || meta.lyrics.isEmpty()) {
        emit notice(QStringLiteral("该文件不含内嵌歌词"));
        return false;
    }

    if (!m_db.saveLyrics(trackId, lyricsFormatOf(meta.lyrics), meta.lyrics)) {
        emit notice(QStringLiteral("歌词写入失败"));
        return false;
    }

    if (trackId == currentTrackId())
        loadLyricsFor(trackId);
    else
        emit lyricsChanged();
    emit notice(QStringLiteral("已从元数据导入歌词"));
    return true;
}

void AppController::clearLyrics(qint64 trackId)
{
    if (trackId <= 0)
        return;
    if (!m_db.removeLyrics(trackId))
        return;
    if (trackId == currentTrackId())
        loadLyricsFor(trackId);
    else
        emit lyricsChanged();
}

