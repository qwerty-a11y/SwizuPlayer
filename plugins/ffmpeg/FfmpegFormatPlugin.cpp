/* 通用格式插件：FFmpeg 能开的容器都归它，因此作为兜底登记。

   它与外部 DLL 插件实现的是同一张 SwizuFormatPlugin 表，走完全相同的路由，
   宿主并不区分「内置」与「外来」。 */

#include "../SwizuFormatPlugin.h"
#include "FfmpegDecoder.h"
#include "MediaProbe.h"

#include <QByteArray>
#include <QFile>
#include <QString>
#include <QVector>

#include <cstring>

namespace {

struct FfmpegHandle {
    FfmpegDecoder decoder;

    /*! 输出帧的持有者。

        平面指针要交给调用方，生命周期必须覆盖到下一次读取。放在栈上时
        函数一返回内存就还给了分配器，调用方拷到的是已经回收的内容——
        表现是大部分帧碰巧还对，少数整段变成别的数据。 */
    AudioFrame frame;
};

FfmpegHandle *handleOf(SwizuDecoder *dec)
{
    return static_cast<FfmpegHandle *>(static_cast<void *>(dec));
}

void writeError(char *errBuf, int32_t errBufLen, const QString &message)
{
    if (!errBuf || errBufLen <= 0)
        return;
    const QByteArray utf8 = message.toUtf8();
    const int n = qMin(int(errBufLen) - 1, int(utf8.size()));
    std::memcpy(errBuf, utf8.constData(), size_t(n));
    errBuf[n] = '\0';
}

/*! 探测结果的字符串字段需要活到本次调用结束之后，用线程局部存储兜住 */
struct ProbeStrings {
    QByteArray container, codec, title, artist, album, lyrics, coverExtension;
    QByteArray cover;
};
thread_local ProbeStrings g_probe;

int SWIZU_CALL probeImpl(const char *pathUtf8, SwizuMediaInfo *info)
{
    if (!pathUtf8)
        return 0;

    AudioMetadata mi;
    if (!MediaProbe::probe(QString::fromUtf8(pathUtf8), mi))
        return 0;

    if (info) {
        g_probe.container = mi.container.toUtf8();
        g_probe.codec = mi.codec.toUtf8();
        g_probe.title = mi.title.toUtf8();
        g_probe.artist = mi.artist.toUtf8();
        g_probe.album = mi.album.toUtf8();
        g_probe.lyrics = mi.lyrics.toUtf8();
        g_probe.cover = mi.coverData;
        g_probe.coverExtension = mi.coverExtension.toUtf8();

        info->container = g_probe.container.constData();
        info->codec = g_probe.codec.constData();
        info->title = g_probe.title.isEmpty() ? nullptr : g_probe.title.constData();
        info->artist = g_probe.artist.isEmpty() ? nullptr : g_probe.artist.constData();
        info->album = g_probe.album.isEmpty() ? nullptr : g_probe.album.constData();
        info->durationMs = mi.durationMs;
        info->sampleRate = mi.sampleRate;
        info->channels = mi.channels;
        info->bitDepth = mi.bitDepth;

        info->lyrics = g_probe.lyrics.isEmpty() ? nullptr : g_probe.lyrics.constData();
        info->coverData = g_probe.cover.isEmpty()
                              ? nullptr
                              : reinterpret_cast<const uint8_t *>(g_probe.cover.constData());
        info->coverSize = int32_t(g_probe.cover.size());
        info->coverExtension = g_probe.coverExtension.isEmpty()
                                   ? nullptr
                                   : g_probe.coverExtension.constData();
        info->audioDataOffset = mi.audioDataOffset;
    }
    return 1;
}

SwizuDecoder *SWIZU_CALL openImpl(const char *pathUtf8, uint32_t flags,
                                  char *errBuf, int32_t errBufLen)
{
    Q_UNUSED(flags)   // 通用格式没有离线缓存

    if (!pathUtf8) {
        writeError(errBuf, errBufLen, QStringLiteral("路径为空"));
        return nullptr;
    }

    auto *handle = new FfmpegHandle();
    QString error;
    if (!handle->decoder.open(QString::fromUtf8(pathUtf8), &error)) {
        delete handle;
        writeError(errBuf, errBufLen, error);
        return nullptr;
    }
    return static_cast<SwizuDecoder *>(static_cast<void *>(handle));
}

int SWIZU_CALL readFrameImpl(SwizuDecoder *dec, SwizuFrame *out)
{
    if (!dec || !out)
        return -1;

    FfmpegHandle *handle = handleOf(dec);
    AudioFrame &frame = handle->frame;
    if (!handle->decoder.readFrame(frame))
        return 0;

    out->planeCount = qMin(frame.planes.size(), int(SWIZU_MAX_PLANES));
    for (int i = 0; i < out->planeCount; ++i)
        out->planes[i] = reinterpret_cast<const uint8_t *>(frame.planes.at(i).constData());
    out->samples = frame.samples;
    out->sampleRate = frame.sampleRate;
    out->channels = frame.channels;

    switch (frame.format) {
    case SampleFormat::U8:  out->sampleFormat = SWIZU_FMT_U8;  break;
    case SampleFormat::S16: out->sampleFormat = SWIZU_FMT_S16; break;
    case SampleFormat::S32: out->sampleFormat = SWIZU_FMT_S32; break;
    case SampleFormat::F32: out->sampleFormat = SWIZU_FMT_F32; break;
    case SampleFormat::F64: out->sampleFormat = SWIZU_FMT_F64; break;
    default:                out->sampleFormat = SWIZU_FMT_UNKNOWN; break;
    }
    return 1;
}

int SWIZU_CALL seekImpl(SwizuDecoder *dec, int64_t positionMs)
{
    if (!dec)
        return 0;
    return handleOf(dec)->decoder.seek(positionMs) ? 1 : 0;
}

void SWIZU_CALL closeImpl(SwizuDecoder *dec)
{
    delete handleOf(dec);
}

/* ---- 属性窗口 ----

   由本插件决定这个文件该显示哪些项。不适用的不出现：
   MP3 的位流里没有「每个采样多少位」，就没有位深这一行。 */

/* 属性值暂存。插件负责生命周期，下次调用之前一直有效 */
struct PropertyScratch {
    QVector<QByteArray> labels;
    QVector<QByteArray> values;
    QVector<SwizuProperty> items;
};

thread_local PropertyScratch g_props;

void addProp(const QString &label, const QString &value)
{
    if (value.isEmpty())
        return;
    g_props.labels.append(label.toUtf8());
    g_props.values.append(value.toUtf8());
}

int SWIZU_CALL propertiesImpl(const char *pathUtf8, SwizuProperties *out)
{
    if (!out)
        return 0;

    out->items = nullptr;
    out->count = 0;
    if (!pathUtf8)
        return 1;

    const QString path = QString::fromUtf8(pathUtf8);

    AudioMetadata mi;
    if (!MediaProbe::probe(path, mi))
        return 1;

    g_props.labels.clear();
    g_props.values.clear();
    g_props.items.clear();

    /* 音频格式在前，规格在后，最后是码率——同一类信息放在一起看 */
    if (!mi.codec.isEmpty())
        addProp(QStringLiteral("编码"), mi.codec);
    if (!mi.container.isEmpty())
        addProp(QStringLiteral("容器"), mi.container);

    if (mi.sampleRate > 0) {
        addProp(QStringLiteral("采样率"),
                QString::number(mi.sampleRate / 1000.0, 'f', 1) + QStringLiteral(" kHz"));
    }
    if (mi.bitDepth > 0)
        addProp(QStringLiteral("位深"), QStringLiteral("%1 bit").arg(mi.bitDepth));
    if (mi.channels > 0) {
        addProp(QStringLiteral("声道"),
                mi.channels == 1 ? QStringLiteral("单声道")
                                 : (mi.channels == 2 ? QStringLiteral("立体声")
                                                     : QStringLiteral("%1 声道").arg(mi.channels)));
    }

    /* 码率只算音频本体：标签区里塞一张两百 KB 的封面，按整个文件算出来的
       数字会比实际高一截，用户拿它跟播放器一对就以为是错的。 */
    if (mi.durationMs > 0) {
        const qint64 raw = MediaProbe::rawAudioBytes(path);
        if (raw > 0) {
            const double kbps = double(raw) * 8.0 / (double(mi.durationMs) / 1000.0) / 1000.0;
            addProp(QStringLiteral("码率"),
                    QString::number(qRound(kbps)) + QStringLiteral(" kbps"));
        }
    }

    g_props.items.reserve(g_props.labels.size());
    for (int i = 0; i < g_props.labels.size(); ++i) {
        SwizuProperty p{};
        p.label = g_props.labels.at(i).constData();
        p.value = g_props.values.at(i).constData();
        g_props.items.append(p);
    }

    out->items = g_props.items.constData();
    out->count = int32_t(g_props.items.size());
    return 1;
}

const SwizuFormatPlugin kFfmpegPlugin = {
    SWIZU_PLUGIN_API_VERSION,
    "通用格式",
    "由 FFmpeg 解码的常规音频容器",
    nullptr,
    probeImpl,
    openImpl,
    readFrameImpl,
    seekImpl,
    closeImpl,
    /* isFallback */ 1,
    /* cacheFormat */ nullptr,
    nullptr, nullptr, nullptr,   // 无上下文操作
    nullptr,                      // 不需要宿主能力
    nullptr, nullptr, nullptr,    // 不声明设置项
    propertiesImpl
};

} // namespace

/*! 插件入口。 */
extern "C" SWIZU_EXPORT SwizuFormatPlugin *SWIZU_CALL swizu_plugin_entry(void)
{
    return const_cast<SwizuFormatPlugin *>(&kFfmpegPlugin);
}
