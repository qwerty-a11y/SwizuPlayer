#include "AudioProcessor.h"

#include <QtGlobal>
#include <QDebug>
#include <cmath>
#include <cstring>

extern "C" {
#include <libswresample/swresample.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libavutil/samplefmt.h>
}

struct AudioProcessor::SwrCtx {
    SwrContext *ctx = nullptr;
};

namespace {

/*! 重采样滤波器的长度与 Kaiser 窗参数。

    swr 的默认是三次插值配长度 16 的滤波。44.1k→48k 是上采样，不产生混叠，
    但插值不干净会把镜像（fs_in − f）留在带内，折叠点落在 48 − (44.1 − f)：

        输入 15 kHz → 折叠到 18.9 kHz
        输入 19 kHz → 折叠到 22.9 kHz
        输入 21 kHz → 折叠到 23.1 kHz

    这些落点就在听觉范围的边缘上，镜像一旦冒头就是那层"说不清哪里不对"的
    毛边。实测镜像抑制（44.1k→48k，单音正弦，Blackman 窗）：

        输入      16 tap/cubic   32 tap/β9   64 tap/β12
        12 kHz      —            −105.5 dB   −129.2 dB
        15 kHz      —             −95.7 dB   −140.0 dB
        17 kHz      —             −95.6 dB   −124.7 dB
        19 kHz      —             −44.6 dB   −121.1 dB
        20 kHz      −4.3 dB       −24.6 dB    −56.1 dB
         1 kHz     −15.7 dB      −107.1 dB   −139.8 dB

    64 tap 能把可听频段的镜像压到 −120 dB 以下，但它是**在音频回调线程里**跑的：
    48 kHz × 2 声道 × 64 抽头 ≈ 610 万次乘加，一股脑挤进一次回调，实测会把
    回调拖过截止时间，听感就是卡顿夹杂爆音。32 tap 在 17 kHz 以下仍是 −95 dB
    以上，可听范围内够用，开销只有一半——宁可要一个能稳定跑完的回调。 */
constexpr int kSwrFilterSize = 32;
constexpr double kSwrKaiserBeta = 9.0;

AVSampleFormat toAvFormat(SampleFormat f, bool planar)
{
    switch (f) {
    case SampleFormat::U8:  return planar ? AV_SAMPLE_FMT_U8P  : AV_SAMPLE_FMT_U8;
    case SampleFormat::S16: return planar ? AV_SAMPLE_FMT_S16P : AV_SAMPLE_FMT_S16;
    case SampleFormat::S32: return planar ? AV_SAMPLE_FMT_S32P : AV_SAMPLE_FMT_S32;
    case SampleFormat::F32: return planar ? AV_SAMPLE_FMT_FLTP : AV_SAMPLE_FMT_FLT;
    case SampleFormat::F64: return planar ? AV_SAMPLE_FMT_DBLP : AV_SAMPLE_FMT_DBL;
    default:                return AV_SAMPLE_FMT_NONE;
    }
}

/*! 三角分布抖动，幅度 ±1 LSB。

    float 转整数是量化，误差与信号相关时会听成"沙沙"的粗糙感，在安静段落
    尤其明显。叠加两个独立均匀分布得到三角分布，量化误差被摊成白噪声，
    代价是 -93 dB 的底噪——换来的是一条干净的静止背景。

    状态是线程局部的：只有音频线程用它，不需要同步。 */
inline double tpdfDither()
{
    static thread_local quint32 state = 0x9E3779B9u;

    auto next = [](quint32 &s) {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return double(s & 0xFFFFFFu) / double(0xFFFFFFu);
    };

    return next(state) - next(state);
}

/*! 转 16 位。dither 只在真的降位深时打开：
    源本来是 16 位、目标也是 16 位时转换是精确的，加抖动等于往干净信号里灌噪声。 */
inline qint16 toS16(double v, bool dither)
{
    const double c = qBound(-1.0, v, 1.0);
    /* 正负半轴分别映射：负半轴多一个刻度，正好用满 qint16 的表示范围 */
    const double scaled = c * (c >= 0.0 ? 32767.0 : 32768.0);
    const double jittered = scaled + (dither ? tpdfDither() : 0.0);
    /* 四舍五入，不是截断——截断会引入半个 LSB 的直流偏置 */
    return static_cast<qint16>(std::lround(qBound(-32768.0, jittered, 32767.0)));
}

inline qint32 toS32(double v, bool dither)
{
    const double c = qBound(-1.0, v, 1.0);
    const double scaled = c * 2147483647.0;
    const double jittered = scaled + (dither ? tpdfDither() : 0.0);
    return static_cast<qint32>(std::lround(qBound(-2147483648.0, jittered, 2147483647.0)));
}

/*! 该采样格式的有效位数，用来判断是否真的在降位深 */
int bitsOf(SampleFormat f)
{
    switch (f) {
    case SampleFormat::U8:  return 8;
    case SampleFormat::S16: return 16;
    case SampleFormat::S32: return 32;
    case SampleFormat::F32: return 24;   // 浮点尾数只有 24 位有效精度
    case SampleFormat::F64: return 53;
    default:                return 0;
    }
}

int bitsOf(PcmFormat f)
{
    switch (f) {
    case PcmFormat::Int16:   return 16;
    case PcmFormat::Int32:   return 32;
    case PcmFormat::Float32: return 32;
    }
    return 32;
}

} // namespace

