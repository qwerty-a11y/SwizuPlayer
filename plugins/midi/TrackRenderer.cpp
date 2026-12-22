#include "TrackRenderer.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QVector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

namespace {

QString errText(int err)
{
    char buf[AV_ERROR_MAX_STRING_SIZE] = {0};
    av_strerror(err, buf, sizeof(buf));
    return QString::fromUtf8(buf);
}

/*! SwizuSampleFormat → FFmpeg 采样格式。插件与宿主之间只走 C ABI 的枚举，
    不互相包含对方的头文件。 */
AVSampleFormat toAv(SwizuSampleFormat f, bool planar)
{
    switch (f) {
    case SWIZU_FMT_U8:  return planar ? AV_SAMPLE_FMT_U8P  : AV_SAMPLE_FMT_U8;
    case SWIZU_FMT_S16: return planar ? AV_SAMPLE_FMT_S16P : AV_SAMPLE_FMT_S16;
    case SWIZU_FMT_S32: return planar ? AV_SAMPLE_FMT_S32P : AV_SAMPLE_FMT_S32;
    case SWIZU_FMT_F32: return planar ? AV_SAMPLE_FMT_FLTP : AV_SAMPLE_FMT_FLT;
    case SWIZU_FMT_F64: return planar ? AV_SAMPLE_FMT_DBLP : AV_SAMPLE_FMT_DBL;
    default:            return AV_SAMPLE_FMT_NONE;
    }
}

int bytesOf(AVSampleFormat f)
{
    return av_get_bytes_per_sample(f);
}

/*! 挑一个刚好覆盖源精度的编码格式：源是 16 位就用 16 位，源有超过 16 位的
    部分才用 32 位容器。用比源更宽的容器只会白白放大文件，不会增加信息。

    FFmpeg 7 起编码器能力统一由 avcodec_get_supported_config() 查询，
    不再挂在 AVCodec 结构体上；更旧的发行版走 AVCodec 字段。
    这里只接受交错（packed）格式。 */
bool pickEncodingFormat(const AVCodec *codec, int sourceBitDepth,
                        AVSampleFormat *fmt, int *bytesPerSample)
{
    const AVSampleFormat *list = nullptr;
    int count = 0;
#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(61, 0, 0)
    const void *configs = nullptr;
    if (avcodec_get_supported_config(nullptr, codec, AV_CODEC_CONFIG_SAMPLE_FORMAT,
                                     0, &configs, &count) < 0 || !configs)
        return false;
    list = static_cast<const AVSampleFormat *>(configs);
#else
    if (!codec->sample_fmts)
        return false;
    list = codec->sample_fmts;
    while (list[count] != AV_SAMPLE_FMT_NONE)
        ++count;
#endif
    bool hasS32 = false;
    bool hasS16 = false;
    for (int i = 0; i < count; ++i) {
        if (list[i] == AV_SAMPLE_FMT_S32)
            hasS32 = true;
        else if (list[i] == AV_SAMPLE_FMT_S16)
            hasS16 = true;
    }

    if (hasS16 && sourceBitDepth <= 16) {
        *fmt = AV_SAMPLE_FMT_S16;
        *bytesPerSample = 2;
        return true;
    }
    if (hasS32) {
        *fmt = AV_SAMPLE_FMT_S32;
        *bytesPerSample = 4;
        return true;
    }
    if (hasS16) {
        *fmt = AV_SAMPLE_FMT_S16;
        *bytesPerSample = 2;
        return true;
    }
    return false;
}

/*! 采样率是否落在编码器接受的范围里 */
bool rateSupported(const AVCodec *codec, int rate)
{
#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(61, 0, 0)
    const void *configs = nullptr;
    int count = 0;
    if (avcodec_get_supported_config(nullptr, codec, AV_CODEC_CONFIG_SAMPLE_RATE,
                                     0, &configs, &count) < 0 || !configs)
        return true;   // 无法查询时交给编码器自己判断
    const int *list = static_cast<const int *>(configs);
    for (int i = 0; i < count; ++i) {
        if (list[i] == rate)
            return true;
    }
    return false;
#else
    if (!codec->supported_samplerates)
        return true;
    for (const int *p = codec->supported_samplerates; *p; ++p) {
        if (*p == rate)
            return true;
    }
    return false;
#endif
}

/*! 接住宿主交出的解码句柄，析构时自动还回去。
    句柄的生命周期归宿主，插件只管用完就还。 */
class ForeignDecoder
{
public:
    ForeignDecoder(const SwizuHost &host, void *handle)
        : m_host(host)
        , m_handle(handle)
    {
    }

