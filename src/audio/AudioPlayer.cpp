#include "AudioPlayer.h"
#include "../plugin/DecoderFactory.h"

#include <QFileInfo>
#include <QMutexLocker>
#include <QDebug>
#include <QElapsedTimer>
#include <cstring>
#include <QStandardPaths>
#include <QDir>
#include "../core/EngineConfig.h"

namespace {

PcmFormat toPcmFormat(SampleFormat f)
{
    switch (f) {
    case SampleFormat::U8:
    case SampleFormat::S16: return PcmFormat::Int16;
    case SampleFormat::S32: return PcmFormat::Int32;
    case SampleFormat::F32:
    case SampleFormat::F64: return PcmFormat::Float32;
    default:                return PcmFormat::Int16;
    }
}

int depthForPcm(PcmFormat f)
{
    switch (f) {
    case PcmFormat::Int16:   return 16;
    case PcmFormat::Int32:   return 32;
    case PcmFormat::Float32: return 32;
    }
    return 16;
}

} // namespace

AudioPlayer::AudioPlayer(QObject *parent)
    : QObject(parent)
{
    const auto &cfg = EngineConfig::instance();
    m_playback = cfg.playback;
    m_tick.setInterval(m_playback.positionRefreshMs);
    m_normalization = cfg.loudness.enabled;
    m_targetLoudness = cfg.loudness.targetLevelDb;
    connect(&m_tick, &QTimer::timeout, this, [this] {
        if (!m_playing)
            return;
        emit positionChanged();
    });
}

AudioPlayer::~AudioPlayer()
{
    teardownOutput();
    unload();
}

bool AudioPlayer::load(const QString &filePath, QString *error)
{
    if (filePath.isEmpty()) {
        teardownOutput();
        m_decoder.reset();
        m_processor.reset();
        return false;
    }

    /* 同步路径：准备与接管连着做。界面走后台准备 + adoptPrepared，
       这里留给离线渲染等不需要响应界面的场景。 */
    auto decoder = DecoderFactory::create(filePath);
    if (!decoder || !decoder->open(filePath, error))
        return false;

    AudioFrame first;
    if (!decoder->readFrame(first)) {
        if (error)
            *error = QStringLiteral("无法从文件中解码出音频帧");
        return false;
    }

    return adoptPrepared(filePath, std::move(decoder), first, error);
}

void AudioPlayer::announceSource(const QString &path, const QString &title,
                                 const QString &artist, const QString &coverPath,
                                 qint64 durationMs)
{
    m_source = path;
    m_title = title;
    m_artist = artist;
    m_coverPath = coverPath;
    m_durationMs = durationMs;

    emit sourceChanged();
    emit durationChanged();
    emit positionChanged();
}

bool AudioPlayer::adoptPrepared(const QString &path, std::unique_ptr<AudioDecoder> decoder,
                                const AudioFrame &firstFrame, QString *error)
{
    teardownOutput();
    m_decoder = std::move(decoder);
    m_processor.reset();

    {
        QMutexLocker lock(&m_mutex);
        m_pendingPcm.clear();
        m_pendingOffset = 0;
        m_eof = false;
        m_positionBaseMs = 0;
        m_framesAtBase = 0;
        m_silenceBytes = 0;
        m_gaplessReady = false;
        m_nextDecoder.reset();
        m_nextPath.clear();
    }

    if (!m_decoder) {
        if (error)
            *error = QStringLiteral("解码器为空");
        return false;
    }

    m_durationMs = m_decoder->durationMs();

    if (!buildOutput(firstFrame, error))
        return false;

    {
        QMutexLocker lock(&m_mutex);
        m_processor.process(firstFrame, m_pendingPcm);
        m_pendingOffset = 0;
    }

    /* 元数据不在这里取：曲目信息以数据库为准，由调用方通过 announceSource
       交过来。播放链路只负责音频。 */
    m_source = path;

    qInfo().noquote() << "[player] 已载入" << m_source
                      << m_durationMs << "ms"
                      << m_decoder->sourceSampleRate() << "Hz"
                      << m_decoder->sourceChannels() << "声道";

    emit sourceChanged();
    emit durationChanged();
    emit positionChanged();
    return true;
}

