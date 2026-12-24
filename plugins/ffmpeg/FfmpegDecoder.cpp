#include "FfmpegDecoder.h"
#include "MediaProbe.h"

#include <QFile>

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/samplefmt.h>
}

struct FfmpegDecoder::Impl {
    AVFormatContext *fmt = nullptr;
    AVCodecContext *codec = nullptr;
    AVPacket *packet = nullptr;
    AVFrame *frame = nullptr;
    int audioStream = -1;
    bool draining = false;
    bool eof = false;
};

namespace {

SampleFormat mapFormat(AVSampleFormat f)
{
    switch (f) {
    case AV_SAMPLE_FMT_U8:
    case AV_SAMPLE_FMT_U8P:  return SampleFormat::U8;
    case AV_SAMPLE_FMT_S16:
    case AV_SAMPLE_FMT_S16P: return SampleFormat::S16;
    case AV_SAMPLE_FMT_S32:
    case AV_SAMPLE_FMT_S32P: return SampleFormat::S32;
    case AV_SAMPLE_FMT_FLT:
    case AV_SAMPLE_FMT_FLTP: return SampleFormat::F32;
    case AV_SAMPLE_FMT_DBL:
    case AV_SAMPLE_FMT_DBLP: return SampleFormat::F64;
    default:                 return SampleFormat::Unknown;
    }
}

QString avErr(int err)
{
    char buf[AV_ERROR_MAX_STRING_SIZE] = {0};
    av_strerror(err, buf, sizeof(buf));
    return QString::fromUtf8(buf);
}

} // namespace

FfmpegDecoder::FfmpegDecoder()
    : d(std::make_unique<Impl>())
{
}

FfmpegDecoder::~FfmpegDecoder()
{
    close();
}

bool FfmpegDecoder::probe(const QString &filePath, AudioMetadata &out) const
{
    return MediaProbe::probe(filePath, out);
}

bool FfmpegDecoder::open(const QString &filePath, QString *error)
{
    close();

    const QByteArray nativePath = filePath.toUtf8();
    int ret = avformat_open_input(&d->fmt, nativePath.constData(), nullptr, nullptr);
    if (ret < 0) {
        if (error)
            *error = QStringLiteral("打开失败(%1): %2").arg(ret).arg(avErr(ret));
        return false;
    }

    /* 播放器只消费音频流，避免探测阶段为视频轨打开解码器。 */
    for (unsigned i = 0; i < d->fmt->nb_streams; ++i) {
        AVStream *stream = d->fmt->streams[i];
        if (!stream->codecpar
            || (stream->codecpar->codec_type != AVMEDIA_TYPE_AUDIO
                && !(stream->disposition & AV_DISPOSITION_ATTACHED_PIC)))
            stream->discard = AVDISCARD_ALL;
    }

    ret = avformat_find_stream_info(d->fmt, nullptr);
    if (ret < 0) {
        if (error)
            *error = QStringLiteral("读取流信息失败(%1): %2").arg(ret).arg(avErr(ret));
        close();
        return false;
    }

    const AVCodec *decoder = nullptr;
    d->audioStream = av_find_best_stream(d->fmt, AVMEDIA_TYPE_AUDIO, -1, -1, &decoder, 0);
    if (d->audioStream < 0 || !decoder) {
        if (error)
            *error = QStringLiteral("没有可解码的音频流");
        close();
        return false;
    }

    d->codec = avcodec_alloc_context3(decoder);
    if (!d->codec) {
        close();
        return false;
    }

    AVStream *stream = d->fmt->streams[d->audioStream];
    if (avcodec_parameters_to_context(d->codec, stream->codecpar) < 0) {
        close();
        return false;
    }
    d->codec->pkt_timebase = stream->time_base;

    ret = avcodec_open2(d->codec, decoder, nullptr);
    if (ret < 0) {
        if (error)
            *error = QStringLiteral("解码器初始化失败(%1): %2").arg(ret).arg(avErr(ret));
        close();
        return false;
    }

    d->packet = av_packet_alloc();
    d->frame = av_frame_alloc();
    if (!d->packet || !d->frame) {
        close();
        return false;
    }

    const int rate = d->codec->sample_rate;
    const int channels = d->codec->ch_layout.nb_channels;
    const SampleFormat format = mapFormat(d->codec->sample_fmt);

    int bitDepth = d->codec->bits_per_raw_sample;
    if (bitDepth <= 0)
        bitDepth = av_get_bytes_per_sample(d->codec->sample_fmt) * 8;

    describeSource(rate, channels, format, bitDepth);

    qint64 duration = 0;
    if (d->fmt->duration > 0)
        duration = d->fmt->duration / (AV_TIME_BASE / 1000);
    else if (stream->duration > 0)
        duration = static_cast<qint64>(stream->duration * av_q2d(stream->time_base) * 1000.0);
    setDurationMs(duration);

    /* 音频流的 time_base 为 1/sample_rate，duration 即精确样本数。
       MP3 的 LAME 头解析后 demuxer 会把编码器 delay 与 padding 从时长里扣掉，
       这里以此作为总样本上限做尾部对齐，消除帧边界多出的残余样本。 */
    m_declaredSamples = 0;
    if (stream->duration > 0 && stream->time_base.num == 1
        && stream->time_base.den == rate) {
        m_declaredSamples = stream->duration;
    }
    m_samplesDecoded = 0;

    d->eof = false;
    d->draining = false;
    setOpenState(true);
    return true;
}

