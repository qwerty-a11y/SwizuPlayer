#pragma once

#include "../audio/AudioDecoder.h"
#include "DecoderFactory.h"
#include "SwizuFormatPlugin.h"

/*! 把任意 SwizuFormatPlugin 适配成 AudioDecoder，使上层与具体格式完全解耦。
    流参数由基类持有，这里只负责在 open / readFrame 时登记。 */
class PluginDecoder : public AudioDecoder
{
public:
    PluginDecoder(const SwizuFormatPlugin *plugin, const DecodeOptions &options);
    ~PluginDecoder() override;

    /*! 转发给插件的 probe。不需要 open，因此可以用一个临时实例来问。 */
    bool probe(const QString &filePath, AudioMetadata &out) const override;

    bool open(const QString &filePath, QString *error = nullptr) override;
    void close() override;
    bool seek(qint64 positionMs) override;
    bool readFrame(AudioFrame &frame) override;

private:
    const SwizuFormatPlugin *m_plugin = nullptr;
    DecodeOptions m_options;
    SwizuDecoder *m_decoder = nullptr;
    SwizuFrame m_frame{};
    /*! 已经为哪个文件打开过，用于让重复 open 变成空操作 */
    QString m_openedPath;
};
