#include "QtAudioOutput.h"

#include <QAudio>
#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSink>
#include <QDebug>
#include <QIODevice>
#include <QMediaDevices>
#include <QObject>

#include <cstring>

#include "../core/EngineConfig.h"

namespace {

class PullDevice : public QIODevice
{
public:
    explicit PullDevice(std::function<qint64(char *, qint64)> readFn)
        : m_read(std::move(readFn))
    {
        open(QIODevice::ReadOnly);
    }

    bool isSequential() const override { return true; }

protected:
    qint64 readData(char *data, qint64 maxSize) override
    {
        return m_read ? m_read(data, maxSize) : 0;
    }

    qint64 writeData(const char *, qint64) override { return -1; }

private:
    std::function<qint64(char *, qint64)> m_read;
};

QAudioFormat::SampleFormat toQtSampleFormat(SampleFormat format)
{
    switch (format) {
    case SampleFormat::U8:  return QAudioFormat::UInt8;
    case SampleFormat::S16: return QAudioFormat::Int16;
    case SampleFormat::S32: return QAudioFormat::Int32;
    case SampleFormat::F32: return QAudioFormat::Float;
    default:                return QAudioFormat::Unknown;
    }
}

bool fromQtSampleFormat(QAudioFormat::SampleFormat format, SampleFormat *out)
{
    switch (format) {
    case QAudioFormat::UInt8: if (out) *out = SampleFormat::U8;  return true;
    case QAudioFormat::Int16: if (out) *out = SampleFormat::S16; return true;
    case QAudioFormat::Int32: if (out) *out = SampleFormat::S32; return true;
    case QAudioFormat::Float: if (out) *out = SampleFormat::F32; return true;
    default: return false;
    }
}

QString formatText(const QAudioFormat &f)
{
    return QStringLiteral("%1 Hz / %2 ch / 格式枚举 %3")
        .arg(f.sampleRate()).arg(f.channelCount()).arg(int(f.sampleFormat()));
}

QString audioErrorText(QAudio::Error error)
{
    switch (error) {
    case QAudio::NoError:    return QStringLiteral("NoError");
    case QAudio::OpenError:  return QStringLiteral("OpenError");
    case QAudio::IOError:    return QStringLiteral("IOError");
    case QAudio::FatalError: return QStringLiteral("FatalError");
    default:                 return QStringLiteral("Unknown(%1)").arg(int(error));
    }
}

} // namespace

QtAudioOutput::QtAudioOutput() = default;

QtAudioOutput::~QtAudioOutput()
{
    close();
}

