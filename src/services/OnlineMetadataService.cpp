#include "OnlineMetadataService.h"

#include "LibraryService.h"
#include "PlaylistService.h"

#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QMimeDatabase>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QStringList>
#include <QTimer>
#include <QUrlQuery>

#include "library/IndependentDatabase.h"

#include <algorithm>

namespace {

constexpr int kRequestTimeoutMs = 10000;

QString normalizedText(const QString &text)
{
    QString out = text.trimmed().toCaseFolded();
    out.remove(QRegularExpression(QStringLiteral("\\s+")));
    return out;
}

int matchScore(const QString &left, const QString &right)
{
    const QString a = normalizedText(left);
    const QString b = normalizedText(right);
    if (a.isEmpty() || b.isEmpty())
        return 0;
    if (a == b)
        return 2;
    if (a.contains(b) || b.contains(a))
        return 1;
    return 0;
}

int artistMatchScore(const QString &hint, const QString &artist)
{
    static const QRegularExpression separators(QStringLiteral("[、,，/&;；]+"));
    const QStringList hintParts = hint.split(separators, Qt::SkipEmptyParts);
    const QStringList artistParts = artist.split(separators, Qt::SkipEmptyParts);
    if (hintParts.isEmpty() || artistParts.isEmpty())
        return 0;
    int best = 0;
    for (const QString &h : hintParts) {
        for (const QString &a : artistParts)
            best = std::max(best, matchScore(h, a));
    }
    if (best == 0 && matchScore(hint, artist) > 0)
        best = 1;
    return best;
}

QString cleanText(QString text)
{
    text.replace(QRegularExpression(QStringLiteral("<[^>]*>")), QString());
    return text.simplified();
}

QString normalizedCoverUrl(QString url)
{
    url = url.trimmed();
    if (url.startsWith(QStringLiteral("//")))
        url.prepend(QStringLiteral("https:"));
    else if (url.startsWith(QStringLiteral("http://")))
        url.replace(0, 7, QStringLiteral("https://"));
    return url;
}

QString decodeHtmlEntities(QString text)
{
    static const QRegularExpression decimal(QStringLiteral("&#(\\d+);"));
    QString out;
    out.reserve(text.size());
    int last = 0;
    auto it = decimal.globalMatch(text);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        out += text.mid(last, m.capturedStart() - last);
        bool ok = false;
        const uint code = m.captured(1).toUInt(&ok);
        if (ok && code > 0 && code <= 0x10FFFF)
            out += QString::fromUcs4(&code, 1);
        last = m.capturedEnd();
    }
    out += text.mid(last);
    out.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
    out.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
    out.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
    out.replace(QStringLiteral("&apos;"), QStringLiteral("'"));
    out.replace(QStringLiteral("&nbsp;"), QStringLiteral(" "));
    out.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    return out;
}

QByteArray refererForSource(const QString &source)
{
    if (source == QLatin1String("qq"))
        return QByteArrayLiteral("https://y.qq.com/");
    if (source == QLatin1String("netease"))
        return QByteArrayLiteral("https://music.163.com/");
    if (source == QLatin1String("kugou"))
        return QByteArrayLiteral("https://www.kugou.com/");
    return {};
}

} // namespace

OnlineMetadataService::OnlineMetadataService(LibraryService *library, PlaylistService *playlists,
                                             QObject *parent)
    : QObject(parent)
    , m_library(library)
    , m_playlists(playlists)
{
    connect(this, &OnlineMetadataService::applyFinished, this,
            [this](bool success, bool, qint64, qint64 trackId) {
        if (!m_batchActive || !m_batchAwaitApply)
            return;
        if (m_batchIndex >= 0 && m_batchIndex < m_batchItems.size()
            && m_batchItems.at(m_batchIndex).trackId == trackId)
            onBatchApplyFinished(success);
    });
}

QNetworkRequest OnlineMetadataService::makeRequest(const QUrl &url, const QByteArray &referer) const
{
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64) ")
                      + QStringLiteral("AppleWebKit/537.36 (KHTML, like Gecko) ")
                      + QStringLiteral("Chrome/124.0 Safari/537.36"));
    req.setRawHeader("Accept", "application/json,text/plain,*/*");
    if (!referer.isEmpty())
        req.setRawHeader("Referer", referer);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(kRequestTimeoutMs);
    return req;
}

void OnlineMetadataService::trackedGet(int generation, const QUrl &url,
                                       const QByteArray &referer, ReplyHandler handler)
{
    beginPending();
    QNetworkReply *reply = m_nam.get(makeRequest(url, referer));
    m_searchReplies.append(reply);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, generation, handler = std::move(handler)]() {
        if (generation != m_generation) {
            reply->deleteLater();
            return;
        }
        const bool ok = reply->error() == QNetworkReply::NoError;
        if (!ok)
            ++m_failures;
        handler(reply, ok);
        reply->deleteLater();
        endPending(generation);
    });
}

void OnlineMetadataService::trackedPost(int generation, const QUrl &url,
                                        const QByteArray &referer, const QByteArray &body,
                                        ReplyHandler handler)
{
    beginPending();
    QNetworkRequest req = makeRequest(url, referer);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json; charset=UTF-8"));
    QNetworkReply *reply = m_nam.post(req, body);
    m_searchReplies.append(reply);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, generation, handler = std::move(handler)]() {
        if (generation != m_generation) {
            reply->deleteLater();
            return;
        }
        const bool ok = reply->error() == QNetworkReply::NoError;
        if (!ok)
            ++m_failures;
        handler(reply, ok);
        reply->deleteLater();
        endPending(generation);
    });
}

void OnlineMetadataService::beginPending()
{
    if (m_pending++ == 0)
        emit searchingChanged();
}

void OnlineMetadataService::endPending(int generation)
{
    if (generation != m_generation || m_pending <= 0)
        return;
    --m_pending;
    if (m_pending == 0) {
        finalizeSearch(generation);
        emit searchingChanged();
    }
}

void OnlineMetadataService::setStatus(const QString &text)
{
    if (m_status == text)
        return;
    m_status = text;
    emit statusChanged();
}

OnlineMetadataService::Candidate *OnlineMetadataService::findCandidate(const QString &source,
                                                                        const QString &id)
{
    for (Candidate &candidate : m_candidates) {
        if (candidate.source == source && candidate.id == id)
            return &candidate;
    }
    return nullptr;
}

int OnlineMetadataService::scoreCandidate(const Candidate &candidate) const
{
    const int titleScore = m_hintTitle.isEmpty() ? matchScore(m_keyword, candidate.title)
                                                  : matchScore(m_hintTitle, candidate.title);
    int artistScore = m_hintArtist.isEmpty() ? matchScore(m_keyword, candidate.artist)
                                              : artistMatchScore(m_hintArtist, candidate.artist);
    if (!m_hintArtist.isEmpty() && artistScore == 0)
        artistScore = -2;
    const int albumScore = m_hintAlbum.isEmpty() ? 0 : matchScore(m_hintAlbum, candidate.album);
    int score = titleScore + artistScore + albumScore;
    if (m_hintTitle.isEmpty() && !m_keyword.isEmpty()) {
        const QString joined = normalizedText(candidate.title + candidate.artist);
        if (joined.contains(normalizedText(m_keyword)))
            score += 2;
    }
    return score;
}

