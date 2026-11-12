/* MIDI 格式插件。

   与外部 DLL 插件实现的是同一张 SwizuFormatPlugin 表，路由规则完全一致；
   区别只在于它由宿主在启动时静态登记。

   本插件只做解码。它自己额外提供一项能力——把 MIDI 离线渲染成 FLAC 缓存，
   以加快重复播放。缓存怎么命名、存在哪、什么时候失效，全部由本插件决定；
   宿主只负责把「有这项操作」显示出来并回调，不需要理解缓存这回事。

   读缓存产物需要一个 FLAC 解码器，但那不是本插件该认识的东西：
   通过宿主的 openForeign 借用路由即可，本插件不加载任何外部库。 */

#include "../BuiltinFormatPlugins.h"
#include "SwizuFormatPlugin.h"
#include "MidiDecoder.h"
#include "SoundFontLibrary.h"
#include "TrackRenderer.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRunnable>
#include <QString>
#include <QThreadPool>

#include <cstring>

namespace {

/*! 缓存产物的路径由插件自己算，宿主只提供了一个可写目录 */
QString cachePathFor(const QString &sourcePath, const SwizuHost *host)
{
    if (!host || !host->dataDir)
        return {};

    char buf[1024] = {0};
    host->dataDir(host->ctx, buf, int32_t(sizeof(buf)));
    const QString base = QString::fromUtf8(buf);
    if (base.isEmpty())
        return {};

    const QString dir = QDir(base).filePath(QStringLiteral("midi-cache"));
    QDir().mkpath(dir);

    QFile f(sourcePath);
    if (!f.open(QIODevice::ReadOnly))
        return {};

    QCryptographicHash h(QCryptographicHash::Sha256);
    h.addData(&f);
    f.close();

    /* 音色库也参与身份：换库之后旧产物自然失效，不需要额外的失效逻辑 */
    const QFileInfo font(SoundFontLibrary::instance().activePath());
    h.addData("|");
    h.addData(font.absoluteFilePath().toUtf8());
    h.addData(QByteArray::number(font.size()));
    h.addData(QByteArray::number(font.lastModified().toSecsSinceEpoch()));

    return QDir(dir).filePath(QString::fromLatin1(h.result().toHex().left(32))
                              + QStringLiteral(".flac"));
}

/*! 离线渲染任务。合成与编码都在后台线程完成，完成后通知宿主刷新界面。 */
class CacheRenderJob : public QRunnable
{
public:
    CacheRenderJob(QString source, QString dest, SwizuHost host)
        : m_source(std::move(source))
        , m_dest(std::move(dest))
        , m_host(host)
    {
        setAutoDelete(true);
    }

    void run() override
    {
        QString error;
        const bool ok = TrackRenderer::renderToFlac(m_source, m_dest, {}, &error);
        if (!ok)
            QFile::remove(m_dest);

        if (m_host.log) {
            const QByteArray msg = ok ? QByteArrayLiteral("MIDI 缓存已生成")
                                      : QStringLiteral("MIDI 缓存生成失败: %1").arg(error).toUtf8();
            m_host.log(m_host.ctx, ok ? 0 : 2, msg.constData());
        }
        if (m_host.notifyChanged)
            m_host.notifyChanged(m_host.ctx);
    }

private:
    QString m_source;
    QString m_dest;
    SwizuHost m_host;
};

/* ---- 解码器句柄：要么自己合成，要么借用宿主打开的文件 ---- */

/*! 宿主能力表由 init 注入一次，之后全进程可用 */
SwizuHost g_host{};
bool g_hostReady = false;

struct MidiHandle {
    ~MidiHandle() { delete decoder; }

    enum class Source { Synth, Foreign };

