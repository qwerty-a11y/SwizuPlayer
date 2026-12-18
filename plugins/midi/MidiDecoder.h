#pragma once

#include "../AudioDecoder.h"

#include <QString>
#include <memory>

/*! MIDI 解码器：把标准 MIDI 文件合成为 PCM，对上层表现为一个普通解码器。

    与其它解码器的差别只在「数据从哪来」——别的格式读文件里现成的波形，
    这里依据音符事件现场合成。对 AudioDecoder 契约没有任何例外：
    open / seek / readFrame / durationMs 的语义与其它格式完全一致，
    因此播放、无缝接续、进度显示、后处理、格式协商全部沿用同一条链路，
    上层不需要为 MIDI 写任何分支。

    合成是重计算，直接塞进音频回调会因单次耗时过长造成欠载，所以内部由
    独立的预渲染线程持续把 PCM 垫到配置的领先量；readFrame 只从已备好的
    内存缓冲切片拷贝，不合成、不读配置、不碰磁盘。

    若该曲目已离线渲染成 FLAC 缓存，open() 会把工作直接交给普通文件解码器，
    此时本类只承担转发，行为与播放一个 FLAC 文件完全一致。 */
class MidiDecoder : public AudioDecoder
{
public:
    MidiDecoder();
    ~MidiDecoder() override;

    /*! MIDI 里只有演奏事件：能给出容器、时长与采样规格，
        标签与封面这类东西标准里就没有，一律留空。 */
    bool probe(const QString &filePath, AudioMetadata &out) const override;

    /*! 探测本体。不需要解码器实例，也不碰合成器，插件可以直接调用。 */
    static bool probeFile(const QString &filePath, AudioMetadata &out);

    bool open(const QString &filePath, QString *error = nullptr) override;
    void close() override;

    bool seek(qint64 positionMs) override;
    bool readFrame(AudioFrame &frame) override;

    /*! 文件头是否为 MIDI（SMF 的 MThd / RIFF 封装的 RMID）。
        只看内容不看后缀：.mid 改成别的名字一样能认出来，反之亦然。 */
    static bool sniff(const QString &filePath);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
