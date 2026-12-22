#pragma once

#include "AudioDecoder.h"
#include "AudioOutput.h"
#include "AudioProcessor.h"
#include "../core/EngineConfig.h"

#include <QObject>
#include <QMutex>
#include <QTimer>
#include <memory>

/*! 播放器门面：解码（FFmpeg / 插件）+ 后处理 + 系统音频输出。

    播放规格（无缝策略、统一格式目标、逐曲输出参数、响度归一化）由本类持有
    并负责应用：界面直接读写这些属性，不需要在别处再存一份镜像。属性变化时
    本类自己按新规格重建音频链路，并保持曲目、位置与播放状态。

    所有格式参数均来自「源文件实际参数 / 用户配置 / 设备协商结果」，
    内部不写死任何默认值。 */
class AudioPlayer : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool playing READ isPlaying NOTIFY playingChanged)
    Q_PROPERTY(qint64 position READ position NOTIFY positionChanged)
    Q_PROPERTY(qint64 duration READ duration NOTIFY durationChanged)
    Q_PROPERTY(qreal volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(QString sourceFile READ sourceFile NOTIFY sourceChanged)
    Q_PROPERTY(QString title READ title NOTIFY sourceChanged)
    Q_PROPERTY(QString artist READ artist NOTIFY sourceChanged)
    Q_PROPERTY(QString coverPath READ coverPath NOTIFY sourceChanged)

    /* ---- 播放规格 ---- */
    Q_PROPERTY(GaplessMode gaplessMode READ gaplessMode WRITE setGaplessMode NOTIFY outputConfigChanged)
    Q_PROPERTY(ChannelMode unifiedChannels READ unifiedChannels WRITE setUnifiedChannels NOTIFY outputConfigChanged)
    Q_PROPERTY(int requestedSampleRate READ requestedSampleRate WRITE setRequestedSampleRate NOTIFY outputConfigChanged)
    Q_PROPERTY(int requestedChannels READ requestedChannels WRITE setRequestedChannels NOTIFY outputConfigChanged)
    Q_PROPERTY(bool normalizationEnabled READ normalizationEnabled WRITE setNormalizationEnabled NOTIFY outputConfigChanged)
    /* 仅 Linux 界面暴露；其他平台的工厂忽略该值。 */
    Q_PROPERTY(QString audioBackend READ audioBackend WRITE setAudioBackend NOTIFY outputConfigChanged)
    Q_PROPERTY(QStringList audioBackendIds READ audioBackendIds CONSTANT)
    Q_PROPERTY(QStringList audioBackendLabels READ audioBackendLabels CONSTANT)
    /* 仅 Windows 使用：所选 WASAPI 渲染端点 id（空 = 系统默认）及其枚举列表。 */
    Q_PROPERTY(QString outputDevice READ outputDevice WRITE setOutputDevice NOTIFY outputDevicesChanged)
    Q_PROPERTY(QStringList outputDeviceIds READ outputDeviceIds NOTIFY outputDevicesChanged)
    Q_PROPERTY(QStringList outputDeviceLabels READ outputDeviceLabels NOTIFY outputDevicesChanged)

public:
    explicit AudioPlayer(QObject *parent = nullptr);
    ~AudioPlayer() override;

    bool load(const QString &filePath, QString *error = nullptr);
    void unload();

    /*! 在解码器就绪之前先预告曲目信息。

        切歌是异步的——打开文件、解析音色库都在后台。界面不该等到那一步
        才动：调用方拿到目标曲目后立刻调用这里，标题、艺人、封面、时长
        马上切过去，队列高亮和播放列表滚动也就能同步跟上。 */
    void announceSource(const QString &path, const QString &title,
                        const QString &artist, const QString &coverPath,
                        qint64 durationMs);

    /*! 接管一个已在后台准备好的解码器：完成输出协商、切换曲目并开始计时。

        解码器必须已经 open 并成功读出首帧。界面走这条路——准备阶段（打开
        文件、解析音色库）在后台线程完成，这里只做必须留在主线程的部分。 */
    bool adoptPrepared(const QString &path, std::unique_ptr<AudioDecoder> decoder,
                       const AudioFrame &firstFrame, QString *error = nullptr);

    /*! 接管后台准备好的下一首，用于无缝接续 */
    bool adoptNextPrepared(const QString &path, std::unique_ptr<AudioDecoder> decoder,
                           const AudioFrame &firstFrame);

    bool isPlaying() const { return m_playing; }
    qint64 position() const;
    qint64 duration() const { return m_durationMs; }
    qreal volume() const { return m_volume; }
    QString sourceFile() const { return m_source; }
    QString title() const { return m_title; }
    QString artist() const { return m_artist; }
    QString coverPath() const { return m_coverPath; }

    /*! 歌单音量均衡的固定增益，直接作用在后处理上 */
    void setStaticGainDb(double db) { m_processor.setStaticGainDb(db); }

    /* ---- 播放规格 ---- */
    GaplessMode gaplessMode() const { return m_playback.gaplessMode; }
    void setGaplessMode(GaplessMode mode);
    ChannelMode unifiedChannels() const { return m_playback.unifiedChannels; }
    void setUnifiedChannels(ChannelMode mode);
    int requestedSampleRate() const { return m_playback.requestedSampleRate; }
    void setRequestedSampleRate(int rate);
    int requestedChannels() const { return m_playback.requestedChannels; }
    void setRequestedChannels(int channels);
    bool normalizationEnabled() const { return m_normalization; }
    void setNormalizationEnabled(bool on);
    QString audioBackend() const { return m_playback.linuxAudioBackend; }
    void setAudioBackend(const QString &id);
    QStringList audioBackendIds() const;
    QStringList audioBackendLabels() const;
    QString outputDevice() const { return m_playback.windowsOutputDeviceId; }
    void setOutputDevice(const QString &id);
    QStringList outputDeviceIds() const;
    QStringList outputDeviceLabels() const;
    /*! 设备热插拔后由界面在展开下拉前调用，重新枚举并通知绑定刷新。 */
    Q_INVOKABLE void refreshOutputDevices();

public slots:
    void play();
    void pause();
    void toggle();
    void stop();
    void seek(qint64 positionMs);
    void setVolume(qreal volume);

    /*! 预载下一首。无缝模式下当前流结束时会直接接续，不重建输出。 */
    bool prepareNext(const QString &filePath);

signals:
    void playingChanged();
    void positionChanged();
    void durationChanged();
    void volumeChanged();
    void sourceChanged();
    void reachedEnd();
    void gaplessAdvanced();          //!< 已无缝切换到下一首
    void errorOccurred(const QString &message);
    /*! 某个播放规格属性发生了变化 */
    void outputConfigChanged();
    void outputDevicesChanged();
    /*! 输出已按新规格重建完毕，上层可以据此重新预载下一首 */
    void outputReconfigured();

private:
    void teardownOutput();
    bool buildOutput(const AudioFrame &reference, QString *error);
    qint64 pullPcm(char *dst, qint64 maxBytes);
    void applyUserConfigToProcessor();

    /*! 把当前规格写回持久化存储 */
    void persistPlaybackConfig();
    /*! 按当前规格重建链路；曲目、位置与播放状态原样恢复 */
    void reconfigureOutput();

    std::unique_ptr<AudioDecoder> m_decoder;
    std::unique_ptr<AudioDecoder> m_nextDecoder;
    AudioFrame m_nextFirstFrame;
    QString m_nextPath;
    bool m_gaplessReady = false;

    std::unique_ptr<AudioOutput> m_output;
    AudioProcessor m_processor;

    QTimer m_tick;
    mutable QMutex m_mutex;

    /*! 不带锁地填满缓冲。对外的 pullPcm 负责加锁与声道对齐 */
    qint64 fillPcm(char *dst, qint64 maxBytes);
    /*! 处理器口径与设备口径声道数不同时，先按处理器口径取数再映射过去 */
    qint64 pullAligned(char *dst, qint64 maxBytes, int devStride, int procStride);

    QByteArray m_mixScratch;
    QByteArray m_pendingPcm;
    qsizetype m_pendingOffset = 0;
    bool m_eof = false;
    qint64 m_silenceBytes = 0;      // seek 后待输出的静音字节数
    qint64 m_positionBaseMs = 0;     // 最近一次 seek 的基点
    qint64 m_framesAtBase = 0;       // seek 时刻已渲染帧数快照

    bool m_playing = false;
    qreal m_volume = 1.0;
    QString m_source;
    QString m_title;
    QString m_artist;
    QString m_coverPath;

    /*! 播放规格的唯一事实来源。持久化只借用 EngineConfig 作为存储载体。 */
    PlaybackConfig m_playback;
    bool m_normalization = true;
    qreal m_targetLoudness = -18.0;

    qint64 m_durationMs = 0;
};
