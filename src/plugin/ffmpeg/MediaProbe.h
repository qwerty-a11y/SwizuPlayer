#pragma once

#include "../../audio/AudioTypes.h"

#include <QString>

/*! 基于 FFmpeg 的媒体探测：容器识别、标签与封面提取、音频数据起点定位。

    它只是 FFmpeg 这一族格式的实现细节，不是主程序的通用设施：
    别的格式（MIDI 等）读自己的标签，不经过这里。所以它不该被当成
    「系统级探测器」直接调用——统一入口是 AudioDecoder::probe。 */
class MediaProbe
{
public:
    static bool probe(const QString &filePath, AudioMetadata &out, QString *error = nullptr);

    static QString ffmpegErrorString(int err);
};
