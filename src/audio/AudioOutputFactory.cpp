#include "AudioOutput.h"
#include "NullOutput.h"
#include "../core/EngineConfig.h"

#include <QDebug>

#if defined(Q_OS_WIN)
#  include "WasapiOutput.h"
#elif defined(Q_OS_LINUX)
#  include "SystemAudioOutput.h"
#elif defined(Q_OS_MACOS)
// #  include "CoreAudioOutput.h" // 待实现：CoreAudio AudioUnit
#endif

std::unique_ptr<AudioOutput> AudioOutputFactory::createDefault()
{
#if defined(Q_OS_WIN)
    auto output = std::make_unique<WasapiOutput>();
    output->setDeviceId(EngineConfig::instance().playback.windowsOutputDeviceId);
    return output;
#elif defined(Q_OS_LINUX)
    return create(EngineConfig::instance().playback.linuxAudioBackend);
#elif defined(Q_OS_MACOS)
    // return std::make_unique<CoreAudioOutput>();
    return std::make_unique<NullOutput>();
#else
    return std::make_unique<NullOutput>();
#endif
}

std::unique_ptr<AudioOutput> AudioOutputFactory::create(const QString &backendId)
{
#if defined(Q_OS_LINUX)
    const QString id = backendId.trimmed().toLower();
    if (id == QStringLiteral("alsa"))
        return std::make_unique<SystemAudioOutput>(SystemAudioOutput::Backend::Alsa);
    if (id != QStringLiteral("pulse") && id != QStringLiteral("pulseaudio")
        && id != QStringLiteral("pipewire") && id != QStringLiteral("pipewire-pulse")
        && id != QStringLiteral("qt") && id != QStringLiteral("qtmultimedia")
        && id != QStringLiteral("null") && !id.isEmpty()) {
        qWarning().noquote() << "[audio] 未知的 Linux 音频后端:" << backendId
                             << "，回退 PulseAudio";
    }
    return std::make_unique<SystemAudioOutput>(SystemAudioOutput::Backend::PulseAudio);
#else
    Q_UNUSED(backendId)
#  if defined(Q_OS_WIN)
    return std::make_unique<WasapiOutput>();
#  elif defined(Q_OS_MACOS)
    return std::make_unique<NullOutput>();
#  else
    return std::make_unique<NullOutput>();
#  endif
#endif
}

QVector<AudioBackendOption> AudioOutputFactory::availableBackends()
{
    QVector<AudioBackendOption> out;
#if defined(Q_OS_LINUX)
    out.append({ QStringLiteral("pulse"), QStringLiteral("PulseAudio") });
    out.append({ QStringLiteral("alsa"), QStringLiteral("ALSA") });
#elif defined(Q_OS_WIN)
    out.append({ QStringLiteral("wasapi"), QStringLiteral("WASAPI (shared)") });
#endif
    return out;
}

QVector<AudioBackendOption> AudioOutputFactory::availableOutputDevices()
{
    QVector<AudioBackendOption> out;
    out.append({ QString(), QStringLiteral("系统默认输出") });
#if defined(Q_OS_WIN)
    QString defaultId;
    const QVector<AudioBackendOption> physical = WasapiOutput::renderDevices(&defaultId);
    for (const AudioBackendOption &device : physical) {
        const QString label = device.id == defaultId
                                  ? QStringLiteral("%1（默认）").arg(device.label)
                                  : device.label;
        out.append({ device.id, label });
    }
#endif
    return out;
}

QString AudioOutputFactory::platformBackendName()
{
#if defined(Q_OS_WIN)
    return QStringLiteral("WASAPI (shared)");
#elif defined(Q_OS_LINUX)
    return QStringLiteral("PulseAudio");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("null (CoreAudio 待接入)");
#else
    return QStringLiteral("null");
#endif
}
