#include "PluginDecoder.h"

PluginDecoder::PluginDecoder(const SwizuFormatPlugin *plugin, const DecodeOptions &options)
    : m_plugin(plugin)
    , m_options(options)
{
}

PluginDecoder::~PluginDecoder()
{
    close();
}

bool PluginDecoder::probe(const QString &filePath, AudioMetadata &out) const
{
    /* 无论成不成，交出去的都必须是合法对象 */
    out.clear();

    if (!m_plugin || !m_plugin->probe)
        return false;

    SwizuMediaInfo info{};
    if (m_plugin->probe(filePath.toUtf8().constData(), &info) != 1)
        return false;

    /* 插件只保证字符串活到本次调用结束，这里全部复制走 */
    if (info.container)
        out.container = QString::fromUtf8(info.container);
    if (info.codec)
        out.codec = QString::fromUtf8(info.codec);
    if (info.title)
        out.title = QString::fromUtf8(info.title);
    if (info.artist)
        out.artist = QString::fromUtf8(info.artist);
    if (info.album)
        out.album = QString::fromUtf8(info.album);
    if (info.lyrics)
        out.lyrics = QString::fromUtf8(info.lyrics);
    if (info.coverData && info.coverSize > 0)
        out.coverData = QByteArray(reinterpret_cast<const char *>(info.coverData), info.coverSize);
    if (info.coverExtension)
        out.coverExtension = QString::fromUtf8(info.coverExtension);

    out.durationMs = info.durationMs;
    out.sampleRate = info.sampleRate;
    out.channels = info.channels;
    out.bitDepth = info.bitDepth;
    out.audioDataOffset = info.audioDataOffset;
    return true;
}

bool PluginDecoder::open(const QString &filePath, QString *error)
{
    /* 路由阶段可能已经试开成功，调用方随后还会再 open 一次，这里不做第二遍 */
    if (m_decoder && m_openedPath == filePath)
        return true;

    close();
    m_openedPath = filePath;

    if (!m_plugin || !m_plugin->open) {
        if (error)
            *error = QStringLiteral("插件不可用");
        return false;
    }

    const QByteArray native = filePath.toUtf8();
    const uint32_t flags = m_options.allowCache ? SWIZU_OPEN_ALLOW_CACHE : SWIZU_OPEN_NO_CACHE;

    char errBuf[512] = {0};
    m_decoder = m_plugin->open(native.constData(), flags, errBuf, int32_t(sizeof(errBuf)));
    if (!m_decoder) {
        if (error)
            *error = QString::fromUtf8(errBuf[0] ? errBuf : "插件打开失败");
        return false;
    }

    /* 借用一次 probe 获取流参数；采样格式要等首帧才知道，先登记为未知 */
    AudioMetadata meta;
    if (probe(filePath, meta)) {
        describeSource(meta.sampleRate, meta.channels, SampleFormat::Unknown, meta.bitDepth);
        setDurationMs(meta.durationMs);
    }
    setOpenState(true);
    return true;
}

void PluginDecoder::close()
{
    if (m_decoder && m_plugin && m_plugin->close) {
        m_plugin->close(m_decoder);
        m_decoder = nullptr;
    }
    m_openedPath.clear();
    resetSourceInfo();
}

bool PluginDecoder::seek(qint64 positionMs)
{
    if (!m_decoder || !m_plugin || !m_plugin->seek)
        return false;
    return m_plugin->seek(m_decoder, positionMs) == 1;
}

bool PluginDecoder::readFrame(AudioFrame &out)
{
    out.clear();
    if (!m_decoder || !m_plugin || !m_plugin->readFrame)
        return false;

    if (m_plugin->readFrame(m_decoder, &m_frame) != 1)
        return false;

    if (m_frame.samples <= 0 || m_frame.channels <= 0 || m_frame.planeCount <= 0)
        return false;

    SampleFormat format = SampleFormat::Unknown;
    switch (m_frame.sampleFormat) {
    case SWIZU_FMT_U8:  format = SampleFormat::U8;  break;
    case SWIZU_FMT_S16: format = SampleFormat::S16; break;
    case SWIZU_FMT_S32: format = SampleFormat::S32; break;
    case SWIZU_FMT_F32: format = SampleFormat::F32; break;
    case SWIZU_FMT_F64: format = SampleFormat::F64; break;
    default:            format = SampleFormat::Unknown; break;
    }

    const int sampleBytes = bytesPerSample(format);
    if (sampleBytes <= 0)
        return false;

    /* 插件允许逐帧改变流参数，每帧登记一次，读取方拿到的永远是最新值 */
    describeSource(m_frame.sampleRate, m_frame.channels, format, sampleBytes * 8);

    const bool planar = m_frame.planeCount > 1;
    const int planeCount = planar ? m_frame.planeCount : 1;
    const qsizetype planeSize = qsizetype(m_frame.samples) * sampleBytes * (planar ? 1 : m_frame.channels);

    out.planes.resize(planeCount);
    for (int i = 0; i < planeCount; ++i) {
        const uint8_t *src = m_frame.planes[i];
        if (!src)
            return false;
        out.planes[i] = QByteArray(reinterpret_cast<const char *>(src), planeSize);
    }

    out.samples = m_frame.samples;
    out.sampleRate = m_frame.sampleRate;
    out.channels = m_frame.channels;
    out.format = format;
    return true;
}
