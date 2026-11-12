#include "MidiDecoder.h"
#include "SoundFontLibrary.h"

#include <QFile>
#include <QDebug>

#include "../../../third_party/tinysoundfont/tml.h"
#include <fluidsynth.h>

namespace {

/*! 事件切分粒度上限。事件落在哪个采样帧，就在那里切一刀交给合成器渲染，
    这样节奏不会被合成块的大小量化。 */
constexpr int kRenderChunkFrames = 256;

/*! 单次合成块长度。这个值直接决定音频回调里一次合成要花多久——
    按 44.1 kHz 算约 23 ms 音频。缓冲再长也不能一次算完：那样会在回调里
    出现十几毫秒的尖峰，超过 WASAPI 的回调周期就必定欠载。 */
constexpr int kSynthesisChunkFrames = 1024;

/*! 文件头识别，返回容器名 */
QByteArray sniffHeader(const QString &filePath)
{
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray head = f.read(12);
    f.close();

    if (head.size() >= 4 && head.startsWith("MThd"))
        return QByteArrayLiteral("smf");
    /* RIFF 封装的 MIDI：RIFF<size>RMID */
    if (head.size() >= 12 && head.startsWith("RIFF") && head.mid(8, 4) == "RMID")
        return QByteArrayLiteral("rmid");
    return {};
}

} // namespace

struct MidiDecoder::Impl
{
    /*! 事件链表。events 是头指针用于整体释放，cursor 负责推进。 */
    tml_message *events = nullptr;
    tml_message *cursor = nullptr;

    fluid_synth_t *synth = nullptr;

    int rate = 0;
    int channels = 2;

    qint64 songMs = 0;         // 乐曲本体时长
    qint64 tailMs = 0;         // 曲末追加的静音
    qint64 durationMs = 0;     // 对外总时长

    qint64 renderedFrames = 0;
    qint64 totalFrames = 0;

    QByteArray buffer;         // 已合成待交付的 S16 立体声交错数据
    qsizetype consumed = 0;    // buffer 中已经交付出去的字节数

    qint64 bytesPerFrame() const { return qint64(channels) * qint64(sizeof(qint16)); }
    qint64 queuedFrames() const { return (buffer.size() - consumed) / bytesPerFrame(); }

    /*! 丢弃已交付的前缀，避免缓冲随着播放无限增长 */
    void compact()
    {
        if (consumed <= 0)
            return;
        buffer.remove(0, consumed);
        consumed = 0;
    }

    /*! 始终领先播放位置多少帧 */
    qint64 lookaheadFrames() const
    {
        const int ms = SoundFontLibrary::instance().preRenderBufferMs();
        return qMax<qint64>(kSynthesisChunkFrames, qint64(rate) * ms / 1000);
    }

    bool allocateSynth()
    {
        releaseSynth();
        QString err;
        synth = SoundFontLibrary::instance().acquire(&err);
        return synth != nullptr;
    }

    void releaseSynth()
    {
        if (synth) {
            SoundFontLibrary::instance().release(synth);
            synth = nullptr;
        }
    }

    void applyMessage(const tml_message *m)
    {
        if (!synth || !m)
            return;

        const int ch = int(m->channel) & 0x0F;

        switch (m->type) {
        case TML_NOTE_ON:
            /* velocity 为 0 的 Note On 等价于 Note Off，这是 MIDI 的既有约定 */
            if (m->velocity == 0)
                fluid_synth_noteoff(synth, ch, int(m->key));
            else
                fluid_synth_noteon(synth, ch, int(m->key), int(m->velocity));
            break;
        case TML_NOTE_OFF:
            fluid_synth_noteoff(synth, ch, int(m->key));
            break;
        case TML_PROGRAM_CHANGE:
            fluid_synth_program_change(synth, ch, int(m->program));
            break;
        case TML_CONTROL_CHANGE:
            /* 银行选择、RPN/NRPN 都在这条路上：合成器内部按控制器号分派，
               比逐个特判可靠。 */
            fluid_synth_cc(synth, ch, int(m->control), int(m->control_value));
            break;
        case TML_PITCH_BEND:
            fluid_synth_pitch_bend(synth, ch, int(m->pitch_bend));
            break;
        default:
            /* TML_SET_TEMPO 无需单独处理：tml 已把时间轴折算成毫秒。
               压力类消息 GM 音色表达不了，忽略。 */
            break;
        }
    }

