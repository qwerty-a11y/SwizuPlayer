#include "FileOperations.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#ifdef Q_OS_WIN
#include "WindowsFileOperations.h"
#elif defined(Q_OS_LINUX)
#include "FreedesktopFileOperations.h"
#endif

namespace {

class GenericFileOperations : public FileOperations
{
public:
    RecycleCheck recycleAvailability(const QString &path, qint64) const override
    {
        RecycleCheck c;
        c.volumeId = QFileInfo(path).absolutePath();
        c.volumeLabel = c.volumeId;
        c.state = RecycleCheck::Unavailable;
        c.reason = QStringLiteral("当前平台没有可用的系统回收站");
        return c;
    }

    bool moveToRecycleBin(const QString &, QString *error) override
    {
        if (error)
            *error = QStringLiteral("当前平台没有可用的系统回收站");
        return false;
    }

    bool removePermanently(const QString &path, QString *error) override
    {
        QFile f(path);
        if (f.remove())
            return true;
        if (error)
            *error = f.errorString();
        return false;
    }
};

} // namespace

std::unique_ptr<FileOperations> FileOperations::create()
{
#ifdef Q_OS_WIN
    return std::make_unique<WindowsFileOperations>();
#elif defined(Q_OS_LINUX)
    return std::make_unique<FreedesktopFileOperations>();
#else
    return std::make_unique<GenericFileOperations>();
#endif
}
