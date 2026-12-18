#include "PluginService.h"
#include "AppControllerInternal.h"

#include "audio/AudioDecoder.h"
#include "core/EngineConfig.h"
#include "library/LibraryDatabase.h"
#include "plugin/DecoderFactory.h"
#include "plugin/FormatPluginRegistry.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QUrl>

#include <memory>

namespace {

/*! 借给插件的解码句柄：插件只看得到不透明指针 */
struct ForeignHandle {
    std::unique_ptr<AudioDecoder> decoder;
    AudioFrame frame;
};

void writeError(char *errBuf, int32_t errBufLen, const QString &message)
{
    if (!errBuf || errBufLen <= 0)
        return;
    const QByteArray utf8 = message.toUtf8();
    const int n = qMin(int(errBufLen) - 1, int(utf8.size()));
    std::memcpy(errBuf, utf8.constData(), size_t(n));
    errBuf[n] = '\0';
}

/*! 插件私有数据目录：按插件 id 隔离到 <AppDataLocation>/plugin-data/<id>/。
    调用时保证目录已创建；插件不需要也不应该自己拼宿主根目录。 */
void SWIZU_CALL psHostDataDir(void *ctx, char *buf, int32_t bufLen)
{
    if (!buf || bufLen <= 0)
        return;
    buf[0] = '\0';

    const auto *plugin = static_cast<const PluginContext *>(ctx);
    if (!plugin || plugin->pluginId.isEmpty())
        return;

    /* id 来自清单，不能让它带着路径分隔符或 .. 逃出插件数据根。 */
    QString safe = plugin->pluginId;
    for (QChar &ch : safe) {
        if (!(ch.isLetterOrNumber() || ch == QLatin1Char('_')
              || ch == QLatin1Char('-') || ch == QLatin1Char('.')))
            ch = QLatin1Char('_');
    }
    if (safe.isEmpty() || safe == QLatin1String(".") || safe == QLatin1String(".."))
        safe = QStringLiteral("_") + safe;

    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (base.isEmpty())
        return;

    const QString dirPath = QDir(base).filePath(QStringLiteral("plugin-data/") + safe);
    if (!QDir().mkpath(dirPath))
        return;

    const QByteArray dir = QDir::cleanPath(dirPath).toUtf8();
    const int n = qMin(int(bufLen) - 1, int(dir.size()));
    std::memcpy(buf, dir.constData(), size_t(n));
    buf[n] = '\0';
}

void SWIZU_CALL psHostLog(void *, int32_t level, const char *message)
{
    if (!message)
        return;
    if (level >= 1)
        qWarning().noquote() << "[format]" << message;
    else
        qInfo().noquote() << "[format]" << message;
}

void *SWIZU_CALL psHostOpenForeign(void *, const char *pathUtf8, uint32_t flags,
                                 char *errBuf, int32_t errBufLen)
{
    if (!pathUtf8) {
        writeError(errBuf, errBufLen, QStringLiteral("路径为空"));
        return nullptr;
    }

    const QString path = QString::fromUtf8(pathUtf8);

    DecodeOptions options;
    options.allowCache = (flags & SWIZU_OPEN_NO_CACHE) == 0;

    auto decoder = DecoderFactory::create(path, options);
    if (!decoder) {
        writeError(errBuf, errBufLen, QStringLiteral("没有能处理该文件的格式"));
        return nullptr;
    }

    QString error;
    if (!decoder->open(path, &error)) {
        writeError(errBuf, errBufLen, error);
        return nullptr;
    }

    auto *handle = new ForeignHandle();
    handle->decoder = std::move(decoder);
    return handle;
}

int SWIZU_CALL psHostReadForeignFrame(void *, void *handle, SwizuFrame *out)
{
    auto *h = static_cast<ForeignHandle *>(handle);
    if (!h || !out)
        return -1;

    if (!h->decoder->readFrame(h->frame))
        return 0;

    const AudioFrame &f = h->frame;
    out->planeCount = qMin(f.planes.size(), int(SWIZU_MAX_PLANES));
    for (int i = 0; i < out->planeCount; ++i)
        out->planes[i] = reinterpret_cast<const uint8_t *>(f.planes.at(i).constData());
    out->samples = f.samples;
    out->sampleRate = f.sampleRate;
    out->channels = f.channels;

    switch (f.format) {
    case SampleFormat::U8:  out->sampleFormat = SWIZU_FMT_U8;  break;
    case SampleFormat::S16: out->sampleFormat = SWIZU_FMT_S16; break;
    case SampleFormat::S32: out->sampleFormat = SWIZU_FMT_S32; break;
    case SampleFormat::F32: out->sampleFormat = SWIZU_FMT_F32; break;
    case SampleFormat::F64: out->sampleFormat = SWIZU_FMT_F64; break;
    default:                out->sampleFormat = SWIZU_FMT_UNKNOWN; break;
    }
    return 1;
}

int SWIZU_CALL psHostSeekForeign(void *, void *handle, int64_t positionMs)
{
    auto *h = static_cast<ForeignHandle *>(handle);
    if (!h)
        return 0;
    return h->decoder->seek(positionMs) ? 1 : 0;
}

void SWIZU_CALL psHostCloseForeign(void *, void *handle)
{
    delete static_cast<ForeignHandle *>(handle);
}

} // namespace

