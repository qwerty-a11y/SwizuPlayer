#include "AppController.h"
#include "AppControllerInternal.h"
#include "audio/AudioPlayer.h"
#include "plugin/BuiltinFormatPlugins.h"
#include "plugin/FormatPluginRegistry.h"
#include "plugin/DecoderFactory.h"
#include "core/EngineConfig.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QHash>
#include <QPair>
#include <QRegularExpression>

#include <algorithm>

#include <QtConcurrent/QtConcurrentMap>
#include <QtConcurrent/QtConcurrentRun>
#include <QFutureWatcher>

#include <QCoreApplication>
#include <QStandardPaths>
#include <QDir>
#include <QFileInfo>
#include <QDirIterator>
#include <QVariantMap>
#include <QRandomGenerator>
#include <QSettings>
#include <QUrl>
#include <QDebug>
#include <QImage>
#include <QBuffer>
#include <QFile>
#include <QCryptographicHash>
#include <QStringDecoder>

/* ---------------------------------------------------------------- 插件宿主 */

namespace AppControllerDetail {

/*! 借给插件的解码句柄：插件只看得到不透明指针 */
struct ForeignHandle {
    std::unique_ptr<AudioDecoder> decoder;
    AudioFrame frame;
};

void writeHostError(char *errBuf, int32_t errBufLen, const QString &message)
{
    if (!errBuf || errBufLen <= 0)
        return;
    const QByteArray utf8 = message.toUtf8();
    const int n = qMin(int(errBufLen) - 1, int(utf8.size()));
    std::memcpy(errBuf, utf8.constData(), size_t(n));
    errBuf[n] = '\0';
}

void SWIZU_CALL hostDataDir(void *ctx, char *buf, int32_t bufLen)
{
    Q_UNUSED(ctx)
    if (!buf || bufLen <= 0)
        return;
    const QByteArray dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation).toUtf8();
    const int n = qMin(int(bufLen) - 1, int(dir.size()));
    std::memcpy(buf, dir.constData(), size_t(n));
    buf[n] = '\0';
}

void SWIZU_CALL hostNotifyChanged(void *ctx)
{
    auto *self = static_cast<AppController *>(ctx);
    if (self)
        QMetaObject::invokeMethod(self, [self] { self->notifyFormatStateChanged(); },
                                  Qt::QueuedConnection);
}

void SWIZU_CALL hostLog(void *ctx, int32_t level, const char *message)
{
    Q_UNUSED(ctx)
    if (!message)
        return;
    if (level >= 1)
        qWarning().noquote() << "[format]" << message;
    else
        qInfo().noquote() << "[format]" << message;
}

void *SWIZU_CALL hostOpenForeign(void *ctx, const char *pathUtf8, uint32_t flags,
                                 char *errBuf, int32_t errBufLen)
{
    Q_UNUSED(ctx)
    if (!pathUtf8) {
        writeHostError(errBuf, errBufLen, QStringLiteral("路径为空"));
        return nullptr;
    }

    const QString path = QString::fromUtf8(pathUtf8);

    DecodeOptions options;
    options.allowCache = (flags & SWIZU_OPEN_NO_CACHE) == 0;

    auto decoder = DecoderFactory::create(path, options);
    if (!decoder) {
        writeHostError(errBuf, errBufLen, QStringLiteral("没有能处理该文件的格式"));
        return nullptr;
    }

    QString error;
    if (!decoder->open(path, &error)) {
        writeHostError(errBuf, errBufLen, error);
        return nullptr;
    }

    auto *handle = new ForeignHandle();
    handle->decoder = std::move(decoder);
    return handle;
}

int SWIZU_CALL hostReadForeignFrame(void *ctx, void *handle, SwizuFrame *out)
{
    Q_UNUSED(ctx)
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

int SWIZU_CALL hostSeekForeign(void *ctx, void *handle, int64_t positionMs)
{
    Q_UNUSED(ctx)
    auto *h = static_cast<ForeignHandle *>(handle);
    if (!h)
        return 0;
    return h->decoder->seek(positionMs) ? 1 : 0;
}

void SWIZU_CALL hostCloseForeign(void *ctx, void *handle)
{
    Q_UNUSED(ctx)
    delete static_cast<ForeignHandle *>(handle);
}

} // namespace AppControllerDetail

QStringList AppController::pluginSettingOwners() const
{
    return FormatPluginRegistry::instance().settingOwners();
}

QString AppController::pluginDisplayName(const QString &pluginId) const
{
    return FormatPluginRegistry::instance().displayNameOf(pluginId);
}

QVariantList AppController::pluginSettings(const QString &pluginId) const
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

void AppController::setPluginSetting(const QString &pluginId, const QString &key,
                                     const QVariant &value)
{
    FormatPluginRegistry::instance().setSetting(pluginId, key, value);
    emit pluginSettingsChanged(pluginId);
}

void AppController::setPluginSettingFromUrl(const QString &pluginId, const QString &key,
                                            const QUrl &url)
{
    if (!url.isLocalFile())
        return;
    setPluginSetting(pluginId, key, url.toLocalFile());
}

QVariantList AppController::trackActions(qint64 trackId)
{
    QVariantList out;
    const TrackRecord t = m_db.track(trackId);
    if (t.id <= 0)
        return out;

    const SwizuFormatPlugin *iface = FormatPluginRegistry::instance().findFor(t.path);
    if (!iface)
        return out;

    /* 宿主只做转换与显示，操作的含义完全属于插件 */
    const QVector<TrackAction> actions = FormatPluginRegistry::actionsOf(iface, t.path, &m_host);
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

bool AppController::runTrackAction(qint64 trackId, const QString &actionId)
{
    if (trackId <= 0)
        return false;

    const TrackRecord t = m_db.track(trackId);
    if (t.id <= 0)
        return false;

    const SwizuFormatPlugin *iface = FormatPluginRegistry::instance().findFor(t.path);
    if (!iface || !iface->runAction)
        return false;

    return iface->runAction(actionId.toUtf8().constData(), t.path.toUtf8().constData(),
                            &m_host) == 1;
}