    ~ForeignDecoder()
    {
        if (m_handle && m_host.closeForeign)
            m_host.closeForeign(m_host.ctx, m_handle);
    }

    ForeignDecoder(const ForeignDecoder &) = delete;
    ForeignDecoder &operator=(const ForeignDecoder &) = delete;

    bool read(SwizuFrame &out)
    {
        if (!m_handle || !m_host.readForeignFrame)
            return false;
        return m_host.readForeignFrame(m_host.ctx, m_handle, &out) == 1;
    }

    void *handle() const { return m_handle; }

private:
    const SwizuHost &m_host;
    void *m_handle = nullptr;
};

} // namespace

bool TrackRenderer::renderToFlac(const SwizuHost &host,
                                 const QString &sourcePath,
                                 const QString &destPath,
                                 qint64 expectedDurationMs,
                                 const std::function<void(double)> &progress,
                                 QString *error)
{
    auto fail = [error](const QString &msg) {
        if (error)
            *error = msg;
        return false;
    };

    if (destPath.isEmpty())
        return fail(QStringLiteral("未指定输出路径"));
    if (!host.openForeign || !host.readForeignFrame || !host.closeForeign)
        return fail(QStringLiteral("宿主没有提供解码能力"));

    QDir().mkpath(QFileInfo(destPath).absolutePath());

    /* 关闭缓存：本函数要读的是源文件本身，若读到上一次渲染的产物，
       写回同一路径就会把文件毁掉。 */
    char openErr[512] = {0};
    const QByteArray nativeSource = sourcePath.toUtf8();
    void *raw = host.openForeign(host.ctx, nativeSource.constData(), SWIZU_OPEN_NO_CACHE,
                                 openErr, int32_t(sizeof(openErr)));
    if (!raw)
        return fail(QString::fromUtf8(openErr[0] ? openErr : "无法打开源文件"));

    ForeignDecoder decoder(host, raw);

    /* 以首帧为准：合成类格式的输出规格要到第一帧才真正确定 */
    SwizuFrame first{};
    if (!decoder.read(first))
        return fail(QStringLiteral("无法从源文件解码出音频帧"));

    const int rate = first.sampleRate;
    const int channels = first.channels;
    if (rate <= 0 || channels <= 0)
        return fail(QStringLiteral("源文件没有可用的音频参数"));

    const AVChannelLayout *inLayoutPtr = nullptr;
    AVChannelLayout inLayout;
    av_channel_layout_default(&inLayout, channels);
    inLayoutPtr = &inLayout;

    const bool inPlanar = first.planeCount > 1;
    const AVSampleFormat inFmt = toAv(SwizuSampleFormat(first.sampleFormat), inPlanar);
    if (inFmt == AV_SAMPLE_FMT_NONE || bytesOf(inFmt) <= 0) {
        av_channel_layout_uninit(&inLayout);
        return fail(QStringLiteral("源文件采样格式无法识别"));
    }

    const int sourceDepth = bytesOf(inFmt) * 8;

    const AVCodec *codec = avcodec_find_encoder(AV_CODEC_ID_FLAC);
    if (!codec) {
        av_channel_layout_uninit(&inLayout);
        return fail(QStringLiteral("当前 FFmpeg 构建不含 FLAC 编码器"));
    }

    if (!rateSupported(codec, rate)) {
        av_channel_layout_uninit(&inLayout);
        return fail(QStringLiteral("源采样率 %1 Hz 不被 FLAC 接受").arg(rate));
    }

    AVSampleFormat encFormat = AV_SAMPLE_FMT_NONE;
    int outSampleBytes = 0;
    if (!pickEncodingFormat(codec, sourceDepth, &encFormat, &outSampleBytes)) {
        av_channel_layout_uninit(&inLayout);
        return fail(QStringLiteral("FLAC 编码器没有可用的采样格式"));
    }

    AVCodecContext *enc = avcodec_alloc_context3(codec);
    if (!enc) {
        av_channel_layout_uninit(&inLayout);
        return fail(QStringLiteral("无法创建编码器上下文"));
    }

    enc->sample_rate = rate;
    enc->sample_fmt = encFormat;
    av_channel_layout_default(&enc->ch_layout, channels);

    int ret = avcodec_open2(enc, codec, nullptr);
    if (ret < 0) {
        avcodec_free_context(&enc);
        av_channel_layout_uninit(&inLayout);
        return fail(QStringLiteral("FLAC 编码器初始化失败: %1").arg(errText(ret)));
    }

    const QByteArray outPath = QFile::encodeName(destPath);
    AVFormatContext *ofmt = nullptr;
    ret = avformat_alloc_output_context2(&ofmt, nullptr, "flac", outPath.constData());
    if (ret < 0 || !ofmt) {
        avcodec_free_context(&enc);
        av_channel_layout_uninit(&inLayout);
        return fail(QStringLiteral("无法创建输出容器: %1").arg(errText(ret)));
    }

    AVStream *stream = avformat_new_stream(ofmt, nullptr);
    if (!stream) {
        avformat_free_context(ofmt);
        avcodec_free_context(&enc);
        av_channel_layout_uninit(&inLayout);
        return fail(QStringLiteral("无法创建输出流"));
    }
    stream->time_base = AVRational{ 1, rate };
    avcodec_parameters_from_context(stream->codecpar, enc);

    ret = avio_open(&ofmt->pb, outPath.constData(), AVIO_FLAG_WRITE);
    if (ret < 0) {
        avformat_free_context(ofmt);
        avcodec_free_context(&enc);
        av_channel_layout_uninit(&inLayout);
        return fail(QStringLiteral("无法写入目标文件: %1").arg(errText(ret)));
    }

    ret = avformat_write_header(ofmt, nullptr);
    if (ret < 0) {
        avio_closep(&ofmt->pb);
        avformat_free_context(ofmt);
        avcodec_free_context(&enc);
        av_channel_layout_uninit(&inLayout);
        QFile::remove(destPath);
        return fail(QStringLiteral("写入容器头失败: %1").arg(errText(ret)));
    }

    /* 采样率与声道都不变，这里只做采样格式转换（S16 → S32 之类）。
       用重采样器而不是手写转换，是因为平面/交错、位深换算的边界情况
       它都已经处理干净。 */
    SwrContext *swr = nullptr;
    AVChannelLayout encLayout;
    av_channel_layout_default(&encLayout, channels);
    ret = swr_alloc_set_opts2(&swr, &encLayout, encFormat, rate,
                              &inLayout, inFmt, rate, 0, nullptr);
    av_channel_layout_uninit(&encLayout);
    av_channel_layout_uninit(&inLayout);

    if (ret < 0 || !swr || swr_init(swr) < 0) {
        swr_free(&swr);
        avio_closep(&ofmt->pb);
        avformat_free_context(ofmt);
        avcodec_free_context(&enc);
        QFile::remove(destPath);
        return fail(QStringLiteral("无法建立采样格式转换器"));
    }

    const int bytesPerFrame = channels * outSampleBytes;
    /* 编码器要求除最后一帧外每帧样本数必须正好等于 frame_size，
       所以不足一帧的尾部数据要跨块累积，不能就地送出。 */
    const int blockFrames = enc->frame_size > 0 ? enc->frame_size : 4096;

    /* 进度分母。SwizuFrame 不带时长，而这条路走的是宿主解码、
       拿不到源文件的时长，所以由调用方给出。为 0 时不报进度。 */
    const qint64 expectedFrames = expectedDurationMs > 0 ? expectedDurationMs * rate / 1000 : 0;

    QByteArray pcmScratch;
    bool ok = true;
    bool wrotePackets = false;
    QString failure;
    qint64 totalSamples = 0;
    QByteArray carry;

    auto drainEncoder = [&]() {
        AVPacket *pkt = av_packet_alloc();
        while (ok && avcodec_receive_packet(enc, pkt) == 0) {
            av_packet_rescale_ts(pkt, enc->time_base, stream->time_base);
            pkt->stream_index = stream->index;
            const int w = av_interleaved_write_frame(ofmt, pkt);
            if (w < 0) {
                ok = false;
                failure = QStringLiteral("写入音频包失败: %1").arg(errText(w));
            } else {
                wrotePackets = true;
            }
        }
        av_packet_free(&pkt);
    };

    auto encodeBlock = [&](const char *data, int frames) {
        AVFrame *out = av_frame_alloc();
        if (!out) {
            ok = false;
            failure = QStringLiteral("无法分配编码帧");
            return;
        }
        out->format = encFormat;
        out->sample_rate = rate;
        av_channel_layout_copy(&out->ch_layout, &enc->ch_layout);
        out->nb_samples = frames;
        out->pts = totalSamples;

        ret = av_frame_get_buffer(out, 0);
        if (ret < 0) {
            av_frame_free(&out);
            ok = false;
            failure = QStringLiteral("无法分配编码帧缓冲");
            return;
        }
        memcpy(out->data[0], data, size_t(frames) * size_t(bytesPerFrame));

        ret = avcodec_send_frame(enc, out);
        av_frame_free(&out);
        if (ret < 0) {
            ok = false;
            failure = QStringLiteral("送入编码器失败: %1").arg(errText(ret));
            return;
        }

        totalSamples += frames;
        drainEncoder();
    };

    SwizuFrame frame = first;
    while (ok) {
        const int maxOut = static_cast<int>(av_rescale_rnd(
            swr_get_delay(swr, rate) + frame.samples, rate, rate, AV_ROUND_UP));
        if (maxOut > 0) {
            pcmScratch.resize(qsizetype(maxOut) * bytesPerFrame);

            const uint8_t *inData[SWIZU_MAX_PLANES] = {nullptr};
            for (int i = 0; i < frame.planeCount && i < SWIZU_MAX_PLANES; ++i)
                inData[i] = frame.planes[i];
            uint8_t *outData[1] = {reinterpret_cast<uint8_t *>(pcmScratch.data())};

            const int converted = swr_convert(swr, outData, maxOut, inData, frame.samples);
            if (converted > 0) {
                const qsizetype bytes = qsizetype(converted) * bytesPerFrame;
                carry.append(pcmScratch.constData(), bytes);

                const qsizetype blockBytes = qsizetype(blockFrames) * bytesPerFrame;
                qsizetype offset = 0;
                while (ok && carry.size() - offset >= blockBytes) {
                    encodeBlock(carry.constData() + offset, blockFrames);
                    offset += blockBytes;
                }
                if (offset > 0)
                    carry.remove(0, offset);

                if (progress && expectedFrames > 0)
                    progress(qBound(0.0, double(totalSamples) / double(expectedFrames), 1.0));
            }
        }

        if (!decoder.read(frame))
            break;
    }

    swr_free(&swr);

    /* 尾部不足一帧的样本作为最后一帧送出，这是编码器唯一接受的短帧 */
    if (ok && !carry.isEmpty()) {
        const int restFrames = int(carry.size() / bytesPerFrame);
        if (restFrames > 0)
            encodeBlock(carry.constData(), restFrames);
    }

    if (ok) {
        avcodec_send_frame(enc, nullptr);
        drainEncoder();
        if (ok) {
            const int w = av_write_trailer(ofmt);
            if (w < 0) {
                ok = false;
                failure = QStringLiteral("写入容器尾失败: %1").arg(errText(w));
            }
        }
    }

    avio_closep(&ofmt->pb);
    avformat_free_context(ofmt);
    avcodec_free_context(&enc);

    if (!ok || !wrotePackets) {
        QFile::remove(destPath);
        return fail(failure.isEmpty() ? QStringLiteral("没有产出任何音频数据") : failure);
    }

    if (progress)
        progress(1.0);

    return true;
}