void FfmpegDecoder::close()
{
    if (d->frame)
        av_frame_free(&d->frame);
    if (d->packet)
        av_packet_free(&d->packet);
    if (d->codec)
        avcodec_free_context(&d->codec);
    if (d->fmt)
        avformat_close_input(&d->fmt);

    d->audioStream = -1;
    d->eof = false;
    d->draining = false;
    m_declaredSamples = 0;
    m_samplesDecoded = 0;
    resetSourceInfo();
}

bool FfmpegDecoder::seek(qint64 positionMs)
{
    if (!isOpen())
        return false;

    const AVStream *stream = d->fmt->streams[d->audioStream];
    const qint64 ts = static_cast<qint64>(positionMs / 1000.0 / av_q2d(stream->time_base));

    if (av_seek_frame(d->fmt, d->audioStream, ts, AVSEEK_FLAG_BACKWARD) < 0)
        return false;

    avcodec_flush_buffers(d->codec);
    d->eof = false;
    d->draining = false;

    /* 重新计算已输出样本基准，保证尾部对齐仍然准确 */
    m_samplesDecoded = static_cast<qint64>(positionMs * sourceSampleRate() / 1000.0);
    return true;
}

bool FfmpegDecoder::feedPacket()
{
    while (av_read_frame(d->fmt, d->packet) >= 0) {
        if (d->packet->stream_index == d->audioStream) {
            const int ret = avcodec_send_packet(d->codec, d->packet);
            av_packet_unref(d->packet);
            if (ret < 0 && ret != AVERROR(EAGAIN))
                return false;
            return true;
        }
        av_packet_unref(d->packet);
    }

    /* 到达文件尾，进入排空阶段 */
    if (!d->draining) {
        d->draining = true;
        avcodec_send_packet(d->codec, nullptr);
    }
    return false;
}

bool FfmpegDecoder::readFrame(AudioFrame &out)
{
    if (!isOpen())
        return false;

    out.clear();

    while (true) {
        int ret = avcodec_receive_frame(d->codec, d->frame);
        if (ret == 0) {
            const int channels = d->frame->ch_layout.nb_channels;
            const int samples = d->frame->nb_samples;
            const AVSampleFormat fmt = static_cast<AVSampleFormat>(d->frame->format);
            const bool planar = av_sample_fmt_is_planar(fmt);
            const int sampleBytes = av_get_bytes_per_sample(fmt);

            if (channels <= 0 || samples <= 0 || sampleBytes <= 0) {
                av_frame_unref(d->frame);
                continue;
            }

            /* 尾部对齐：丢弃超过容器声明时长的样本 */
            int effectiveSamples = samples;
            if (m_declaredSamples > 0) {
                const qint64 remaining = m_declaredSamples - m_samplesDecoded;
                if (remaining <= 0) {
                    av_frame_unref(d->frame);
                    return false;
                }
                if (effectiveSamples > remaining)
                    effectiveSamples = int(remaining);
            }
            m_samplesDecoded += effectiveSamples;

            const int planeCount = planar ? channels : 1;
            out.planes.resize(planeCount);
            out.samples = effectiveSamples;
            out.sampleRate = d->frame->sample_rate > 0 ? d->frame->sample_rate : sourceSampleRate();
            out.channels = channels;
            out.format = mapFormat(fmt);

            if (planar) {
                for (int ch = 0; ch < channels; ++ch) {
                    /* 平面指针以 extended_data 为准：data[] 只有前 8 个位置，
                       FFmpeg 对多声道明确要求走 extended_data。 */
                    const uint8_t *src = (d->frame->extended_data && ch < channels)
                                             ? d->frame->extended_data[ch]
                                             : d->frame->data[ch];
                    if (!src) {
                        out.planes[ch].clear();
                        continue;
                    }
                    out.planes[ch] = QByteArray(reinterpret_cast<const char *>(src),
                                                effectiveSamples * sampleBytes);
                }

            } else {
                out.planes[0] = QByteArray(reinterpret_cast<const char *>(d->frame->data[0]),
                                            effectiveSamples * channels * sampleBytes);
            }

            av_frame_unref(d->frame);
            return true;
        }

        if (ret == AVERROR(EAGAIN)) {
            if (d->eof)
                return false;
            if (!feedPacket()) {
                d->eof = d->draining;
                /* 继续尝试 receive，可能仍有缓存帧 */
            }
            continue;
        }

        if (ret == AVERROR_EOF)
            return false;

        return false;
    }
}
