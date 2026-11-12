#pragma once

#include "../audio/AudioDecoder.h"

#include <memory>
#include <QString>

/*! 创建解码器时的选项 */
struct DecodeOptions {
    /*! 允许使用离线渲染缓存。离线渲染管线自身必须关闭这一项：
        否则它会把上一次渲染出来的产物当成源读进来，再写回同一个路径。 */
    bool allowCache = true;
};

/*! 解码器入口：路由交给格式注册表，这里不做任何格式判断 */
class DecoderFactory
{
public:
    static std::unique_ptr<AudioDecoder> create(const QString &filePath,
                                                const DecodeOptions &options = {});

    /*! 读出该文件的全部元数据。走与解码完全相同的路由顺序，但不开流：
        谁能认领这个文件，就由谁报告它的内容。 */
    static bool readMetadata(const QString &filePath, AudioMetadata &out);
};
