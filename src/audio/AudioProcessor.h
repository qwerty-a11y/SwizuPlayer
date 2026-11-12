#pragma once

#include "AudioTypes.h"
#include "../core/EngineConfig.h"

#include <QByteArray>
#include <memory>

/*! PCM 输出容器格式（16 位 / 32 位整型 / 32 位浮点）。
    具体用哪个由设备能力与用户配置协商决定，不在此处假设。 */
enum class PcmFormat {
    Int16,
    Int32,
    Float32
};

inline int bytesPerPcmSample(PcmFormat f)
{
    switch (f) {
    case PcmFormat::Int16:   return 2;
    case PcmFormat::Int32:   return 4;
    case PcmFormat::Float32: return 4;
    }
    return 2;
}

/*! 播放链路的后处理段：采样率 / 声道 / 位深转换 + 播放期响度归一化。
    全部在内存中完成，不修改源文件，也不产生缓存文件。 */
class AudioProcessor
{
public:
    AudioProcessor();
    ~AudioProcessor();

    /*! 目标参数全部由调用方给出，来源于源文件、用户配置与设备协商结果。 */
    bool configure(const AudioFrame &reference,
                   int targetSampleRate,
                   int targetChannels,
                   PcmFormat targetFormat);

    void reset();

    /*! 把一帧处理成目标格式，结果写进调用方给的缓冲，返回写入的字节数。

        不返回 QByteArray。返回值一旦被调用方存下来，下一帧再写这个成员时
        引用计数就大于一，resize 于是触发 detach——一次堆分配加一次整块拷贝，
        每帧一遍。这段代码跑在音频回调线程里，那种抖动会直接听成断续。

        out 由调用方独占持有，往里面 resize 不会 detach。 */
    qsizetype process(const AudioFrame &frame, QByteArray &out);

    void setLoudnessConfig(const LoudnessConfig &cfg) { m_loudness = cfg; }

    /*! 歌单音量均衡给出的固定增益。

        与上面的动态归一化各管各的：那一套按块自适应，这一层是整曲一个值，
        由用户事先算好并确认过，播放期间不再变化。 */
    void setStaticGainDb(double db) { m_staticGainDb = db; }
    double staticGainDb() const { return m_staticGainDb; }
    const LoudnessConfig &loudnessConfig() const { return m_loudness; }

    void setNormalizationEnabled(bool enabled) { m_loudness.enabled = enabled; }
    bool normalizationEnabled() const { return m_loudness.enabled; }

    void setTargetLevelDb(double db) { m_loudness.targetLevelDb = db; }
    double targetLevelDb() const { return m_loudness.targetLevelDb; }

    double currentGainDb() const { return m_gainDb; }

    int outputSampleRate() const { return m_outRate; }
    int outputChannels() const { return m_outChannels; }
    PcmFormat outputFormat() const { return m_outFormat; }
    int bytesPerFrame() const { return m_outChannels * bytesPerPcmSample(m_outFormat); }
    int bytesPerSecond() const { return m_outRate * bytesPerFrame(); }

private:
    void releaseSwr();

    struct SwrCtx;
    SwrCtx *m_swr = nullptr;

    int m_inRate = 0;
    int m_inChannels = 0;
    SampleFormat m_inFormat = SampleFormat::Unknown;
    bool m_inPlanar = false;

    int m_outRate = 0;
    int m_outChannels = 0;
    PcmFormat m_outFormat = PcmFormat::Int16;

    LoudnessConfig m_loudness;
    double m_gainDb = 0.0;
    double m_staticGainDb = 0.0;

    /*! 浮点中转。容量只增不减：转出的样本数随重采样器残余延迟浮动一两个，
        按需 resize 会在容量边界上来回伸缩，每次都进一次分配。 */
    QByteArray m_scratchFloat;
};