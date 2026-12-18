#pragma once

#include "library/LibraryDatabase.h"

#include <QJsonDocument>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

/*! 导入冲突比对：当前音乐库已有曲目 vs 即将导入的同一首曲目（按内容哈希认定相同）。

    元数据包包含标题、作者、专辑、容器/编码、技术规格、扩展信息、封面和歌词；
    只有真正不同的字段才会列入比对结果。用户选择“使用导入”时整包采用导入值，
    “保留当前”时整包保持不动。 */
namespace MetadataDiff {

inline QString displayText(const QString &text)
{
    return text.isEmpty() ? QStringLiteral("（空）") : text;
}

inline QString bytesText(const QByteArray &data, const QString &extra = {})
{
    if (data.isEmpty())
        return QStringLiteral("无");
    const double kb = double(data.size()) / 1024.0;
    return QStringLiteral("有（%1 KB%2）").arg(kb, 0, 'f', 1)
        .arg(extra.isEmpty() ? QString() : QStringLiteral("，") + extra);
}

inline QString lyricsText(const QString &content, const QString &format)
{
    if (content.isEmpty())
        return QStringLiteral("无");
    return format.isEmpty() ? QStringLiteral("有（%1 字）").arg(content.size())
                            : QStringLiteral("有（%1 字，%2）").arg(content.size()).arg(format);
}

inline QString extraText(const QJsonObject &obj)
{
    if (obj.isEmpty())
        return QStringLiteral("（空）");
    return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

inline QVariantList diffRows(const TrackRecord &cur,
                             const QByteArray &curCover, const QString &curCoverMime,
                             const QString &curLyricsFormat, const QString &curLyrics,
                             const TrackRecord &imp,
                             const QByteArray &impCover, const QString &impCoverMime,
                             const QString &impLyricsFormat, const QString &impLyrics,
                             bool *different = nullptr)
{
    QVariantList rows;
    auto add = [&rows](const QString &label, const QString &current, const QString &imported) {
        QVariantMap row;
        row.insert(QStringLiteral("label"), label);
        row.insert(QStringLiteral("current"), current);
        row.insert(QStringLiteral("imported"), imported);
        rows.append(row);
    };
    auto addText = [&](const QString &label, const QString &a, const QString &b) {
        if (a != b)
            add(label, displayText(a), displayText(b));
    };

    addText(QStringLiteral("标题"), cur.title, imp.title);
    addText(QStringLiteral("作者"), cur.artist, imp.artist);
    addText(QStringLiteral("专辑"), cur.album, imp.album);
    addText(QStringLiteral("容器"), cur.container, imp.container);
    addText(QStringLiteral("编码"), cur.codec, imp.codec);

    if (cur.durationMs != imp.durationMs)
        add(QStringLiteral("时长"),
            QStringLiteral("%1 秒").arg(cur.durationMs / 1000.0, 0, 'f', 2),
            QStringLiteral("%1 秒").arg(imp.durationMs / 1000.0, 0, 'f', 2));
    if (cur.sampleRate != imp.sampleRate)
        add(QStringLiteral("采样率"), QStringLiteral("%1 Hz").arg(cur.sampleRate),
            QStringLiteral("%1 Hz").arg(imp.sampleRate));
    if (cur.channels != imp.channels)
        add(QStringLiteral("声道"), QString::number(cur.channels), QString::number(imp.channels));
    if (cur.bitDepth != imp.bitDepth)
        add(QStringLiteral("位深"), QStringLiteral("%1 bit").arg(cur.bitDepth),
            QStringLiteral("%1 bit").arg(imp.bitDepth));

    if (extraText(cur.extra) != extraText(imp.extra))
        add(QStringLiteral("扩展信息"), extraText(cur.extra), extraText(imp.extra));

    if (curCover != impCover)
        add(QStringLiteral("封面"), bytesText(curCover, curCoverMime), bytesText(impCover, impCoverMime));
    if (curLyrics != impLyrics)
        add(QStringLiteral("歌词"), lyricsText(curLyrics, curLyricsFormat),
            lyricsText(impLyrics, impLyricsFormat));

    if (different)
        *different = !rows.isEmpty();
    return rows;
}

} // namespace MetadataDiff
