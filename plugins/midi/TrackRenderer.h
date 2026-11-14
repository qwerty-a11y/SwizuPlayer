#pragma once

#include "SwizuFormatPlugin.h"

#include <QString>
#include <functional>

/*! 离线渲染：把一个源文件整段解码并编码成 FLAC。

    解码一侧走宿主的能力表——插件不认识源文件的格式，也不该认识；
    把路径交给宿主，宿主按正常路由挑一个插件打开。编码一侧是插件自己的事，
    直接用 FFmpeg 的 FLAC 编码器。

    这样这条渲染管线不依赖宿主任何内部类型，插件可以独立成库。 */
class TrackRenderer
{
public:
    /*! 渲染 sourcePath 到 destPath。host 用于借宿主的解码能力。

        expectedDurationMs 只用于进度分母——SwizuFrame 不带时长，
        这条路又不解析源文件，拿不到它。给 0 就不报进度。
        失败时不会留下残缺文件。 */
    static bool renderToFlac(const SwizuHost &host,
                             const QString &sourcePath,
                             const QString &destPath,
                             qint64 expectedDurationMs = 0,
                             const std::function<void(double)> &progress = {},
                             QString *error = nullptr);
};
