#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

/*! 插件侧的数据类型。

    插件与宿主之间的线格式是 C ABI 的 SwizuFrame / SwizuMediaInfo；
    这些 C++ 类型只在插件内部的解码器之间传递，不跨 DLL 边界。
    与宿主侧的 AudioFrame / AudioMetadata 字段一一对应，但彼此独立——
    插件不该为了一个结构体去包含宿主的内部头文件。 */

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

/*! 一个文件能提供的全部元数据。不存在的项保持空值。 */
struct AudioMetadata {
    QString container;
    QString codec;
    QString title;
    QString artist;
    QString album;

    qint64 durationMs = 0;
    int sampleRate = 0;
    int channels = 0;
    int bitDepth = 0;

    QString lyrics;
    QByteArray coverData;
    QString coverExtension;

    qint64 audioDataOffset = 0;

    void clear() { *this = AudioMetadata(); }
};

/*! 一帧解码结果。planar 格式下 planes 有 channels 个平面，packed 格式下只有 1 个。 */
struct AudioFrame {
    QVector<QByteArray> planes;
    int samples = 0;
    int sampleRate = 0;
    int channels = 0;
    SampleFormat format = SampleFormat::Unknown;

    bool isValid() const { return samples > 0 && channels > 0 && !planes.isEmpty(); }
    void clear() { planes.clear(); samples = 0; }
};
