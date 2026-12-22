#pragma once

#include "AudioTypes.h"

#include <QString>
#include <QVector>
#include <functional>

/*! 音频输出的抽象接口。
    实现与具体系统 API 解耦，播放器只依赖这个接口。
    所有格式参数都由调用方按「源文件参数 / 用户配置 / 设备能力」协商后传入，接口内部不假设任何默认值。 */
class AudioOutput
{
public:
    /*! 拉取回调：向上游索要最多 maxBytes 字节的 PCM，返回实际写入字节数，0 表示无数据。 */
    using PullFn = std::function<qint64(char *dst, qint64 maxBytes)>;

    virtual ~AudioOutput() = default;

    /*! 打开设备。实现可以协商出与请求不同的实际格式，用实际值回填。
        返回 false 时 error 含原因。 */
    virtual bool open(int sampleRate, int channels, SampleFormat format, QString *error) = 0;
    virtual void close() = 0;

    virtual bool start() = 0;
    virtual void stop() = 0;

    /*! 已播放的帧数，用于进度计算 */
    virtual qint64 framesRendered() const = 0;

    virtual void setPullCallback(PullFn fn) = 0;
    virtual void setVolume(float volume) = 0;

    /*! 设备最终采用的格式 */
    virtual int actualSampleRate() const = 0;
    virtual int actualChannels() const = 0;
    virtual SampleFormat actualFormat() const = 0;

    virtual QString backendName() const = 0;

    virtual bool isOpen() const = 0;
    virtual bool isRunning() const = 0;
};

struct AudioBackendOption {
    QString id;
    QString label;
};

/*! 音频输出工厂：按运行平台挑选实现。
    接入新平台只需新增一个 AudioOutput 子类并在工厂里登记，播放器本身无需改动。 */
class AudioOutputFactory
{
public:
    static std::unique_ptr<AudioOutput> createDefault();
    /*! 按后端 id 创建；Linux 下支持运行时可选的多个后端，其他平台忽略 id。 */
    static std::unique_ptr<AudioOutput> create(const QString &backendId);
    /*! 当前平台可选的后端列表（Linux 用于设置界面）。 */
    static QVector<AudioBackendOption> availableBackends();
    /*! 当前平台可选的物理输出设备；首项为空 id 的“系统默认输出”，其后为实际枚举到的端点。 */
    static QVector<AudioBackendOption> availableOutputDevices();

    /*! 当前平台后端的展示名，例如 "WASAPI (shared)" */
    static QString platformBackendName();
};
