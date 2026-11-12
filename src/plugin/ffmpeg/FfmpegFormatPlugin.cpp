/* 通用格式插件：FFmpeg 能开的容器都归它，因此作为兜底登记。

   它与外部 DLL 插件实现的是同一张 SwizuFormatPlugin 表，走完全相同的路由，
   宿主并不区分「内置」与「外来」。 */

#include "../BuiltinFormatPlugins.h"
#include "SwizuFormatPlugin.h"
#include "FfmpegDecoder.h"
#include "MediaProbe.h"

#include <QByteArray>
#include <QString>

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
    nullptr                       // 不需要宿主能力
};

} // namespace

/*! 内置格式的登记入口。与外部插件导出的 swizu_plugin_entry 语义相同，
    只是由宿主在启动时直接调用。 */
const SwizuFormatPlugin *swizuFfmpegFormatPlugin()
{
    return &kFfmpegPlugin;
}

PluginManifest swizuFfmpegManifest()
{
    PluginManifest m;
    m.id = QStringLiteral("ffmpeg");
    m.name = QStringLiteral("通用格式");
    m.mainLibrary = QStringLiteral("<builtin>");
    /* 兜底格式认识的东西太多，不逐个声明文件头，靠 probe 与 isFallback 收尾 */
    return m;
}