/*! 只为了让头文件不必包含 <memory> */
class PluginService::Detail {};

PluginService::PluginService(LibraryDatabase *db, QObject *parent)
    : QObject(parent)
    , m_db(db)
    , m_detail(new Detail)
{
    SwizuHost host{};
    host.dataDir = psHostDataDir;
    host.log = psHostLog;
    host.openForeign = psHostOpenForeign;
    host.readForeignFrame = psHostReadForeignFrame;
    host.seekForeign = psHostSeekForeign;
    host.closeForeign = psHostCloseForeign;

    /* 把这个服务的能力表交给注册表当原型。此后无论插件是在 init、
       动作回调还是设置回调里拿到 host，看到的都是同一张完整表——
       能力不该因为插件从哪个入口进来而时有时无。

       刷新请求单独走一条路：注册表把 ctx 留给插件自己的上下文，
       转发时用这里给出的接收者。两者不能混用一个指针。 */
    FormatPluginRegistry::instance().setHostTemplate(
        &host, this, [](void *self) {
            auto *service = static_cast<PluginService *>(self);
            QMetaObject::invokeMethod(service, [service] { service->formatStateChanged(); },
                                      Qt::QueuedConnection);
        });
}

PluginService::~PluginService() = default;

QStringList PluginService::settingOwners() const
{
    return FormatPluginRegistry::instance().settingOwners();
}

QString PluginService::displayName(const QString &pluginId) const
{
    return FormatPluginRegistry::instance().displayNameOf(pluginId);
}

QVariantList PluginService::settings(const QString &pluginId) const
{
    QVariantList out;
    for (const PluginSetting &s : FormatPluginRegistry::instance().settingsOf(pluginId)) {
        QVariantMap m;
        m.insert(QStringLiteral("key"), s.key);
        m.insert(QStringLiteral("label"), s.label);
        m.insert(QStringLiteral("type"), s.type);
        m.insert(QStringLiteral("value"), s.value);
        m.insert(QStringLiteral("min"), s.minValue);
        m.insert(QStringLiteral("max"), s.maxValue);
        m.insert(QStringLiteral("step"), s.step);
        m.insert(QStringLiteral("options"), s.options);
        m.insert(QStringLiteral("filter"), s.filter);
        out.append(m);
    }
    return out;
}

void PluginService::setSetting(const QString &pluginId, const QString &key,
                               const QVariant &value)
{
    FormatPluginRegistry::instance().setSetting(pluginId, key, value);
    emit settingsChanged(pluginId);
}

void PluginService::setSettingFromUrl(const QString &pluginId, const QString &key,
                                      const QUrl &url)
{
    if (!url.isLocalFile())
        return;
    setSetting(pluginId, key, url.toLocalFile());
}

QVariantList PluginService::trackActions(qint64 trackId)
{
    QVariantList out;
    FormatPluginRegistry &registry = FormatPluginRegistry::instance();
    const TrackRecord t = m_db->track(trackId);
    if (t.id <= 0)
        return out;

    const SwizuFormatPlugin *iface = registry.findFor(t.path);
    if (!iface)
        return out;

    /* 宿主只做转换与显示，操作的含义完全属于插件 */
    const QVector<TrackAction> actions = registry.actionsOf(iface, t.path);
    for (const TrackAction &action : actions) {
        QVariantMap m;
        m.insert(QStringLiteral("id"), action.id);
        m.insert(QStringLiteral("label"), action.label);
        m.insert(QStringLiteral("enabled"), action.enabled);
        m.insert(QStringLiteral("danger"), action.danger);
        out.append(m);
    }
    return out;
}

bool PluginService::runTrackAction(qint64 trackId, const QString &actionId)
{
    if (trackId <= 0)
        return false;

    const TrackRecord t = m_db->track(trackId);
    if (t.id <= 0)
        return false;

    FormatPluginRegistry &registry = FormatPluginRegistry::instance();
    const SwizuFormatPlugin *iface = registry.findFor(t.path);
    const QString pluginId = registry.pluginIdOf(iface);
    if (!iface || !iface->runAction || pluginId.isEmpty())
        return false;

    SwizuHost host = registry.hostFor(pluginId);
    return iface->runAction(actionId.toUtf8().constData(), t.path.toUtf8().constData(),
                            &host) == 1;
}
