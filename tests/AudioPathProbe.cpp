/*! 音频链路时序探针。

    独立于主程序：不经过界面、不读数据库，只把一条播放链路单独跑起来，
    观察两件事——播放位置有没有停滞，主线程的事件循环有没有被长时间占住。

    卡顿的原因分两类，探针也分开量：位置停滞说明音频流没跟上，
    事件循环阻塞说明界面线程被占住。两者的处置完全不同，
    混在一起看只会得出"有点卡"这种没法动手的结论。

    用法：audioPathProbe <音频文件> [秒数] [音量 0~1]

    例如：audioPathProbe "E:/CloudMusic/foo.flac" 30 0.25 */

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTimer>
#include <QVector>
#include <QDebug>

#include <algorithm>

#include "audio/AudioPlayer.h"
#include "plugin/BuiltinFormatPlugins.h"
#include "plugin/FormatPluginRegistry.h"

namespace {

/*! 采样间隔。够细能看见几十毫秒的断点，又不会让采样本身成为负载 */
constexpr int kSampleMs = 20;

/*! 定时器本该每 kSampleMs 触发一次，超过这个间隔就说明主线程被占住了 */
constexpr qint64 kBlockThresholdMs = 50;

struct Span {
    qint64 startMs = 0;
    qint64 durationMs = 0;
};

void report(const char *label, const QVector<Span> &spans, qint64 windowMs)
{
    if (spans.isEmpty()) {
        qInfo().noquote() << QStringLiteral("[probe] %1：无").arg(QLatin1String(label));
        return;
    }

    qint64 total = 0;
    qint64 longest = 0;
    for (const Span &s : spans) {
        total += s.durationMs;
        longest = std::max(longest, s.durationMs);
    }

    qInfo().noquote() << QStringLiteral("[probe] %1：%2 次，累计 %3 ms，最长 %4 ms，占播放时间 %5%")
                             .arg(QLatin1String(label))
                             .arg(spans.size())
                             .arg(total)
                             .arg(longest)
                             .arg(windowMs > 0 ? double(total) * 100.0 / double(windowMs) : 0.0, 0, 'f', 1);

    for (const Span &s : spans)
        qInfo().noquote() << QStringLiteral("         第 %1 ms 起，持续 %2 ms")
                                 .arg(s.startMs).arg(s.durationMs);
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("SwizuPlayer"));
    app.setOrganizationName(QStringLiteral("Swizu"));

    FormatPluginRegistry::instance().registerBuiltin(swizuMidiFormatPlugin(), swizuMidiManifest());
    FormatPluginRegistry::instance().registerBuiltin(swizuFfmpegFormatPlugin(), swizuFfmpegManifest());

    const QStringList args = app.arguments();
    if (args.size() < 2) {
        qCritical().noquote() << "用法: audioPathProbe <音频文件> [秒数] [音量 0~1]";
        return 2;
    }

    const QString path = args.at(1);
    const int seconds = args.size() > 2 ? args.at(2).toInt() : 30;
    const qreal volume = args.size() > 3 ? args.at(3).toDouble() : 0.25;

    AudioPlayer player;
    player.setVolume(volume);

    QString error;
    if (!player.load(path, &error)) {
        qCritical().noquote() << "加载失败:" << error;
        return 1;
    }

    qInfo().noquote() << QStringLiteral("[probe] %1，播放 %2 秒，音量 %3")
                             .arg(path).arg(seconds).arg(volume);

    player.play();

    QVector<Span> stalls;   // 位置不推进
    QVector<Span> blocks;   // 事件循环被占

    qint64 lastPos = -1;
    qint64 finalPos = 0;
    qint64 stallStart = -1;
    qint64 blockStart = -1;

    QElapsedTimer clock;
    clock.start();
    QElapsedTimer tick;
    tick.start();

    QTimer sampler;
    sampler.setTimerType(Qt::PreciseTimer);
    sampler.setInterval(kSampleMs);
    QObject::connect(&sampler, &QTimer::timeout, [&] {
        const qint64 now = clock.elapsed();

        /* 事件循环阻塞：定时器的实际间隔被撑长了多少 */
        const qint64 gap = tick.restart();
        if (gap > kBlockThresholdMs) {
            if (blockStart < 0)
                blockStart = now - gap;
        } else if (blockStart >= 0) {
            blocks.append({blockStart, now - blockStart});
            blockStart = -1;
        }

        /* 位置停滞：暂停不算，只有播放中位置不动才是流没跟上 */
        const qint64 pos = player.position();
        if (lastPos >= 0 && player.isPlaying() && pos <= lastPos) {
            if (stallStart < 0)
                stallStart = now;
        } else if (stallStart >= 0) {
            stalls.append({stallStart, now - stallStart});
            stallStart = -1;
        }
        lastPos = pos;

        if (now >= qint64(seconds) * 1000) {
            sampler.stop();
            /* 位置要在 stop 之前取：停机会把它清零 */
            finalPos = pos;
            player.stop();
            app.quit();
        }
    });
    sampler.start();

    app.exec();

    const qint64 played = clock.elapsed();
    qInfo().noquote() << QStringLiteral("[probe] 挂钟 %1 ms，音频推进 %2 ms，偏差 %3 ms")
                             .arg(played).arg(finalPos).arg(finalPos - played);
    report("位置停滞", stalls, played);
    report("事件循环阻塞", blocks, played);

    return 0;
}
