#include "audio/FingerprintAnalyzer.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QTextStream>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTextStream out(stdout);
    const QStringList args = app.arguments();
    if (args.size() < 3) {
        out << "usage: fingerprintProbe analyze <file...> | compare <a> <b>\n";
        return 2;
    }
    std::atomic_bool cancel{false};
    const QString mode = args.at(1);
    if (mode == QStringLiteral("analyze")) {
        int failed = 0;
        for (int i = 2; i < args.size(); ++i) {
            const FingerprintResult r = FingerprintAnalyzer::analyze(args.at(i), 60000, cancel);
            out << QFileInfo(args.at(i)).fileName() << " ok=" << r.ok
                << " ms=" << r.durationMs << " frames=" << r.frameCount
                << " bytes=" << r.compressed.size() << " lossless=" << r.quality.lossless
                << " codec=" << r.quality.codec << " rate=" << r.quality.bitRate
                << " depth=" << r.quality.bitDepth << " sr=" << r.quality.sampleRate;
            if (!r.ok)
                out << " error=" << r.error << " timeout=" << r.timedOut;
            out << "\n";
            if (!r.ok)
                ++failed;
        }
        return failed ? 1 : 0;
    }
    if (mode == QStringLiteral("compare") && args.size() >= 4) {
        const FingerprintResult a = FingerprintAnalyzer::analyze(args.at(2), 60000, cancel);
        const FingerprintResult b = FingerprintAnalyzer::analyze(args.at(3), 60000, cancel);
        if (!a.ok || !b.ok) {
            out << "analyze failed: " << a.error << " / " << b.error << "\n";
            return 1;
        }
        QVector<quint32> ra;
        QVector<quint32> rb;
        const bool da = FingerprintComparator::decode(a.compressed, &ra);
        const bool db = FingerprintComparator::decode(b.compressed, &rb);
        const FingerprintMatchMetrics m = FingerprintComparator::compare(ra, rb, a.durationMs, b.durationMs);
        out << "durationA=" << a.durationMs << " durationB=" << b.durationMs
            << " framesA=" << ra.size() << " framesB=" << rb.size()
            << " durOk=" << m.durationOk << " whole=" << m.wholeSimilarity
            << " worst=" << m.worstWindowSimilarity << " coverage=" << m.coverage
            << " offset=" << m.offsetFrames << " passed=" << m.passed
            << " decoded=" << da << "/" << db << "\n";
        return 0;
    }
    out << "bad arguments\n";
    return 2;
}
