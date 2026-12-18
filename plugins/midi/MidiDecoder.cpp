#include "MidiDecoder.h"
#include "SoundFontLibrary.h"

#include <QDebug>
#include <QFile>
#include <QMutex>
#include <QMutexLocker>
#include <QWaitCondition>

#include <thread>

#include "../../third_party/tinysoundfont/tml.h"
#include <fluidsynth.h>

namespace {

/*! 事件切分粒度上限。事件落在哪个采样帧，就在那里切一刀交给合成器渲染，
    这样节奏不会被合成块的大小量化。 */
constexpr int kRenderChunkFrames = 256;

/*! 单次合成块长度。合成只在预渲染线程里做，音频回调只从这个块里拷走已备好的 PCM。 */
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
    /*! 事件链表。events 是头指针用于整体释放，cursor 负责推进。
        只在没有预渲染线程运行时由打开/定位线程初始化，之后由预渲染线程独占访问。 */
    tml_message *events = nullptr;
    tml_message *cursor = nullptr;

    fluid_synth_t *synth = nullptr;

    int rate = 0;
    int channels = 2;

    qint64 songMs = 0;         // 乐曲本体时长
    qint64 tailMs = 0;         // 曲末追加的静音
    qint64 durationMs = 0;     // 对外总时长

    /*! 合成流的位置，由预渲染线程（或未启动线程时的打开/定位线程）推进。 */
    qint64 renderedFrames = 0;
    qint64 totalFrames = 0;
    /*! 预渲染线程要保持的领先量，打开时按宿主的缓冲配置快照一次。 */
    qint64 lookaheadFrames = 0;

    /*! 已合成、尚未交付的 S16 立体声交错数据。buffer 与 consumed 由 mutex 保护。 */
    QByteArray buffer;
    qsizetype consumed = 0;

    mutable QMutex mutex;
    QWaitCondition cond;
    std::thread worker;
    bool workerRunning = false;
    bool stopRequested = false;
    bool productionFinished = false;
    bool productionFailed = false;
    bool captureReady = false;

    qint64 bytesPerFrame() const { return qint64(channels) * qint64(sizeof(qint16)); }
    qint64 queuedFramesLocked() const { return (buffer.size() - consumed) / bytesPerFrame(); }

