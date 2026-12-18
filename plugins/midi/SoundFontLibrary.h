#pragma once

#include <QHash>
#include <QMutex>
#include <QString>
#include <QStringList>
#include <QVector>

#include <atomic>
#include <memory>

#include "SwizuFormatPlugin.h"

/* 只引类型声明，不把整棵合成器头文件拖进每个使用方 */
#include <fluidsynth/types.h>

/*! 合成器参数快照。由插件在 init 与设置变更时从宿主读出，之后只在锁内
    访问插件自己的副本——音频/预渲染线程不再反复查询宿主配置。 */
struct SynthConfig {
    int sampleRate = 44100;
    double gainDb = -6.0;
    int interpolation = 3;
    bool reverb = true;
    bool chorus = false;
    int polyphony = 256;
};

/*! SoundFont 音色库仓库。

    MIDI 文件只记录"什么时间按下了哪个键"，不含任何波形数据，真正发声依赖
    SoundFont 音色库。合成由 FluidSynth 承担——它对 SF2/SF3 的支持、插值精度
    （最高七阶 sinc）、混响与合唱效果，都是 TinySoundFont 那一类单文件库给不了的。

    本类只负责「找到库、配置合成器、发放实例」：每个播放实例拿到一个独立的
    fluid_synth_t，互不干扰；settings 是只读模板，全体共用。 */
class SoundFontLibrary
{
public:
    static SoundFontLibrary &instance();

    /*! 由插件在 init 时注入宿主能力表；此后所有配置都从这里读。 */
    void setHost(const SwizuHost *host);

    /* 插件内部使用的配置，宿主没注入时返回默认值 */
    int preRenderBufferMs() const;
    int tailSilenceMs() const;
    QString soundFontOverride() const;

    /*! 合成输出的采样率。MIDI 文件里没有这个信息，它由合成器配置决定；
        probe 报告的值必须与真正解码时一致，否则界面会显示错误的规格。 */
    int outputSampleRate() const;
    /*! 合成输出的声道数：立体声是合成器的固有输出，不随文件变化 */
    static constexpr int OutputChannels = 2;
    /*! 合成输出的位深：合成结果是浮点，交付给上层前统一按 16 位整数 */
    static constexpr int OutputBitDepth = 16;

    /*! 当前生效的音色库路径；未找到时为空 */
    QString activePath() const;

    /*! 显式指定音色库，传空则回到自动查找。返回是否成功装载。 */
    bool setActivePath(const QString &path);

    /*! 自动查找的候选列表，按优先级排列 */
    QStringList candidates() const;

    /*! 重新扫描候选位置。用户把音色库文件放进去之后调用即可生效。 */
    void rescan();

    bool isAvailable();

    /*! 取一份可独立渲染的合成器实例，输出规格按当前配置设置。
        调用方负责 release()。失败返回 nullptr 并填写 error。

        实例是池化的：音色库只解析一次，之后归还的实例会带着已加载好的
        音色库留着复用。切歌因此不会反复解析几十 MB 的库文件。 */
    fluid_synth_t *acquire(QString *error = nullptr);
    void release(fluid_synth_t *synth);

    QString lastError() const;

    /*! 配置改变后从宿主重读配置快照、清掉路径解析缓存并失效旧代实例，
        下次 acquire 时按新配置重建。 */
    void invalidateSettings();

    /*! 缓存键材料：当前生效的音色库身份 + 全部影响产物的设置 + 渲染版本。
        任何一项变化都必须让旧的离线缓存失效，插件据此计算缓存路径。 */
    QString renderFingerprint() const;

private:
    SoundFontLibrary() = default;
    ~SoundFontLibrary();
    SoundFontLibrary(const SoundFontLibrary &) = delete;
    SoundFontLibrary &operator=(const SoundFontLibrary &) = delete;

    bool ensureSettings(QString *error);
    void dropSettings();
    /*! 只做文件系统查找，不解析音色库。调用方必须已持有 m_lock；
        只使用 m_overridePath 与候选目录，不回调宿主。 */
    QString resolve() const;

    void clearPool();

    /*! 一代合成器配置。

        FluidSynth 的 fluid_synth_t 只存 settings 的裸指针，不持引用；
        settings 比合成器先死，合成器下一次查参数就是 use-after-free。

        所以每条 settings 连同由它造出来的实例打包成一代，靠引用计数定死
        存活期：只要还有实例在外面被使用，这一代的 settings 就不会被销毁。
        配置一改就换新一代，旧一代自然衰亡。 */
    struct Generation {
        Generation() = default;
        ~Generation();
        Generation(const Generation &) = delete;
        Generation &operator=(const Generation &) = delete;

        fluid_settings_t *settings = nullptr;
        QString signature;                 //!< 建 settings 时的配置指纹
        QVector<fluid_synth_t *> pool;     //!< 空闲实例，可带着已加载的音色库复用
    };

    /*! 合成器池会被缓存渲染线程与播放线程同时触碰，必须串行化。
        用值成员而不是 new 出来的指针：它不需要为空，也就不必每处判空。 */
    mutable QMutex m_lock;

    /*! 宿主能力表，由插件 init 时注入、之后只读。
        仅在配置重载时通过它读取设置。 */
    std::atomic<const SwizuHost *> m_host{ nullptr };

    /*! 下面这些全部在 m_lock 之下 */
    SynthConfig m_config;
    int m_tailMs = 1200;
    int m_preRenderMs = 200;
    QString m_overridePath;

    std::shared_ptr<Generation> m_active;
    /*! 借出去还没归还的实例 → 它所属的那一代。shared_ptr 负责续命。 */
    QHash<fluid_synth_t *, std::shared_ptr<Generation>> m_borrowed;

    QString m_masterPath;
    /*! activePath() 是 const 的，缓存要能就地写 */
    mutable QString m_resolved;
    QString m_lastError;
};
