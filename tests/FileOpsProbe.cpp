#include "platform/FileOperations.h"
#include "platform/AppTrash.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTextStream out(stdout);
    const QStringList args = app.arguments();
    if (args.size() < 3) {
        out << "usage: fileOpsProbe check <path> | app-trash <root> <move|restore> <path> | recycle <path>\n";
        return 2;
    }
    if (args.at(1) == QStringLiteral("check")) {
        auto ops = FileOperations::create();
        const QFileInfo fi(args.at(2));
        const RecycleCheck c = ops->recycleAvailability(args.at(2), fi.size());
        out << "state=" << int(c.state) << " available=" << c.available()
            << " volume=" << c.volumeLabel << " id=" << c.volumeId
            << " reason=" << c.reason << "\n";
        return 0;
    }
    if (args.at(1) == QStringLiteral("recycle") && args.size() >= 3) {
        auto ops = FileOperations::create();
        QString error;
        const bool ok = ops->moveToRecycleBin(args.at(2), &error);
        out << "recycle ok=" << ok << " stillExists=" << QFileInfo::exists(args.at(2))
            << " error=" << error << "\n";
        return ok ? 0 : 1;
    }
    if (args.at(1) == QStringLiteral("app-trash") && args.size() >= 4) {
        AppTrash trash(args.at(2));
        QString error;
        if (args.at(3) == QStringLiteral("move") && args.size() >= 5) {
            QString id;
            const QByteArray before = AppTrash::sha256OfFile(args.at(4));
            const bool ok = trash.moveIn(args.at(4), QStringLiteral("probe"), &id, &error);
            const QByteArray moved = ok ? AppTrash::sha256OfFile(args.at(2) + QStringLiteral("/") + id + QStringLiteral("/payload")) : QByteArray();
            out << "move ok=" << ok << " id=" << id << " sourceExists=" << QFileInfo::exists(args.at(4))
                << " shaEqual=" << (!before.isEmpty() && before == moved) << " error=" << error << "\n";
            return ok ? 0 : 1;
        }
        if (args.at(3) == QStringLiteral("restore") && args.size() >= 5) {
            const QString destination = args.size() >= 6 ? args.at(5) : QString();
            const QByteArray before = AppTrash::sha256OfFile(args.at(2) + QStringLiteral("/") + args.at(4) + QStringLiteral("/payload"));
            const bool ok = trash.restore(args.at(4), destination, &error);
            const QString mf = args.at(2) + QStringLiteral("/") + args.at(4) + QStringLiteral("/manifest.json");
            QFile f(mf);
            QString original;
            if (ok) {
                // Caller supplies destination separately through the manifest in real app; probe uses fixed destination.
            }
            out << "restore ok=" << ok << " error=" << error << "\n";
            return ok ? 0 : 1;
        }
    }
    out << "bad arguments\n";
    return 2;
}