void OnlineMetadataService::reset()
{
    ++m_generation;
    for (const QPointer<QNetworkReply> &reply : m_searchReplies) {
        if (reply)
            reply->abort();
    }
    m_searchReplies.clear();
    if (m_pending != 0) {
        m_pending = 0;
        emit searchingChanged();
    }
    m_candidates.clear();
    if (!m_results.isEmpty()) {
        m_results.clear();
        emit resultsChanged();
    }
    setStatus(QString());
}

void OnlineMetadataService::search(const QString &keyword, const QString &source,
                                   const QString &hintTitle, const QString &hintArtist,
                                   const QString &hintAlbum)
{
    reset();
    const QString q = keyword.trimmed();
    if (q.isEmpty()) {
        setStatus(QStringLiteral("请输入要检索的歌曲、歌手或专辑"));
        return;
    }
    ++m_generation;
    const int generation = m_generation;
    m_keyword = q;
    m_hintTitle = hintTitle.trimmed();
    m_hintArtist = hintArtist.trimmed();
    m_hintAlbum = hintAlbum.trimmed();
    m_failures = 0;
    setStatus(QStringLiteral("正在检索音乐信息…"));

    const QString src = source.trimmed().toLower();
    const bool all = src.isEmpty() || src == QLatin1String("all");
    if (all || src == QLatin1String("qq"))
        startQqSearch(generation, q);
    if (all || src == QLatin1String("netease"))
        startNetEaseSearch(generation, q);
    if (all || src == QLatin1String("kugou"))
        startKugouSearch(generation, q);

    if (m_pending == 0 && m_failures == 0)
        setStatus(QStringLiteral("未知的检索来源"));
}

