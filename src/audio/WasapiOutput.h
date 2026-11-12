#pragma once

#include "AudioOutput.h"

#include <atomic>
#include <thread>

/*! Windows WASAPI 共享模式输出。
    共享模式下采样率与位深必须与设备混音格式一致，因此这里读取设备格式作为实际输出参数，
    由上游重采样对齐；任何值都不写死。 */
class WasapiOutput : public AudioOutput
{
public:
    WasapiOutput();
    ~WasapiOutput() override;

    bool open(int sampleRate, int channels, SampleFormat format, QString *error) override;
    void close() override;

    bool start() override;
    void stop() override;

    qint64 framesRendered() const override { return m_framesRendered.load(std::memory_order_relaxed); }

    void setPullCallback(PullFn fn) override { m_pull = std::move(fn); }
    void setVolume(float volume) override { m_volume.store(volume); }

    int actualSampleRate() const override { return m_sampleRate; }
    int actualChannels() const override { return m_channels; }
    SampleFormat actualFormat() const override { return m_format; }

    QString backendName() const override { return QStringLiteral("WASAPI (shared)"); }

    bool isOpen() const override { return m_open; }
    bool isRunning() const override { return m_running.load(); }

private:
    void runLoop();
    void releaseAll();

    struct Impl;
    Impl *d = nullptr;

    PullFn m_pull;
    std::thread m_thread;
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_stopRequested{false};
    std::atomic<qint64> m_framesRendered{0};
    std::atomic<float> m_volume{1.0f};
    float m_smoothedVolume = 1.0f;   // 音量平滑状态，仅音频线程访问

    bool m_open = false;
    int m_sampleRate = 0;
    int m_channels = 0;
    SampleFormat m_format = SampleFormat::Unknown;
};