bool AudioPlayer::buildOutput(const AudioFrame &reference, QString *error)
{
    /* 目标参数优先级：统一格式（无缝加强模式）> 逐曲配置 > 设备原生。

       默认不把源规格压给设备。设备几乎不会正好是 44.1 kHz，硬压过去的结果
       是让 Windows 音频引擎在背后重采样一次，而它还会把 actualSampleRate()
       报成请求值——上层的重采样器因此以为自己什么都不用做，两边的账对不上。
       改成向设备要它的原生格式，由自己的重采样器完成转换：算法明确、
       参数可调、跨平台一致。 */
    const bool unify = (m_playback.gaplessMode == GaplessMode::UnifyFormat);

    int wantRate = 0;
    int wantChannels = 0;
    SampleFormat wantFormat = SampleFormat::Unknown;

    /* 只有用户显式指定采样率时才把具体规格交给输出层去协商 */
    if (m_playback.requestedSampleRate > 0) {
        wantRate = m_playback.requestedSampleRate;
        wantChannels = (m_playback.requestedChannels > 0) ? m_playback.requestedChannels
                                                         : reference.channels;
        wantFormat = reference.format;
    }

    if (unify) {
        /* 采样率与位深不设目标：输出规格由设备混音格式唯一决定。
           用户在这条路径上能调的只剩声道数，它作用于重采样器，
           再由输出层铺满设备要求的声道。 */
        wantRate = 0;
        wantFormat = SampleFormat::Unknown;
        wantChannels = (m_playback.unifiedChannels == ChannelMode::Follow)
                       ? 0 : int(m_playback.unifiedChannels);
    }

    auto output = AudioOutputFactory::createDefault();
    if (!output) {
        if (error)
            *error = QStringLiteral("当前平台没有可用的音频输出后端");
        return false;
    }
    QString outError;
    if (!output->open(wantRate, wantChannels, wantFormat, &outError)) {
        if (error)
            *error = outError;
        return false;
    }

    const int actualRate = output->actualSampleRate();
    const int actualChannels = output->actualChannels();
    const PcmFormat pcm = toPcmFormat(output->actualFormat());

    /* 统一模式下允许把内容压成单声道：目标交给重采样器，
       它同时完成下混；输出层再把结果铺满设备要求的声道数。 */
    int procChannels = actualChannels;
    if (unify && m_playback.unifiedChannels != ChannelMode::Follow)
        procChannels = int(m_playback.unifiedChannels);

    if (!m_processor.configure(reference, actualRate, procChannels, pcm)) {
        if (error)
            *error = QStringLiteral("无法配置重采样器");
        return false;
    }

    applyUserConfigToProcessor();


    output->setPullCallback([this](char *dst, qint64 maxBytes) {
        return pullPcm(dst, maxBytes);
    });
    output->setVolume(float(m_volume));

    m_output = std::move(output);
    return true;
}

void AudioPlayer::persistPlaybackConfig()
{
    EngineConfig::instance().playback = m_playback;
    EngineConfig::instance().save();
}

void AudioPlayer::reconfigureOutput()
{
    /* 规格变了，输出必须按新参数重新协商。曲目、位置与播放状态原样恢复。 */
    if (!m_source.isEmpty()) {
        const QString path = m_source;
        const bool wasPlaying = m_playing;
        const qint64 resumeAt = position();

        QString error;
        if (load(path, &error)) {
            if (resumeAt > 0)
                seek(resumeAt);
            if (wasPlaying)
                play();
        } else {
            qWarning() << "[player] 按新规格重建失败:" << error;
        }
    }

    /* 预载结果在重建中作废了，交给上层按当前队列重新准备 */
    emit outputReconfigured();
}

