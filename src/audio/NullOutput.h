#pragma once

#include "AudioOutput.h"

#include <QElapsedTimer>

/*! 无输出后端：不产生声音，但按设备节奏消费数据。
    用于平台尚未适配时保持工程可运行，也便于自动化测试。 */
class NullOutput : public AudioOutput
{
public:
    bool open(int sampleRate, int channels, SampleFormat format, QString *error) override;
    void close() override;

    bool start() override;
    void stop() override;

    qint64 framesRendered() const override;

    void setPullCallback(PullFn fn) override { m_pull = std::move(fn); }
    void setVolume(float volume) override { m_volume = volume; }

    int actualSampleRate() const override { return m_rate; }
    int actualChannels() const override { return m_channels; }
    SampleFormat actualFormat() const override { return m_format; }

    QString backendName() const override { return QStringLiteral("null"); }

    bool isOpen() const override { return m_open; }
    bool isRunning() const override { return m_running; }

private:
    PullFn m_pull;
    QElapsedTimer m_timer;
    qint64 m_frames = 0;

    bool m_open = false;
    bool m_running = false;
    int m_rate = 0;
    int m_channels = 0;
    SampleFormat m_format = SampleFormat::F32;
    float m_volume = 1.0f;
    QByteArray m_sink;
};
