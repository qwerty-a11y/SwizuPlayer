#pragma once

#include "../../audio/AudioDecoder.h"

/*! FFmpeg 后端实现 */
class FfmpegDecoder : public AudioDecoder
{
public:
    FfmpegDecoder();
    ~FfmpegDecoder() override;

    /*! 容器与标签由 FFmpeg 的 demuxer 一次解析给出，格式本身无需另行判断。 */
    bool probe(const QString &filePath, AudioMetadata &out) const override;

    bool open(const QString &filePath, QString *error = nullptr) override;
    void close() override;
    bool seek(qint64 positionMs) override;
    bool readFrame(AudioFrame &frame) override;

private:
    bool feedPacket();
    void flushCodec();

    struct Impl;
    std::unique_ptr<Impl> d;

    qint64 m_declaredSamples = 0;   // 容器声明的精确样本数（MP3 的 LAME 头会给出）
    qint64 m_samplesDecoded = 0;    // 已输出样本数，用于尾部对齐
};