void AudioPlayer::setGaplessMode(GaplessMode mode)
{
    if (m_playback.gaplessMode == mode)
        return;
    m_playback.gaplessMode = mode;
    persistPlaybackConfig();
    emit outputConfigChanged();
    reconfigureOutput();
}

void AudioPlayer::setUnifiedChannels(ChannelMode mode)
{
    if (m_playback.unifiedChannels == mode)
        return;
    m_playback.unifiedChannels = mode;
    persistPlaybackConfig();
    emit outputConfigChanged();
    reconfigureOutput();
}

void AudioPlayer::setRequestedSampleRate(int rate)
{
    if (m_playback.requestedSampleRate == rate)
        return;
    m_playback.requestedSampleRate = rate;
    persistPlaybackConfig();
    emit outputConfigChanged();
    reconfigureOutput();
}

void AudioPlayer::setRequestedChannels(int channels)
{
    if (m_playback.requestedChannels == channels)
        return;
    m_playback.requestedChannels = channels;
    persistPlaybackConfig();
    emit outputConfigChanged();
    reconfigureOutput();
}

void AudioPlayer::setAudioBackend(const QString &id)
{
    if (m_playback.linuxAudioBackend == id)
        return;
    bool known = false;
    const auto options = AudioOutputFactory::availableBackends();
    for (const AudioBackendOption &option : options) {
        if (option.id == id) {
            known = true;
            break;
        }
    }
    if (!known) {
        qWarning().noquote() << "[player] 未知音频输出后端:" << id;
        return;
    }
    m_playback.linuxAudioBackend = id;
    persistPlaybackConfig();
    emit outputConfigChanged();
    qInfo().noquote() << "[player] 切换音频输出后端:" << id;
    reconfigureOutput();
}

QStringList AudioPlayer::audioBackendIds() const
{
    QStringList out;
    const auto options = AudioOutputFactory::availableBackends();
    for (const AudioBackendOption &option : options)
        out << option.id;
    return out;
}

QStringList AudioPlayer::audioBackendLabels() const
{
    QStringList out;
    const auto options = AudioOutputFactory::availableBackends();
    for (const AudioBackendOption &option : options)
        out << option.label;
    return out;
}

void AudioPlayer::setOutputDevice(const QString &id)
{
    const QString normalized = id.trimmed();
    if (m_playback.windowsOutputDeviceId == normalized)
        return;

    const QStringList ids = outputDeviceIds();
    if (!normalized.isEmpty() && !ids.contains(normalized)) {
        qWarning().noquote() << "[player] 输出设备不存在或已断开:" << normalized;
        emit outputDevicesChanged();
        return;
    }

    m_playback.windowsOutputDeviceId = normalized;
    persistPlaybackConfig();
    emit outputDevicesChanged();
    qInfo().noquote() << "[player] 切换输出设备:" << (normalized.isEmpty() ? QStringLiteral("系统默认") : normalized);
    reconfigureOutput();
}

QStringList AudioPlayer::outputDeviceIds() const
{
    QStringList out;
    const auto devices = AudioOutputFactory::availableOutputDevices();
    for (const AudioBackendOption &device : devices)
        out << device.id;
    return out;
}

QStringList AudioPlayer::outputDeviceLabels() const
{
    QStringList out;
    const auto devices = AudioOutputFactory::availableOutputDevices();
    for (const AudioBackendOption &device : devices)
        out << device.label;
    return out;
}

void AudioPlayer::refreshOutputDevices()
{
    emit outputDevicesChanged();
}

void AudioPlayer::setNormalizationEnabled(bool on)
{
    if (m_normalization == on)
        return;
    m_normalization = on;

    EngineConfig::instance().loudness.enabled = on;
    EngineConfig::instance().save();
    applyUserConfigToProcessor();

    emit outputConfigChanged();
}