void OnlineMetadataService::startQqSearch(int generation, const QString &keyword)
{
    QUrl url(QStringLiteral("https://c.y.qq.com/splcloud/fcgi-bin/smartbox_new.fcg"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("key"), keyword);
    query.addQueryItem(QStringLiteral("format"), QStringLiteral("json"));
    query.addQueryItem(QStringLiteral("inCharset"), QStringLiteral("utf-8"));
    query.addQueryItem(QStringLiteral("outCharset"), QStringLiteral("utf-8"));
    url.setQuery(query);

    trackedGet(generation, url, QByteArrayLiteral("https://y.qq.com/"),
               [this, generation](QNetworkReply *reply, bool ok) {
        if (!ok)
            return;
        const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
        const QJsonArray items = root.value(QStringLiteral("data")).toObject()
                                     .value(QStringLiteral("song")).toObject()
                                     .value(QStringLiteral("itemlist")).toArray();
        int seq = 0;
        for (const QJsonValue &value : items) {
            if (seq >= 8)
                break;
            const QJsonObject item = value.toObject();
            const QString mid = item.value(QStringLiteral("mid")).toString();
            if (mid.isEmpty())
                continue;
            Candidate candidate;
            candidate.source = QStringLiteral("qq");
            candidate.sourceName = QStringLiteral("QQ音乐");
            candidate.id = mid;
            candidate.title = cleanText(item.value(QStringLiteral("name")).toString());
            candidate.artist = cleanText(item.value(QStringLiteral("singer")).toString());
            candidate.sourceRank = 0;
            candidate.sourceOrder = seq++;
            m_candidates.append(candidate);

            const qint64 songId = item.value(QStringLiteral("id")).toVariant().toLongLong();
            QJsonObject param;
            param.insert(QStringLiteral("song_id"), QJsonValue::fromVariant(songId));
            param.insert(QStringLiteral("song_mid"), mid);
            param.insert(QStringLiteral("song_type"), 0);
            QJsonObject comm;
            comm.insert(QStringLiteral("ct"), 19);
            comm.insert(QStringLiteral("cv"), 1845);
            comm.insert(QStringLiteral("uin"), QStringLiteral("0"));
            QJsonObject detail;
            detail.insert(QStringLiteral("module"), QStringLiteral("music.pf_song_detail_svr"));
            detail.insert(QStringLiteral("method"), QStringLiteral("get_song_detail"));
            detail.insert(QStringLiteral("param"), param);
            QJsonObject payload;
            payload.insert(QStringLiteral("comm"), comm);
            payload.insert(QStringLiteral("get_song_detail"), detail);
            trackedPost(generation, QUrl(QStringLiteral("https://u.y.qq.com/cgi-bin/musicu.fcg")),
                        QByteArrayLiteral("https://y.qq.com/"),
                        QJsonDocument(payload).toJson(QJsonDocument::Compact),
                        [this, mid](QNetworkReply *detailReply, bool detailOk) {
                if (!detailOk)
                    return;
                const QJsonObject root = QJsonDocument::fromJson(detailReply->readAll()).object();
                const QJsonObject info = root.value(QStringLiteral("get_song_detail")).toObject()
                                              .value(QStringLiteral("data")).toObject()
                                              .value(QStringLiteral("track_info")).toObject();
                if (info.isEmpty())
                    return;
                Candidate *candidate = findCandidate(QStringLiteral("qq"), mid);
                if (!candidate)
                    return;
                const QString title = cleanText(info.value(QStringLiteral("title")).toString());
                if (!title.isEmpty())
                    candidate->title = title;
                QStringList singers;
                for (const QJsonValue &singer : info.value(QStringLiteral("singer")).toArray()) {
                    const QString name = singer.toObject().value(QStringLiteral("name")).toString();
                    if (!name.isEmpty())
                        singers.append(name);
                }
                if (!singers.isEmpty())
                    candidate->artist = singers.join(QStringLiteral(" / "));
                const QJsonObject album = info.value(QStringLiteral("album")).toObject();
                const QString albumTitle = cleanText(album.value(QStringLiteral("title")).toString());
                if (!albumTitle.isEmpty())
                    candidate->album = albumTitle;
                const QString albumMid = album.value(QStringLiteral("mid")).toString();
                if (!albumMid.isEmpty())
                    candidate->coverUrl = QStringLiteral("https://y.qq.com/music/photo_new/T002R300x300M000%1.jpg").arg(albumMid);
                candidate->durationSec = info.value(QStringLiteral("interval")).toInt();
            });
        }
    });
}

void OnlineMetadataService::startNetEaseSearch(int generation, const QString &keyword)
{
    QUrl url(QStringLiteral("https://music.163.com/api/cloudsearch/pc"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("s"), keyword);
    query.addQueryItem(QStringLiteral("type"), QStringLiteral("1"));
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("10"));
    query.addQueryItem(QStringLiteral("offset"), QStringLiteral("0"));
    url.setQuery(query);
    trackedGet(generation, url, QByteArrayLiteral("https://music.163.com/"),
               [this](QNetworkReply *reply, bool ok) {
        if (!ok)
            return;
        const QJsonArray songs = QJsonDocument::fromJson(reply->readAll()).object()
                                     .value(QStringLiteral("result")).toObject()
                                     .value(QStringLiteral("songs")).toArray();
        int seq = 0;
        for (const QJsonValue &value : songs) {
            const QJsonObject song = value.toObject();
            Candidate candidate;
            candidate.source = QStringLiteral("netease");
            candidate.sourceName = QStringLiteral("网易云音乐");
            candidate.id = song.value(QStringLiteral("id")).toVariant().toString();
            if (candidate.id.isEmpty())
                continue;
            candidate.title = cleanText(song.value(QStringLiteral("name")).toString());
            QStringList artists;
            const QJsonArray ar = song.contains(QStringLiteral("ar"))
                                      ? song.value(QStringLiteral("ar")).toArray()
                                      : song.value(QStringLiteral("artists")).toArray();
            for (const QJsonValue &artist : ar) {
                const QString name = artist.toObject().value(QStringLiteral("name")).toString();
                if (!name.isEmpty())
                    artists.append(name);
            }
            candidate.artist = artists.join(QStringLiteral(" / "));
            const QJsonObject album = song.contains(QStringLiteral("al"))
                                          ? song.value(QStringLiteral("al")).toObject()
                                          : song.value(QStringLiteral("album")).toObject();
            candidate.album = cleanText(album.value(QStringLiteral("name")).toString());
            candidate.coverUrl = normalizedCoverUrl(album.value(QStringLiteral("picUrl")).toString());
            const double durationMs = song.contains(QStringLiteral("dt"))
                                          ? song.value(QStringLiteral("dt")).toDouble()
                                          : song.value(QStringLiteral("duration")).toDouble();
            candidate.durationSec = qRound(durationMs / 1000.0);
            candidate.sourceRank = 1;
            candidate.sourceOrder = seq++;
            m_candidates.append(candidate);
        }
    });
}

void OnlineMetadataService::startKugouSearch(int generation, const QString &keyword)
{
    QUrl url(QStringLiteral("http://mobilecdn.kugou.com/api/v3/search/song"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("format"), QStringLiteral("json"));
    query.addQueryItem(QStringLiteral("keyword"), keyword);
    query.addQueryItem(QStringLiteral("page"), QStringLiteral("1"));
    query.addQueryItem(QStringLiteral("pagesize"), QStringLiteral("10"));
    query.addQueryItem(QStringLiteral("showtype"), QStringLiteral("1"));
    url.setQuery(query);
    trackedGet(generation, url, QByteArrayLiteral("http://m.kugou.com/"),
               [this, generation](QNetworkReply *reply, bool ok) {
        if (!ok)
            return;
        const QJsonArray songs = QJsonDocument::fromJson(reply->readAll()).object()
                                     .value(QStringLiteral("data")).toObject()
                                     .value(QStringLiteral("info")).toArray();
        int seq = 0;
        for (const QJsonValue &value : songs) {
            const QJsonObject song = value.toObject();
            const QString hash = song.value(QStringLiteral("hash")).toString();
            if (hash.isEmpty())
                continue;
            Candidate candidate;
            candidate.source = QStringLiteral("kugou");
            candidate.sourceName = QStringLiteral("酷狗音乐");
            candidate.id = hash;
            candidate.title = cleanText(song.value(QStringLiteral("songname")).toString());
            if (candidate.title.isEmpty())
                candidate.title = cleanText(song.value(QStringLiteral("filename")).toString());
            candidate.artist = cleanText(song.value(QStringLiteral("singername")).toString());
            candidate.album = cleanText(song.value(QStringLiteral("album_name")).toString());
            candidate.durationSec = song.value(QStringLiteral("duration")).toInt();
            candidate.sourceRank = 2;
            candidate.sourceOrder = seq++;
            m_candidates.append(candidate);

            QUrl infoUrl(QStringLiteral("http://m.kugou.com/app/i/getSongInfo.php"));
            QUrlQuery infoQuery;
            infoQuery.addQueryItem(QStringLiteral("cmd"), QStringLiteral("playInfo"));
            infoQuery.addQueryItem(QStringLiteral("hash"), hash);
            infoUrl.setQuery(infoQuery);
            trackedGet(generation, infoUrl, QByteArrayLiteral("http://m.kugou.com/"),
                       [this, hash](QNetworkReply *infoReply, bool infoOk) {
                if (!infoOk)
                    return;
                const QJsonObject info = QJsonDocument::fromJson(infoReply->readAll()).object();
                Candidate *candidate = findCandidate(QStringLiteral("kugou"), hash);
                if (!candidate)
                    return;
                QString cover = info.value(QStringLiteral("album_img")).toString();
                if (cover.isEmpty()) {
                    cover = info.value(QStringLiteral("trans_param")).toObject()
                                .value(QStringLiteral("union_cover")).toString();
                }
                if (!cover.isEmpty()) {
                    cover.replace(QStringLiteral("{size}"), QStringLiteral("400"));
                    candidate->coverUrl = normalizedCoverUrl(cover);
                }
            });
        }
    });
}

void OnlineMetadataService::finalizeSearch(int generation)
{
    if (generation != m_generation)
        return;
    for (Candidate &candidate : m_candidates)
        candidate.score = scoreCandidate(candidate);
    std::stable_sort(m_candidates.begin(), m_candidates.end(),
                     [](const Candidate &a, const Candidate &b) {
        if (a.score != b.score)
            return a.score > b.score;
        if (a.sourceRank != b.sourceRank)
            return a.sourceRank < b.sourceRank;
        return a.sourceOrder < b.sourceOrder;
    });

    QVariantList out;
    out.reserve(m_candidates.size());
    for (const Candidate &candidate : m_candidates) {
        QVariantMap item;
        item.insert(QStringLiteral("source"), candidate.source);
        item.insert(QStringLiteral("sourceName"), candidate.sourceName);
        item.insert(QStringLiteral("id"), candidate.id);
        item.insert(QStringLiteral("title"), candidate.title);
        item.insert(QStringLiteral("artist"), candidate.artist);
        item.insert(QStringLiteral("album"), candidate.album);
        item.insert(QStringLiteral("coverUrl"), candidate.coverUrl);
        item.insert(QStringLiteral("durationSec"), candidate.durationSec);
        item.insert(QStringLiteral("score"), candidate.score);
        out.append(item);
    }
    m_results = out;
    emit resultsChanged();
    if (out.isEmpty()) {
        if (m_failures > 0)
            setStatus(QStringLiteral("未找到匹配结果，部分音乐源请求失败，请检查网络后重试"));
        else
            setStatus(QStringLiteral("未找到匹配结果，可以修改关键词或切换来源"));
    } else {
        setStatus(QStringLiteral("找到 %1 条结果").arg(out.size()));
    }
    if (m_batchAwaitSearch) {
        m_batchAwaitSearch = false;
        QTimer::singleShot(0, this, &OnlineMetadataService::processBatchSearchResult);
    }
}

void OnlineMetadataService::applyToTrack(qint64 trackId, bool independent, qint64 playlistId,
                                         const QVariantMap &choice, const QVariantMap &fields)
{
    if (m_applying) {
        emit notice(QStringLiteral("正在应用上一条检索结果，请稍候"));
        return;
    }
    if (trackId <= 0) {
        emit notice(QStringLiteral("无效的曲目"));
        return;
    }
    const QString source = choice.value(QStringLiteral("source")).toString();
    const QString id = choice.value(QStringLiteral("id")).toString();
    if (source.isEmpty() || id.isEmpty()) {
        emit notice(QStringLiteral("请先选择一条检索结果"));
        return;
    }

    m_wantTitle = fields.value(QStringLiteral("title"), true).toBool();
    m_wantArtist = fields.value(QStringLiteral("artist"), true).toBool();
    m_wantAlbum = fields.value(QStringLiteral("album"), true).toBool();
    m_wantCover = fields.value(QStringLiteral("cover"), true).toBool();
    m_wantLyrics = fields.value(QStringLiteral("lyrics"), true).toBool();
    if (!m_wantTitle && !m_wantArtist && !m_wantAlbum && !m_wantCover && !m_wantLyrics) {
        emit notice(QStringLiteral("请至少选择一个要应用的项目"));
        return;
    }

    m_applyTrackId = trackId;
    m_applyIndependent = independent;
    m_applyPlaylistId = playlistId;
    m_applyTitle = m_wantTitle ? choice.value(QStringLiteral("title")).toString().trimmed() : QString();
    m_applyArtist = m_wantArtist ? choice.value(QStringLiteral("artist")).toString().trimmed() : QString();
    m_applyAlbum = m_wantAlbum ? choice.value(QStringLiteral("album")).toString().trimmed() : QString();
    m_applyCover.clear();
    m_applyCoverMime.clear();
    m_applyLyrics.clear();
    m_applyResultTitle = choice.value(QStringLiteral("title")).toString().trimmed();
    m_applyResultArtist = choice.value(QStringLiteral("artist")).toString().trimmed();
    m_applyLyricSource.clear();
    m_applyLyricOriginal.clear();
    m_applyLyricTranslation.clear();
    m_applyNotes.clear();
    m_applyPending = 0;
    m_applyReplies.clear();
    m_applying = true;
    emit applyingChanged();

    if (m_wantCover) {
        const QString coverUrl = choice.value(QStringLiteral("coverUrl")).toString().trimmed();
        if (coverUrl.isEmpty())
            m_applyNotes.append(QStringLiteral("该结果没有可用封面"));
        else
            requestApplyCover(coverUrl, source);
    }
    if (m_wantLyrics)
        requestApplyLyrics(source, id, m_applyResultTitle, m_applyResultArtist);

    if (m_applyPending == 0)
        finishApply();
}

void OnlineMetadataService::requestApplyCover(const QString &url, const QString &source)
{
    ++m_applyPending;
    QNetworkReply *reply = m_nam.get(makeRequest(QUrl(url), refererForSource(source)));
    m_applyReplies.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        QByteArray bytes;
        if (reply->error() == QNetworkReply::NoError)
            bytes = reply->readAll();
        if (bytes.isEmpty() || bytes.size() > 12 * 1024 * 1024) {
            m_applyNotes.append(QStringLiteral("封面获取失败"));
        } else {
            QImage image;
            if (!image.loadFromData(bytes)) {
                m_applyNotes.append(QStringLiteral("封面图片无法识别"));
            } else {
                m_applyCover = bytes;
                m_applyCoverMime = QMimeDatabase().mimeTypeForData(bytes).name();
            }
        }
        reply->deleteLater();
        finishApplyPart();
    });
}

