#pragma once

#include <QString>
#include <QStringList>

/*! 响度归一化参数。播放期实时处理，不修改源文件。 */
struct LoudnessConfig {
    bool enabled = false;
    double targetLevelDb = -18.0;   // 目标 RMS 电平
    double maxGainDb = 30.0;        // 增益上限，防止把静音段吹起来
    double peakCeiling = 0.98;      // 峰值天花板，避免削波
    double smoothing = 0.12;        // 增益平滑系数（0~1，越大跟随越快）
};

/*! 稀疏度补偿参数。

    BS.1770 用 400 ms 窗取能量平均，这对能量连绵铺满的素材是对的。
    遇到「雨滴敲在金属上」这类稀疏瞬态——每一记都很响，但只占极小的时间
    比例——400 ms 窗把单次敲击摊薄几十倍，测出来比听感低一大截。

    判据不看峰值：峰值对稀疏和密集素材一样。看的是「短窗响度的分布宽度」，
    即短窗响度的高分位与中位数之差。能量铺满的密集音乐这个差在 5 dB 上下，
    稀疏瞬态能到 20 dB 以上。超出阈值的部分按权重折算成响度增量。

    两个门槛值目前只有「同一母带的人声版 / 伴奏版」一对标定样本，
    阈值的下沿有分布支撑（密集音乐的典型值），权重是反解出来的。 */
struct SparsityConfig {
    /*! 短窗长度（毫秒）。要短于一次敲击的衰减，否则单次事件被摊平 */
    double windowMs = 10.0;
    /*! 短窗步长（毫秒）。决定分布曲线的分辨率，也是微段长度 */
    double hopMs = 2.0;
    /*! 分布上沿：稀疏事件出现在这一端 */
    double percentileHigh = 0.99;
    /*! 分布下沿：能量的常态水平 */
    double percentileLow = 0.50;
    /*! 分布宽度超过这个值才开始补 */
    double thresholdDb = 6.0;
    /*! 每超出 1 dB，折算成多少 dB 响度增量 */
    double weight = 0.453;
};

/*! 目标声道数策略 */
enum class ChannelMode {
    Follow = 0,
    Mono = 1,
    Stereo = 2
};

/*! 无缝播放策略 */
enum class GaplessMode {
    Off = 0,          //!< 关闭：切歌时重建输出
    Preload = 1,      //!< 预载：提前打开下一首解码器，按原始规格播放
    UnifyFormat = 2   //!< 统一格式：预载 + 强制重采样到一致的采样率/位深/声道
};

/*! 播放行为参数 */
struct PlaybackConfig {
    /* 无缝播放 */
    GaplessMode gaplessMode = GaplessMode::Off;
    /* 统一格式目标；0 表示跟随设备/首个曲目 */
    ChannelMode unifiedChannels = ChannelMode::Follow;
    int positionRefreshMs = 60;     // 进度刷新间隔
    int requestedSampleRate = 0;    // 0 表示跟随源文件
    int requestedChannels = 0;      // 0 表示跟随源文件
    /* 共享模式的缓冲深度，单位 100ns。0 表示交给系统（通常 10 ms）。

       10 ms 的余量太薄：解码一帧、重采样、再加上偶发的磁盘延迟，很容易把一次
       回调顶过截止时间，听感就是卡顿夹杂爆音。30 ms 有三倍余量，延迟增加在
       音乐播放里察觉不到。设成设备不接受的深度会自动回退到 0。 */
    int deviceBufferDuration100ns = 300000;
    /* 音量变化时的块级平滑步进，避免增益跳变产生爆音 */
    float volumeSmoothingStep = 0.08f;
    /* seek 后插入的静音过渡长度（毫秒） */
    int seekSilenceMs = 20;
    qint64 previousRestartThresholdMs = 3000;  // 按上一首时先回本曲开头的阈值
    /* 仅 Linux 生效：音频输出后端 id（qt / null）。其他平台工厂忽略此值。 */
    QString linuxAudioBackend = QStringLiteral("pulse");
    /* 仅 Windows 生效：WASAPI 渲染端点 id；空表示跟随系统默认。 */
    QString windowsOutputDeviceId;
};

/*! MIDI 合成采样率的合法区间。用来挡住配置里的非法值，不是默认值。 */
constexpr int kMidiMinSampleRate = 8000;
constexpr int kMidiMaxSampleRate = 192000;

/*! 合成器插值精度。数值与 FluidSynth 的 synth.interpolation-method 一致：
    0 关闭 / 1 线性 / 2 四阶 / 3 七阶。阶数越高，升采样时的镜像越少。 */
enum class MidiInterpolation {
    None = 0,
    Linear = 1,
    FourthOrder = 2,
    SeventhOrder = 3
};

/*! MIDI 合成参数。
     MIDI 文件只描述演奏事件，不含波形，必须经 SoundFont 合成才能出声。
     合成规格、缓冲长度、缓存策略全部来自这里，不在实现里写死。 */
struct MidiConfig {
    /*! 音色库路径。空表示按 candidates() 的候选顺序自动查找 */
    QString soundFontPath;
    /*! 合成输出采样率（也是离线缓存的采样率） */
    int renderSampleRate = 44100;
    /*! 合成器全局增益，单位 dB。合成是多声部叠加，满增益必然削波。 */
    double gainDb = -6.0;
    /*! 插值精度。七阶 sinc 的镜像抑制最好，代价是合成耗时更高。 */
    MidiInterpolation interpolation = MidiInterpolation::SeventhOrder;
    /*! 混响与合唱。开启后单薄的音色会自然许多，也是 GM 编曲的常态。 */
    bool reverbEnabled = true;
    bool chorusEnabled = true;
    /*! 复音上限。GM 编曲里同一时刻十几个音很常见，每个音还可能占多个 voice。 */
    int polyphony = 256;
    /*! 预渲染 PCM 缓冲时长，即始终领先于播放位置多少数据。
         合成按小块摊进回调，这个值只决定抗抖动的余量。 */
    int preRenderBufferMs = 200;
    /*! 存在离线渲染缓存时是否优先使用 */
    bool useCache = true;
    /*! 曲末追加的静音长度，让最后一个音的释音尾巴自然收完 */
    int tailSilenceMs = 1200;
};

/*! 导入与去重参数 */
struct ImportConfig {
    qint64 hashWindowBytes = 1024 * 1024;   // 内容指纹取样窗口
    int hashAlgorithm = 0;                  // 预留：0 = SHA-256
    QStringList extraExtensions;            // 额外允许的扩展名（插件之外的补充）
    bool recursiveScan = true;              // 导入文件夹时是否递归子目录
};

/*! 全局引擎配置。集中所有可调参数，避免散落的魔法数字。 */
struct EngineConfig {
    LoudnessConfig loudness;
    SparsityConfig sparsity;
    PlaybackConfig playback;
    MidiConfig midi;
    ImportConfig import;

    static EngineConfig &instance();

    void load();
    void save() const;
};