void AudioPlayer::applyUserConfigToProcessor()
{
    /* 归一化的算法参数取全局配置，开关与目标电平由播放器自身持有 */
    LoudnessConfig loudness = EngineConfig::instance().loudness;
    loudness.enabled = m_normalization;
    loudness.targetLevelDb = double(m_targetLoudness);
    m_processor.setLoudnessConfig(loudness);
}

void AudioPlayer::teardownOutput()
{
    if (m_output) {
        m_output->stop();
        m_output->close();
        m_output.reset();
    }
    m_playing = false;
    m_tick.stop();
    emit playingChanged();
}

void AudioPlayer::unload()
{
    teardownOutput();
    m_decoder.reset();
    m_processor.reset();
    m_source.clear();
    m_title.clear();
    m_artist.clear();
    m_durationMs = 0;
    emit sourceChanged();
    emit durationChanged();
}

qint64 AudioPlayer::position() const
{
    if (!m_output)
        return m_positionBaseMs;

    const int rate = m_processor.outputSampleRate();
    const qint64 frames = m_output->framesRendered();
    const qint64 delta = frames - m_framesAtBase;
    if (delta <= 0 || rate <= 0)
        return m_positionBaseMs;

    return m_positionBaseMs + (delta * 1000) / rate;
}

void AudioPlayer::setVolume(qreal volume)
{
    m_volume = qBound(0.0, volume, 1.0);
    if (m_output)
        m_output->setVolume(float(m_volume));
    emit volumeChanged();
}

void AudioPlayer::play()
{
    if (!m_decoder) {
        if (m_source.isEmpty())
            return;
        if (!load(m_source))
            return;
    }
    if (!m_output) {
        qWarning() << "[play] 音频输出未初始化";
        return;
    }

    /* 输出已在运行（例如无缝切歌期间）时 start() 会返回 false，
       这不是失败，不能因此跳过状态更新 */
    if (!m_output->isRunning() && !m_output->start()) {
        qWarning() << "[play] 音频输出启动失败";
        return;
    }

    m_playing = true;
    m_tick.start();
    emit playingChanged();
}

void AudioPlayer::pause()
{
    if (m_output)
        m_output->stop();
    m_playing = false;
    m_tick.stop();
    emit playingChanged();
}

void AudioPlayer::toggle()
{
    if (m_playing)
        pause();
    else
        play();
}

void AudioPlayer::stop()
{
    pause();
    seek(0);
}

void AudioPlayer::seek(qint64 positionMs)
{
    if (!m_decoder)
        return;

    const qint64 target = qBound<qint64>(0, positionMs,
                                         m_durationMs > 0 ? m_durationMs : positionMs);

    QMutexLocker lock(&m_mutex);

    m_decoder->seek(target);
    m_pendingPcm.clear();
    m_pendingOffset = 0;
    m_eof = false;

    AudioFrame frame;
    if (m_decoder->readFrame(frame))
        m_processor.process(frame, m_pendingPcm);

    /* 跳转会在波形上造成硬切，先垫一小段静音缓冲，避免爆音 */
    const int bps = m_processor.bytesPerSecond();
    m_silenceBytes = bps > 0 ? qint64(bps) * m_playback.seekSilenceMs / 1000 : 0;

    m_positionBaseMs = target;
    m_framesAtBase = m_output ? m_output->framesRendered() : 0;

    emit positionChanged();
}

bool AudioPlayer::prepareNext(const QString &filePath)
{
    if (m_playback.gaplessMode == GaplessMode::Off || filePath.isEmpty()) {
        QMutexLocker lock(&m_mutex);
        m_gaplessReady = false;
        m_nextDecoder.reset();
        m_nextPath.clear();
        return false;
    }

    {
        QMutexLocker lock(&m_mutex);
        if (m_gaplessReady && m_nextPath == filePath)
            return true;
    }

    /* 同步路径：打开解码器在这里做。界面走后台准备 + adoptNextPrepared。 */
    auto next = DecoderFactory::create(filePath);
    QString err;
    if (!next || !next->open(filePath, &err))
        return false;

    AudioFrame first;
    if (!next->readFrame(first))
        return false;

    return adoptNextPrepared(filePath, std::move(next), first);
}