    /*! 把合成器状态摆到指定时刻：复位所有通道后从头重放事件，只应用不渲染。

        复位用 system_reset 而不是重建实例——音色库（几十 MB）已经加载在实例里，
        重建意味着重新解析一遍，seek 会明显变慢。 */
    void rewindTo(qint64 positionMs)
    {
        cursor = events;
        renderedFrames = 0;

        if (synth) {
            fluid_synth_system_reset(synth);
        } else if (!allocateSynth()) {
            return;
        }

        while (cursor && qint64(cursor->time) <= positionMs) {
            applyMessage(cursor);
            cursor = cursor->next;
        }

        renderedFrames = positionMs * rate / 1000;
    }

    /*! 合成一小块追到缓冲末尾。单次开销固定，可以安全地放进音频回调。 */
    bool synthesizeChunk()
    {
        if (!synth || renderedFrames >= totalFrames)
            return false;

        const qint64 frames = qMin<qint64>(kSynthesisChunkFrames, totalFrames - renderedFrames);
        if (frames <= 0)
            return false;

        const qsizetype bpf = bytesPerFrame();
        const qsizetype start = buffer.size();
        buffer.resize(start + qsizetype(frames) * bpf);

        /* resize 可能触发重新分配，指针必须在 resize 之后取 */
        short *dst = reinterpret_cast<short *>(buffer.data() + start);

        qint64 done = 0;
        while (done < frames) {
            /* 事件落在哪个采样帧，就在那里切一刀，节奏才不会被块边界量化 */
            qint64 span = frames - done;
            while (cursor) {
                const qint64 evtFrame = qint64(cursor->time) * rate / 1000;
                if (evtFrame > renderedFrames + done)
                    break;
                applyMessage(cursor);
                cursor = cursor->next;
            }
            if (cursor) {
                const qint64 evtFrame = qint64(cursor->time) * rate / 1000;
                span = qMin(span, evtFrame - (renderedFrames + done));
            }
            span = qBound<qint64>(qint64(1), span, qint64(kRenderChunkFrames));

            short *out = dst + qsizetype(done) * channels;
            fluid_synth_write_s16(synth, int(span), out, 0, 2, out, 1, 2);
            done += span;
        }

        renderedFrames += frames;
        return true;
    }

    /*! 把缓冲填到领先量。只在打开与 seek 之后做一次，不在回调路径上。 */
    void prefill()
    {
        const qint64 target = lookaheadFrames();
        while (synth && renderedFrames < totalFrames && queuedFrames() < target) {
            if (!synthesizeChunk())
                break;
        }
    }
};

MidiDecoder::MidiDecoder()
    : d(std::make_unique<Impl>())
{
}

MidiDecoder::~MidiDecoder()
{
    close();
}

bool MidiDecoder::sniff(const QString &filePath)
{
    return !sniffHeader(filePath).isEmpty();
}

bool MidiDecoder::probe(const QString &filePath, AudioMetadata &out) const
{
    return probeFile(filePath, out);
}

bool MidiDecoder::probeFile(const QString &filePath, AudioMetadata &out)
{
    /* 无论走哪条路，出去的对象都是合法值，绝不留上一次的结果 */
    out.clear();

    /* 先读文件头：不是 MIDI 立刻退出，别让每个文件都跑一遍完整解析 */
    const QByteArray container = sniffHeader(filePath);
    if (container.isEmpty())
        return false;

    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QByteArray blob = f.readAll();
    f.close();

    tml_message *events = tml_load_memory(blob.constData(), int(blob.size()));
    if (!events)
        return false;

    unsigned int length = 0;
    tml_get_info(events, nullptr, nullptr, nullptr, nullptr, &length);
    tml_free(events);

    out.clear();
    /* 用户认的是「MIDI」，SMF 与 RIFF 封装的区别对他没有意义 */
    out.container = QStringLiteral("midi");
    out.codec = QStringLiteral("midi");
    /* 与解码器口径一致：曲末补一段静音，让释音收得干净 */
    out.durationMs = qint64(length) + qMax(0, SoundFontLibrary::instance().tailSilenceMs());
    /* 采样规格由合成器决定，不是文件给的 */
    out.sampleRate = SoundFontLibrary::instance().outputSampleRate();
    out.channels = SoundFontLibrary::OutputChannels;
    out.bitDepth = SoundFontLibrary::OutputBitDepth;
    /* 事件从第一个字节开始，前面没有标签区可跳过 */
    out.audioDataOffset = 0;
    return true;
}