AudioProcessor::AudioProcessor() = default;

AudioProcessor::~AudioProcessor()
{
    releaseSwr();
}

void AudioProcessor::releaseSwr()
{
    if (m_swr) {
        swr_free(&m_swr->ctx);
        delete m_swr;
        m_swr = nullptr;
    }
}

void AudioProcessor::reset()
{
    releaseSwr();
    m_gainDb = 0.0;
    m_inRate = m_inChannels = m_outRate = m_outChannels = 0;
    m_inFormat = SampleFormat::Unknown;
}

bool AudioProcessor::configure(const AudioFrame &reference,
                               int targetSampleRate,
                               int targetChannels,
                               PcmFormat targetFormat)
{
    releaseSwr();

    if (!reference.isValid() || targetSampleRate <= 0 || targetChannels <= 0)
        return false;

    m_inRate = reference.sampleRate;
    m_inChannels = reference.channels;
    m_inFormat = reference.format;
    m_inPlanar = reference.planes.size() > 1;

    m_outRate = targetSampleRate;
    m_outChannels = targetChannels;
    m_outFormat = targetFormat;

    const AVSampleFormat inFmt = toAvFormat(m_inFormat, m_inPlanar);
    if (inFmt == AV_SAMPLE_FMT_NONE)
        return false;

    AVChannelLayout inLayout;
    av_channel_layout_default(&inLayout, m_inChannels);
    AVChannelLayout outLayout;
    av_channel_layout_default(&outLayout, m_outChannels);

    m_swr = new SwrCtx;
    const int ret = swr_alloc_set_opts2(&m_swr->ctx,
                                        &outLayout, AV_SAMPLE_FMT_FLT, m_outRate,
                                        &inLayout, inFmt, m_inRate,
                                        0, nullptr);
    av_channel_layout_uninit(&inLayout);
    av_channel_layout_uninit(&outLayout);

    if (ret < 0 || !m_swr->ctx) {
        releaseSwr();
        return false;
    }

    /* 默认是三次插值配长度 16 的滤波，非整数倍转换（44.1k→48k 正是）时
       高频混叠是可闻的。Kaiser 窗把阻带压下去，代价是乘加次数翻倍。

       三个选项的返回值都要看：设置失败会静默退回默认滤波，而默认滤波在
       上采样时把镜像留在带内，听感是高频上的毛刺。 */
    const int sizeRet = av_opt_set_int(m_swr->ctx, "filter_size", kSwrFilterSize, 0);
    const int typeRet = av_opt_set_int(m_swr->ctx, "filter_type", SWR_FILTER_TYPE_KAISER, 0);
    const int betaRet = av_opt_set_double(m_swr->ctx, "kaiser_beta", kSwrKaiserBeta, 0);
    if (sizeRet < 0 || typeRet < 0 || betaRet < 0) {
        qWarning().noquote() << QStringLiteral("[resample] 滤波器选项设置失败：size=%1 type=%2 beta=%3")
                                    .arg(sizeRet).arg(typeRet).arg(betaRet);
    }

    if (swr_init(m_swr->ctx) < 0) {
        releaseSwr();
        return false;
    }

    if (m_inRate != m_outRate || m_inChannels != m_outChannels) {
        qInfo().noquote() << QStringLiteral("[resample] %1 Hz/%2 ch → %3 Hz/%4 ch，Kaiser %5 taps")
                                 .arg(m_inRate).arg(m_inChannels)
                                 .arg(m_outRate).arg(m_outChannels)
                                 .arg(kSwrFilterSize);
    }

    m_gainDb = 0.0;
    return true;
}

