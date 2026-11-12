#pragma once

#include <QString>
#include <QVector>

/*! 响度的统计口径。

    BS.1770 是为「广播节目」设计的：人声、连续音乐，能量在时间轴上铺得均匀。
    遇到稀疏瞬态素材（人声分离出来的伴奏、纯打击乐、雨滴敲金属这类拟音）
    就会失准——能量集中在几百个瞬间，400 ms 窗把它摊平，测出来比听感低一截。

    两种口径由用户按素材挑：标准，以及按稀疏度补偿过的。 */
enum class LoudnessAlgorithm {
    Bs1770 = 0,   //!< ITU-R BS.1770 积分响度，门控后的能量平均
    Sparsity = 1  //!< 标准值 + 稀疏度补偿，把摊平掉的瞬态补回来
};

/*! 一首曲目的电平测量结果。 */
struct TrackLoudness {
    qint64 trackId = -1;

    /*! 采样峰值（未加权）。削波与否的唯一判据 */
    double peakDb = -200.0;

    double lufsBs1770 = -200.0;

    /*! 稀疏度：短窗响度的分布宽度（高分位 − 中位数）。

        能量铺满的密集音乐在 5 dB 上下；一记一记敲、中间歇着的素材能到 20 dB
        以上。它是「能量在时间上有多集中」的度量，和音色、频谱无关。 */
    double sparsityDb = 0.0;

    /*! 稀疏度补偿后的响度。密集素材与 lufsBs1770 相同 */
    double lufsSparsity = -200.0;

    /*! 波形包络，固定点数，每个是所在区间的最大瞬时幅度（0~1） */
    QVector<float> envelope;

    /*! 按指定口径取一个值 */
    double valueFor(LoudnessAlgorithm algo) const
    {
        if (algo == LoudnessAlgorithm::Sparsity)
            return lufsSparsity;
        return lufsBs1770;
    }

    bool isValid() const { return lufsBs1770 > -199.0; }
};

/*! 离线电平测量。 */
class LoudnessAnalyzer
{
public:
    /*! 测量数据的格式版本。

        算法或包络点数一变就加一。库里存着旧版本的数据时必须能认出来——
        否则界面会拿着 96 点的 RMS 包络当成峰值包络来画，比例整个是错的。 */
    static constexpr int kVersion = 4;

    /*! 包络点数上限。短曲目段数不够时按实际段数取，不会留下空洞 */
    static constexpr int kMaxEnvelopePoints = 2048;

    /*! 量一首曲目。稀疏度参数取自 EngineConfig::sparsity */
    static bool measure(const QString &filePath, TrackLoudness &out, QString *error = nullptr);
};