    /*! 丢弃已交付的前缀，避免缓冲随着播放无限增长。调用方持有 mutex。 */
    void compactLocked()
    {
        if (consumed <= 0)
            return;
        buffer.remove(0, consumed);
        consumed = 0;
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
        重建意味着重新解析一遍，seek 会明显变慢。调用时必须保证预渲染线程已停止。 */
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

    /*! 合成一小块到独立的局部缓冲。只在预渲染线程（或打开/定位时线程尚未启动的
        阶段）调用，不持有 mutex；调用方随后再把结果挂到共享缓冲上。 */
    bool synthesizeChunk(QByteArray &chunk, int &outSamples)
    {
        chunk.clear();
        outSamples = 0;
        if (!synth || renderedFrames >= totalFrames)
            return false;

        const qint64 frames = qMin<qint64>(kSynthesisChunkFrames, totalFrames - renderedFrames);
        if (frames <= 0)
            return false;

        const qsizetype bpf = bytesPerFrame();
        chunk.resize(qsizetype(frames) * bpf);
        short *dst = reinterpret_cast<short *>(chunk.data());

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
        outSamples = int(frames);
        return true;
    }

    /*! 预渲染线程：始终把缓冲补到领先量，等音频回调取走数据后再继续补。
        它独占 synth / events / cursor / renderedFrames，音频线程只碰 buffer 与 consumed。 */
    void workerLoop()
    {
        for (;;) {
            {
                QMutexLocker lock(&mutex);
                while (!stopRequested && !productionFinished
                       && queuedFramesLocked() >= lookaheadFrames)
                    cond.wait(&mutex);
                if (stopRequested || productionFinished)
                    return;
                compactLocked();
            }

            QByteArray chunk;
            int samples = 0;
            const bool ok = synthesizeChunk(chunk, samples);

            QMutexLocker lock(&mutex);
            if (stopRequested)
                return;
            if (!ok || samples <= 0) {
                productionFailed = true;
                productionFinished = true;
                captureReady = true;
                cond.wakeAll();
                return;
            }

            buffer.append(chunk);
            if (renderedFrames >= totalFrames)
                productionFinished = true;
            if (!captureReady && (queuedFramesLocked() >= lookaheadFrames || productionFinished))
                captureReady = true;
            cond.wakeAll();
            if (productionFinished)
                return;
        }
    }

    void startWorker()
    {
        stopWorker();

        {
            QMutexLocker lock(&mutex);
            stopRequested = false;
            productionFailed = false;
            captureReady = false;
            if (renderedFrames >= totalFrames) {
                productionFinished = true;
                captureReady = true;
                return;
            }
        }
        productionFinished = false;
        workerRunning = true;
        worker = std::thread(&MidiDecoder::Impl::workerLoop, this);
    }

    void stopWorker()
    {
        {
            QMutexLocker lock(&mutex);
            stopRequested = true;
            cond.wakeAll();
        }
        if (worker.joinable())
            worker.join();
        workerRunning = false;
    }

    /*! 打开或定位后等待预渲染线程把缓冲垫到目标水位；只发生在加载/定位阶段。 */
    bool waitUntilReady()
    {
        QMutexLocker lock(&mutex);
        while (!captureReady && !stopRequested)
            cond.wait(&mutex);
        return captureReady && !productionFailed;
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
    /* 采样规格由合成器配置快照决定，不是文件给的 */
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
    d->totalFrames = d->durationMs * d->rate / 1000;
    if (d->totalFrames <= 0) {
        close();
        if (error)
            *error = QStringLiteral("MIDI 输出规格无效");
        return false;
    }

    /* 预渲染缓冲至少覆盖四个合成块，避免消费一块后生产线程还没补上。 */
    const int preRenderMs = SoundFontLibrary::instance().preRenderBufferMs();
    d->lookaheadFrames = qMax<qint64>(qint64(kSynthesisChunkFrames) * 4,
                                      qint64(d->rate) * preRenderMs / 1000);

    if (!d->allocateSynth()) {
        close();
        if (error)
            *error = SoundFontLibrary::instance().lastError();
        return false;
    }

    d->renderedFrames = 0;
    {
        QMutexLocker lock(&d->mutex);
        d->buffer.clear();
        d->consumed = 0;
        d->productionFinished = false;
        d->productionFailed = false;
        d->captureReady = false;
        d->stopRequested = false;
    }
    d->startWorker();
    if (!d->waitUntilReady()) {
        close();
        if (error)
            *error = QStringLiteral("MIDI 预渲染失败");
        return false;
    }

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

    d->stopWorker();
    d->releaseSynth();

    if (d->events) {
        tml_free(d->events);
        d->events = nullptr;
    }
    d->cursor = nullptr;
    {
        QMutexLocker lock(&d->mutex);
        d->buffer.clear();
        d->consumed = 0;
        d->productionFinished = false;
        d->productionFailed = false;
        d->captureReady = false;
        d->stopRequested = false;
    }
    d->renderedFrames = 0;
    d->totalFrames = 0;
    d->lookaheadFrames = 0;
    d->songMs = d->tailMs = d->durationMs = 0;
    d->rate = 0;
    resetSourceInfo();
}

bool MidiDecoder::seek(qint64 positionMs)
{
    if (!d || !d->synth)
        return false;

    const qint64 target = qBound<qint64>(0, positionMs, d->durationMs);

    /* 声部状态、事件游标与缓冲必须一起重来：先停预渲染线程，避免它和定位线程
        同时碰同一个 FluidSynth 实例。 */
    d->stopWorker();
    {
        QMutexLocker lock(&d->mutex);
        d->buffer.clear();
        d->consumed = 0;
        d->productionFinished = false;
        d->productionFailed = false;
        d->captureReady = false;
        d->stopRequested = false;
    }

    d->rewindTo(target);
    d->startWorker();
    if (!d->waitUntilReady())
        return false;
    return d->synth != nullptr;
}

bool MidiDecoder::readFrame(AudioFrame &out)
{
    if (!d)
        return false;

    QMutexLocker lock(&d->mutex);

    /* 正常情况下缓冲里始终有预渲染好的数据；只有离线全速读取或调度抖动
        导致暂时见底时才等生产线程补一块。这里不合成、不读配置、不碰磁盘。 */
    while (d->queuedFramesLocked() <= 0 && !d->productionFinished
           && !d->productionFailed && !d->stopRequested)
        d->cond.wait(&d->mutex);

    const qint64 available = d->queuedFramesLocked();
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

    /* 消费掉了数据，唤醒可能正在等待腾出空间的生产线程。 */
    d->cond.wakeAll();
    return true;
}
