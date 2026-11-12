#include "AudioOutput.h"
#include "NullOutput.h"

#if defined(Q_OS_WIN)
#  include "WasapiOutput.h"
#elif defined(Q_OS_LINUX)
// #  include "PulseOutput.h"     // 待实现：PulseAudio / PipeWire
#elif defined(Q_OS_MACOS)
// #  include "CoreAudioOutput.h" // 待实现：CoreAudio AudioUnit
#endif

std::unique_ptr<AudioOutput> AudioOutputFactory::createDefault()
{
#if defined(Q_OS_WIN)
    return std::make_unique<WasapiOutput>();
#elif defined(Q_OS_LINUX)
    // return std::make_unique<PulseOutput>();
    return std::make_unique<NullOutput>();
#elif defined(Q_OS_MACOS)
    // return std::make_unique<CoreAudioOutput>();
    return std::make_unique<NullOutput>();
#else
    return std::make_unique<NullOutput>();
#endif
}

QString AudioOutputFactory::platformBackendName()
{
#if defined(Q_OS_WIN)
    return QStringLiteral("WASAPI (shared)");
#elif defined(Q_OS_LINUX)
    return QStringLiteral("null (PulseAudio 待接入)");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("null (CoreAudio 待接入)");
#else
    return QStringLiteral("null");
#endif
}
