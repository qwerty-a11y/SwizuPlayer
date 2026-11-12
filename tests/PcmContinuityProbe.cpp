/*! 音频连续性探针。

    按播放链路的真实参数把一首曲目跑一遍：解码 → 重采样 → 位深转换，
    然后逐样本检查相邻差值。

    「撕裂」在波形上就是不该出现的跳变。一个正常的音频信号，相邻样本的
    差值有明确的量级；一旦出现帧边界错位、缓冲拼接错误或重采样相位断裂，
    就会在固定周期上冒出远超量级的尖峰。把尖峰的位置和相邻间隔打出来，
    周期是多少就指向哪一层。

    用法：pcmContinuityProbe <音频文件> [目标采样率] [目标声道] */

#include <QCoreApplication>
#include <QVector>
#include <QDebug>

#include <algorithm>
#include <cmath>

#include <QFile>
#include <QDataStream>

#include "audio/AudioProcessor.h"
#include "audio/AudioTypes.h"
#include "plugin/BuiltinFormatPlugins.h"
#include "plugin/DecoderFactory.h"
#include "plugin/FormatPluginRegistry.h"

namespace {

/*! 跳变的判据不是绝对差值，而是「这点远超它周围的常态」。

    音乐本身有瞬态：鼓点、拨弦的起音，相邻差值同样可以很大，用固定阈值
    会把这些全算进来。撕裂的特征是孤立——前后几十个样本都很平缓，唯独
    这一点陡一下。所以拿它跟邻域差值的水平比。 */
constexpr int kNeighborRadius = 64;
constexpr double kSpikeRatio = 10.0;
/*! 绝对下限：再陡也要有这点幅度才值得看。

    定在 0.1 而不是更低，有两个原因：低位噪声里比值没有意义；
    候选点少了，逐个算邻域中位数的代价才受得住。 */
constexpr double kSpikeFloor = 0.1;

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("SwizuPlayer"));
    app.setOrganizationName(QStringLiteral("Swizu"));

    FormatPluginRegistry::instance().registerBuiltin(swizuMidiFormatPlugin(), swizuMidiManifest());
    FormatPluginRegistry::instance().registerBuiltin(swizuFfmpegFormatPlugin(), swizuFfmpegManifest());

    const QStringList args = app.arguments();
    if (args.size() < 2) {
        qCritical().noquote() << "用法: pcmContinuityProbe <音频文件> [采样率] [声道]";
        return 2;
    }

    /* 自检：喂一段左右不同频的正弦，看输出两端是不是还各是各的。
       两步就能判定 swr 有没有把右声道喂成左声道的复制。 */
    if (args.at(1) == QLatin1String("--selftest")) {
        constexpr int kIn = 44100;
        constexpr double kPi = 3.14159265358979323846;

        AudioFrame probe;
        probe.sampleRate = kIn;
        probe.channels = 2;
        probe.format = SampleFormat::F32;
        probe.samples = kIn;
        probe.planes.resize(2);
        for (int ch = 0; ch < 2; ++ch) {
            QByteArray &p = probe.planes[ch];
            p.resize(kIn * int(sizeof(float)));
            auto *v = reinterpret_cast<float *>(p.data());
            const double freq = (ch == 0) ? 440.0 : 880.0;
            for (int i = 0; i < kIn; ++i)
                v[i] = float(0.5 * std::sin(2.0 * kPi * freq * double(i) / double(kIn)));
        }

        AudioProcessor proc;
        if (!proc.configure(probe, 48000, 2, PcmFormat::Float32)) {
            qCritical().noquote() << "配置失败";
            return 1;
        }

        /* 反复喂同一段：单帧对不代表连着一千帧还对。重采样器跨调用的
           内部状态才是嫌疑所在，所以这里连着跑，一有偏离立刻报。 */
        QByteArray out;
        int firstBad = -1;
        for (int round = 1; round <= 2000; ++round) {
            proc.process(probe, out);
            const auto *f = reinterpret_cast<const float *>(out.constData());
            const qsizetype framesOut = out.size() / qsizetype(sizeof(float)) / 2;

            double hz[2] = {0.0, 0.0};
            for (int ch = 0; ch < 2; ++ch) {
                int crossings = 0;
                for (qsizetype i = 1; i < framesOut; ++i) {
                    const float prev = f[(i - 1) * 2 + ch];
                    const float cur = f[i * 2 + ch];
                    if ((prev <= 0.0f) != (cur <= 0.0f))
                        ++crossings;
                }
                hz[ch] = double(crossings) / 2.0 * 48000.0 / double(framesOut);
            }

            /* 容差按过零率估计的粗糙度给，±15 Hz 以外就是真的串了 */
            if (std::fabs(hz[0] - 440.0) > 15.0 || std::fabs(hz[1] - 880.0) > 15.0) {
                firstBad = round;
                qInfo().noquote() << QStringLiteral("[selftest] 第 %1 轮出错：L=%2 Hz R=%3 Hz")
                                         .arg(round).arg(hz[0], 0, 'f', 0).arg(hz[1], 0, 'f', 0);
                break;
            }
            if (round == 1 || round % 500 == 0)
                qInfo().noquote() << QStringLiteral("[selftest] 第 %1 轮正常：L=%2 Hz R=%3 Hz")
                                         .arg(round).arg(hz[0], 0, 'f', 0).arg(hz[1], 0, 'f', 0);
        }

        if (firstBad < 0)
            qInfo().noquote() << "[selftest] 2000 轮全部正常";
        return 0;
    }

    const QString path = args.at(1);
    const int targetRate = args.size() > 2 ? args.at(2).toInt() : 48000;
    const int targetChannels = args.size() > 3 ? args.at(3).toInt() : 2;

    auto decoder = DecoderFactory::create(path);
    QString error;
    if (!decoder || !decoder->open(path, &error)) {
        qCritical().noquote() << "打开失败:" << error;
        return 1;
    }

    AudioFrame first;
    if (!decoder->readFrame(first)) {
        qCritical().noquote() << "读不到首帧";
        return 1;
    }

    AudioProcessor processor;
    if (!processor.configure(first, targetRate, targetChannels, PcmFormat::Float32)) {
        qCritical().noquote() << "处理器配置失败";
        return 1;
    }

    qInfo().noquote() << QStringLiteral("[probe] %1 → %2 Hz / %3 ch / f32")
                             .arg(path).arg(targetRate).arg(targetChannels);

    /* 全部 PCM 摊平成一个 float 序列，方便按样本下标看间隔 */
    QVector<float> pcm;
    QByteArray scratch;
    QVector<qsizetype> frameOffsets;   // 每个处理帧的起始样本下标

    static int reported = 0;
    int samePlaneFrames = 0;

    /* 解码器交出来的原始平面，原样攒下来。
       重采样之后比不出是谁的错，只有把解码这一步单独拎出来，
       和 ffmpeg 的解码结果逐样本对，才能确定问题在哪一层。 */
    QVector<float> decL, decR;

    auto drain = [&](const AudioFrame &f) {
        if (f.planes.size() >= 2 && f.samples > 0) {
            const auto *l = reinterpret_cast<const float *>(f.planes[0].constData());
            const auto *r = reinterpret_cast<const float *>(f.planes[1].constData());
            const qsizetype nL = f.planes[0].size() / qsizetype(sizeof(float));
            const qsizetype nR = f.planes[1].size() / qsizetype(sizeof(float));
            const qsizetype oL = decL.size();
            const qsizetype oR = decR.size();
            decL.resize(oL + nL);
            decR.resize(oR + nR);
            std::memcpy(decL.data() + oL, l, size_t(nL) * sizeof(float));
            std::memcpy(decR.data() + oR, r, size_t(nR) * sizeof(float));
        }

        if (reported < 5) {
            ++reported;
            qInfo().noquote() << QStringLiteral("[probe] 帧 %1：planes=%2 channels=%3 samples=%4 fmt=%5")
                                     .arg(reported).arg(f.planes.size()).arg(f.channels)
                                     .arg(f.samples).arg(int(f.format));
        }
        frameOffsets.append(pcm.size());
        processor.process(f, scratch);
        const auto *p = reinterpret_cast<const float *>(scratch.constData());
        const qsizetype n = scratch.size() / qsizetype(sizeof(float));

        /* 逐帧核对解码器交出来的两个平面。

           左声道能逐位对上 ffmpeg，右声道对不上，那只可能是解码这一层
           交出来的右平面本身就不对。先看它是不是直接等于左平面。 */
        {
            static int idx = 0;
            ++idx;
            if (f.planes.size() >= 2) {
                const bool identical =
                    f.planes[0].size() == f.planes[1].size()
                    && std::memcmp(f.planes[0].constData(), f.planes[1].constData(),
                                   size_t(f.planes[0].size())) == 0;
                if (identical)
                    ++samePlaneFrames;
                if (idx == 1)
                    qInfo().noquote() << QStringLiteral("[chk] 首帧 p0=%1 B p1=%2 B 相同=%3")
                                             .arg(f.planes[0].size())
                                             .arg(f.planes[1].size()).arg(identical);
                if (idx % 200 == 0)
                    qInfo().noquote() << QStringLiteral("[chk] 第 %1 帧，至此完全相同平面 %2 帧")
                                             .arg(idx).arg(samePlaneFrames);
            }
        }

        pcm.resize(pcm.size() + n);
        memcpy(pcm.data() + (pcm.size() - n), p, size_t(n) * sizeof(float));
    };

    drain(first);

    AudioFrame frame;
    while (decoder->readFrame(frame))
        drain(frame);

    decoder->close();

    if (pcm.isEmpty()) {
        qCritical().noquote() << "没有产出样本";
        return 1;
    }

    qInfo().noquote() << QStringLiteral("[probe] 共 %1 样本（%2 帧，%3 秒）")
                             .arg(pcm.size()).arg(frameOffsets.size())
                             .arg(double(pcm.size()) / double(targetChannels) / targetRate, 0, 'f', 1);

    /* 原始解码平面落地，交给外部和 ffmpeg 的解码结果逐样本比 */
    if (!decL.isEmpty()) {
        for (int ch = 0; ch < 2; ++ch) {
            const QVector<float> &v = (ch == 0) ? decL : decR;
            QFile raw(path + (ch == 0 ? QStringLiteral(".dec.L.raw")
                                      : QStringLiteral(".dec.R.raw")));
            if (raw.open(QIODevice::WriteOnly)) {
                raw.write(reinterpret_cast<const char *>(v.constData()),
                          qint64(v.size()) * qint64(sizeof(float)));
                raw.close();
            }
        }
        qInfo().noquote() << QStringLiteral("[probe] 解码原始平面已导出（%1 样本/声道）")
                                 .arg(decL.size());
    }

    /* 把链路输出原样落成 WAV（32 位浮点）。

       这是判断问题出在前级还是后级的唯一硬证据：同一个文件用别的播放器
       放没问题，那就把这条链路吐出来的东西拿去放一遍。WAV 本身干净，
       说明前级无损，问题在输出环节；WAV 也撕裂，那就锁定在解码或转换。 */
    const QString wavPath = path + QStringLiteral(".probe48k.wav");
    {
        QFile wav(wavPath);
        if (wav.open(QIODevice::WriteOnly)) {
            const qint64 dataBytes = qint64(pcm.size()) * qint64(sizeof(float));
            const quint16 channels = quint16(targetChannels);
            const quint16 blockAlign = quint16(channels * sizeof(float));
            const quint32 rate = quint32(targetRate);

            /* 头部先攒在内存里，再一次性交给文件。
               直接往 QDataStream 上写大块数据会走它的内部分块路径，
               大文件容易只落下一截。 */
            QByteArray header;
            {
                QDataStream ds(&header, QIODevice::WriteOnly);
                ds.setByteOrder(QDataStream::LittleEndian);
                ds.writeRawData("RIFF", 4);
                ds << quint32(36 + dataBytes);
                ds.writeRawData("WAVE", 4);
                ds.writeRawData("fmt ", 4);
                ds << quint32(16) << quint16(3) << channels << rate
                   << quint32(qint64(rate) * blockAlign) << blockAlign << quint16(32);
                ds.writeRawData("data", 4);
                ds << quint32(dataBytes);
            }

            /* QFile::write 一次写不完是正常的，循环到写尽为止 */
            wav.write(header);
            const char *src = reinterpret_cast<const char *>(pcm.constData());
            qint64 left = dataBytes;
            while (left > 0) {
                const qint64 n = wav.write(src, left);
                if (n <= 0)
                    break;
                src += n;
                left -= n;
            }
            wav.close();

            qInfo().noquote() << QStringLiteral("[probe] 已导出 %1（%2 字节）")
                                     .arg(wavPath).arg(wav.size());
        }
    }

    const qint64 frames = pcm.size() / targetChannels;

    /* 逐声道算相邻差值 */
    QVector<QVector<float>> diff(targetChannels);
    for (int ch = 0; ch < targetChannels; ++ch) {
        QVector<float> &d = diff[ch];
        d.resize(frames);
        d[0] = 0.0f;
        for (qint64 n = 1; n < frames; ++n)
            d[n] = float(std::fabs(double(pcm[n * targetChannels + ch])
                                   - double(pcm[(n - 1) * targetChannels + ch])));
    }

    /* 只在候选点上算邻域中位数：全量算太慢，而绝大多数点本来就不陡 */
    QVector<qint64> spikes;
    QVector<double> spikeValues;
    QVector<double> locals;
    QVector<float> scratchVec;

    for (int ch = 0; ch < targetChannels; ++ch) {
        const qsizetype before = spikes.size();
        const QVector<float> &d = diff[ch];
        for (qint64 n = 1; n < frames - 1; ++n) {
            if (d[n] < kSpikeFloor)
                continue;

            const qint64 from = std::max<qint64>(1, n - kNeighborRadius);
            const qint64 to = std::min<qint64>(frames - 1, n + kNeighborRadius);
            scratchVec.clear();
            scratchVec.reserve(int(to - from));
            for (qint64 k = from; k <= to; ++k) {
                if (k != n)
                    scratchVec.append(d[k]);
            }
            if (scratchVec.size() < 8)
                continue;

            std::nth_element(scratchVec.begin(),
                             scratchVec.begin() + scratchVec.size() / 2,
                             scratchVec.end());
            const double local = double(scratchVec.at(scratchVec.size() / 2));

            if (local > 1e-9 && double(d[n]) > local * kSpikeRatio) {
                spikes.append(n);
                spikeValues.append(double(d[n]));
                locals.append(local);
            }
        }

        /* 间隔只在同一声道内才有意义，跨声道相减得到的是噪声 */
        Q_UNUSED(before)
    }

    qInfo().noquote() << QStringLiteral("[probe] 孤立尖峰（邻域比 > %1，且 > %2）：%3 处")
                             .arg(kSpikeRatio).arg(kSpikeFloor).arg(spikes.size());

    if (spikes.isEmpty())
        return 0;

    /* 间隔分布：周期稳定指向帧边界，随机分布就是别的成因 */
    QVector<qint64> gaps;
    for (int i = 1; i < spikes.size(); ++i)
        gaps.append(spikes[i] - spikes[i - 1]);
    std::sort(gaps.begin(), gaps.end());

    qInfo().noquote() << QStringLiteral("[probe] 间隔中位 %1 样本（%2 ms），最小 %3，最大 %4")
                             .arg(gaps.at(gaps.size() / 2))
                             .arg(double(gaps.at(gaps.size() / 2)) * 1000.0 / targetRate, 0, 'f', 1)
                             .arg(gaps.first()).arg(gaps.last());

    qInfo().noquote() << "[probe] 前 16 处（位置 / 秒 / 差值 / 邻域中位）：";
    for (int i = 0; i < spikes.size() && i < 16; ++i) {
        qInfo().noquote() << QStringLiteral("        %1  %2 s  d=%3  local=%4")
                                 .arg(spikes.at(i))
                                 .arg(double(spikes.at(i)) / targetRate, 0, 'f', 2)
                                 .arg(spikeValues.at(i), 0, 'f', 4)
                                 .arg(locals.at(i), 0, 'f', 5);
    }

    return 0;
}
