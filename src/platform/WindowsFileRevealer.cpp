#include "WindowsFileRevealer.h"

#include <QDir>
#include <QFileInfo>

#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <objbase.h>

WindowsFileRevealer::WindowsFileRevealer() = default;

bool WindowsFileRevealer::reveal(const QString &path)
{
    if (path.isEmpty())
        return false;

    const QFileInfo info(path);
    if (!info.exists())
        return false;

    /* Shell API 要求 COM 已初始化。调用方可能已经在别的套间里，
       所以 RPC_E_CHANGED_MODE 不算失败——那种情况下直接用即可。 */
    const HRESULT comInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool ownsCom = SUCCEEDED(comInit);

    bool ok = false;

    /* PIDL 是 Shell 内部的文件标识。用绝对路径换。
       ILCreateFromPathW 只认原生分隔符与宽字符。 */
    const QString native = QDir::toNativeSeparators(info.absoluteFilePath());
    PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(reinterpret_cast<LPCWSTR>(native.utf16()));

    if (pidl) {
        /* 第二个参数 0 表示「没有要一起选中的兄弟项」，
           即只选中 pidl 自己这一个。 */
        ok = SUCCEEDED(SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0));
        ILFree(pidl);
    }

    if (ownsCom)
        CoUninitialize();

    return ok;
}