bool AudioPlayer::adoptNextPrepared(const QString &path, std::unique_ptr<AudioDecoder> decoder,
                                    const AudioFrame &first)
{
    if (m_playback.gaplessMode == GaplessMode::Off || path.isEmpty() || !decoder)
        return false;

    {
        QMutexLocker lock(&m_mutex);
        if (m_gaplessReady && m_nextPath == path)
            return true;
    }

    /* 预载档要求源格式一致才能直接接续；统一格式档无此限制 */
    if (m_playback.gaplessMode == GaplessMode::Preload) {
        const int curRate = m_decoder ? m_decoder->sourceSampleRate() : 0;
        const int curChannels = m_decoder ? m_decoder->sourceChannels() : 0;
        const bool sameFormat = (curRate == 0)   /* 尚未播放时不做限制 */
                                || (first.sampleRate == curRate && first.channels == curChannels);
        if (!sameFormat)
            return false;
    }

    /* 仅在提交预载结果时短暂持锁 */
    {
        QMutexLocker lock(&m_mutex);
        m_nextDecoder = std::move(decoder);
        m_nextFirstFrame = first;
        m_nextPath = path;
        m_gaplessReady = true;
    }
    return true;
}

qint64 AudioPlayer::pullPcm(char *dst, qint64 maxBytes)
{
    QMutexLocker lock(&m_mutex);

    const int devStride = m_output
                          ? m_output->actualChannels() * bytesPerSample(m_output->actualFormat())
                          : 0;
    const int procStride = m_processor.bytesPerFrame();

    /* 声道数被统一模式改过时，处理器口径与设备口径对不上，
       要先按处理器口径取够数，再映射成设备帧 */
    if (devStride > 0 && procStride > 0 && devStride != procStride)
        return pullAligned(dst, maxBytes, devStride, procStride);

    return fillPcm(dst, maxBytes);
}

qint64 AudioPlayer::pullAligned(char *dst, qint64 maxBytes, int devStride, int procStride)
{
    const int devCh = m_output ? m_output->actualChannels() : 0;
    const int procCh = m_processor.outputChannels();
    if (devCh <= 0 || procCh <= 0)
        return fillPcm(dst, maxBytes);

    const qint64 frames = maxBytes / devStride;
    if (frames <= 0)
        return 0;

    m_mixScratch.resize(qsizetype(frames) * procStride);
    fillPcm(m_mixScratch.data(), m_mixScratch.size());

    const int sampleBytes = qMax(1, procStride / procCh);
    const char *src = m_mixScratch.constData();
    char *out = dst;

    for (qint64 f = 0; f < frames; ++f) {
        const char *frame = src + f * procStride;

        if (procCh == 1) {
            /* 单声道铺到每一路，各路之间不引入任何增益差 */
            for (int ch = 0; ch < devCh; ++ch)
                memcpy(out + ch * sampleBytes, frame, size_t(sampleBytes));
        } else if (devCh == 1) {
            /* 设备只要一路：取第一声道。下混已经在重采样器里做过了 */
            memcpy(out, frame, size_t(sampleBytes));
        } else {
            const int n = qMin(procCh, devCh);
            memcpy(out, frame, size_t(n * sampleBytes));
            if (devCh > n)
                memset(out + n * sampleBytes, 0, size_t((devCh - n) * sampleBytes));
        }

        out += devStride;
    }

    const qint64 produced = frames * devStride;
    if (produced < maxBytes)
        memset(dst + produced, 0, size_t(maxBytes - produced));

    return maxBytes;
}