bool MidiDecoder::open(const QString &filePath, QString *error)
{
    close();


    if (sniffHeader(filePath).isEmpty()) {
        if (error)
            *error = QStringLiteral("不是 MIDI 文件");
        return false;
    }

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("无法读取 MIDI 文件");
        return false;
    }
    const QByteArray blob = file.readAll();
    file.close();

    d->events = tml_load_memory(blob.constData(), int(blob.size()));
    if (!d->events) {
        if (error)
            *error = QStringLiteral("MIDI 解析失败");
        return false;
    }
    d->cursor = d->events;

    unsigned int length = 0;
    tml_get_info(d->events, nullptr, nullptr, nullptr, nullptr, &length);
    d->songMs = qint64(length);
    d->tailMs = qMax(0, SoundFontLibrary::instance().tailSilenceMs());
    d->durationMs = d->songMs + d->tailMs;
    if (d->durationMs <= 0) {
        close();
        if (error)
            *error = QStringLiteral("MIDI 文件没有有效时长");
        return false;
    }

    d->rate = SoundFontLibrary::instance().outputSampleRate();
    d->channels = SoundFontLibrary::OutputChannels;

    if (!d->allocateSynth()) {
        close();
        if (error)
            *error = SoundFontLibrary::instance().lastError();
        return false;
    }

    d->renderedFrames = 0;
    d->totalFrames = d->durationMs * d->rate / 1000;
    d->buffer.clear();
    d->consumed = 0;
    d->prefill();

    describeSource(d->rate, d->channels, SampleFormat::S16, 16);
    setDurationMs(d->durationMs);
    setOpenState(true);

    qInfo().noquote() << "[midi] 现场合成" << filePath
                      << "音色库" << SoundFontLibrary::instance().activePath()
                      << "输出" << d->rate << "Hz" << d->channels << "声道"
                      << "时长" << d->durationMs << "ms";
    return true;
}

void MidiDecoder::close()
{
    if (!d)
        return;

    d->releaseSynth();

    if (d->events) {
        tml_free(d->events);
        d->events = nullptr;
    }
    d->cursor = nullptr;
    d->buffer.clear();
    d->consumed = 0;
    d->renderedFrames = 0;
    d->totalFrames = 0;
    d->songMs = d->tailMs = d->durationMs = 0;
    d->rate = 0;
    resetSourceInfo();
}

bool MidiDecoder::seek(qint64 positionMs)
{
    if (!d)
        return false;
    if (!d->synth)
        return false;

    const qint64 target = qBound<qint64>(0, positionMs, d->durationMs);
    d->rewindTo(target);
    d->buffer.clear();
    d->consumed = 0;
    d->prefill();
    return d->synth != nullptr;
}

bool MidiDecoder::readFrame(AudioFrame &out)
{
    if (!d)
        return false;
    if (!d->synth)
        return false;

    /* 先丢掉已交付的前缀，再看要不要补一块。
       稳态下每次只补一块，回调里的合成开销恒定且很小。 */
    d->compact();
    if (d->queuedFrames() < d->lookaheadFrames())
        d->synthesizeChunk();

    const qint64 available = d->queuedFrames();
    if (available <= 0)
        return false;

    const qint64 n = qMin<qint64>(available, kSynthesisChunkFrames);
    const qsizetype bpf = d->bytesPerFrame();

    out.clear();
    out.planes.resize(1);
    out.planes[0] = QByteArray(d->buffer.constData() + d->consumed, n * bpf);
    out.samples = int(n);
    out.sampleRate = d->rate;
    out.channels = d->channels;
    out.format = SampleFormat::S16;
    d->consumed += n * bpf;
    return true;
}