bool QtAudioOutput::open(int sampleRate, int channels, SampleFormat format, QString *error)
{
    auto fail = [&](const QString &message) {
        qWarning().noquote() << "[audio] 打开失败:" << message;
        close();
        if (error)
            *error = message;
        return false;
    };

    close();

    const QAudioDevice device = QMediaDevices::defaultAudioOutput();
    if (device.isNull())
        return fail(QStringLiteral("没有默认音频输出设备"));

    qInfo().noquote() << "[audio] 默认输出设备:" << device.description()
                      << "id=" << QString::fromLatin1(device.id())
                      << "首选格式" << formatText(device.preferredFormat());

    QAudioFormat chosen = device.preferredFormat();
    if (sampleRate > 0 || channels > 0 || format != SampleFormat::Unknown) {
        QAudioFormat candidate = chosen;
        if (sampleRate > 0)
            candidate.setSampleRate(sampleRate);
        if (channels > 0)
            candidate.setChannelCount(channels);
        if (format != SampleFormat::Unknown) {
            const QAudioFormat::SampleFormat qtFormat = toQtSampleFormat(format);
            if (qtFormat != QAudioFormat::Unknown)
                candidate.setSampleFormat(qtFormat);
        }
        if (candidate.isValid() && device.isFormatSupported(candidate)) {
            chosen = candidate;
        } else {
            qWarning().noquote() << "[audio] 请求格式" << formatText(candidate)
                                 << "不被设备支持，改用设备首选格式" << formatText(device.preferredFormat());
        }
    }

    if (!chosen.isValid()) {
        const QAudioFormat::SampleFormat fallbacks[] = {
            QAudioFormat::Float, QAudioFormat::Int16, QAudioFormat::Int32
        };
        for (QAudioFormat::SampleFormat sf : fallbacks) {
            QAudioFormat f;
            f.setSampleRate(48000);
            f.setChannelCount(2);
            f.setSampleFormat(sf);
            if (device.isFormatSupported(f)) {
                chosen = f;
                qWarning().noquote() << "[audio] 设备首选格式无效，改用回退格式" << formatText(chosen);
                break;
            }
        }
    }
    if (!chosen.isValid())
        return fail(QStringLiteral("音频设备没有可用的输出格式"));

    SampleFormat mapped = SampleFormat::Unknown;
    if (!fromQtSampleFormat(chosen.sampleFormat(), &mapped))
        return fail(QStringLiteral("不支持的设备采样格式: %1").arg(int(chosen.sampleFormat())));
    if (chosen.sampleRate() <= 0 || chosen.channelCount() <= 0)
        return fail(QStringLiteral("设备返回了无效的采样率或声道数: %1").arg(formatText(chosen)));

    m_sampleRate = chosen.sampleRate();
    m_channels = chosen.channelCount();
    m_format = mapped;
    m_frameBytes = m_channels * bytesPerSample(m_format);
    if (m_frameBytes <= 0)
        return fail(QStringLiteral("无法计算音频帧大小"));

    m_pullDevice = std::make_unique<PullDevice>([this](char *dst, qint64 maxBytes) {
        return readSamples(dst, maxBytes);
    });
    m_sink = std::make_unique<QAudioSink>(device, chosen);
    if (m_sink->isNull())
        return fail(QStringLiteral("QAudioSink 创建失败"));

    QObject::connect(m_sink.get(), &QAudioSink::stateChanged, m_sink.get(), [this](QAudio::State state) {
        if (!m_sink)
            return;
        const QAudio::Error err = m_sink->error();
        if (state == QAudio::StoppedState && err != QAudio::NoError) {
            qWarning().noquote() << "[audio] QAudioSink 意外停止，错误:" << audioErrorText(err);
            m_running.store(false);
        } else if (qEnvironmentVariableIsSet("SWIZU_AUDIO_LOG")) {
            qInfo().noquote() << "[audio] QAudioSink 状态变化:" << int(state)
                              << "错误:" << audioErrorText(err);
        }
    });

    const int buffer100ns = EngineConfig::instance().playback.deviceBufferDuration100ns;
    if (buffer100ns > 0) {
        const qint64 bytes = qint64(buffer100ns) * qint64(m_sampleRate)
                             * m_channels * bytesPerSample(m_format) / 10000000;
        if (bytes > 0) {
            m_sink->setBufferSize(qsizetype(bytes));
            qInfo().noquote() << "[audio] 缓冲请求" << bytes << "字节（"
                              << (double(buffer100ns) / 10000.0) << "ms）";
        }
    }

    m_framesRendered.store(0);
    m_smoothedVolume = m_volume.load();
    m_open = true;
    qInfo().noquote() << "[audio] 输出格式" << formatText(chosen)
                      << "实际缓冲" << m_sink->bufferSize() << "字节";
    return true;
}

void QtAudioOutput::close()
{
    m_running.store(false);
    if (m_sink) {
        m_sink->stop();
        m_sink.reset();
    }
    m_pullDevice.reset();
    m_pull = nullptr;
    m_open = false;
    m_sampleRate = 0;
    m_channels = 0;
    m_frameBytes = 0;
    m_format = SampleFormat::Unknown;
}

