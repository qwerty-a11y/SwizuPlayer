#include "SystemAudioOutput.h"
#include "../core/EngineConfig.h"

#include <QDebug>
#include <QByteArray>
#include <cstring>
#include <pulse/error.h>

SystemAudioOutput::SystemAudioOutput(Backend backend)
    : m_backend(backend)
{
}

SystemAudioOutput::~SystemAudioOutput()
{
    close();
}

QString SystemAudioOutput::backendName() const
{
    return m_backend == Backend::PulseAudio ? QStringLiteral("PulseAudio")
                                            : QStringLiteral("ALSA");
}

bool SystemAudioOutput::open(int sampleRate, int channels, SampleFormat format, QString *error)
{
    Q_UNUSED(format)
    close();
    int rate = sampleRate > 0 ? sampleRate : 48000;
    int ch = (channels == 1 || channels == 2) ? channels : 2;

    bool ok = false;
    if (m_backend == Backend::PulseAudio) {
        ok = openPulse(rate, ch, error);
        if (!ok && (rate != 48000 || ch != 2))
            ok = openPulse(48000, 2, error);
    } else {
        ok = openAlsa(rate, ch, error);
        if (!ok && (rate != 48000 || ch != 2))
            ok = openAlsa(48000, 2, error);
    }
    if (!ok)
        return false;

    m_format = SampleFormat::S16;
    m_open = true;
    m_framesRendered.store(0, std::memory_order_relaxed);
    m_smoothedVolume = m_volume.load(std::memory_order_relaxed);
    qInfo().noquote() << "[audio] 系统后端" << backendName() << "已打开:"
                      << m_sampleRate << "Hz /" << m_channels << "ch / S16";
    return true;
}

bool SystemAudioOutput::openPulse(int rate, int channels, QString *error)
{
    pa_sample_spec spec;
    spec.format = PA_SAMPLE_S16LE;
    spec.rate = quint32(rate);
    spec.channels = quint8(channels);
    int err = 0;
    m_pa = pa_simple_new(nullptr, "SwizuPlayer", PA_STREAM_PLAYBACK, nullptr,
                         "music", &spec, nullptr, nullptr, &err);
    if (!m_pa) {
        const QString msg = QStringLiteral("PulseAudio 打开失败: %1")
                                .arg(QString::fromUtf8(pa_strerror(err)));
        qWarning().noquote() << "[audio]" << msg;
        if (error) *error = msg;
        return false;
    }
    m_sampleRate = rate;
    m_channels = channels;
    return true;
}

bool SystemAudioOutput::openAlsa(int rate, int channels, QString *error)
{
    int rc = snd_pcm_open(&m_pcm, "default", SND_PCM_STREAM_PLAYBACK, 0);
    if (rc < 0) {
        const QString msg = QStringLiteral("ALSA 打开失败: %1")
                                .arg(QString::fromUtf8(snd_strerror(rc)));
        qWarning().noquote() << "[audio]" << msg;
        if (error) *error = msg;
        m_pcm = nullptr;
        return false;
    }
    rc = snd_pcm_set_params(m_pcm, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED,
                            unsigned(channels), unsigned(rate), 1, 100000);
    if (rc < 0) {
        const QString msg = QStringLiteral("ALSA 配置失败: %1")
                                .arg(QString::fromUtf8(snd_strerror(rc)));
        qWarning().noquote() << "[audio]" << msg;
        if (error) *error = msg;
        snd_pcm_close(m_pcm);
        m_pcm = nullptr;
        return false;
    }
    m_sampleRate = rate;
    m_channels = channels;
    return true;
}

void SystemAudioOutput::close()
{
    stop();
    if (m_pa) {
        pa_simple_free(m_pa);
        m_pa = nullptr;
    }
    if (m_pcm) {
        snd_pcm_close(m_pcm);
        m_pcm = nullptr;
    }
    m_open = false;
}

bool SystemAudioOutput::start()
{
    if (!m_open || m_running.load(std::memory_order_relaxed))
        return false;
    if (m_pcm) {
        const int rc = snd_pcm_prepare(m_pcm);
        if (rc < 0) {
            qWarning().noquote() << "[audio] ALSA prepare 失败:" << snd_strerror(rc);
            return false;
        }
    }
    m_running.store(true, std::memory_order_relaxed);
    m_thread = std::thread([this] { writerLoop(); });
    return true;
}

void SystemAudioOutput::stop()
{
    m_running.store(false, std::memory_order_relaxed);
    if (m_thread.joinable())
        m_thread.join();
    if (m_pcm && m_open) {
        snd_pcm_drain(m_pcm);
        snd_pcm_prepare(m_pcm);
    }
}

void SystemAudioOutput::applyVolume(char *dst, qint64 bytes)
{
    const float targetVol = m_volume.load(std::memory_order_relaxed);
    const float step = EngineConfig::instance().playback.volumeSmoothingStep;
    if (m_smoothedVolume < targetVol)
        m_smoothedVolume = qMin(targetVol, m_smoothedVolume + step);
    else if (m_smoothedVolume > targetVol)
        m_smoothedVolume = qMax(targetVol, m_smoothedVolume - step);
    const float vol = m_smoothedVolume;
    if (vol >= 0.999f)
        return;
    auto *p = reinterpret_cast<qint16 *>(dst);
    const qsizetype n = bytes / qsizetype(sizeof(qint16));
    for (qsizetype i = 0; i < n; ++i)
        p[i] = qint16(p[i] * vol);
}

void SystemAudioOutput::writerLoop()
{
    const int frameBytes = m_channels * int(sizeof(qint16));
    const int chunkFrames = qMax(64, m_sampleRate / 100);
    const qint64 chunkBytes = qint64(chunkFrames) * frameBytes;
    QByteArray buffer(chunkBytes, 0);

    while (m_running.load(std::memory_order_relaxed)) {
        qint64 got = 0;
        if (m_pull)
            got = m_pull(buffer.data(), buffer.size());
        if (got < 0)
            got = 0;
        if (got < buffer.size())
            std::memset(buffer.data() + got, 0, size_t(buffer.size() - got));
        applyVolume(buffer.data(), got);

        if (m_pa) {
            int err = 0;
            if (pa_simple_write(m_pa, buffer.constData(), size_t(got), &err) < 0) {
                qWarning().noquote() << "[audio] PulseAudio 写入失败:" << pa_strerror(err);
                m_running.store(false, std::memory_order_relaxed);
                break;
            }
        } else if (m_pcm) {
            qint64 frames = got / frameBytes;
            const char *src = buffer.constData();
            while (frames > 0 && m_running.load(std::memory_order_relaxed)) {
                snd_pcm_sframes_t n = snd_pcm_writei(m_pcm, src, snd_pcm_uframes_t(frames));
                if (n < 0) {
                    n = snd_pcm_recover(m_pcm, int(n), 1);
                    if (n < 0) {
                        qWarning().noquote() << "[audio] ALSA 写入失败:" << snd_strerror(int(n));
                        m_running.store(false, std::memory_order_relaxed);
                        break;
                    }
                    continue;
                }
                src += n * frameBytes;
                frames -= n;
            }
        }
        if (got > 0)
            m_framesRendered.fetch_add(got / frameBytes, std::memory_order_relaxed);
    }
}
