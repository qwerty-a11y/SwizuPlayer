#include "LoudnessAnalyzer.h"
#include "AudioDecoder.h"
#include "../core/EngineConfig.h"
#include "../plugin/DecoderFactory.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace {

/*! K 加权的系数推导，与 FFmpeg libavfilter/f_ebur128.c 的 config_audio_input 一致。

    规范只给 48 kHz 的一组系数，其它采样率要用模拟原型重新设计。这里用的是
    预畸变双线性变换（tan(π·f0/fs)）而不是常见的 RBJ cookbook 公式——两者在
    低频差别不大，但高架那一段的曲线不同，整曲响度会差到 1 dB 以上。
    对照 FFmpeg 的 loudnorm 实测过，同一文件两者现在能对上。 */
constexpr double kShelfF0 = 1681.974450955533;
constexpr double kShelfGainDb = 3.999843853973347;
constexpr double kShelfQ = 0.7071752369554196;
/*! 高架的形状指数，不是简单的 sqrt */
constexpr double kShelfVbPower = 0.4996667741545416;

constexpr double kHighPassF0 = 38.13547087602444;
constexpr double kHighPassQ = 0.5003270373238773;

constexpr double kPi = 3.14159265358979323846;

/*! 二阶节，转置直接 II 型。 */
struct Biquad {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
    double z1 = 0.0, z2 = 0.0;

    double process(double x)
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

void designHighShelf(Biquad &q, double fs)
{
    const double K = std::tan(kPi * kShelfF0 / fs);
    const double Vh = std::pow(10.0, kShelfGainDb / 20.0);
    const double Vb = std::pow(Vh, kShelfVbPower);
    const double a0 = 1.0 + K / kShelfQ + K * K;

    q.b0 = (Vh + Vb * K / kShelfQ + K * K) / a0;
    q.b1 = 2.0 * (K * K - Vh) / a0;
    q.b2 = (Vh - Vb * K / kShelfQ + K * K) / a0;
    q.a1 = 2.0 * (K * K - 1.0) / a0;
    q.a2 = (1.0 - K / kShelfQ + K * K) / a0;
}

void designHighPass(Biquad &q, double fs)
{
    const double K = std::tan(kPi * kHighPassF0 / fs);
    const double a0 = 1.0 + K / kHighPassQ + K * K;

    /* 通带增益归一化在 a1/a2 里完成，b 保持 [1, -2, 1] 不动 */
    q.b0 = 1.0;
    q.b1 = -2.0;
    q.b2 = 1.0;
    q.a1 = 2.0 * (K * K - 1.0) / a0;
    q.a2 = (1.0 - K / kHighPassQ + K * K) / a0;
}

/*! 从任意采样格式取出一个归一化到 [-1, 1] 的值。

    QByteArray 不保证按样本宽度对齐，统一用 memcpy 取，不做指针强转。 */
inline double sampleAt(const char *p, SampleFormat f)
{
    switch (f) {
    case SampleFormat::U8:  { quint8 v = 0;  memcpy(&v, p, 1); return (double(v) - 128.0) / 128.0; }
    case SampleFormat::S16: { qint16 v = 0;  memcpy(&v, p, 2); return double(v) / 32768.0; }
    case SampleFormat::S32: { qint32 v = 0;  memcpy(&v, p, 4); return double(v) / 2147483648.0; }
    case SampleFormat::F32: { float v = 0;   memcpy(&v, p, 4); return double(v); }
    case SampleFormat::F64: { double v = 0;  memcpy(&v, p, 8); return v; }
    default: return 0.0;
    }
}

/*! 一个 100 ms 短块的加权平方和。400 ms 窗由连续四个短块相加得到，
    这样窗口之间天然重叠 75%，不必维护滑动缓冲。 */
struct Segment {
    double sumSq = 0.0;
    /*! 这一段里未加权的最大幅度。波形图要画的是用户实际听到的轮廓，
        所以取原始采样；K 加权只用于响度统计，画进波形会失真。 */
    double peak = 0.0;
};

/*! BS.1770 的响度是各声道均方**相加**，分母是每声道的采样点数。
    段长固定，所以分母可以用常数算，不必逐段数样本。 */

double loudnessOf(double meanSquare)
{
    if (meanSquare <= 0.0)
        return -200.0;
    return -0.691 + 10.0 * std::log10(meanSquare);
}

double meanOf(const std::vector<double> &v, const std::vector<bool> &keep)
{
    double sum = 0.0;
    qint64 n = 0;
    for (size_t i = 0; i < v.size(); ++i) {
        if (!keep[i])
            continue;
        sum += v[i];
        ++n;
    }
    return n > 0 ? sum / double(n) : 0.0;
}

} // namespace