void OnlineMetadataService::requestApplyLyrics(const QString &source, const QString &id,
                                               const QString &title, const QString &artist)
{
    m_applyResultTitle = title.trimmed();
    m_applyResultArtist = artist.trimmed();
    m_applyLyricSource = source;
    m_applyLyricOriginal.clear();
    m_applyLyricTranslation.clear();

    QUrl url;
    QByteArray referer;
    if (source == QLatin1String("qq")) {
        url = QUrl(QStringLiteral("https://c.y.qq.com/lyric/fcgi-bin/fcg_query_lyric_new.fcg"));
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("g_tk"), QStringLiteral("5381"));
        query.addQueryItem(QStringLiteral("format"), QStringLiteral("json"));
        query.addQueryItem(QStringLiteral("inCharset"), QStringLiteral("utf-8"));
        query.addQueryItem(QStringLiteral("outCharset"), QStringLiteral("utf-8"));
        query.addQueryItem(QStringLiteral("notice"), QStringLiteral("0"));
        query.addQueryItem(QStringLiteral("platform"), QStringLiteral("h5"));
        query.addQueryItem(QStringLiteral("needNewCode"), QStringLiteral("1"));
        query.addQueryItem(QStringLiteral("ct"), QStringLiteral("121"));
        query.addQueryItem(QStringLiteral("cv"), QStringLiteral("0"));
        query.addQueryItem(QStringLiteral("songmid"), id);
        url.setQuery(query);
        referer = QByteArrayLiteral("https://y.qq.com/");
    } else if (source == QLatin1String("netease")) {
        url = QUrl(QStringLiteral("https://music.163.com/api/song/lyric"));
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("id"), id);
        query.addQueryItem(QStringLiteral("lv"), QStringLiteral("-1"));
        query.addQueryItem(QStringLiteral("kv"), QStringLiteral("-1"));
        query.addQueryItem(QStringLiteral("tv"), QStringLiteral("-1"));
        url.setQuery(query);
        referer = QByteArrayLiteral("https://music.163.com/");
    } else if (source == QLatin1String("kugou")) {
        url = QUrl(QStringLiteral("http://m.kugou.com/app/i/krc.php"));
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("cmd"), QStringLiteral("100"));
        query.addQueryItem(QStringLiteral("timelength"), QStringLiteral("999999"));
        query.addQueryItem(QStringLiteral("hash"), id);
        url.setQuery(query);
        referer = QByteArrayLiteral("http://m.kugou.com/");
    } else {
        m_applyNotes.append(QStringLiteral("该来源不支持获取歌词"));
        return;
    }

    ++m_applyPending;
    QNetworkReply *reply = m_nam.get(makeRequest(url, referer));
    m_applyReplies.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, source]() {
        QString lyric;
        QString translation;
        if (reply->error() == QNetworkReply::NoError) {
            const QByteArray data = reply->readAll();
            if (source == QLatin1String("qq")) {
                const QJsonObject root = QJsonDocument::fromJson(data).object();
                const auto decodeField = [&root](const QString &key) {
                    const QByteArray encoded = root.value(key).toString().toLatin1();
                    return encoded.isEmpty() ? QString()
                                             : QString::fromUtf8(QByteArray::fromBase64(encoded));
                };
                lyric = decodeField(QStringLiteral("lyric"));
                translation = decodeField(QStringLiteral("trans"));
            } else if (source == QLatin1String("netease")) {
                const QJsonObject root = QJsonDocument::fromJson(data).object();
                lyric = root.value(QStringLiteral("lrc")).toObject()
                            .value(QStringLiteral("lyric")).toString();
                translation = root.value(QStringLiteral("tlyric")).toObject()
                                  .value(QStringLiteral("lyric")).toString();
            } else if (source == QLatin1String("kugou")) {
                lyric = QString::fromUtf8(data);
            }
        }
        m_applyLyricOriginal = decodeHtmlEntities(lyric).trimmed();
        m_applyLyricTranslation = decodeHtmlEntities(translation).trimmed();
        reply->deleteLater();
        continueLyricsAfterPrimary();
    });
}

