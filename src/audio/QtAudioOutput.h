#pragma once

#include "AudioOutput.h"

#include <atomic>
#include <memory>

class QAudioSink;
class QIODevice;

/*! Linux 音频输出：Qt Multimedia QAudioSink 拉模式。

   通过 libpulse 后端对接 PulseAudio / PipeWire(pulse 兼容)，设备原生格式由
   QAudioSink 协商后如实上报，上层重采样器按实际规格转换。 */
class QtAudioOutput : public AudioOutput
{
public:
    QtAudioOutput();
    ~QtAudioOutput() override;

    bool open(int sampleRate, int channels, SampleFormat format, QString *error) override;
    void close() override;

    bool start() override;
    void stop() override;

    qint64 framesRendered() const override { return m_framesRendered.load(std::memory_order_relaxed); }

    void setPullCallback(PullFn fn) override { m_pull = std::move(fn); }
    void setVolume(float volume) override { m_volume.store(volume, std::memory_order_relaxed); }

    int actualSampleRate() const override { return m_sampleRate; }
    int actualChannels() const override { return m_channels; }
    SampleFormat actualFormat() const override { return m_format; }

    QString backendName() const override { return QStringLiteral("Qt Multimedia (PulseAudio/PipeWire)"); }

    bool isOpen() const override { return m_open; }
    bool isRunning() const override { return m_running.load(); }

private:
    qint64 readSamples(char *dst, qint64 maxBytes);

    std::unique_ptr<QAudioSink> m_sink;
    std::unique_ptr<QIODevice> m_pullDevice;

    PullFn m_pull;
    std::atomic<float> m_volume{1.0f};
    std::atomic<qint64> m_framesRendered{0};
    std::atomic<bool> m_running{false};
    float m_smoothedVolume = 1.0f;

    bool m_open = false;
    int m_sampleRate = 0;
    int m_channels = 0;
    int m_frameBytes = 0;
    SampleFormat m_format = SampleFormat::Unknown;
};