bool LoudnessAnalyzer::measure(const QString &filePath, TrackLoudness &out, QString *error)
{
    out = TrackLoudness();

    auto decoder = DecoderFactory::create(filePath, {});
    if (!decoder) {
        if (error)
            *error = QStringLiteral("没有能处理该文件的格式");
        return false;
    }
    if (!decoder->open(filePath, error))
        return false;

    const double fs = double(decoder->sourceSampleRate());

    /* 采样率拿不到就没法切段：段长会退化成 1 个样本，向 vector 里灌几千万个
       节点，堆当场写坏。宁可报错也不能带着这个值往下跑。 */
    if (!(fs >= 1000.0) || fs > 1000000.0) {
        decoder->close();
        if (error)
            *error = QStringLiteral("解码器没有报告有效的采样率");
        return false;
    }

    /* K 加权必须每个声道各用一套滤波器。共用一套的话，右声道的样本会接在
       左声道的滤波器状态后面继续算，两个声道互相污染，结果完全不可信。 */
    constexpr int kMaxChannels = 8;
    QVector<Biquad> shelf(kMaxChannels), highPass(kMaxChannels);
    for (int ch = 0; ch < kMaxChannels; ++ch) {
        designHighShelf(shelf[ch], fs);
        designHighPass(highPass[ch], fs);
    }

    const qint64 segmentSamples = qint64(fs * 0.1);   // 100 ms，每声道的采样点数
    constexpr int kWindowSegments = 4;                // 400 ms
    constexpr double kAbsoluteGate = -70.0;
    constexpr double kRelativeGate = -10.0;

    /* 稀疏度要的时间分辨率比 BS.1770 细得多：一次敲击只持续几毫秒，
       100 ms 的段根本看不出来，必须切到毫秒级微段再拼短窗。 */
    const SparsityConfig &sparsity = EngineConfig::instance().sparsity;
    const qint64 microSamples = qMax<qint64>(1, qint64(fs * sparsity.hopMs / 1000.0));
    const int microPerWindow = qMax(1, int(std::lround(sparsity.windowMs / sparsity.hopMs)));

    std::vector<Segment> segments;
    std::vector<double> microSums;   // 每个微段的加权平方和
    double peak = 0.0;
    qint64 elapsed = 0;   // 已处理的每声道采样点数

    AudioFrame frame;
    while (decoder->readFrame(frame)) {
        const int bytes = bytesPerSample(frame.format);
        if (bytes <= 0 || frame.planes.isEmpty())
            continue;

        /* 两种布局都要走对：
           planar —— 每个平面是一整个声道，第 i 个值就是第 elapsed+i 个时刻；
           packed —— 只有一个平面，样本值是交错的，时间点要按声道数折算。 */
        const bool packed = (frame.planes.size() == 1 && frame.channels > 1);
        const int channels = qMax(1, frame.channels);

        for (int pi = 0; pi < frame.planes.size(); ++pi) {
            const QByteArray &plane = frame.planes[pi];
            const qsizetype n = plane.size() / bytes;
            const char *base = plane.constData();

            for (qsizetype i = 0; i < n; ++i) {
                const qint64 t = packed ? (elapsed + qint64(i) / channels)
                                        : (elapsed + qint64(i));
                const int ch = qMin(packed ? int(i % channels) : pi, kMaxChannels - 1);

                const double raw = sampleAt(base + i * bytes, frame.format);

                /* 峰值取未加权的原始采样：K 加权会改变幅度，不能用来判削波 */
                const double a = std::fabs(raw);
                if (a > peak)
                    peak = a;

                double y = shelf[ch].process(raw);
                y = highPass[ch].process(y);

                const double sq = y * y;

                const qint64 seg = t / segmentSamples;
                if (seg >= qint64(segments.size()))
                    segments.resize(size_t(seg) + 1);

                Segment &s = segments[size_t(seg)];
                s.sumSq += sq;
                if (a > s.peak)
                    s.peak = a;

                const qint64 mic = t / microSamples;
                if (mic >= qint64(microSums.size()))
                    microSums.resize(size_t(mic) + 1);
                microSums[size_t(mic)] += sq;
            }
        }

        elapsed += frame.samples;
    }
    decoder->close();

    if (segments.empty()) {
        if (error)
            *error = QStringLiteral("没有读到任何采样");
        return false;
    }



    /* 400 ms 窗，步长 100 ms */
    /* 一个窗固定覆盖 kWindowSegments 段，每段 segmentSamples 个采样点，
       所以分母是常数，不必逐段去数 */
    const double windowSamples = double(kWindowSegments) * double(segmentSamples);

    std::vector<double> blocks;
    for (size_t i = 0; i + kWindowSegments <= segments.size(); ++i) {
        double sum = 0.0;
        for (int k = 0; k < kWindowSegments; ++k)
            sum += segments[i + k].sumSq;
        blocks.push_back(sum / windowSamples);
    }

    /* 曲目短到一个 400 ms 窗都凑不齐时，整曲当作一块 */
    if (blocks.empty()) {
        double sum = 0.0;
        for (const Segment &s : segments)
            sum += s.sumSq;
        if (!segments.empty())
            blocks.push_back(sum / (double(segments.size()) * double(segmentSamples)));
    }

    if (blocks.empty()) {
        if (error)
            *error = QStringLiteral("没有可用的测量块");
        return false;
    }

    /* 第一道门：丢掉绝对静音块 */
    std::vector<bool> keepAbs(blocks.size(), false);
    for (size_t i = 0; i < blocks.size(); ++i)
        keepAbs[i] = loudnessOf(blocks[i]) > kAbsoluteGate;

    const double absMean = meanOf(blocks, keepAbs);
    if (absMean <= 0.0) {
        if (error)
            *error = QStringLiteral("整曲低于绝对门限");
        return false;
    }

    /* 第二道门：相对门限按第一次的结果下沉 10 LU */
    const double relative = loudnessOf(absMean) + kRelativeGate;
    std::vector<bool> keepRel(blocks.size(), false);
    for (size_t i = 0; i < blocks.size(); ++i)
        keepRel[i] = keepAbs[i] && loudnessOf(blocks[i]) > relative;

    const double finalMean = meanOf(blocks, keepRel);
    out.lufsBs1770 = loudnessOf(finalMean > 0.0 ? finalMean : absMean);
    out.peakDb = 20.0 * std::log10(peak + 1e-20);

    /* 稀疏度：短窗响度的分布宽度。

       密集素材的短窗电平挤在一起，高、低分位只差几 dB；稀疏瞬态则是大多
       数窗贴着底噪、少数窗冲得很高，分布被拉成一条长尾。这个宽度与音色和
       频谱无关，纯粹是「能量在时间上有多集中」。 */
    std::vector<double> microLevels;
    microLevels.reserve(microSums.size());
    if (microSums.size() >= size_t(microPerWindow)) {
        const double winSamples = double(microPerWindow) * double(microSamples);
        for (size_t i = 0; i + size_t(microPerWindow) <= microSums.size(); ++i) {
            double sum = 0.0;
            for (int k = 0; k < microPerWindow; ++k)
                sum += microSums[i + size_t(k)];
            const double level = loudnessOf(sum / winSamples);
            if (level > kAbsoluteGate)
                microLevels.push_back(level);
        }
    }

    out.sparsityDb = 0.0;
    out.lufsSparsity = out.lufsBs1770;

    if (microLevels.size() >= 2) {
        std::sort(microLevels.begin(), microLevels.end());

        /* 分位取线性插值，与标定时用的 numpy.percentile 默认算法一致 */
        const auto percentile = [&microLevels](double p) {
            const double pos = p * double(microLevels.size() - 1);
            const size_t lo = size_t(std::floor(pos));
            if (lo + 1 >= microLevels.size())
                return microLevels.back();
            const double frac = pos - double(lo);
            return microLevels[lo] * (1.0 - frac) + microLevels[lo + 1] * frac;
        };

        out.sparsityDb = percentile(sparsity.percentileHigh)
                         - percentile(sparsity.percentileLow);
        const double excess = std::max(0.0, out.sparsityDb - sparsity.thresholdDb);
        out.lufsSparsity = out.lufsBs1770 + excess * sparsity.weight;
    }

    /* 波形包络：固定 512 个点，每点取该区间内的最大瞬时幅度。

       512 点铺到几百像素宽的画布上接近柱状连续，看得出瞬态的形状；
       点数太少会糊成一条带子，看起来不像波形而像进度条。 */
    const int points = std::min<int>(kMaxEnvelopePoints, int(segments.size()));
    out.envelope.resize(points);
    for (int i = 0; i < points; ++i) {
        const size_t from = size_t(double(segments.size()) * i / points);
        const size_t to = size_t(double(segments.size()) * (i + 1) / points);
        double mx = 0.0;
        for (size_t k = from; k < to && k < segments.size(); ++k)
            mx = std::max(mx, segments[k].peak);
        out.envelope[i] = float(std::min(1.0, mx));
    }

    return true;
}
