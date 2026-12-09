#pragma once

#include "../AudioTypes.h"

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

    /*! 音频本体的字节数：去掉标签、封面、索引之后剩下多少。

        做法是把容器完整解一遍，累加音频流里每个包的大小——MP4 的 sample
        table、Matroska 的 cluster、Ogg 的 page 结构各不相同，而 demuxer
        已经知道自己的布局，不必为每种容器写一份解析器。

        只读包不解码。失败返回 -1。 */
    static qint64 rawAudioBytes(const QString &filePath);
};