bool QtAudioOutput::start()
{
    if (!m_open || !m_sink || !m_pullDevice)
        return false;
    if (m_running.load())
        return false;

    m_smoothedVolume = m_volume.load();
    if (m_sink->state() == QAudio::SuspendedState) {
        m_sink->resume();
    } else {
        m_sink->start(m_pullDevice.get());
    }

    const QAudio::Error err = m_sink->error();
    if (err != QAudio::NoError) {
        qWarning().noquote() << "[audio] 启动失败:" << audioErrorText(err);
        return false;
    }
    if (m_sink->state() == QAudio::StoppedState) {
        qWarning().noquote() << "[audio] 启动后 sink 仍处于停止状态";
        return false;
    }

    m_running.store(true);
    if (qEnvironmentVariableIsSet("SWIZU_AUDIO_LOG"))
        qInfo().noquote() << "[audio] 已启动，缓冲" << m_sink->bufferSize() << "字节";
    return true;
}

void QtAudioOutput::stop()
{
    if (!m_open || !m_sink || !m_running.load())
        return;
    m_sink->suspend();
    if (m_sink->error() != QAudio::NoError)
        qWarning().noquote() << "[audio] 暂停时出错:" << audioErrorText(m_sink->error());
    m_running.store(false);
}

qint64 QtAudioOutput::readSamples(char *dst, qint64 maxBytes)
{
    if (!dst || maxBytes <= 0)
        return 0;

    qint64 got = 0;
    if (m_pull) {
        got = m_pull(dst, maxBytes);
        if (got < 0) {
            qWarning().noquote() << "[audio] 拉取回调返回负值:" << got;
            got = 0;
        } else if (got > maxBytes) {
            qWarning().noquote() << "[audio] 拉取回调返回超过请求长度:" << got << ">" << maxBytes;
            got = maxBytes;
        }
    }
    if (got < maxBytes)
        std::memset(dst + got, 0, size_t(maxBytes - got));

    const float targetVol = m_volume.load(std::memory_order_relaxed);
    const float step = EngineConfig::instance().playback.volumeSmoothingStep;
    if (m_smoothedVolume < targetVol)
        m_smoothedVolume = qMin(targetVol, m_smoothedVolume + step);
    else if (m_smoothedVolume > targetVol)
        m_smoothedVolume = qMax(targetVol, m_smoothedVolume - step);

    const float vol = m_smoothedVolume;
    if (vol < 0.999f && got > 0) {
        switch (m_format) {
        case SampleFormat::F32: {
            auto *p = reinterpret_cast<float *>(dst);
            const qsizetype n = got / qsizetype(sizeof(float));
            for (qsizetype i = 0; i < n; ++i)
                p[i] *= vol;
            break;
        }
        case SampleFormat::S16: {
            auto *p = reinterpret_cast<qint16 *>(dst);
            const qsizetype n = got / qsizetype(sizeof(qint16));
            for (qsizetype i = 0; i < n; ++i)
                p[i] = qint16(p[i] * vol);
            break;
        }
        case SampleFormat::S32: {
            auto *p = reinterpret_cast<qint32 *>(dst);
            const qsizetype n = got / qsizetype(sizeof(qint32));
            for (qsizetype i = 0; i < n; ++i)
                p[i] = qint32(double(p[i]) * vol);
            break;
        }
        case SampleFormat::U8: {
            auto *p = reinterpret_cast<quint8 *>(dst);
            const qsizetype n = got;
            for (qsizetype i = 0; i < n; ++i)
                p[i] = quint8(128 + (int(p[i]) - 128) * vol);
            break;
        }
        default:
            break;
        }
    }

    if (m_frameBytes > 0) {
        if (maxBytes % m_frameBytes != 0) {
            static bool warned = false;
            if (!warned) {
                warned = true;
                qWarning().noquote() << "[audio] QAudioSink 请求的字节数不是帧大小的整数倍:"
                                     << maxBytes << "/" << m_frameBytes;
            }
        }
        m_framesRendered.fetch_add(maxBytes / m_frameBytes, std::memory_order_relaxed);
    }
    return maxBytes;
}
