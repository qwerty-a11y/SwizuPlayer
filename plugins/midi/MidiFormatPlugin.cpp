/* MIDI 格式插件。

   与外部 DLL 插件实现的是同一张 SwizuFormatPlugin 表，路由规则完全一致；
   区别只在于它由宿主在启动时静态登记。

   本插件只做解码。它自己额外提供一项能力——把 MIDI 离线渲染成 FLAC 缓存，
   以加快重复播放。缓存怎么命名、存在哪、什么时候失效，全部由本插件决定；
   宿主只负责把「有这项操作」显示出来并回调，不需要理解缓存这回事。

   读缓存产物需要一个 FLAC 解码器，但那不是本插件该认识的东西：
   通过宿主的 openForeign 借用路由即可，本插件不加载任何外部库。 */

#include "../SwizuFormatPlugin.h"
#include "MidiDecoder.h"
#include "SoundFontLibrary.h"
#include "TrackRenderer.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QVector>
#include <QThread>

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

/*! 离线渲染任务。

    自己起一条线程，不借宿主的全局线程池：那是宿主的资源，插件的后台工作
    不该去跟宿主抢。一次渲染一条线程，跑完就退。 */
void renderCacheInBackground(SwizuHost host, QString source, QString dest, qint64 durationMs)
{
    QThread *thread = QThread::create([host, source, dest, durationMs]() {
        QString error;
        const bool ok = TrackRenderer::renderToFlac(host, source, dest, durationMs, {}, &error);
        if (!ok)
            QFile::remove(dest);

        if (host.log) {
            const QByteArray msg = ok ? QByteArrayLiteral("MIDI 缓存已生成")
                                      : QStringLiteral("MIDI 缓存生成失败: %1").arg(error).toUtf8();
            host.log(host.ctx, ok ? 0 : 2, msg.constData());
        }
        if (host.notifyChanged)
            host.notifyChanged(host.ctx);
    });
    QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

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
        /* 渲染用的是同一个文件，时长先问一次自己的 probe，
           免得在渲染线程里再解析一遍只是为了算进度。 */
        qint64 durationMs = 0;
        SwizuMediaInfo info{};
        if (probeImpl(pathUtf8, &info) == 1)
            durationMs = info.durationMs;

        renderCacheInBackground(*host, source, cache, durationMs);
        return 1;
    }
    if (std::strcmp(actionId, kActionDrop) == 0)
        return QFile::remove(cache) ? 1 : 0;

    return 0;
}

/* ---- 属性窗口 ----

   MIDI 只记录演奏事件，文件里一个波形采样都没有。所以没有码率、没有位深、
   也没有容器开销可谈——那些项直接不出现，而不是显示成 0。 */

struct PropertyScratch {
    QVector<QByteArray> labels;
    QVector<QByteArray> values;
    QVector<SwizuProperty> items;
};

thread_local PropertyScratch g_props;

void addProp(const QString &label, const QString &value)
{
    if (value.isEmpty())
        return;
    g_props.labels.append(label.toUtf8());
    g_props.values.append(value.toUtf8());
}

int SWIZU_CALL propertiesImpl(const char *pathUtf8, SwizuProperties *out)
{
    if (!out)
        return 0;

    out->items = nullptr;
    out->count = 0;
    if (!pathUtf8)
        return 1;

    const QString path = QString::fromUtf8(pathUtf8);

    AudioMetadata mi;
    if (!MidiDecoder::probeFile(path, mi))
        return 1;

    g_props.labels.clear();
    g_props.values.clear();
    g_props.items.clear();

    addProp(QStringLiteral("格式"), QStringLiteral("MIDI（%1）").arg(mi.container));

    /* 下面两项不是文件属性，是「本机合成出来会是什么规格」——
       对 MIDI 来说这才是用户真正关心的，因为文件本身不含声音。 */
    if (mi.sampleRate > 0) {
        addProp(QStringLiteral("合成采样率"),
                QString::number(mi.sampleRate / 1000.0, 'f', 1) + QStringLiteral(" kHz"));
    }
    if (mi.channels > 0) {
        addProp(QStringLiteral("合成声道"),
                mi.channels == 1 ? QStringLiteral("单声道") : QStringLiteral("立体声"));
    }

    /* 音色库决定实际听到的声音。换库之后同一份 MIDI 会完全不同，
       所以它算这个文件的「播放条件」，值得列出来。 */
    const QString font = SoundFontLibrary::instance().activePath();
    if (!font.isEmpty()) {
        const QFileInfo info(font);
        addProp(QStringLiteral("音色库"), info.fileName());
    }

    g_props.items.reserve(g_props.labels.size());
    for (int i = 0; i < g_props.labels.size(); ++i) {
        SwizuProperty p{};
        p.label = g_props.labels.at(i).constData();
        p.value = g_props.values.at(i).constData();
        g_props.items.append(p);
    }

    out->items = g_props.items.constData();
    out->count = int32_t(g_props.items.size());
    return 1;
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
    onSettingChangedImpl,
    propertiesImpl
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

/*! 插件入口。宿主只认这一个符号，其余一概不知道。 */
extern "C" SWIZU_EXPORT SwizuFormatPlugin *SWIZU_CALL swizu_plugin_entry(void)
{
    return const_cast<SwizuFormatPlugin *>(&kMidiPlugin);
}
