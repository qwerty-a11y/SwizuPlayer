#pragma once

#include "AudioTypes.h"

#include <QString>
#include <memory>

/*! 插件内部解码器的抽象接口。

    与宿主侧的 AudioDecoder 同名同形，但刻意是两份：插件不包含宿主的
    任何内部头文件，两边的契约靠 SwizuFormatPlugin.h 那张 C ABI 表对齐。

    源音频的描述性参数由基类统一持有——绝大多数解码器在 open 时登记一次
    就不再变化，派生类不必逐个重写 getter。真正属于各格式差异的是五个
    动词：probe / open / close / seek / readFrame。 */
class AudioDecoder
{
public:
    virtual ~AudioDecoder() = default;

    virtual bool probe(const QString &filePath, AudioMetadata &out) const = 0;

    virtual bool open(const QString &filePath, QString *error = nullptr) = 0;
    virtual void close() = 0;
    virtual bool seek(qint64 positionMs) = 0;

    /*! 读取下一帧。返回 false 表示流结束或出错。 */
    virtual bool readFrame(AudioFrame &frame) = 0;

    virtual bool isOpen() const { return m_open; }
    virtual int sourceSampleRate() const { return m_sampleRate; }
    virtual int sourceChannels() const { return m_channels; }
    virtual SampleFormat sourceFormat() const { return m_format; }
    virtual int sourceBitDepth() const { return m_bitDepth; }
    virtual qint64 durationMs() const { return m_durationMs; }

protected:
    void describeSource(int sampleRate, int channels, SampleFormat format, int bitDepth)
    {
        m_sampleRate = sampleRate;
        m_channels = channels;
        m_format = format;
        m_bitDepth = bitDepth;
    }

    void setDurationMs(qint64 ms) { m_durationMs = ms; }
    void setOpenState(bool on) { m_open = on; }

    void resetSourceInfo()
    {
        m_open = false;
        m_sampleRate = 0;
        m_channels = 0;
        m_format = SampleFormat::Unknown;
        m_bitDepth = 0;
        m_durationMs = 0;
    }

private:
    bool m_open = false;
    int m_sampleRate = 0;
    int m_channels = 0;
    SampleFormat m_format = SampleFormat::Unknown;
    int m_bitDepth = 0;
    qint64 m_durationMs = 0;
};
