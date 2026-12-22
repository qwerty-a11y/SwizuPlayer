#pragma once

#include "AudioOutput.h"

#include <atomic>
#include <memory>
#include <thread>

#include <pulse/simple.h>
#include <alsa/asoundlib.h>

/*! Linux 系统层音频输出：直接使用 PulseAudio 或 ALSA，不经过 Qt Multimedia。 */
class SystemAudioOutput : public AudioOutput
{
public:
    enum class Backend { PulseAudio, Alsa };

    explicit SystemAudioOutput(Backend backend);
    ~SystemAudioOutput() override;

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
    QString backendName() const override;
    bool isOpen() const override { return m_open; }
    bool isRunning() const override { return m_running.load(std::memory_order_relaxed); }

private:
    void writerLoop();
    bool openPulse(int rate, int channels, QString *error);
    bool openAlsa(int rate, int channels, QString *error);
    void applyVolume(char *dst, qint64 bytes);

    Backend m_backend;
    pa_simple *m_pa = nullptr;
    snd_pcm_t *m_pcm = nullptr;
    std::thread m_thread;
    PullFn m_pull;
    std::atomic<float> m_volume{1.0f};
    std::atomic<qint64> m_framesRendered{0};
    std::atomic<bool> m_running{false};
    float m_smoothedVolume = 1.0f;
    bool m_open = false;
    int m_sampleRate = 48000;
    int m_channels = 2;
    SampleFormat m_format = SampleFormat::S16;
};