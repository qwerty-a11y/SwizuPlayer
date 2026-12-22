#include "EngineConfig.h"

#include <QSettings>

EngineConfig &EngineConfig::instance()
{
    /* 首次取用时就把配置读进来。

       AudioPlayer 在 AppController 构造期间就会抄走一份播放规格，而宿主的
       initialize() 在那之后才跑。装载一旦晚于抄写，所有持久化的播放设置
       （无缝模式、目标声道、缓冲时长）在启动时都等于没存过——界面显示的是
       存的值，实际跑的却是默认值。放在这里装载，取用顺序就不再是隐患。 */
    static EngineConfig config = [] {
        EngineConfig loaded;
        loaded.load();
        return loaded;
    }();
    return config;
}

void EngineConfig::load()
{
    QSettings s;
    s.beginGroup(QStringLiteral("engine/loudness"));
    loudness.enabled = s.value(QStringLiteral("enabled"), loudness.enabled).toBool();
    loudness.targetLevelDb = s.value(QStringLiteral("targetLevelDb"), loudness.targetLevelDb).toDouble();
    loudness.maxGainDb = s.value(QStringLiteral("maxGainDb"), loudness.maxGainDb).toDouble();
    loudness.peakCeiling = s.value(QStringLiteral("peakCeiling"), loudness.peakCeiling).toDouble();
    loudness.smoothing = s.value(QStringLiteral("smoothing"), loudness.smoothing).toDouble();
    s.endGroup();

    s.beginGroup(QStringLiteral("engine/playback"));
    playback.positionRefreshMs = s.value(QStringLiteral("positionRefreshMs"), playback.positionRefreshMs).toInt();
    playback.requestedSampleRate = s.value(QStringLiteral("requestedSampleRate"), playback.requestedSampleRate).toInt();
    playback.requestedChannels = s.value(QStringLiteral("requestedChannels"), playback.requestedChannels).toInt();
    playback.deviceBufferDuration100ns = s.value(QStringLiteral("deviceBufferDuration100ns"),
                                                 playback.deviceBufferDuration100ns).toInt();
    playback.previousRestartThresholdMs = s.value(QStringLiteral("previousRestartThresholdMs"),
                                                  playback.previousRestartThresholdMs).toLongLong();
    playback.gaplessMode = GaplessMode(qBound(int(GaplessMode::Off),
                                              s.value(QStringLiteral("gaplessMode"),
                                                      int(playback.gaplessMode)).toInt(),
                                              int(GaplessMode::UnifyFormat)));
    playback.unifiedChannels = ChannelMode(qBound(int(ChannelMode::Follow),
                                                  s.value(QStringLiteral("unifiedChannels"),
                                                          int(playback.unifiedChannels)).toInt(),
                                                  int(ChannelMode::Stereo)));
    playback.volumeSmoothingStep = float(s.value(QStringLiteral("volumeSmoothingStep"),
                                                 double(playback.volumeSmoothingStep)).toDouble());
    playback.seekSilenceMs = s.value(QStringLiteral("seekSilenceMs"), playback.seekSilenceMs).toInt();
    {
        QString backend = s.value(QStringLiteral("linuxAudioBackend"),
                                  playback.linuxAudioBackend).toString().trimmed().toLower();
        if (backend == QStringLiteral("qt") || backend == QStringLiteral("qtmultimedia")
            || backend == QStringLiteral("null") || backend == QStringLiteral("pipewire")
            || backend == QStringLiteral("pipewire-pulse") || backend.isEmpty())
            backend = QStringLiteral("pulse");
        if (backend != QStringLiteral("pulse") && backend != QStringLiteral("alsa"))
            backend = QStringLiteral("pulse");
        playback.linuxAudioBackend = backend;
    }
    playback.windowsOutputDeviceId = s.value(QStringLiteral("windowsOutputDeviceId"),
                                             playback.windowsOutputDeviceId).toString().trimmed();
    s.endGroup();

    s.beginGroup(QStringLiteral("engine/midi"));
    midi.soundFontPath = s.value(QStringLiteral("soundFontPath"), midi.soundFontPath).toString();
    midi.renderSampleRate = s.value(QStringLiteral("renderSampleRate"), midi.renderSampleRate).toInt();
    midi.gainDb = s.value(QStringLiteral("gainDb"), midi.gainDb).toDouble();
    midi.interpolation = MidiInterpolation(qBound(0,
                                                  s.value(QStringLiteral("interpolation"),
                                                          int(midi.interpolation)).toInt(),
                                                  3));
    midi.reverbEnabled = s.value(QStringLiteral("reverbEnabled"), midi.reverbEnabled).toBool();
    midi.chorusEnabled = s.value(QStringLiteral("chorusEnabled"), midi.chorusEnabled).toBool();
    midi.polyphony = s.value(QStringLiteral("polyphony"), midi.polyphony).toInt();
    midi.preRenderBufferMs = s.value(QStringLiteral("preRenderBufferMs"), midi.preRenderBufferMs).toInt();
    midi.useCache = s.value(QStringLiteral("useCache"), midi.useCache).toBool();
    midi.tailSilenceMs = s.value(QStringLiteral("tailSilenceMs"), midi.tailSilenceMs).toInt();
    s.endGroup();

    s.beginGroup(QStringLiteral("engine/import"));
    import.hashWindowBytes = s.value(QStringLiteral("hashWindowBytes"), import.hashWindowBytes).toLongLong();
    import.hashAlgorithm = s.value(QStringLiteral("hashAlgorithm"), import.hashAlgorithm).toInt();
    import.extraExtensions = s.value(QStringLiteral("extraExtensions"), import.extraExtensions).toStringList();
    import.recursiveScan = s.value(QStringLiteral("recursiveScan"), import.recursiveScan).toBool();
    s.endGroup();
}

