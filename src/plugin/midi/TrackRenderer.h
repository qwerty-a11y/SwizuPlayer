#pragma once

#include <QString>
#include <functional>

/*! 一次离线渲染产出的音频规格，用于写进缓存登记 */
struct RenderedAudio {
    int sampleRate = 0;
    int channels = 0;
    int bitDepth = 0;
};

/*! 离线渲染：把任意可解码的源整段解码并编码成 FLAC 文件。

    解码一侧走的是与播放完全相同的 AudioDecoder 契约，因此本类不关心源是
    什么格式——MIDI 现场合成、插件解码、FFmpeg 解码都在同一条路上。
    任何"实时解码代价太高"的格式都可以直接复用这条管线。 */
class TrackRenderer
{
public:
    /*! 渲染 sourcePath 到 destPath。progress 收到 0.0~1.0 的进度，可为空。
        失败时不会留下残缺文件。 */
    static bool renderToFlac(const QString &sourcePath,
                             const QString &destPath,
                             const std::function<void(double)> &progress = {},
                             QString *error = nullptr,
                             RenderedAudio *result = nullptr);
};
