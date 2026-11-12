#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

#include "SwizuFormatPlugin.h"

class QMutex;

/* 只引类型声明，不把整棵合成器头文件拖进每个使用方 */
#include <fluidsynth/types.h>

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

    QString lastError() const { return m_lastError; }

    /*! 配置改变后丢弃已缓存的 settings，下次 acquire 时按新配置重建 */
    void invalidateSettings();

private:
    SoundFontLibrary() = default;
    ~SoundFontLibrary();
    SoundFontLibrary(const SoundFontLibrary &) = delete;
    SoundFontLibrary &operator=(const SoundFontLibrary &) = delete;

    bool ensureSettings(QString *error);
    void dropSettings();
    /*! 只做文件系统查找，不解析音色库。缓存键需要在不加载库的前提下拿到路径。 */
    QString resolve() const;

    void clearPool();

    /*! 合成器池会被加载线程与播放线程同时触碰，必须串行化 */
    mutable class QMutex *m_lock = nullptr;

    /*! 宿主能力表，由插件 init 时注入 */
    const SwizuHost *m_host = nullptr;

    fluid_settings_t *m_settings = nullptr;
    QString m_settingsSignature;   // 生成 settings 时的配置指纹
    QString m_masterPath;
    mutable QString m_resolved;
    QString m_lastError;
    QVector<fluid_synth_t *> m_pool;   //!< 已加载音色库、可复用的实例
};