void EngineConfig::save() const
{
    QSettings s;
    s.beginGroup(QStringLiteral("engine/loudness"));
    s.setValue(QStringLiteral("enabled"), loudness.enabled);
    s.setValue(QStringLiteral("targetLevelDb"), loudness.targetLevelDb);
    s.setValue(QStringLiteral("maxGainDb"), loudness.maxGainDb);
    s.setValue(QStringLiteral("peakCeiling"), loudness.peakCeiling);
    s.setValue(QStringLiteral("smoothing"), loudness.smoothing);
    s.endGroup();

    s.beginGroup(QStringLiteral("engine/playback"));
    s.setValue(QStringLiteral("positionRefreshMs"), playback.positionRefreshMs);
    s.setValue(QStringLiteral("requestedSampleRate"), playback.requestedSampleRate);
    s.setValue(QStringLiteral("requestedChannels"), playback.requestedChannels);
    s.setValue(QStringLiteral("deviceBufferDuration100ns"), playback.deviceBufferDuration100ns);
    s.setValue(QStringLiteral("previousRestartThresholdMs"), playback.previousRestartThresholdMs);
    s.setValue(QStringLiteral("gaplessMode"), int(playback.gaplessMode));
    s.setValue(QStringLiteral("unifiedChannels"), int(playback.unifiedChannels));
    s.setValue(QStringLiteral("volumeSmoothingStep"), double(playback.volumeSmoothingStep));
    s.setValue(QStringLiteral("seekSilenceMs"), playback.seekSilenceMs);
    s.setValue(QStringLiteral("linuxAudioBackend"), playback.linuxAudioBackend);
    s.setValue(QStringLiteral("windowsOutputDeviceId"), playback.windowsOutputDeviceId);
    s.endGroup();

    s.beginGroup(QStringLiteral("engine/midi"));
    s.setValue(QStringLiteral("soundFontPath"), midi.soundFontPath);
    s.setValue(QStringLiteral("renderSampleRate"), midi.renderSampleRate);
    s.setValue(QStringLiteral("gainDb"), midi.gainDb);
    s.setValue(QStringLiteral("interpolation"), int(midi.interpolation));
    s.setValue(QStringLiteral("reverbEnabled"), midi.reverbEnabled);
    s.setValue(QStringLiteral("chorusEnabled"), midi.chorusEnabled);
    s.setValue(QStringLiteral("polyphony"), midi.polyphony);
    s.setValue(QStringLiteral("preRenderBufferMs"), midi.preRenderBufferMs);
    s.setValue(QStringLiteral("useCache"), midi.useCache);
    s.setValue(QStringLiteral("tailSilenceMs"), midi.tailSilenceMs);
    s.endGroup();

    s.beginGroup(QStringLiteral("engine/import"));
    s.setValue(QStringLiteral("hashWindowBytes"), import.hashWindowBytes);
    s.setValue(QStringLiteral("hashAlgorithm"), import.hashAlgorithm);
    s.setValue(QStringLiteral("extraExtensions"), import.extraExtensions);
    s.setValue(QStringLiteral("recursiveScan"), import.recursiveScan);
    s.endGroup();
}
