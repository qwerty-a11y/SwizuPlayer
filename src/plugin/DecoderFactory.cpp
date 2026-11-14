#include "DecoderFactory.h"
#include "FormatPluginRegistry.h"
#include "PluginDecoder.h"

#include <QDebug>

#include <stdexcept>

/* 所有格式都是动态插件，注册表在启动时扫描 formatplugins/ 建表。
   这里不再有「内置格式」这条特例：路由只有一条路。 */

std::unique_ptr<AudioDecoder> DecoderFactory::create(const QString &filePath,
                                                     const DecodeOptions &options)
{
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

std::optional<DecoderFactory::PreparedSource> DecoderFactory::prepareFromAny(
    const QStringList &paths, QString *error, const DecodeOptions &options)
{
    QString lastError;

    for (const QString &path : paths) {
        if (path.isEmpty())
            continue;

        /* 一个位置失败不是错误，只是这条路暂时不通。用异常表达「这一次没成」，
           就地接住，换下一条继续——try 块里是这个位置的完整尝试，
           catch 之后就当它没发生过。
        */
        try {
            /* 每条路径都重新走一遍路由：同一首曲子的两份副本未必是同一个容器，
               换个位置的 FLAC 也可能换成了 MP3。 */
            auto decoder = create(path, options);
            if (!decoder)
                throw std::runtime_error("没有插件能处理这个文件");

            AudioFrame first;
            if (!decoder->readFrame(first))
                throw std::runtime_error("无法从文件中解码出音频帧");

            PreparedSource out;
            out.decoder = std::move(decoder);
            out.first = first;
            out.path = path;
            return out;
        } catch (const std::exception &e) {
            lastError = QString::fromUtf8(e.what());
            qInfo().noquote() << "[format] 这个位置用不了，换下一个:" << path << lastError;
            continue;
        }
    }

    if (error)
        *error = lastError.isEmpty() ? QStringLiteral("没有可用的文件位置") : lastError;
    return std::nullopt;
}

bool DecoderFactory::readMetadata(const QString &filePath, AudioMetadata &out)
{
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