qint64 AudioPlayer::fillPcm(char *dst, qint64 maxBytes)
{
    /* 回调里到底花了多久。重采样是 32 抽头，一帧一万多次乘加，正常在微秒级；
       真拖到毫秒级说明瓶颈不在算法，而在锁、解码或磁盘。 */
    QElapsedTimer timer;
    timer.start();

    qint64 written = 0;

    /* 先输出静音过渡 */
    if (m_silenceBytes > 0) {
        const qint64 take = qMin<qint64>(m_silenceBytes, maxBytes);
        memset(dst, 0, size_t(take));
        m_silenceBytes -= take;
        written += take;
    }

    while (written < maxBytes) {
        if (m_pendingOffset < m_pendingPcm.size()) {
            const qsizetype available = m_pendingPcm.size() - m_pendingOffset;
            const qint64 take = qMin<qint64>(available, maxBytes - written);
            memcpy(dst + written, m_pendingPcm.constData() + m_pendingOffset, size_t(take));
            m_pendingOffset += take;
            written += take;
            continue;
        }

        if (m_eof) {
            /* 无缝衔接：直接换上预载的解码器，输出通道保持不变 */
            if (m_gaplessReady && m_nextDecoder) {
                m_decoder = std::move(m_nextDecoder);
                m_nextDecoder.reset();
                m_gaplessReady = false;

                /* 目标格式不变，仅按新源重建重采样器 */
                m_processor.configure(m_nextFirstFrame,
                                      m_processor.outputSampleRate(),
                                      m_processor.outputChannels(),
                                      m_processor.outputFormat());
                applyUserConfigToProcessor();

                m_processor.process(m_nextFirstFrame, m_pendingPcm);
                m_pendingOffset = 0;
                m_eof = false;

                /* 新曲目从头计时：换个基准点，
                   否则 position 会沿着上一首的累计帧数继续算下去 */
                m_positionBaseMs = 0;
                m_framesAtBase = m_output ? m_output->framesRendered() : 0;

                m_source = m_nextPath;
                m_nextPath.clear();

                /* 元数据由控制器在 gaplessAdvanced 里统一交过来，这里只管音频 */
                m_durationMs = m_decoder->durationMs();

                emit gaplessAdvanced();
                emit sourceChanged();
                emit positionChanged();
                emit durationChanged();
                continue;
            }
            emit reachedEnd();
            break;
        }

        if (!m_decoder)
            break;

        /* 分开计时：解码慢是磁盘或格式的问题，处理慢才是链路太重 */
        QElapsedTimer stage;
        stage.start();

        AudioFrame frame;
        if (!m_decoder->readFrame(frame)) {
            m_eof = true;
            continue;
        }
        const qint64 decodeUs = stage.nsecsElapsed() / 1000;

        stage.restart();
        const qsizetype produced = m_processor.process(frame, m_pendingPcm);
        m_pendingOffset = 0;
        const qint64 processUs = stage.nsecsElapsed() / 1000;

        /* 单帧超过 5 ms 就值得记一笔，正常应该在百微秒级 */
        if (decodeUs + processUs > 5000) {
            static qint64 lastStageMs = -10000;
            const qint64 nowMs = stage.msecsSinceReference();
            if (nowMs - lastStageMs > 1000) {
                lastStageMs = nowMs;
                qWarning().noquote() << QStringLiteral("[audio] 解码 %1 µs，处理 %2 µs")
                                            .arg(decodeUs).arg(processUs);
            }
        }

        if (produced <= 0)
            continue;
    }

    if (written < maxBytes)
        memset(dst + written, 0, size_t(maxBytes - written));

    /* 超过 8 ms 一定会在听感上表现为卡顿或爆音，记一笔便于定位是算法还是 IO */
    const qint64 usElapsed = timer.nsecsElapsed() / 1000;
    if (usElapsed > 8000) {
        static qint64 lastReportMs = -10000;
        const qint64 nowMs = timer.msecsSinceReference();
        if (nowMs - lastReportMs > 1000) {
            lastReportMs = nowMs;
            qWarning().noquote() << QStringLiteral("[audio] fillPcm 耗时 %1 µs，本次填充 %2 字节")
                                        .arg(usElapsed).arg(written);
        }
    }

    return written;
}
