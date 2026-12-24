#include "FingerprintAnalyzer.h"

#include <chromaprint.h>

#include <QFileInfo>
#include <QSet>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

namespace {

constexpr int kOutputRate = 11025;

struct TimeGuard {
    const std::atomic_bool *cancel = nullptr;
    std::chrono::steady_clock::time_point deadline;
    bool timedOut = false;
};

int interruptCallback(void *opaque)
{
    auto *g = static_cast<TimeGuard *>(opaque);
    if (!g)
        return 0;
    if (g->cancel && g->cancel->load())
        return 1;
    if (std::chrono::steady_clock::now() >= g->deadline) {
        g->timedOut = true;
        return 1;
    }
    return 0;
}

QString avError(int code)
{
    char buf[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(code, buf, sizeof(buf));
    return QString::fromUtf8(buf);
}

FingerprintResult failure(FingerprintResult r, const QString &why)
{
    r.ok = false;
    r.error = why;
    return r;
}

} // namespace

FingerprintResult FingerprintAnalyzer::analyze(const QString &path, int timeoutMs,
                                               const std::atomic_bool &cancel)
{
    FingerprintResult result;
    const QFileInfo fileInfo(path);
    if (!fileInfo.exists() || !fileInfo.isFile())
        return failure(result, QStringLiteral("文件不存在"));
    result.fileSize = fileInfo.size();
    result.mtimeMs = fileInfo.lastModified().toMSecsSinceEpoch();

    TimeGuard guard;
    guard.cancel = &cancel;
    guard.deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(qMax(1, timeoutMs));

    struct FmtGuard {
        AVFormatContext *p = nullptr;
        ~FmtGuard()
        {
            if (p)
                avformat_close_input(&p);
        }
    } fmtGuard;

    fmtGuard.p = avformat_alloc_context();
    if (!fmtGuard.p)
        return failure(result, QStringLiteral("无法分配解码上下文"));
    fmtGuard.p->interrupt_callback.callback = &interruptCallback;
    fmtGuard.p->interrupt_callback.opaque = &guard;

    const QByteArray nativePath = path.toUtf8();
    int ret = avformat_open_input(&fmtGuard.p, nativePath.constData(), nullptr, nullptr);
    if (ret < 0) {
        result.cancelled = cancel.load();
        result.timedOut = !result.cancelled && (guard.timedOut
                                                || std::chrono::steady_clock::now() >= guard.deadline);
        return failure(result, result.timedOut ? QStringLiteral("分析超时")
                                               : (result.cancelled ? QStringLiteral("已取消")
                                                                   : QStringLiteral("打不开媒体：%1").arg(avError(ret))));
    }

    /* 指纹只依赖音频，避免探测带视频文件时实例化视频解码器。 */
    for (unsigned i = 0; i < fmtGuard.p->nb_streams; ++i) {
        AVStream *stream = fmtGuard.p->streams[i];
        if (!stream->codecpar
            || (stream->codecpar->codec_type != AVMEDIA_TYPE_AUDIO
                && !(stream->disposition & AV_DISPOSITION_ATTACHED_PIC)))
            stream->discard = AVDISCARD_ALL;
    }

    ret = avformat_find_stream_info(fmtGuard.p, nullptr);
    if (ret < 0)
        return failure(result, QStringLiteral("读取媒体信息失败：%1").arg(avError(ret)));

    const int audioIndex = av_find_best_stream(fmtGuard.p, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (audioIndex < 0)
        return failure(result, QStringLiteral("没有可解码的音频流"));
    AVStream *stream = fmtGuard.p->streams[audioIndex];
    const AVCodecParameters *par = stream->codecpar;
    const AVCodec *decoderCodec = avcodec_find_decoder(par->codec_id);
    if (!decoderCodec)
        return failure(result, QStringLiteral("没有对应的音频解码器"));

    struct CodecGuard {
        AVCodecContext *p = nullptr;
        ~CodecGuard()
        {
            if (p)
                avcodec_free_context(&p);
        }
    } codecGuard;
    codecGuard.p = avcodec_alloc_context3(decoderCodec);
    if (!codecGuard.p)
        return failure(result, QStringLiteral("无法分配解码器"));
    ret = avcodec_parameters_to_context(codecGuard.p, par);
    if (ret < 0)
        return failure(result, QStringLiteral("无法配置解码器：%1").arg(avError(ret)));
    ret = avcodec_open2(codecGuard.p, decoderCodec, nullptr);
    if (ret < 0)
        return failure(result, QStringLiteral("无法打开解码器：%1").arg(avError(ret)));

    const int channels = codecGuard.p->ch_layout.nb_channels;
    const int inRate = codecGuard.p->sample_rate;
    if (channels <= 0 || inRate <= 0 || codecGuard.p->sample_fmt == AV_SAMPLE_FMT_NONE)
        return failure(result, QStringLiteral("音频流参数无效"));

    struct SwrGuard {
        SwrContext *p = nullptr;
        ~SwrGuard()
        {
            if (p)
                swr_free(&p);
        }
    } swrGuard;
    AVChannelLayout outLayout;
    av_channel_layout_default(&outLayout, 1);
    ret = swr_alloc_set_opts2(&swrGuard.p, &outLayout, AV_SAMPLE_FMT_S16, kOutputRate,
                              &codecGuard.p->ch_layout, codecGuard.p->sample_fmt, inRate, 0, nullptr);
    av_channel_layout_uninit(&outLayout);
    if (ret < 0 || !swrGuard.p)
        return failure(result, QStringLiteral("无法创建重采样器：%1").arg(avError(ret)));
    ret = swr_init(swrGuard.p);
    if (ret < 0)
        return failure(result, QStringLiteral("无法初始化重采样器：%1").arg(avError(ret)));

    const AVCodecDescriptor *desc = avcodec_descriptor_get(par->codec_id);
    result.quality.codec = desc ? QString::fromLatin1(desc->name) : QStringLiteral("unknown");
    result.quality.lossless = desc && (desc->props & AV_CODEC_PROP_LOSSLESS);
    result.quality.sampleRate = inRate;
    result.quality.channels = channels;
    if (result.quality.lossless) {
        int bits = par->bits_per_raw_sample;
        if (bits <= 0)
            bits = par->bits_per_coded_sample;
        if (bits <= 0)
            bits = av_get_bits_per_sample(par->codec_id);
        if (bits <= 0)
            bits = av_get_bytes_per_sample(codecGuard.p->sample_fmt) * 8;
        result.quality.bitDepth = bits > 0 ? bits : 0;
    }
    result.quality.valid = !result.quality.codec.isEmpty() && result.quality.sampleRate > 0;

    struct ChromaGuard {
        ChromaprintContext *p = nullptr;
        ~ChromaGuard()
        {
            if (p)
                chromaprint_free(p);
        }
    } chromaGuard;
    chromaGuard.p = chromaprint_new(CHROMAPRINT_ALGORITHM_DEFAULT);
    if (!chromaGuard.p)
        return failure(result, QStringLiteral("无法创建 Chromaprint 上下文"));
    if (!chromaprint_start(chromaGuard.p, kOutputRate, 1))
        return failure(result, QStringLiteral("无法启动指纹计算"));

    struct PacketGuard {
        AVPacket *p = nullptr;
        ~PacketGuard()
        {
            if (p)
                av_packet_free(&p);
        }
    } packetGuard;
    struct FrameGuard {
        AVFrame *p = nullptr;
        ~FrameGuard()
        {
            if (p)
                av_frame_free(&p);
        }
    } frameGuard;
    packetGuard.p = av_packet_alloc();
    frameGuard.p = av_frame_alloc();
    if (!packetGuard.p || !frameGuard.p)
        return failure(result, QStringLiteral("无法分配解码缓冲"));

    qint64 totalSamples = 0;
    qint64 audioBytes = 0;
    double sumSq = 0.0;
    int peak = 0;
    qint64 audibleSamples = 0;
    std::vector<int16_t> output;

    auto checkStop = [&]() -> bool {
        if (cancel.load()) {
            result.cancelled = true;
            return true;
        }
        if (std::chrono::steady_clock::now() >= guard.deadline) {
            result.timedOut = true;
            return true;
        }
        return false;
    };

    auto consumeFrame = [&](AVFrame *frame) -> bool {
        const int maxOut = swr_get_out_samples(swrGuard.p, frame->nb_samples) + 64;
        if (maxOut <= 0)
            return true;
        output.resize(size_t(maxOut));
        uint8_t *outData[1] = {reinterpret_cast<uint8_t *>(output.data())};
        const int converted = swr_convert(swrGuard.p, outData, maxOut,
                                          const_cast<const uint8_t **>(frame->extended_data),
                                          frame->nb_samples);
        if (converted < 0)
            return false;
        if (converted > 0) {
            if (!chromaprint_feed(chromaGuard.p, output.data(), converted))
                return false;
            totalSamples += converted;
            for (int i = 0; i < converted; ++i) {
                const int s = output[size_t(i)];
                const int a = s < 0 ? -s : s;
                if (a > peak)
                    peak = a;
                sumSq += double(s) * double(s);
                if (a > 32)
                    ++audibleSamples;
            }
        }
        return true;
    };

    bool decoderDone = false;
    int decodeErrors = 0;
    bool failed = false;
    QString decodeError;

    auto drainDecoder = [&]() -> bool {
        while (true) {
            if (checkStop())
                return false;
            ret = avcodec_receive_frame(codecGuard.p, frameGuard.p);
            if (ret == AVERROR(EAGAIN))
                return true;
            if (ret == AVERROR_EOF) {
                decoderDone = true;
                return true;
            }
            if (ret < 0) {
                /* 播放器可继续的局部损坏：跳过损坏帧继续解码，最终用解码覆盖率把关。 */
                ++decodeErrors;
                if (decodeErrors > 256) {
                    decodeError = QStringLiteral("损坏帧过多，无法可靠计算指纹");
                    return false;
                }
                continue;
            }
            const bool ok = consumeFrame(frameGuard.p);
            av_frame_unref(frameGuard.p);
            if (!ok) {
                decodeError = QStringLiteral("音频转换或指纹计算失败");
                return false;
            }
        }
    };

    while (!decoderDone && !failed) {
        if (checkStop())
            break;
        ret = av_read_frame(fmtGuard.p, packetGuard.p);
        if (ret < 0) {
            if (checkStop())
                break;
            if (ret != AVERROR_EOF) {
                decodeError = QStringLiteral("读取音频失败：%1").arg(avError(ret));
                failed = true;
                break;
            }
            /* 只有正常到达文件尾才排空解码器；中途读取出错的曲目不入库。 */
            ret = avcodec_send_packet(codecGuard.p, nullptr);
            if (ret < 0 && ret != AVERROR_EOF) {
                decodeError = QStringLiteral("无法结束解码：%1").arg(avError(ret));
                failed = true;
                break;
            }
            if (!drainDecoder())
                failed = !result.cancelled && !result.timedOut;
            break;
        }
        if (packetGuard.p->stream_index != audioIndex) {
            av_packet_unref(packetGuard.p);
            continue;
        }
        audioBytes += packetGuard.p->size;
        ret = avcodec_send_packet(codecGuard.p, packetGuard.p);
        if (ret == AVERROR(EAGAIN)) {
            if (!drainDecoder()) {
                av_packet_unref(packetGuard.p);
                failed = !result.cancelled && !result.timedOut;
                break;
            }
            ret = avcodec_send_packet(codecGuard.p, packetGuard.p);
        }
        av_packet_unref(packetGuard.p);
        if (ret < 0 && ret != AVERROR_EOF) {
            ++decodeErrors;
            if (decodeErrors > 256) {
                decodeError = QStringLiteral("损坏包过多，无法可靠计算指纹");
                failed = true;
                break;
            }
            continue;
        }
        if (!drainDecoder()) {
            failed = !result.cancelled && !result.timedOut;
            break;
        }
    }

    if (result.cancelled) {
        result.error = QStringLiteral("已取消");
        return result;
    }
    if (result.timedOut) {
        result.error = QStringLiteral("分析超时");
        return result;
    }
    if (failed)
        return failure(result, decodeError);

    /* 冲刷重采样器余下的样本。 */
    while (true) {
        if (checkStop()) {
            result.error = result.timedOut ? QStringLiteral("分析超时") : QStringLiteral("已取消");
            return result;
        }
        const int maxOut = swr_get_out_samples(swrGuard.p, 0) + 64;
        if (maxOut <= 0)
            break;
        output.resize(size_t(qMax(64, maxOut)));
        uint8_t *outData[1] = {reinterpret_cast<uint8_t *>(output.data())};
        const int converted = swr_convert(swrGuard.p, outData, int(output.size()), nullptr, 0);
        if (converted < 0) {
            result.error = QStringLiteral("重采样收尾失败：%1").arg(avError(converted));
            return result;
        }
        if (converted == 0)
            break;
        if (!chromaprint_feed(chromaGuard.p, output.data(), converted)) {
            result.error = QStringLiteral("指纹收尾失败");
            return result;
        }
        totalSamples += converted;
        for (int i = 0; i < converted; ++i) {
            const int s = output[size_t(i)];
            const int a = s < 0 ? -s : s;
            if (a > peak)
                peak = a;
            sumSq += double(s) * double(s);
            if (a > 32)
                ++audibleSamples;
        }
    }

    if (!chromaprint_finish(chromaGuard.p))
        return failure(result, QStringLiteral("无法完成指纹计算"));
    if (totalSamples <= 0)
        return failure(result, QStringLiteral("没有解出音频样本"));

    result.durationMs = totalSamples * 1000 / kOutputRate;

    if (decodeErrors > 0) {
        qint64 expectedMs = 0;
        if (stream->duration > 0 && stream->time_base.den > 0)
            expectedMs = qint64(double(stream->duration) * av_q2d(stream->time_base) * 1000.0);
        else if (fmtGuard.p->duration > 0)
            expectedMs = fmtGuard.p->duration / (AV_TIME_BASE / 1000);
        if (expectedMs > 0 && result.durationMs + qMax<qint64>(2000, expectedMs / 50) < expectedMs)
            return failure(result, QStringLiteral("解码严重不完整，只恢复了 %1 / %2 毫秒").arg(result.durationMs).arg(expectedMs));
    }

    uint32_t *raw = nullptr;
    int rawSize = 0;
    if (!chromaprint_get_raw_fingerprint(chromaGuard.p, &raw, &rawSize) || rawSize <= 0)
        return failure(result, QStringLiteral("指纹为空"));
    const QVector<quint32> rawCopy(raw, raw + rawSize);
    chromaprint_dealloc(raw);

    if (rawSize < FingerprintComparator::kMinFrames)
        return failure(result, QStringLiteral("有效音频太短，无法可靠比对"));
    if (peak < 32 || audibleSamples * 100 < totalSamples) {
        return failure(result, QStringLiteral("音频过轻或近乎静音，无法可靠比对"));
    }
    const QSet<quint32> unique(rawCopy.cbegin(), rawCopy.cend());
    if (unique.size() < 8)
        return failure(result, QStringLiteral("声学变化过少，无法可靠比对"));

    char *encoded = nullptr;
    int encodedSize = 0;
    if (!chromaprint_encode_fingerprint(rawCopy.constData(), rawCopy.size(),
                                        CHROMAPRINT_ALGORITHM_DEFAULT,
                                        &encoded, &encodedSize, 0) || encodedSize <= 0) {
        return failure(result, QStringLiteral("无法压缩指纹"));
    }
    result.compressed = QByteArray(encoded, encodedSize);
    chromaprint_dealloc(encoded);
    result.frameCount = rawSize;
    result.quality.bitRate = result.durationMs > 0
                                 ? (audioBytes * 8 * 1000 / result.durationMs)
                                 : par->bit_rate;
    result.ok = true;
    return result;
}

bool FingerprintComparator::decode(const QByteArray &compressed, QVector<quint32> *raw)
{
    if (!raw)
        return false;
    raw->clear();
    if (compressed.isEmpty())
        return false;
    uint32_t *ptr = nullptr;
    int size = 0;
    int algo = 0;
    if (!chromaprint_decode_fingerprint(compressed.constData(), compressed.size(),
                                        &ptr, &size, &algo, 0)
        || !ptr || size <= 0)
        return false;
    *raw = QVector<quint32>(ptr, ptr + size);
    chromaprint_dealloc(ptr);
    return true;
}

FingerprintMatchMetrics FingerprintComparator::compare(const QVector<quint32> &a,
                                                       const QVector<quint32> &b,
                                                       qint64 durationAMs, qint64 durationBMs)
{
    FingerprintMatchMetrics best;
    if (durationAMs <= 0 || durationBMs <= 0)
        return best;
    const qint64 delta = durationAMs > durationBMs ? durationAMs - durationBMs : durationBMs - durationAMs;
    best.durationOk = delta < FingerprintAnalyzer::kMaxDurationDeltaMs;
    if (!best.durationOk)
        return best;
    if (a.size() < kMinFrames || b.size() < kMinFrames)
        return best;

    const int nA = int(a.size());
    const int nB = int(b.size());
    double bestWhole = -1.0;
    double bestWorst = 0.0;
    double bestCoverage = 0.0;
    int bestOffset = 0;
    int bestOverlap = 0;

    for (int shift = -kMaxOffsetFrames; shift <= kMaxOffsetFrames; ++shift) {
        const int i0 = qMax(0, -shift);
        const int j0 = qMax(0, shift);
        const int overlap = qMin(nA - i0, nB - j0);
        if (overlap < kMinFrames)
            continue;
        const double coverage = double(overlap) / double(qMax(nA, nB));
        if (coverage < kMinCoverage)
            continue;

        std::vector<float> sim(static_cast<size_t>(overlap), 0.0f);
        double sum = 0.0;
        for (int k = 0; k < overlap; ++k) {
            const unsigned diff = a[i0 + k] ^ b[j0 + k];
            const float s = 1.0f - float(__builtin_popcount(diff)) / 32.0f;
            sim[size_t(k)] = s;
            sum += s;
        }
        const double whole = sum / double(overlap);
        if (whole <= bestWhole)
            continue;

        /* 滑动窗口最低分用前缀和计算，内存只有一维相似度序列。 */
        const int window = qMin(kWindowFrames, overlap);
        const int step = qMax(1, window / 2);
        std::vector<double> prefix(static_cast<size_t>(overlap) + 1, 0.0);
        for (int k = 0; k < overlap; ++k)
            prefix[size_t(k) + 1] = prefix[size_t(k)] + double(sim[size_t(k)]);
        double worst = std::numeric_limits<double>::infinity();
        for (int start = 0; start + window <= overlap; start += step) {
            const double avg = (prefix[size_t(start + window)] - prefix[size_t(start)]) / double(window);
            if (avg < worst)
                worst = avg;
        }
        if (!std::isfinite(worst))
            worst = whole;

        bestWhole = whole;
        bestWorst = worst;
        bestCoverage = coverage;
        bestOffset = shift;
        bestOverlap = overlap;
    }

    if (bestWhole < 0.0)
        return best;
    best.wholeSimilarity = bestWhole;
    best.worstWindowSimilarity = bestWorst;
    best.coverage = bestCoverage;
    best.offsetFrames = bestOffset;
    best.overlapFrames = bestOverlap;
    best.passed = bestWhole >= kMinWholeSimilarity
                  && bestWorst >= kMinWindowSimilarity
                  && bestCoverage >= kMinCoverage;
    return best;
}
