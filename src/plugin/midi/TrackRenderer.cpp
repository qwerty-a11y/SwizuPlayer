#include "TrackRenderer.h"

#include "../../audio/AudioDecoder.h"
#include "../../audio/AudioProcessor.h"
#include "../DecoderFactory.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
}

namespace {

QString errText(int err)
{
    char buf[AV_ERROR_MAX_STRING_SIZE] = {0};
    av_strerror(err, buf, sizeof(buf));
    return QString::fromUtf8(buf);
}

/*! 挑一个刚好覆盖源精度的编码格式：源是 16 位就用 16 位，源有超过 16 位的
    部分才用 32 位容器。用比源更宽的容器只会白白放大文件，不会增加信息。

    FFmpeg 9 起编码器能力统一由 avcodec_get_supported_config() 查询，
    不再挂在 AVCodec 结构体上。这里只接受交错（packed）格式，因为本工程的
    PCM 供给单元输出的就是交错数据。 */
bool pickEncodingFormat(const AVCodec *codec, int sourceBitDepth,
                        AVSampleFormat *fmt, PcmFormat *pcm)
{
    const void *configs = nullptr;
    int count = 0;
    if (avcodec_get_supported_config(nullptr, codec, AV_CODEC_CONFIG_SAMPLE_FORMAT,
                                     0, &configs, &count) < 0 || !configs)
        return false;

    const AVSampleFormat *list = static_cast<const AVSampleFormat *>(configs);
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
        *pcm = PcmFormat::Int16;
        return true;
    }
    if (hasS32) {
        *fmt = AV_SAMPLE_FMT_S32;
        *pcm = PcmFormat::Int32;
        return true;
    }
    if (hasS16) {
        *fmt = AV_SAMPLE_FMT_S16;
        *pcm = PcmFormat::Int16;
        return true;
    }
    return false;
}

/*! 采样率是否落在编码器接受的范围里 */
bool rateSupported(const AVCodec *codec, int rate)
{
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
}

} // namespace

