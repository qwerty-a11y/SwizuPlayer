#include "DecoderFactory.h"
#include "FormatPluginRegistry.h"
#include "PluginDecoder.h"
#include "BuiltinFormatPlugins.h"

#include <QDebug>

namespace {

/*! 内置格式与外部插件登记在同一张表里，这里只保证它们被登记过一次 */
void ensureBuiltinFormats()
{
    static const bool once = [] {
        auto &registry = FormatPluginRegistry::instance();
        registry.registerBuiltin(swizuMidiFormatPlugin(), swizuMidiManifest());
        registry.registerBuiltin(swizuFfmpegFormatPlugin(), swizuFfmpegManifest());
        return true;
    }();
    Q_UNUSED(once)
}

} // namespace

std::unique_ptr<AudioDecoder> DecoderFactory::create(const QString &filePath,
                                                     const DecodeOptions &options)
{
    ensureBuiltinFormats();

    /* 文件头只是候选依据：真正能不能解，得打开才知道。按优先级逐个试，
       第一个打开成功的胜出——文件标记不在开头的格式就是靠这一步兜住的。 */
    const QVector<const SwizuFormatPlugin *> candidates =
        FormatPluginRegistry::instance().candidatesFor(filePath);

    for (const SwizuFormatPlugin *iface : candidates) {
        auto decoder = std::make_unique<PluginDecoder>(iface, options);

        QString error;
        if (decoder->open(filePath, &error))
            return decoder;

        qInfo().noquote() << "[format]"
                          << (iface && iface->name ? QString::fromUtf8(iface->name)
                                                   : QStringLiteral("?"))
                          << "打不开，换下一个:" << error;
    }

    return nullptr;
}

bool DecoderFactory::readMetadata(const QString &filePath, AudioMetadata &out)
{
    ensureBuiltinFormats();

    const QVector<const SwizuFormatPlugin *> candidates =
        FormatPluginRegistry::instance().candidatesFor(filePath);

    for (const SwizuFormatPlugin *iface : candidates) {
        /* 只为读元数据而建的适配器：不 open，也就没有流状态要收拾 */
        const PluginDecoder probe(iface, {});
        if (probe.probe(filePath, out))
            return true;
    }
    return false;
}
