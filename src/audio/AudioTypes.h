#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>
#include <QMetaType>

/*! 采样格式，与具体解码库解耦 */
enum class SampleFormat {
    Unknown = 0,
    U8,
    S16,
    S32,
    F32,
    F64
};

inline int bytesPerSample(SampleFormat f)
{
    switch (f) {
    case SampleFormat::U8:  return 1;
    case SampleFormat::S16: return 2;
    case SampleFormat::S32: return 4;
    case SampleFormat::F32: return 4;
    case SampleFormat::F64: return 8;
    default:                return 0;
    }
}

/*! 一个文件能提供的全部元数据。

    不存在的项保持空值：空字符串、空字节数组、0。调用方据此判断「没有」，
    不需要区分「没有这个字段」和「字段是空」——这两种情况对界面是一样的。 */
struct AudioMetadata {
    QString container;         //!< 容器标识，例如 flac / mov,mp4 / smf
    QString codec;             //!< 编码标识，例如 flac / aac / midi
    QString title;
    QString artist;
    QString album;

    qint64 durationMs = 0;
    int sampleRate = 0;        //!< 0 表示由解码器决定（如 MIDI）
    int channels = 0;
    int bitDepth = 0;

    QString lyrics;            //!< 内嵌歌词原文：带 [mm:ss] 的是 LRC，否则整篇文本
    QByteArray coverData;      //!< 内嵌封面原始字节
    QString coverExtension;    //!< 封面图片格式，例如 jpg

    /*! 首个音频字节在文件中的位置。标签区在它之前，因此从它开始取哈希
        才能让「同一段音频换个标签」仍然去重成同一首。 */
    qint64 audioDataOffset = 0;

    void clear() { *this = AudioMetadata(); }
};

/*! 一帧解码结果。planar 格式下 planes 有 channels 个平面，packed 格式下只有 1 个。
    每个平面含 samples 个采样值。 */
struct AudioFrame {
    QVector<QByteArray> planes;
    int samples = 0;
    int sampleRate = 0;
    int channels = 0;
    SampleFormat format = SampleFormat::Unknown;

    bool isValid() const { return samples > 0 && channels > 0 && !planes.isEmpty(); }
    void clear() { planes.clear(); samples = 0; }
};