void OnlineMetadataService::continueLyricsAfterPrimary()
{
    /* QQ / 酷狗没有返回翻译时，用同一首歌去网易云补一份翻译；
       网易云本身尚未带翻译则说明该曲目没有可用的翻译歌词。 */
    if (m_applyLyricTranslation.isEmpty()
        && m_applyLyricSource != QLatin1String("netease")
        && !m_applyResultTitle.isEmpty()) {
        requestNetEaseTranslationFallback();
        return;
    }
    commitLyricsAndFinish();
}

void OnlineMetadataService::requestNetEaseTranslationFallback()
{
    QString keyword = m_applyResultTitle;
    if (!m_applyResultArtist.isEmpty())
        keyword += QLatin1Char(' ') + m_applyResultArtist;
    keyword = keyword.trimmed();
    if (keyword.isEmpty()) {
        commitLyricsAndFinish();
        return;
    }

    QUrl url(QStringLiteral("https://music.163.com/api/cloudsearch/pc"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("s"), keyword);
    query.addQueryItem(QStringLiteral("type"), QStringLiteral("1"));
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("5"));
    query.addQueryItem(QStringLiteral("offset"), QStringLiteral("0"));
    url.setQuery(query);
    QNetworkReply *reply = m_nam.get(makeRequest(url, QByteArrayLiteral("https://music.163.com/")));
    m_applyReplies.append(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        finishLyricsFallbackSearch(reply);
        reply->deleteLater();
    });
}

