#pragma once

#include <QByteArray>
#include <QHash>
#include <QtGlobal>

/*! 一首曲目的电平测量记录。

    单独成表而不是挂在 tracks 上：它是「对某一段具体内容的一次测量」，
    内容一变（哈希变化）整条作废，和曲目本身的元数据是两回事。
    两种口径各占一列，用哪种由用户在对话框里选。 */
struct LoudnessRecord {
    double peakDb = -200.0;
    double lufsBs1770 = -200.0;
    /*! 短窗响度的分布宽度，稀疏度补偿的依据 */
    double sparsityDb = 0.0;
    /*! 补偿后的响度 */
    double lufsSparsity = -200.0;
    QByteArray envelope;
    /*! 与 LoudnessAnalyzer::kVersion 不符就作废重测 */
    int version = 0;
    bool valid = false;
};

/*! 音量均衡配置。只有一行。

    均衡不改动音频文件，只给每首曲目算一个固定增益叠在后处理上。 */
enum class LoudnessMode {
    Off = 0,      //!< 不处理
    Fixed = 1,    //!< 固定目标，用户直接给一个 LUFS
    Global = 2    //!< 全局：目标 = 冻结的不削波上限 + 全局偏移
};

struct LoudnessSettings {
    LoudnessMode mode = LoudnessMode::Off;
    /*! 独立歌单专用：目标跟随音乐库的全局均衡。为真时忽略本歌单自己的 mode，
        但每首曲目的测量值与逐曲偏移仍取独立歌单自己的数据。音乐库自身恒为 false。 */
    bool followGlobal = false;
    double fixedTargetDb = -16.0;
    /*! 不削波上限：把全库拉到同一响度时，最尖那首刚好不碰天花板的目标。
        冻结保存，库变了也不动，只有用户手动重新推算才刷新。 */
    double globalUpperDb = 0.0;
    bool hasUpper = false;
    double globalDeltaDb = 0.0;
    qint64 computedAt = 0;     //!< 上限的推算时刻
};

/*! 音量均衡数据的存放处。

    音乐库与每张独立歌单各自持有一份实现，互不读写对方的配置、测量与偏移。
    均衡服务只依赖这张接口，不关心数据来自库还是独立歌单。 */
class LoudnessStore
{
public:
    virtual ~LoudnessStore() = default;

    virtual LoudnessRecord trackLoudness(qint64 trackId) const = 0;
    virtual bool saveTrackLoudness(qint64 trackId, const LoudnessRecord &rec) = 0;
    virtual bool dropTrackLoudness(qint64 trackId) = 0;
    virtual LoudnessSettings loudnessSettings() const = 0;
    virtual bool saveLoudnessSettings(const LoudnessSettings &cfg) = 0;
    virtual QHash<qint64, LoudnessRecord> allTrackLoudness() const = 0;
    virtual double upperLoudnessBound(bool *ok = nullptr) const = 0;
    virtual QHash<qint64, double> gainOffsets() const = 0;
    virtual double gainOffset(qint64 trackId) const = 0;
    virtual bool setGainOffset(qint64 trackId, double deltaDb) = 0;
    virtual bool clearGainOffsets(const QVector<qint64> &trackIds = {}) = 0;
    virtual QVector<qint64> tracksWithGainOffset() const = 0;
};