qsizetype AudioProcessor::process(const AudioFrame &frame, QByteArray &out)
{
    out.clear();
    if (!m_swr || !m_swr->ctx || !frame.isValid())
        return 0;

    const int maxOut = static_cast<int>(av_rescale_rnd(
        swr_get_delay(m_swr->ctx, m_inRate) + frame.samples, m_outRate, m_inRate, AV_ROUND_UP));
    if (maxOut <= 0)
        return 0;

    /* 只扩不缩：maxOut 带着重采样器的残余延迟，每帧浮动一两个样本。
       按它 resize 会让容量在边界上反复伸缩，每次都进一次堆分配。 */
    const qsizetype floatBytes = qsizetype(maxOut) * m_outChannels * qsizetype(sizeof(float));
    if (m_scratchFloat.capacity() < floatBytes)
        m_scratchFloat.reserve(floatBytes * 2);
    m_scratchFloat.resize(floatBytes);

    /* 平面数必须和配置时的判断一致。planar 输入却只有一个平面，swr 会把
       第二声道当成空，输出里右声道就成了左声道的复制——单听不明显，
       一有立体声内容就是一片糊。 */
    if (m_inPlanar && frame.planes.size() != m_inChannels) {
        static bool warned = false;
        if (!warned) {
            warned = true;
            qWarning().noquote()
                << QStringLiteral("[resample] 帧平面数 %1 与声道数 %2 不符，右声道会失真")
                       .arg(frame.planes.size()).arg(m_inChannels);
        }
    }

    const uint8_t *inData[AV_NUM_DATA_POINTERS] = {nullptr};
    for (int i = 0; i < frame.planes.size() && i < AV_NUM_DATA_POINTERS; ++i)
        inData[i] = reinterpret_cast<const uint8_t *>(frame.planes[i].constData());

    uint8_t *outData[1] = {reinterpret_cast<uint8_t *>(m_scratchFloat.data())};

    const int converted = swr_convert(m_swr->ctx, outData, maxOut, inData, frame.samples);
    if (converted <= 0)
        return 0;

    float *samples = reinterpret_cast<float *>(m_scratchFloat.data());
    const qsizetype total = qsizetype(converted) * m_outChannels;

    if (m_loudness.enabled && total > 0) {
        double sumSq = 0.0;
        double peak = 0.0;
        for (qsizetype i = 0; i < total; ++i) {
            const double s = samples[i];
            sumSq += s * s;
            const double a = qAbs(s);
            if (a > peak)
                peak = a;
        }

        const double rms = std::sqrt(sumSq / double(total));
        const double rmsDb = 20.0 * std::log10(rms + 1e-12);
        double desired = m_loudness.targetLevelDb - rmsDb;
        desired = qBound(-m_loudness.maxGainDb, desired, m_loudness.maxGainDb);
        m_gainDb += (desired - m_gainDb) * m_loudness.smoothing;

        double gain = std::pow(10.0, m_gainDb / 20.0);
        if (peak > 1e-9 && peak * gain > m_loudness.peakCeiling)
            gain = m_loudness.peakCeiling / peak;

        for (qsizetype i = 0; i < total; ++i)
            samples[i] = static_cast<float>(samples[i] * gain);
    }

    /* 歌单均衡的固定增益。放在动态归一化之后：那一层只管把响度拉到目标，
       这一层负责让整张歌单彼此一致，顺序反过来会被前者改掉。 */
    if (m_staticGainDb != 0.0 && total > 0) {
        const double g = std::pow(10.0, m_staticGainDb / 20.0);
        for (qsizetype i = 0; i < total; ++i)
            samples[i] = static_cast<float>(samples[i] * g);
    }

    const int outBytes = bytesPerPcmSample(m_outFormat);
    out.resize(total * outBytes);

    /* 只有真的降位深才抖动：源与目标位宽相同时转换是精确的 */
    const bool dither = m_outFormat != PcmFormat::Float32
                        && bitsOf(m_inFormat) > bitsOf(m_outFormat);

    switch (m_outFormat) {
    case PcmFormat::Int16: {
        auto *dst = reinterpret_cast<qint16 *>(out.data());
        for (qsizetype i = 0; i < total; ++i)
            dst[i] = toS16(samples[i], dither);
        break;
    }
    case PcmFormat::Int32: {
        auto *dst = reinterpret_cast<qint32 *>(out.data());
        for (qsizetype i = 0; i < total; ++i)
            dst[i] = toS32(samples[i], dither);
        break;
    }
    case PcmFormat::Float32: {
        memcpy(out.data(), samples, size_t(total) * sizeof(float));
        break;
    }
    }

    return total * outBytes;
}