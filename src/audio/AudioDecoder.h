#pragma once

#include "AudioTypes.h"

#include <QString>
#include <memory>

/*! 音频解码器的抽象接口。
    上层只依赖这个接口，具体实现（FFmpeg 解码 / MIDI 合成 / 第三方插件）可替换。

    源音频的描述性参数——采样率、声道、位深、格式、时长——由基类统一持有：
    绝大多数解码器在 open（以及必要时的 readFrame）里登记一次就不再变化，
    派生类不必逐个重写 getter。只有确实要把这些参数转发给内部后端的实现
    才覆盖对应方法。

    真正属于各自格式差异的是五个动词：probe / open / close / seek / readFrame。

    probe 与 open 无关：导入阶段要先知道这是什么、叫什么、带不带封面和歌词，
    才决定放不放进来，此时不该把流打开。MIDI 这类需要初始化合成器的格式
    尤其不能为了读几个标签就付一次全量初始化。 */
class AudioDecoder
{
public:
    virtual ~AudioDecoder() = default;

    /*! 读取该文件能提供的全部元数据，不认识或没有的字段留空。
        返回 false 表示这不是本解码器认得的文件。 */
    virtual bool probe(const QString &filePath, AudioMetadata &out) const = 0;

    virtual bool open(const QString &filePath, QString *error = nullptr) = 0;
    virtual void close() = 0;
    virtual bool seek(qint64 positionMs) = 0;

    /*! 读取下一帧。返回 false 表示流结束或出错。 */
    virtual bool readFrame(AudioFrame &frame) = 0;

    /* ---- 以下按 open 时登记的信息作答，一般无需覆盖 ---- */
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

    /*! close() 之后清空，避免残留上一首的参数 */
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
