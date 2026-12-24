#include "MediaProbe.h"

#include <QHash>

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/dict.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
}

namespace {

QString dictValue(AVDictionary *dict, const char *key)
{
    if (!dict)
        return {};
    AVDictionaryEntry *e = av_dict_get(dict, key, nullptr, AV_DICT_IGNORE_SUFFIX);
    return e ? QString::fromUtf8(e->value) : QString();
}

/* 定位首个音频包的字节偏移：这一位置已经越过容器前部的标签区 */
qint64 firstAudioPacketOffset(AVFormatContext *fmt, int audioStreamIndex)
{
    AVPacket *pkt = av_packet_alloc();
    if (!pkt)
        return -1;

    qint64 offset = -1;
    while (av_read_frame(fmt, pkt) >= 0) {
        if (pkt->stream_index == audioStreamIndex && pkt->pos >= 0) {
            offset = pkt->pos;
            av_packet_unref(pkt);
            break;
        }
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);

    /* 复位，供后续再次读取（探测阶段此处之后不再读包，复位更稳妥） */
    av_seek_frame(fmt, -1, 0, AVSEEK_FLAG_BACKWARD);
    return offset;
}

/* 依据图片魔数判断扩展名，不依赖容器声明 */
QString guessImageExtension(const uint8_t *data, int size)
{
    if (!data || size < 4)
        return QStringLiteral("jpg");
    if (data[0] == 0xFF && data[1] == 0xD8)
        return QStringLiteral("jpg");
    if (data[0] == 0x89 && data[1] == 0x50 && data[2] == 0x4E && data[3] == 0x47)
        return QStringLiteral("png");
    if (data[0] == 0x42 && data[1] == 0x4D)
        return QStringLiteral("bmp");
    if (data[0] == 0x47 && data[1] == 0x49 && data[2] == 0x46)
        return QStringLiteral("gif");
    if (data[4] == 0x66 && data[5] == 0x74 && data[6] == 0x79 && data[7] == 0x70)
        return QStringLiteral("heic");
    return QStringLiteral("jpg");
}

/*! 容器的对外名称。

    FFmpeg 的 iformat 名可能是 "mov,mp4,m4a,3gp,3g2,mj2" 这种同族一串，
    直接显示没法看。这里取同族里最常被用户提起的那个，保持小写。
    这属于 FFmpeg 这一族格式的内部常识，放在这里，主程序不必知道。 */
QString containerLabel(const AVInputFormat *iformat)
{
    if (!iformat || !iformat->name)
        return {};

    const QString first = QString::fromLatin1(iformat->name)
                              .section(QLatin1Char(','), 0, 0);

    static const QHash<QString, QString> alias = {
        { QStringLiteral("mov"), QStringLiteral("mp4") },
        { QStringLiteral("matroska"), QStringLiteral("mkv") },
        { QStringLiteral("asf"), QStringLiteral("wma") },
    };
    return alias.value(first, first);
}

/* USLT 帧的载荷前部是语言码与内容描述，两者都以空字符分隔，正文在最后一个分隔符之后 */
QString cleanLyricPayload(const QString &raw)
{
    const int sep = raw.lastIndexOf(QLatin1Char('\0'));
    return (sep >= 0 ? raw.mid(sep + 1) : raw).trimmed();
}

/*! 内嵌歌词的标签名随容器而异：ID3v2 是 USLT，Vorbis comment 用 LYRICS /
    UNSYNCEDLYRICS，APE 用 Lyrics；同一份文件里也可能出现 lyrics-eng 这类带语言
    后缀的变体。因此按键名归一化后匹配，而不是逐个硬编码。 */
QString dictLyrics(AVDictionary *dict)
{
    if (!dict)
        return {};

    static const QStringList exact = {
        QStringLiteral("lyrics"),
        QStringLiteral("unsyncedlyrics"),
        QStringLiteral("uslt"),
        QStringLiteral("synchronisedlyrics"),
        QStringLiteral("synchronizedlyrics"),
    };

    QString prefixed;
    const AVDictionaryEntry *entry = nullptr;
#if LIBAVUTIL_VERSION_INT >= AV_VERSION_INT(58, 29, 100)
    while ((entry = av_dict_iterate(dict, entry)) != nullptr) {
#else
    while ((entry = av_dict_get(dict, "", entry, AV_DICT_IGNORE_SUFFIX)) != nullptr) {
#endif
        if (!entry->value || !*entry->value)
            continue;

        QString key = QString::fromUtf8(entry->key).toLower();
        key.remove(QLatin1Char('-'));
        key.remove(QLatin1Char('_'));
        key.remove(QLatin1Char(' '));

        const QString text = cleanLyricPayload(QString::fromUtf8(entry->value));
        if (text.isEmpty())
            continue;
        if (exact.contains(key))
            return text;
        if (prefixed.isEmpty() && key.startsWith(QLatin1String("lyrics")))
            prefixed = text;
    }
    return prefixed;
}

} // namespace

QString MediaProbe::ffmpegErrorString(int err)
{
    char buf[AV_ERROR_MAX_STRING_SIZE] = {0};
    av_strerror(err, buf, sizeof(buf));
    return QString::fromUtf8(buf);
}

bool MediaProbe::probe(const QString &filePath, AudioMetadata &out, QString *error)
{
    /* 无论成败都不给调用方留上一次的结果 */
    out.clear();

    const QByteArray nativePath = filePath.toUtf8();

    AVFormatContext *fmt = nullptr;
    int ret = avformat_open_input(&fmt, nativePath.constData(), nullptr, nullptr);
    if (ret < 0) {
        if (error)
            *error = QStringLiteral("无法打开文件: %1").arg(ffmpegErrorString(ret));
        return false;
    }

    /* 这里只读取音频元数据；禁止探测阶段打开视频解码器。 */
    for (unsigned i = 0; i < fmt->nb_streams; ++i) {
        AVStream *stream = fmt->streams[i];
        if (!stream->codecpar
            || (stream->codecpar->codec_type != AVMEDIA_TYPE_AUDIO
                && !(stream->disposition & AV_DISPOSITION_ATTACHED_PIC)))
            stream->discard = AVDISCARD_ALL;
    }

    if (avformat_find_stream_info(fmt, nullptr) < 0) {
        if (error)
            *error = QStringLiteral("无法读取流信息");
        avformat_close_input(&fmt);
        return false;
    }

    const int audioIndex = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (audioIndex < 0) {
        if (error)
            *error = QStringLiteral("文件中没有音频流");
        avformat_close_input(&fmt);
        return false;
    }

    /* 容器由文件头决定，不依赖后缀 */
    out.container = containerLabel(fmt->iformat);

    AVStream *stream = fmt->streams[audioIndex];
    AVCodecParameters *par = stream->codecpar;

    out.codec = QString::fromLatin1(avcodec_get_name(par->codec_id));
    out.sampleRate = par->sample_rate;
    out.channels = par->ch_layout.nb_channels;

    int depth = par->bits_per_raw_sample;
    if (depth <= 0)
        depth = par->bits_per_coded_sample;
    if (depth <= 0)
        depth = av_get_bits_per_sample(par->codec_id);
    out.bitDepth = depth > 0 ? depth : 0;

    if (fmt->duration > 0) {
        out.durationMs = fmt->duration / (AV_TIME_BASE / 1000);
    } else if (stream->duration > 0) {
        out.durationMs = static_cast<qint64>(stream->duration * av_q2d(stream->time_base) * 1000.0);
    }

    /* 标签：容器级优先，其次流级。容器里没有的字段就留空，不猜。 */
    out.title = dictValue(fmt->metadata, "title");
    out.artist = dictValue(fmt->metadata, "artist");
    out.album = dictValue(fmt->metadata, "album");
    if (out.title.isEmpty())
        out.title = dictValue(stream->metadata, "title");
    if (out.artist.isEmpty())
        out.artist = dictValue(stream->metadata, "artist");
    if (out.album.isEmpty())
        out.album = dictValue(stream->metadata, "album");

    /* 内嵌歌词：容器级优先，其次流级 */
    out.lyrics = dictLyrics(fmt->metadata);
    if (out.lyrics.isEmpty())
        out.lyrics = dictLyrics(stream->metadata);

    /* 内嵌封面：MP3 的 APIC / FLAC 的 PICTURE / MP4 的 covr 都会以 attached_pic 流呈现 */
    for (unsigned i = 0; i < fmt->nb_streams; ++i) {
        const AVStream *st = fmt->streams[i];
        if (!(st->disposition & AV_DISPOSITION_ATTACHED_PIC))
            continue;
        if (st->attached_pic.size > 0 && st->attached_pic.data) {
            out.coverData = QByteArray(reinterpret_cast<const char *>(st->attached_pic.data),
                                       st->attached_pic.size);
            out.coverExtension = guessImageExtension(st->attached_pic.data, st->attached_pic.size);
            break;
        }
    }

    /* 音频数据的起点交给宿主，哈希怎么算由宿主决定 */
    const qint64 start = firstAudioPacketOffset(fmt, audioIndex);
    out.audioDataOffset = start > 0 ? start : 0;

    avformat_close_input(&fmt);
    return true;
}

qint64 MediaProbe::rawAudioBytes(const QString &filePath)
{
    /* 与 probe 用同一种编码：UTF-8。Windows 上 QFile::encodeName 给的是
       本地 8 位编码，FFmpeg 认不出来，中文路径会直接打不开。 */
    const QByteArray native = filePath.toUtf8();

    AVFormatContext *fmt = nullptr;
    if (avformat_open_input(&fmt, native.constData(), nullptr, nullptr) < 0)
        return -1;

    for (unsigned i = 0; i < fmt->nb_streams; ++i) {
        AVStream *stream = fmt->streams[i];
        if (!stream->codecpar
            || (stream->codecpar->codec_type != AVMEDIA_TYPE_AUDIO
                && !(stream->disposition & AV_DISPOSITION_ATTACHED_PIC)))
            stream->discard = AVDISCARD_ALL;
    }

    if (avformat_find_stream_info(fmt, nullptr) < 0) {
        avformat_close_input(&fmt);
        return -1;
    }

    const int audio = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (audio < 0) {
        avformat_close_input(&fmt);
        return -1;
    }

    qint64 total = 0;
    AVPacket *pkt = av_packet_alloc();
    if (!pkt) {
        avformat_close_input(&fmt);
        return -1;
    }

    while (av_read_frame(fmt, pkt) >= 0) {
        if (pkt->stream_index == audio)
            total += pkt->size;
        av_packet_unref(pkt);
    }

    av_packet_free(&pkt);
    avformat_close_input(&fmt);
    return total > 0 ? total : -1;
}
