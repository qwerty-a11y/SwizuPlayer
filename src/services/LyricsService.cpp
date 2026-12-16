#include "LyricsService.h"
#include "AppControllerInternal.h"
#include "LibraryService.h"
#include "library/IndependentDatabase.h"

#include "plugin/DecoderFactory.h"

#include <QFile>
#include <QMap>
#include <QRegularExpression>
#include <QUrl>

LyricsService::LyricsService(LibraryDatabase *db, QObject *parent)
    : QObject(parent)
    , m_db(db)
{
}

QVector<LyricsService::Line> LyricsService::parseLrc(const QString &content)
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
    QVector<Line> out;
    out.reserve(byTime.size());
    for (auto it = byTime.constBegin(); it != byTime.constEnd(); ++it) {
        Line line;
        line.timeMs = it.key();
        line.texts = it.value();
        out.append(line);
    }
    return out;
}

QVector<LyricsService::Line> LyricsService::parsePlain(const QString &content)
{
    QVector<Line> out;
    const QStringList lines = content.split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        const QString text = raw.trimmed();
        if (text.isEmpty())
            continue;
        Line line;
        line.timeMs = -1;          // 没有时间轴
        line.texts = { text };
        out.append(line);
    }
    return out;
}

QString LyricsService::formatOf(const QString &content)
{
    return parseLrc(content).isEmpty() ? QStringLiteral("plain") : QStringLiteral("lrc");
}

void LyricsService::load(qint64 trackId)
{
    QString content;
    if (trackId > 0)
        m_db->lyricsOf(trackId, nullptr, &content);
    setLyricContent(content);

    emit lyricsChanged();
    emit currentLyricChanged();
}

void LyricsService::loadForIndependent(IndependentDatabase *db, qint64 trackId,
                                       const QString &audioPath)
{
    QString content;
    if (db && trackId > 0) {
        /* 独立歌单以目录为准：同名 .lrc 是用户可随时增改的外部来源，
           存在就优先读它，并写回独立数据库；没写回时才用库里的缓存
           （导入时存下的外部歌词或音频内嵌歌词）。 */
        const QString external = LibraryService::externalLyricFor(audioPath);
        if (!external.isEmpty()) {
            content = external;
            QString cached;
            if (!(db->lyricsOf(trackId, nullptr, &cached) && cached == content))
                db->saveLyrics(trackId, formatOf(content), content);
        } else {
            db->lyricsOf(trackId, nullptr, &content);
        }
    }
    setLyricContent(content);

    emit lyricsChanged();
    emit currentLyricChanged();
}

void LyricsService::setLyricContent(const QString &content)
{
    m_lines.clear();
    m_index = -1;
    m_current.clear();

    if (content.isEmpty())
        return;
    /* 一律以内容为准：带时间戳的走 LRC 解析，否则当整篇文本 */
    m_lines = parseLrc(content);
    if (m_lines.isEmpty())
        m_lines = parsePlain(content);
}

void LyricsService::updatePosition(qint64 positionMs)
{
    /* 纯文本歌词没有时间轴，不参与滚动定位 */
    if (m_lines.isEmpty() || m_lines.first().timeMs < 0)
        return;

    int lo = 0;
    int hi = int(m_lines.size()) - 1;
    int found = -1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        if (m_lines.at(mid).timeMs <= positionMs) {
            found = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }

    if (found == m_index)
        return;

    m_index = found;
    m_current = (found >= 0) ? m_lines.at(found).texts.join(QStringLiteral(" / "))
                             : QString();
    emit currentLyricChanged();
}

QVariantList LyricsService::lines() const
{
    QVariantList out;
    for (const Line &line : m_lines) {
        QVariantMap m;
        m.insert(QStringLiteral("time"), line.timeMs);
        /* 一个时间点可能有原文和译文两条，交给界面逐条渲染 */
        m.insert(QStringLiteral("texts"), QVariant::fromValue(line.texts));
        out.append(m);
    }
    return out;
}

bool LyricsService::has(qint64 trackId) const
{
    return trackId > 0 && m_db->hasLyrics(trackId);
}

bool LyricsService::importFromFile(qint64 trackId, const QUrl &file)
{
    if (trackId <= 0 || !file.isLocalFile())
        return false;

    QFile f(file.toLocalFile());
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QString content = AppControllerDetail::decodeLyricText(f.readAll());
    f.close();

    if (content.trimmed().isEmpty())
        return false;

    if (!m_db->saveLyrics(trackId, formatOf(content), content)) {
        emit notice(QStringLiteral("歌词写入失败"));
        return false;
    }

    emit lyricsChanged();
    emit notice(QStringLiteral("歌词已导入"));
    return true;
}

bool LyricsService::importEmbedded(qint64 trackId, const QString &path)
{
    AudioMetadata meta;
    if (!DecoderFactory::readMetadata(path, meta) || meta.lyrics.isEmpty()) {
        emit notice(QStringLiteral("该文件不含内嵌歌词"));
        return false;
    }

    if (!m_db->saveLyrics(trackId, formatOf(meta.lyrics), meta.lyrics)) {
        emit notice(QStringLiteral("歌词写入失败"));
        return false;
    }

    emit lyricsChanged();
    emit notice(QStringLiteral("已从元数据导入歌词"));
    return true;
}

void LyricsService::clear(qint64 trackId)
{
    if (trackId <= 0)
        return;
    if (!m_db->removeLyrics(trackId))
        return;

    emit lyricsChanged();
}
