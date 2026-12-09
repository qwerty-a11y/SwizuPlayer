#include "FileRevealer.h"

#if defined(Q_OS_WIN)
#  include "WindowsFileRevealer.h"
#else
#  include <QDesktopServices>
#  include <QFileInfo>
#  include <QUrl>
#endif

namespace {

#if !defined(Q_OS_WIN)
/*! 其它平台只能打开所在目录。

    没有统一的「选中某个文件」标准：macOS 要 AppleScript 跟 Finder 说话，
    Linux 各文件管理器各有各的 D-Bus 接口，都试一遍的代价远大于收益。
    打开目录已经解决了用户的问题——找到那个文件。 */
class GenericFileRevealer : public FileRevealer
{
public:
    bool reveal(const QString &path) override
    {
        const QFileInfo info(path);
        if (!info.exists())
            return false;
        return QDesktopServices::openUrl(QUrl::fromLocalFile(info.absolutePath()));
    }
};
#endif

} // namespace

std::unique_ptr<FileRevealer> FileRevealer::create()
{
#if defined(Q_OS_WIN)
    return std::make_unique<WindowsFileRevealer>();
#else
    return std::make_unique<GenericFileRevealer>();
#endif
}
