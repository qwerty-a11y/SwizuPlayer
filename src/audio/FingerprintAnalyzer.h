#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

#include <atomic>
#include <cstdint>

/*! 从实际解码得到的音质规格。container/codec 不看扩展名。 */
struct AudioQualitySnapshot {
    QString codec;
    bool lossless = false;
    int sampleRate = 0;
    int channels = 0;
    int bitDepth = 0;
    qint64 bitRate = 0;   //!< 实际音频流平均码率（bit/s）
    bool valid = false;
};

struct FingerprintResult {
    bool ok = false;
    bool cancelled = false;
    bool timedOut = false;
    QString error;
    qint64 durationMs = 0;
    int frameCount = 0;
    QByteArray compressed;
    AudioQualitySnapshot quality;
    qint64 fileSize = 0;
    qint64 mtimeMs = 0;
};

/*! 流式解码 + Chromaprint 原始指纹。

    单曲在独立工作线程中运行，固定小缓冲，不保存整曲 PCM。任何解码失败、
    超时或取消都不会留下可用指纹。 */
class FingerprintAnalyzer
{
public:
    /*! 全库统一的分析口径版本；改变重采样、算法或阈值策略时递增。 */
    static constexpr int kSchemaVersion = 1;
    static constexpr qint64 kMaxDurationDeltaMs = 2000;

    static FingerprintResult analyze(const QString &path, int timeoutMs,
                                     const std::atomic_bool &cancel);
};

struct FingerprintMatchMetrics {
    bool durationOk = false;
    bool passed = false;
    double wholeSimilarity = 0.0;
    double worstWindowSimilarity = 0.0;
    double coverage = 0.0;
    int offsetFrames = 0;
    int overlapFrames = 0;
};

/*! 严格全曲比较。

    Chromaprint 只负责提取；是否相同由这里决定。只允许一个整曲恒定的帧偏移，
    不做时间伸缩或大范围规整。阈值是保守默认值，宁漏不误并。 */
class FingerprintComparator
{
public:
    static constexpr double kMinWholeSimilarity = 0.92;
    static constexpr double kMinWindowSimilarity = 0.90;
    static constexpr double kMinCoverage = 0.95;
    static constexpr int kWindowFrames = 33;      // 约 4 秒，短到能暴露尾部替换
    static constexpr int kMaxOffsetFrames = 16;   // 约 2 秒
    static constexpr int kMinFrames = 24;         // 约 3 秒有效指纹

    static bool decode(const QByteArray &compressed, QVector<quint32> *raw);
    static FingerprintMatchMetrics compare(const QVector<quint32> &a,
                                           const QVector<quint32> &b,
                                           qint64 durationAMs, qint64 durationBMs);
};