void OnlineMetadataService::finishLyricsFallbackSearch(QNetworkReply *reply)
{
    if (reply->error() != QNetworkReply::NoError) {
        commitLyricsAndFinish();
        return;
    }
    const QJsonArray songs = QJsonDocument::fromJson(reply->readAll()).object()
                                 .value(QStringLiteral("result")).toObject()
                                 .value(QStringLiteral("songs")).toArray();
    QString bestId;
    int bestScore = -1;
    int examined = 0;
    for (const QJsonValue &value : songs) {
        if (examined++ >= 6)
            break;
        const QJsonObject song = value.toObject();
        const QString songId = song.value(QStringLiteral("id")).toVariant().toString();
        if (songId.isEmpty())
            continue;
        const int titleScore = matchScore(m_applyResultTitle,
                                          song.value(QStringLiteral("name")).toString());
        if (titleScore == 0)
            continue;
        QStringList artists;
        const QJsonArray ar = song.contains(QStringLiteral("ar"))
                                  ? song.value(QStringLiteral("ar")).toArray()
                                  : song.value(QStringLiteral("artists")).toArray();
        for (const QJsonValue &artist : ar) {
            const QString name = artist.toObject().value(QStringLiteral("name")).toString();
            if (!name.isEmpty())
                artists.append(name);
        }
        const int score = titleScore
                          + artistMatchScore(m_applyResultArtist, artists.join(QStringLiteral(" / ")));
        if (score > bestScore) {
            bestScore = score;
            bestId = songId;
        }
    }
    if (bestId.isEmpty()) {
        commitLyricsAndFinish();
        return;
    }

    QUrl url(QStringLiteral("https://music.163.com/api/song/lyric"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("id"), bestId);
    query.addQueryItem(QStringLiteral("lv"), QStringLiteral("-1"));
    query.addQueryItem(QStringLiteral("kv"), QStringLiteral("-1"));
    query.addQueryItem(QStringLiteral("tv"), QStringLiteral("-1"));
    url.setQuery(query);
    QNetworkReply *lyricReply = m_nam.get(makeRequest(url, QByteArrayLiteral("https://music.163.com/")));
    m_applyReplies.append(lyricReply);
    connect(lyricReply, &QNetworkReply::finished, this, [this, lyricReply]() {
        finishLyricsFallbackLyric(lyricReply);
        lyricReply->deleteLater();
    });
}

void OnlineMetadataService::finishLyricsFallbackLyric(QNetworkReply *reply)
{
    if (reply->error() == QNetworkReply::NoError) {
        const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
        const QString fallbackOriginal = root.value(QStringLiteral("lrc")).toObject()
                                            .value(QStringLiteral("lyric")).toString();
        const QString fallbackTranslation = root.value(QStringLiteral("tlyric")).toObject()
                                                .value(QStringLiteral("lyric")).toString();
        if (m_applyLyricOriginal.isEmpty() && !fallbackOriginal.trimmed().isEmpty())
            m_applyLyricOriginal = decodeHtmlEntities(fallbackOriginal).trimmed();
        if (!fallbackTranslation.trimmed().isEmpty())
            m_applyLyricTranslation = decodeHtmlEntities(fallbackTranslation).trimmed();
    }
    commitLyricsAndFinish();
}

void OnlineMetadataService::commitLyricsAndFinish()
{
    const QString original = decodeHtmlEntities(m_applyLyricOriginal).trimmed();
    QString translation = decodeHtmlEntities(m_applyLyricTranslation).trimmed();
    if (translation == original)
        translation.clear();
    if (!original.isEmpty() && !translation.isEmpty())
        m_applyLyrics = original + QLatin1Char('\n') + translation;
    else if (!original.isEmpty())
        m_applyLyrics = original;
    else
        m_applyLyrics = translation;
    if (m_applyLyrics.trimmed().isEmpty()) {
        m_applyLyrics.clear();
        m_applyNotes.append(QStringLiteral("歌词获取失败"));
    }
    finishApplyPart();
}

void OnlineMetadataService::finishApplyPart()
{
    if (m_applyPending <= 0)
        return;
    --m_applyPending;
    if (m_applyPending == 0)
        finishApply();
}

void OnlineMetadataService::finishApply()
{
    QString error;
    bool ok = false;
    if (m_applyIndependent) {
        ok = m_playlists && m_playlists->applyOnlineMetadata(
            m_applyPlaylistId, m_applyTrackId, m_applyTitle, m_applyArtist, m_applyAlbum,
            m_applyCover, m_applyCoverMime, m_applyLyrics, &error);
    } else {
        ok = m_library && m_library->applyOnlineMetadata(
            m_applyTrackId, m_applyTitle, m_applyArtist, m_applyAlbum,
            m_applyCover, m_applyCoverMime, m_applyLyrics, &error);
    }
    m_applying = false;
    emit applyingChanged();
    if (!ok) {
        if (!m_batchAwaitApply)
            emit notice(error.isEmpty() ? QStringLiteral("应用在线音乐信息失败")
                                        : QStringLiteral("应用在线音乐信息失败：%1").arg(error));
        emit applyFinished(false, m_applyIndependent, m_applyPlaylistId, m_applyTrackId);
        return;
    }

    QStringList parts;
    if (!m_applyTitle.isEmpty())
        parts.append(QStringLiteral("标题"));
    if (!m_applyArtist.isEmpty())
        parts.append(QStringLiteral("艺人"));
    if (!m_applyAlbum.isEmpty())
        parts.append(QStringLiteral("专辑"));
    if (!m_applyCover.isEmpty())
        parts.append(QStringLiteral("封面"));
    if (!m_applyLyrics.isEmpty())
        parts.append(QStringLiteral("歌词"));

    QString message;
    if (parts.isEmpty())
        message = QStringLiteral("没有获取到可应用的内容");
    else
        message = QStringLiteral("已应用在线音乐信息：%1").arg(parts.join(QStringLiteral("、")));
    if (!m_applyNotes.isEmpty())
        message += QStringLiteral("（%1）").arg(m_applyNotes.join(QStringLiteral("；")));
    if (!m_batchAwaitApply)
        emit notice(message);
    const bool anyApplied = !parts.isEmpty();
    if (anyApplied) {
        if (!m_batchAwaitApply && m_batchAwaitManual)
            noteManualBatchApply(m_applyTrackId, parts);
        emit applied(m_applyIndependent, m_applyPlaylistId, m_applyTrackId);
    }
    emit applyFinished(anyApplied, m_applyIndependent, m_applyPlaylistId, m_applyTrackId);
}


QVariantMap OnlineMetadataService::trackInfo(bool independent, qint64 playlistId, qint64 trackId)
{
    if (!independent)
        return m_library ? m_library->trackMeta(trackId) : QVariantMap();
    if (!m_playlists)
        return {};
    IndependentDatabase *idb = m_playlists->independentDatabase(playlistId);
    if (!idb)
        return {};
    const TrackRecord row = idb->track(trackId);
    if (row.id <= 0)
        return {};

    QVariantMap info;
    info.insert(QStringLiteral("id"), row.id);
    info.insert(QStringLiteral("path"), row.path);
    info.insert(QStringLiteral("title"), row.title);
    info.insert(QStringLiteral("artist"), row.artist);
    info.insert(QStringLiteral("album"), row.album);
    info.insert(QStringLiteral("coverPath"), row.coverUrl);
    bool hasCover = false;
    const bool hasLyrics = idb->hasLyrics(trackId);
    if (row.libraryId > 0 && m_library) {
        const QVariantMap lib = m_library->trackMeta(row.libraryId);
        hasCover = lib.value(QStringLiteral("hasCover")).toBool();
    } else {
        hasCover = idb->hasCover(QFileInfo(row.path).fileName());
    }
    info.insert(QStringLiteral("hasCover"), hasCover);
    info.insert(QStringLiteral("hasLyrics"), hasLyrics);
    return info;
}

QVariantMap OnlineMetadataService::batchFieldsFor(const BatchItem &item) const
{
    QVariantMap fields;
    const QStringList keys = {QStringLiteral("title"), QStringLiteral("artist"),
                              QStringLiteral("album"), QStringLiteral("cover"),
                              QStringLiteral("lyrics")};
    if (m_batchMode == QLatin1String("missing")) {
        fields.insert(QStringLiteral("title"), !item.hasTitle);
        fields.insert(QStringLiteral("artist"), !item.hasArtist);
        fields.insert(QStringLiteral("album"), !item.hasAlbum);
        fields.insert(QStringLiteral("cover"), !item.hasCover);
        fields.insert(QStringLiteral("lyrics"), !item.hasLyrics);
    } else if (m_batchMode == QLatin1String("selected")) {
        for (const QString &key : keys)
            fields.insert(key, m_batchInputFields.value(key, false).toBool());
    } else {
        for (const QString &key : keys)
            fields.insert(key, true);
    }
    return fields;
}

void OnlineMetadataService::emitBatchChanged()
{
    QVariantList rows;
    QVector<BatchMetadataModel::Row> modelRows;
    rows.reserve(m_batchItems.size());
    modelRows.reserve(m_batchItems.size());
    for (const BatchItem &item : m_batchItems) {
        QVariantMap row;
        row.insert(QStringLiteral("trackId"), item.trackId);
        row.insert(QStringLiteral("title"), item.title);
        row.insert(QStringLiteral("artist"), item.artist);
        row.insert(QStringLiteral("album"), item.album);
        row.insert(QStringLiteral("status"), item.status);
        row.insert(QStringLiteral("detail"), item.detail);
        rows.append(row);
        BatchMetadataModel::Row modelRow;
        modelRow.trackId = item.trackId;
        modelRow.title = item.title;
        modelRow.artist = item.artist;
        modelRow.album = item.album;
        modelRow.status = item.status;
        modelRow.detail = item.detail;
        modelRows.append(modelRow);
    }
    m_batchRows = rows;
    m_batchModel.syncRows(modelRows);
    emit batchChanged();
}

void OnlineMetadataService::startPlaylistMetadata(bool independent, qint64 playlistId,
                                                  const QString &mode, const QVariantMap &fields,
                                                  const QString &preferredSource)
{
    if (m_batchActive)
        return;
    if (m_applying) {
        emit notice(QStringLiteral("正在应用上一条检索结果，请稍候"));
        return;
    }
    if (!m_playlists || playlistId <= 0 || m_playlists->currentId() != playlistId) {
        emit notice(QStringLiteral("请先打开要处理的歌单"));
        return;
    }
    const QString modeKey = mode.trimmed().toLower();
    if (modeKey != QLatin1String("missing") && modeKey != QLatin1String("selected")
        && modeKey != QLatin1String("all")) {
        emit notice(QStringLiteral("未知的批量处理方式"));
        return;
    }
    if (modeKey == QLatin1String("selected")) {
        const bool any = fields.value(QStringLiteral("title"), false).toBool()
                         || fields.value(QStringLiteral("artist"), false).toBool()
                         || fields.value(QStringLiteral("album"), false).toBool()
                         || fields.value(QStringLiteral("cover"), false).toBool()
                         || fields.value(QStringLiteral("lyrics"), false).toBool();
        if (!any) {
            emit notice(QStringLiteral("请至少选择一个要覆盖的项目"));
            return;
        }
    }

    const QVector<TrackRecord> tracks = m_playlists->currentTracks();
    if (tracks.isEmpty()) {
        emit notice(QStringLiteral("这个歌单还没有曲目"));
        return;
    }

    m_batchIndependent = independent;
    m_batchPlaylistId = playlistId;
    m_batchMode = modeKey;
    QString preferred = preferredSource.trimmed().toLower();
    if (preferred.isEmpty() || preferred == QLatin1String("all"))
        preferred = QStringLiteral("all");
    else if (preferred != QLatin1String("qq") && preferred != QLatin1String("netease")
             && preferred != QLatin1String("kugou"))
        preferred = QStringLiteral("all");
    m_batchPreferredSource = preferred;
    m_batchInputFields = fields;
    m_batchItems.clear();
    m_batchRows.clear();
    m_batchModel.clearRows();
    m_batchIndex = -1;
    m_batchDoneCount = 0;
    m_batchCancelRequested = false;
    m_batchAwaitSearch = false;
    m_batchAwaitApply = false;
    m_batchPaused = false;
    m_batchPauseRequested = false;
    m_batchAwaitManual = false;

    for (const TrackRecord &track : tracks) {
        const QVariantMap info = trackInfo(independent, playlistId, track.id);
        BatchItem item;
        item.trackId = track.id;
        item.title = info.value(QStringLiteral("title")).toString().trimmed();
        if (item.title.isEmpty())
            item.title = QFileInfo(track.path).completeBaseName();
        item.artist = info.value(QStringLiteral("artist")).toString().trimmed();
        item.album = info.value(QStringLiteral("album")).toString().trimmed();
        item.coverUrl = info.value(QStringLiteral("coverPath")).toString();
        item.hasTitle = !info.value(QStringLiteral("title")).toString().trimmed().isEmpty();
        item.hasArtist = !item.artist.isEmpty();
        item.hasAlbum = !item.album.isEmpty();
        item.hasCover = info.value(QStringLiteral("hasCover")).toBool();
        item.hasLyrics = info.value(QStringLiteral("hasLyrics")).toBool();
        item.status = QStringLiteral("等待");
        m_batchItems.append(item);
    }

    m_batchActive = true;
    m_batchIndex = 0;
    m_batchStatus = QStringLiteral("准备检索…");
    emitBatchChanged();
    QTimer::singleShot(0, this, &OnlineMetadataService::advanceBatch);
}

void OnlineMetadataService::advanceBatch()
{
    if (!m_batchActive)
        return;
    if (m_batchCancelRequested) {
        finishBatch(true);
        return;
    }
    if (m_batchPaused || m_batchPauseRequested)
        return;
    while (m_batchIndex >= 0 && m_batchIndex < m_batchItems.size()) {
        BatchItem &item = m_batchItems[m_batchIndex];
        /* 暂停期间可能已经用单曲检索手工处理过这一行，恢复后不再覆盖。 */
        if (item.handled) {
            ++m_batchIndex;
            continue;
        }
        const QVariantMap fields = batchFieldsFor(item);
        const bool any = fields.value(QStringLiteral("title"), false).toBool()
                         || fields.value(QStringLiteral("artist"), false).toBool()
                         || fields.value(QStringLiteral("album"), false).toBool()
                         || fields.value(QStringLiteral("cover"), false).toBool()
                         || fields.value(QStringLiteral("lyrics"), false).toBool();
        if (!any) {
            item.status = QStringLiteral("跳过");
            item.detail = m_batchMode == QLatin1String("missing")
                              ? QStringLiteral("已有资料完整")
                              : QStringLiteral("没有选择要覆盖的项目");
            item.handled = true;
            item.outcome = BatchItem::Skipped;
            ++m_batchDoneCount;
            ++m_batchIndex;
            emitBatchChanged();
            continue;
        }
        if (item.title.trimmed().isEmpty()) {
            item.status = QStringLiteral("跳过");
            item.detail = QStringLiteral("缺少检索关键词");
            item.handled = true;
            item.outcome = BatchItem::Skipped;
            ++m_batchDoneCount;
            ++m_batchIndex;
            emitBatchChanged();
            continue;
        }
        item.fields = fields;
        item.status = QStringLiteral("检索中");
        item.detail = QStringLiteral("正在搜索匹配曲目…");
        item.outcome = BatchItem::Running;
        m_batchStatus = QStringLiteral("正在处理 %1 / %2：%3")
                            .arg(m_batchIndex + 1)
                            .arg(m_batchItems.size())
                            .arg(item.title);
        emitBatchChanged();
        QString keyword = item.title;
        if (!item.artist.isEmpty())
            keyword += QLatin1Char(' ') + item.artist;
        m_batchAwaitSearch = true;
        search(keyword, QStringLiteral("all"), item.title, item.artist, item.album);
        return;
    }
    finishBatch(false);
}

void OnlineMetadataService::processBatchSearchResult()
{
    if (!m_batchActive)
        return;
    if (m_batchPaused || m_batchPauseRequested)
        return;
    if (m_batchCancelRequested) {
        finishBatch(true);
        return;
    }
    if (m_batchIndex < 0 || m_batchIndex >= m_batchItems.size()) {
        finishBatch(false);
        return;
    }
    BatchItem &item = m_batchItems[m_batchIndex];

    const Candidate *best = nullptr;
    const bool preferSource = !m_batchPreferredSource.isEmpty()
                              && m_batchPreferredSource != QLatin1String("all");
    /* 先在优先平台里找可信匹配；该平台没有结果或全部不可信时再回退其他来源。 */
    for (int pass = 0; pass < (preferSource ? 2 : 1) && !best; ++pass) {
        for (const Candidate &candidate : m_candidates) {
            if (preferSource) {
                const bool preferred = candidate.source == m_batchPreferredSource;
                if ((pass == 0 && !preferred) || (pass == 1 && preferred))
                    continue;
            }
            if (matchScore(item.title, candidate.title) == 0)
                continue;
            if (!item.artist.isEmpty() && artistMatchScore(item.artist, candidate.artist) == 0)
                continue;
            best = &candidate;
            break;
        }
    }
    if (!best) {
        item.status = QStringLiteral("未匹配");
        item.detail = QStringLiteral("未找到可信匹配，可点击右侧“单独检索”手动查找");
        item.handled = true;
        item.outcome = BatchItem::Unmatched;
        ++m_batchDoneCount;
        ++m_batchIndex;
        emitBatchChanged();
        QTimer::singleShot(0, this, &OnlineMetadataService::advanceBatch);
        return;
    }

    QVariantMap choice;
    choice.insert(QStringLiteral("source"), best->source);
    choice.insert(QStringLiteral("sourceName"), best->sourceName);
    choice.insert(QStringLiteral("id"), best->id);
    choice.insert(QStringLiteral("title"), best->title);
    choice.insert(QStringLiteral("artist"), best->artist);
    choice.insert(QStringLiteral("album"), best->album);
    choice.insert(QStringLiteral("coverUrl"), best->coverUrl);
    choice.insert(QStringLiteral("durationSec"), best->durationSec);

    item.status = QStringLiteral("应用中");
    item.detail = best->sourceName + QStringLiteral(" · ") + best->title
                  + (best->artist.isEmpty() ? QString() : QStringLiteral(" - ") + best->artist);
    m_batchStatus = QStringLiteral("正在写入 %1 / %2：%3")
                        .arg(m_batchIndex + 1)
                        .arg(m_batchItems.size())
                        .arg(item.title);
    emitBatchChanged();
    m_batchAwaitApply = true;
    applyToTrack(item.trackId, m_batchIndependent, m_batchPlaylistId, choice, item.fields);
}

void OnlineMetadataService::onBatchApplyFinished(bool success)
{
    if (!m_batchActive || !m_batchAwaitApply)
        return;
    m_batchAwaitApply = false;
    if (m_batchIndex < 0 || m_batchIndex >= m_batchItems.size())
        return;
    BatchItem &item = m_batchItems[m_batchIndex];
    if (success) {
        if (m_batchMode == QLatin1String("missing"))
            item.status = QStringLiteral("已补全");
        else if (m_batchMode == QLatin1String("selected"))
            item.status = QStringLiteral("已覆盖指定项");
        else
            item.status = QStringLiteral("已全部覆盖");
    } else {
        item.status = QStringLiteral("应用失败");
    }
    item.handled = true;
    item.outcome = success ? BatchItem::Applied : BatchItem::Failed;
    ++m_batchDoneCount;
    ++m_batchIndex;
    emitBatchChanged();
    if (m_batchCancelRequested) {
        finishBatch(true);
        return;
    }
    if (m_batchPauseRequested) {
        m_batchPauseRequested = false;
        m_batchPaused = true;
        m_batchStatus = QStringLiteral("批量任务已暂停，关闭单曲检索后继续");
        emitBatchChanged();
        return;
    }
    QTimer::singleShot(0, this, &OnlineMetadataService::advanceBatch);
}

void OnlineMetadataService::noteManualBatchApply(qint64 trackId, const QStringList &parts)
{
    if (parts.isEmpty())
        return;
    for (BatchItem &item : m_batchItems) {
        if (item.trackId != trackId)
            continue;
        if (!item.handled && m_batchActive) {
            item.handled = true;
            ++m_batchDoneCount;
        }
        item.status = QStringLiteral("已手动处理");
        item.detail = QStringLiteral("单曲检索已更新：%1").arg(parts.join(QStringLiteral("、")));
        item.outcome = BatchItem::Manual;
        emitBatchChanged();
        return;
    }
}

bool OnlineMetadataService::pausePlaylistMetadata()
{
    if (!m_batchActive) {
        m_batchAwaitManual = !m_batchItems.isEmpty();
        return true;
    }
    if (m_batchPaused) {
        m_batchAwaitManual = true;
        return true;
    }
    m_batchAwaitManual = true;
    if (m_applying) {
        /* 正在写回当前曲目时不能中断，标记一下，写完就停。 */
        m_batchPauseRequested = true;
        m_batchStatus = QStringLiteral("等待当前曲目写入完成后暂停…");
        emitBatchChanged();
        return true;
    }
    if (m_batchAwaitSearch || m_pending > 0) {
        reset();
        m_batchAwaitSearch = false;
    }
    m_batchPauseRequested = false;
    m_batchPaused = true;
    if (m_batchIndex >= 0 && m_batchIndex < m_batchItems.size()) {
        BatchItem &item = m_batchItems[m_batchIndex];
        if (!item.handled) {
            item.status = QStringLiteral("等待");
            item.detail = QStringLiteral("已暂停，关闭单曲检索后继续");
            item.outcome = BatchItem::Pending;
        }
    }
    m_batchStatus = QStringLiteral("批量任务已暂停，关闭单曲检索后继续");
    emitBatchChanged();
    return true;
}

void OnlineMetadataService::resumePlaylistMetadata()
{
    m_batchAwaitManual = false;
    if (!m_batchActive)
        return;
    m_batchPauseRequested = false;
    if (!m_batchPaused)
        return;
    m_batchPaused = false;
    m_batchStatus = QStringLiteral("正在继续批量处理…");
    emitBatchChanged();
    QTimer::singleShot(0, this, &OnlineMetadataService::advanceBatch);
}

void OnlineMetadataService::cancelPlaylistMetadata()
{
    if (!m_batchActive)
        return;
    m_batchCancelRequested = true;
    m_batchPauseRequested = false;
    if (m_applying) {
        m_batchStatus = QStringLiteral("正在取消，等待当前曲目写入完成…");
        emitBatchChanged();
        return;
    }
    if (m_pending > 0)
        reset();
    m_batchAwaitSearch = false;
    finishBatch(true);
}

void OnlineMetadataService::resetBatch()
{
    if (m_batchActive) {
        cancelPlaylistMetadata();
        return;
    }
    m_batchItems.clear();
    m_batchRows.clear();
    m_batchModel.clearRows();
    m_batchStatus.clear();
    m_batchDoneCount = 0;
    m_batchIndex = -1;
    emit batchChanged();
}

void OnlineMetadataService::finishBatch(bool cancelled)
{
    if (!m_batchActive)
        return;
    m_batchActive = false;
    m_batchAwaitSearch = false;
    m_batchAwaitApply = false;
    m_batchCancelRequested = false;
    m_batchPaused = false;
    m_batchPauseRequested = false;
    m_batchAwaitManual = false;
    if (cancelled) {
        for (int i = qMax(0, m_batchIndex); i < m_batchItems.size(); ++i) {
            if (m_batchItems[i].status == QLatin1String("等待")
                || m_batchItems[i].status == QLatin1String("检索中")) {
                m_batchItems[i].status = QStringLiteral("已取消");
                m_batchItems[i].detail.clear();
                m_batchItems[i].outcome = BatchItem::Cancelled;
            }
        }
        m_batchStatus = QStringLiteral("任务已取消，已处理 %1 / %2 首")
                            .arg(m_batchDoneCount)
                            .arg(m_batchItems.size());
    } else {
        int applied = 0;
        int skipped = 0;
        int unmatched = 0;
        int failed = 0;
        for (const BatchItem &item : m_batchItems) {
            switch (item.outcome) {
            case BatchItem::Applied:
            case BatchItem::Manual:
                ++applied;
                break;
            case BatchItem::Skipped:
                ++skipped;
                break;
            case BatchItem::Unmatched:
                ++unmatched;
                break;
            case BatchItem::Failed:
            default:
                /* 正常结束时仍未落到成功/跳过/未匹配的条目也归入失败，不能从统计里消失。 */
                ++failed;
                break;
            }
        }
        m_batchStatus = QStringLiteral("已完成：%1 首已处理，%2 首跳过，%3 首未匹配，%4 首失败")
                            .arg(applied).arg(skipped).arg(unmatched).arg(failed);
    }
    emitBatchChanged();
    emit notice(m_batchStatus);
}