bool TrackRenderer::renderToFlac(const QString &sourcePath,
                                 const QString &destPath,
                                 const std::function<void(double)> &progress,
                                 QString *error,
                                 RenderedAudio *result)
{
    auto fail = [error](const QString &msg) {
        if (error)
            *error = msg;
        return false;
    };

    if (destPath.isEmpty())
        return fail(QStringLiteral("未指定输出路径"));

    QDir().mkpath(QFileInfo(destPath).absolutePath());

    /* 关闭缓存：本函数要读的是源文件本身，若读到上一次渲染的产物，
       写回同一路径就会把文件毁掉。 */
    DecodeOptions options;
    options.allowCache = false;
    std::unique_ptr<AudioDecoder> decoder = DecoderFactory::create(sourcePath, options);
    if (!decoder)
        return fail(QStringLiteral("无法为该格式创建解码器"));

    QString openError;
    if (!decoder->open(sourcePath, &openError))
        return fail(openError.isEmpty() ? QStringLiteral("无法打开源文件") : openError);

    /* 以首帧为准：合成类格式的输出规格要到第一帧才真正确定 */
    AudioFrame firstFrame;
    if (!decoder->readFrame(firstFrame))
        return fail(QStringLiteral("无法从源文件解码出音频帧"));

    const int rate = firstFrame.sampleRate;
    const int channels = firstFrame.channels;
    if (rate <= 0 || channels <= 0)
        return fail(QStringLiteral("源文件没有可用的音频参数"));

    const AVCodec *codec = avcodec_find_encoder(AV_CODEC_ID_FLAC);
    if (!codec)
        return fail(QStringLiteral("当前 FFmpeg 构建不含 FLAC 编码器"));

    if (!rateSupported(codec, rate))
        return fail(QStringLiteral("源采样率 %1 Hz 不被 FLAC 接受").arg(rate));

    AVSampleFormat encFormat = AV_SAMPLE_FMT_NONE;
    PcmFormat pcmFormat = PcmFormat::Int16;
    const int sourceDepth = decoder->sourceBitDepth() > 0
                                ? decoder->sourceBitDepth()
                                : (bytesPerSample(firstFrame.format) * 8);
    if (!pickEncodingFormat(codec, sourceDepth, &encFormat, &pcmFormat))
        return fail(QStringLiteral("FLAC 编码器没有可用的采样格式"));

    AVCodecContext *enc = avcodec_alloc_context3(codec);
    if (!enc)
        return fail(QStringLiteral("无法创建编码器上下文"));

    enc->sample_rate = rate;
    enc->sample_fmt = encFormat;
    av_channel_layout_default(&enc->ch_layout, channels);

    int ret = avcodec_open2(enc, codec, nullptr);
    if (ret < 0) {
        avcodec_free_context(&enc);
        return fail(QStringLiteral("FLAC 编码器初始化失败: %1").arg(errText(ret)));
    }

    const QByteArray outPath = QFile::encodeName(destPath);
    AVFormatContext *ofmt = nullptr;
    ret = avformat_alloc_output_context2(&ofmt, nullptr, "flac", outPath.constData());
    if (ret < 0 || !ofmt) {
        avcodec_free_context(&enc);
        return fail(QStringLiteral("无法创建输出容器: %1").arg(errText(ret)));
    }

    AVStream *stream = avformat_new_stream(ofmt, nullptr);
    if (!stream) {
        avformat_free_context(ofmt);
        avcodec_free_context(&enc);
        return fail(QStringLiteral("无法创建输出流"));
    }
    stream->time_base = AVRational{ 1, rate };
    avcodec_parameters_from_context(stream->codecpar, enc);

    ret = avio_open(&ofmt->pb, outPath.constData(), AVIO_FLAG_WRITE);
    if (ret < 0) {
        avformat_free_context(ofmt);
        avcodec_free_context(&enc);
        return fail(QStringLiteral("无法写入目标文件: %1").arg(errText(ret)));
    }

    ret = avformat_write_header(ofmt, nullptr);
    if (ret < 0) {
        avio_closep(&ofmt->pb);
        avformat_free_context(ofmt);
        avcodec_free_context(&enc);
        QFile::remove(destPath);
        return fail(QStringLiteral("写入容器头失败: %1").arg(errText(ret)));
    }

    const int bytesPerFrame = channels * bytesPerPcmSample(pcmFormat);
    /* 编码器要求除最后一帧外每帧样本数必须正好等于 frame_size，
       所以不足一帧的尾部数据要跨块累积，不能就地送出。 */
    const int blockFrames = enc->frame_size > 0 ? enc->frame_size : 4096;

    AudioProcessor processor;
    bool processorReady = false;
/*! 处理结果的复用缓冲。离线渲染不在回调线程上，这里省的是分配次数，
    不是时序——但每帧一次分配在这种循环里同样没必要。 */
QByteArray pcmScratch;
    bool ok = true;
    bool wrotePackets = false;
    QString failure;
    qint64 totalSamples = 0;
    QByteArray carry;

    const qint64 expectedSamples = decoder->durationMs() > 0
                                       ? decoder->durationMs() * rate / 1000
                                       : 0;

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

    AudioFrame frame = firstFrame;
    while (ok) {
        if (!processorReady) {
            if (!processor.configure(frame, rate, channels, pcmFormat)) {
                ok = false;
                failure = QStringLiteral("无法建立重采样器");
                break;
            }
            processorReady = true;
        }

        /* 这里是离线渲染，不在回调线程上，用一块复用缓冲就够了 */
        processor.process(frame, pcmScratch);
        if (pcmScratch.isEmpty())
            continue;

        carry.append(pcmScratch);

        const qsizetype blockBytes = qsizetype(blockFrames) * bytesPerFrame;
        qsizetype offset = 0;
        while (ok && carry.size() - offset >= blockBytes) {
            encodeBlock(carry.constData() + offset, blockFrames);
            offset += blockBytes;
        }
        if (offset > 0)
            carry.remove(0, offset);

        if (progress && expectedSamples > 0)
            progress(qBound(0.0, double(totalSamples) / double(expectedSamples), 1.0));

        if (!decoder->readFrame(frame))
            break;
    }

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

    if (result) {
        result->sampleRate = rate;
        result->channels = channels;
        /* FLAC 用 32 位容器承载 24 位整数，报有效位深而不是容器宽度 */
        result->bitDepth = encFormat == AV_SAMPLE_FMT_S32 ? 24 : 16;
    }
    return true;
}
