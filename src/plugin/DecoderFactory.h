#pragma once

#include "../audio/AudioDecoder.h"

#include <memory>
#include <optional>
#include <QString>
#include <QStringList>

/*! 创建解码器时的选项 */
struct DecodeOptions {
    /*! 允许使用离线渲染缓存。离线渲染管线自身必须关闭这一项：
        否则它会把上一次渲染出来的产物当成源读进来，再写回同一个路径。 */
    bool allowCache = true;
};

/*! 解码器工厂。

    「用哪个解码器」由格式注册表决定：注册表在启动时扫描 formatplugins/
    建出插件表，表是磁盘上的东西决定的，不是代码里写死的名单。
    这里只做一件事——拿着文件去问表，按候选链依次创建，第一个解得开的胜出。

    同一首音乐可能存在多个位置。对这种情形，调用方给一组路径，
    工厂逐条尝试：每条路径都重新走一遍类型路由（不同位置的副本未必是
    同一个容器），全都打不开才算真的没有。 */
class DecoderFactory
{
public:
    /*! 按单个路径创建。没有插件能解时返回空。 */
    static std::unique_ptr<AudioDecoder> create(const QString &filePath,
                                                const DecodeOptions &options = {});

    /*! 一个已经可以开始播的源 */
    struct PreparedSource {
        std::unique_ptr<AudioDecoder> decoder;
        /*! 首帧。它已经被读出来了，调用方要接着用它，不能丢 */
        AudioFrame first;
        /*! 实际用上的那个路径 */
        QString path;
    };

    /*! 按候选顺序从一组路径里准备第一个可用的。

        某个位置打不开就换下一个，这是工厂的内部行为，调用方只看到
        「拿到了可播的源」或「一个都不行」两种结果。

        首帧在这里被读出并一并返回——它既能证明这个位置真的解得开，
        也是播放第一帧所需。没有可用的位置时返回空，error 给出最后一次的原因。 */
    static std::optional<PreparedSource> prepareFromAny(const QStringList &paths,
                                                        QString *error = nullptr,
                                                        const DecodeOptions &options = {});

    /*! 读出该文件的全部元数据。走与解码完全相同的路由顺序，但不开流：
        谁能认领这个文件，就由谁报告它的内容。 */
    static bool readMetadata(const QString &filePath, AudioMetadata &out);
};