    Source source = Source::Synth;
    MidiDecoder *decoder = nullptr;   // Source::Synth
    void *foreign = nullptr;          // Source::Foreign
    AudioFrame frame;                 // 保持到下次 readFrame
};

int32_t SWIZU_CALL settingCountImpl();
void SWIZU_CALL settingSpecImpl(int32_t index, SwizuSettingSpec *out);
void SWIZU_CALL onSettingChangedImpl(const char *key, SwizuHost *host);

int SWIZU_CALL initImpl(SwizuHost *host)
{
    if (!host)
        return 0;
    g_host = *host;
    g_hostReady = true;
    /* 配置源交给音色库：采样率、插值、效果、缓冲都由它按设置取 */
    SoundFontLibrary::instance().setHost(&g_host);
    return 1;
}

MidiHandle *handleOf(SwizuDecoder *dec)
{
    return static_cast<MidiHandle *>(static_cast<void *>(dec));
}

void writeError(char *errBuf, int32_t errBufLen, const QString &message)
{
    if (!errBuf || errBufLen <= 0)
        return;
    const QByteArray utf8 = message.toUtf8();
    const int n = qMin(int(errBufLen) - 1, int(utf8.size()));
    std::memcpy(errBuf, utf8.constData(), size_t(n));
    errBuf[n] = '\0';
}

struct ProbeStrings {
    QByteArray container, codec;
};
thread_local ProbeStrings g_probe;

int SWIZU_CALL probeImpl(const char *pathUtf8, SwizuMediaInfo *info)
{
    if (!pathUtf8)
        return 0;

    /* 让解码器自己回答：认不认得这个文件、能给哪些字段，都由它决定 */
    AudioMetadata meta;
    if (!MidiDecoder::probeFile(QString::fromUtf8(pathUtf8), meta))
        return 0;

    if (info) {
        g_probe.container = meta.container.toUtf8();
        g_probe.codec = meta.codec.toUtf8();

        info->container = g_probe.container.constData();
        info->codec = g_probe.codec.constData();

        /* MIDI 标准里没有标题、艺人、专辑、封面、歌词，这些字段固定留空 */
        info->title = nullptr;
        info->artist = nullptr;
        info->album = nullptr;
        info->lyrics = nullptr;
        info->coverData = nullptr;
        info->coverSize = 0;
        info->coverExtension = nullptr;

        info->durationMs = meta.durationMs;
        info->sampleRate = meta.sampleRate;
        info->channels = meta.channels;
        info->bitDepth = meta.bitDepth;
        info->audioDataOffset = meta.audioDataOffset;
    }
    return 1;
}

SwizuDecoder *SWIZU_CALL openImpl(const char *pathUtf8, uint32_t flags,
                                  char *errBuf, int32_t errBufLen)
{
    if (!pathUtf8) {
        writeError(errBuf, errBufLen, QStringLiteral("路径为空"));
        return nullptr;
    }

    const QString path = QString::fromUtf8(pathUtf8);

    /* 有离线产物就借宿主的解码能力读它——本插件不加载任何外部库，
       也不需要知道那个文件由谁负责。离线渲染自身会传 NO_CACHE，
       避免读到上一次的产物再写回同一路径。 */
    if ((flags & SWIZU_OPEN_NO_CACHE) == 0 && g_hostReady && g_host.openForeign) {
        const QString cache = cachePathFor(path, &g_host);
        if (!cache.isEmpty() && QFileInfo::exists(cache)) {
            char foreignErr[512] = {0};
            void *foreign = g_host.openForeign(g_host.ctx, cache.toUtf8().constData(), 0,
                                               foreignErr, int32_t(sizeof(foreignErr)));
            if (foreign) {
                auto *handle = new MidiHandle();
                handle->source = MidiHandle::Source::Foreign;
                handle->foreign = foreign;
                return static_cast<SwizuDecoder *>(static_cast<void *>(handle));
            }
            qWarning() << "[midi] 缓存打不开，回退现场合成:" << foreignErr;
        }
    }

    auto *handle = new MidiHandle();
    handle->decoder = new MidiDecoder();

    QString error;
    if (!handle->decoder->open(path, &error)) {
        delete handle;
        writeError(errBuf, errBufLen, error);
        return nullptr;
    }
    return static_cast<SwizuDecoder *>(static_cast<void *>(handle));
}

int SWIZU_CALL readFrameImpl(SwizuDecoder *dec, SwizuFrame *out)
{
    if (!dec || !out)
        return -1;

    MidiHandle *handle = handleOf(dec);

    if (handle->source == MidiHandle::Source::Foreign) {
        if (!g_host.readForeignFrame)
            return -1;
        SwizuFrame foreign{};
        if (g_host.readForeignFrame(g_host.ctx, handle->foreign, &foreign) != 1)
            return 0;
        *out = foreign;
        return 1;
    }

    if (!handle->decoder || !handle->decoder->readFrame(handle->frame))
        return 0;

    const AudioFrame &frame = handle->frame;
    out->planeCount = qMin(frame.planes.size(), int(SWIZU_MAX_PLANES));
    for (int i = 0; i < out->planeCount; ++i)
        out->planes[i] = reinterpret_cast<const uint8_t *>(frame.planes.at(i).constData());
    out->samples = frame.samples;
    out->sampleRate = frame.sampleRate;
    out->channels = frame.channels;
    out->sampleFormat = SWIZU_FMT_S16;
    return 1;
}

int SWIZU_CALL seekImpl(SwizuDecoder *dec, int64_t positionMs)
{
    if (!dec)
        return 0;

    MidiHandle *handle = handleOf(dec);
    if (handle->source == MidiHandle::Source::Foreign)
        return (g_host.seekForeign
                && g_host.seekForeign(g_host.ctx, handle->foreign, positionMs) == 1)
                   ? 1 : 0;

    return (handle->decoder && handle->decoder->seek(positionMs)) ? 1 : 0;
}

void SWIZU_CALL closeImpl(SwizuDecoder *dec)
{
    if (!dec)
        return;

    MidiHandle *handle = handleOf(dec);
    if (handle->source == MidiHandle::Source::Foreign && handle->foreign) {
        if (g_host.closeForeign)
            g_host.closeForeign(g_host.ctx, handle->foreign);
        handle->foreign = nullptr;
    }
    delete handle;
}

/* ---- 上下文操作：缓存 ----

   这是插件自己的功能，宿主只负责显示与回调。 */

const char *const kActionRender = "midi.renderCache";
const char *const kActionDrop = "midi.dropCache";

int32_t SWIZU_CALL actionCountImpl(const char *pathUtf8)
{
    return pathUtf8 ? 1 : 0;
}

void SWIZU_CALL actionInfoImpl(int32_t index, const char *pathUtf8, SwizuHost *host,
                               SwizuActionInfo *out)
{
    if (index != 0 || !pathUtf8 || !out)
        return;

    const QString cache = cachePathFor(QString::fromUtf8(pathUtf8), host);
    const bool cached = !cache.isEmpty() && QFileInfo::exists(cache);

    out->id = cached ? kActionDrop : kActionRender;
    out->label = cached ? "删除 FLAC 缓存" : "转为 FLAC 缓存";
    out->enabled = 1;
    out->danger = cached ? 1 : 0;
}

int SWIZU_CALL runActionImpl(const char *actionId, const char *pathUtf8, SwizuHost *host)
{
    if (!actionId || !pathUtf8 || !host)
        return 0;

    const QString source = QString::fromUtf8(pathUtf8);
    const QString cache = cachePathFor(source, host);
    if (cache.isEmpty())
        return 0;

    if (std::strcmp(actionId, kActionRender) == 0) {
        if (QFileInfo::exists(cache))
            return 1;
        QThreadPool::globalInstance()->start(new CacheRenderJob(source, cache, *host));
        return 1;
    }
    if (std::strcmp(actionId, kActionDrop) == 0)
        return QFile::remove(cache) ? 1 : 0;

    return 0;
}

const SwizuFormatPlugin kMidiPlugin = {
    SWIZU_PLUGIN_API_VERSION,
    "MIDI",
    "标准 MIDI 文件，经 SoundFont 合成后播放",
    "mid;midi;rmi;kar",
    probeImpl,
    openImpl,
    readFrameImpl,
    seekImpl,
    closeImpl,
    /* isFallback */ 0,  // 见下方设置声明
    /* cacheFormat */ "flac",
    actionCountImpl,
    actionInfoImpl,
    runActionImpl,
    initImpl,
    settingCountImpl,
    settingSpecImpl,
    onSettingChangedImpl
};

/* ---- 设置页声明 ----

   插件只描述字段与类型，控件、布局、持久化全部由宿主负责。 */

int32_t SWIZU_CALL settingCountImpl()
{
    return 6;
}

void SWIZU_CALL settingSpecImpl(int32_t index, SwizuSettingSpec *out)
{
    static const SwizuSettingSpec specs[] = {
        { "soundFont", "音色库", SWIZU_SETTING_PATH, "", 0, 0, 0, nullptr,
          "SoundFont (*.sf2 *.sf3)" },
        { "bufferMs", "合成缓冲", SWIZU_SETTING_ENUM, "200", 0, 0, 0,
          "200:200 ms|400:400 ms|800:800 ms|1600:1600 ms", nullptr },
        { "interpolation", "插值精度", SWIZU_SETTING_ENUM, "3", 0, 0, 0,
          "1:线性|2:四阶|3:七阶", nullptr },
        { "reverb", "混响", SWIZU_SETTING_BOOL, "1", 0, 0, 0, nullptr, nullptr },
        { "chorus", "合唱", SWIZU_SETTING_BOOL, "0", 0, 0, 0, nullptr, nullptr },
        { "polyphony", "复音上限", SWIZU_SETTING_INT, "256", 32, 512, 32, nullptr, nullptr },
    };

    const int32_t count = int32_t(sizeof(specs) / sizeof(specs[0]));
    if (!out || index < 0 || index >= count)
        return;
    *out = specs[index];
}

void SWIZU_CALL onSettingChangedImpl(const char *key, SwizuHost *host)
{
    Q_UNUSED(key)
    Q_UNUSED(host)
    /* 任何一项变了都要按新参数重建合成器：池里的实例是按旧配置建的 */
    SoundFontLibrary::instance().invalidateSettings();
}

} // namespace

const SwizuFormatPlugin *swizuMidiFormatPlugin()
{
    return &kMidiPlugin;
}

PluginManifest swizuMidiManifest()
{
    PluginManifest m;
    m.id = QStringLiteral("midi");
    m.name = QStringLiteral("MIDI");
    m.mainLibrary = QStringLiteral("<builtin>");
    m.extensions = { QStringLiteral("mid"), QStringLiteral("midi"),
                     QStringLiteral("rmi"), QStringLiteral("kar") };
    /* 一个文件头对应一个格式 id。RIFF 只是粗筛，真正的判定仍由 probe 完成。 */
    m.headers = {
        HeaderSignature{ QStringLiteral("smf"), QByteArrayLiteral("MThd"), 0 },
        HeaderSignature{ QStringLiteral("rmid"), QByteArrayLiteral("RIFF"), 0 },
    };
    return m;
}
