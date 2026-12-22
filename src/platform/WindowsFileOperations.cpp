#include "WindowsFileOperations.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <objbase.h>
#include <iterator>

#ifndef FOFX_RECYCLEONDELETE
#define FOFX_RECYCLEONDELETE 0x00080000
#endif

namespace {

QString winErrorText(unsigned long code)
{
    if (code == ERROR_SUCCESS)
        return {};
    wchar_t *buffer = nullptr;
    const unsigned long n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER
                                               | FORMAT_MESSAGE_FROM_SYSTEM
                                               | FORMAT_MESSAGE_IGNORE_INSERTS,
                                           nullptr, code, 0,
                                           reinterpret_cast<wchar_t *>(&buffer), 0, nullptr);
    QString text = n && buffer ? QString::fromWCharArray(buffer, int(n)).trimmed()
                               : QStringLiteral("Windows 错误 %1").arg(code);
    if (buffer)
        LocalFree(buffer);
    return text;
}

bool readDword(HKEY root, const QString &subKey, const wchar_t *name,
               unsigned long *value, bool *exists, QString *error)
{
    *exists = false;
    const std::wstring sub = subKey.toStdWString();
    DWORD data = 0;
    DWORD size = sizeof(data);
    const LONG rc = RegGetValueW(root, sub.c_str(), name, RRF_RT_REG_DWORD,
                                 nullptr, &data, &size);
    if (rc == ERROR_SUCCESS) {
        *exists = true;
        *value = data;
        return true;
    }
    if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND)
        return true;
    if (error)
        *error = winErrorText(static_cast<unsigned long>(rc));
    return false;
}

RecycleCheck failedCheck(const QString &volumeId, const QString &label,
                        const QString &reason,
                        RecycleCheck::State state = RecycleCheck::Unknown)
{
    RecycleCheck c;
    c.state = state;
    c.volumeId = volumeId;
    c.volumeLabel = label;
    c.reason = reason;
    return c;
}

} // namespace

RecycleCheck WindowsFileOperations::recycleAvailability(const QString &path, qint64 bytes) const
{
    const QFileInfo info(path);
    const QString absolute = QDir::toNativeSeparators(info.absoluteFilePath());
    if (absolute.isEmpty())
        return failedCheck({}, {}, QStringLiteral("无法确定文件所在位置"));

    wchar_t root[MAX_PATH * 4] = {};
    if (!GetVolumePathNameW(reinterpret_cast<LPCWSTR>(absolute.utf16()), root,
                            DWORD(std::size(root)))) {
        return failedCheck({}, {}, QStringLiteral("无法确定文件所在卷：%1")
                                         .arg(winErrorText(GetLastError())));
    }
    const QString rootText = QString::fromWCharArray(root);
    const QString label = QDir::toNativeSeparators(rootText);

    wchar_t volumeName[MAX_PATH * 4] = {};
    if (!GetVolumeNameForVolumeMountPointW(root, volumeName, DWORD(std::size(volumeName)))) {
        return failedCheck(label, label,
                           QStringLiteral("无法读取卷标识：%1")
                               .arg(winErrorText(GetLastError())));
    }
    QString volumeId = QString::fromWCharArray(volumeName);

    const UINT driveType = GetDriveTypeW(root);
    if (driveType != DRIVE_FIXED) {
        return failedCheck(volumeId, label,
                           QStringLiteral("可移动、网络或其他非固定介质不保证提供回收站"),
                           RecycleCheck::Unavailable);
    }

    /* 用户策略：禁止把删除的文件放进回收站。存在即遵守，不尝试绕过。 */
    for (HKEY rootKey : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        unsigned long policy = 0;
        bool exists = false;
        QString err;
        if (!readDword(rootKey,
                       QStringLiteral("Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer"),
                       L"NoRecycleFiles", &policy, &exists, &err)) {
            return failedCheck(volumeId, label,
                               QStringLiteral("无法确认回收站策略：%1").arg(err));
        }
        if (exists && policy == 1) {
            return failedCheck(volumeId, label,
                               QStringLiteral("Windows 策略已禁用回收站"),
                               RecycleCheck::Unavailable);
        }
    }

    /* BitBucket 的卷键是 {GUID}；GetVolumeNameForVolumeMountPointW 给的是
       \\?\Volume{GUID}\，去掉前后缀后与注册表项对应。 */
    QString guid = volumeId;
    guid.remove(QStringLiteral("\\\\?\\Volume"));
    guid.remove(QLatin1Char('\\'));
    const QString bucket = QStringLiteral("Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\BitBucket\\Volume\\%1").arg(guid);

    unsigned long nuke = 0;
    bool nukeExists = false;
    QString err;
    if (!readDword(HKEY_CURRENT_USER, bucket, L"NukeOnDelete", &nuke, &nukeExists, &err))
        return failedCheck(volumeId, label, QStringLiteral("无法确认该卷回收站设置：%1").arg(err));
    if (nukeExists && nuke == 1) {
        return failedCheck(volumeId, label,
                           QStringLiteral("该卷的回收站已被禁用（删除会直接永久删除）"),
                           RecycleCheck::Unavailable);
    }

    unsigned long capacityMb = 0;
    bool capacityExists = false;
    if (!readDword(HKEY_CURRENT_USER, bucket, L"MaxCapacity", &capacityMb, &capacityExists, &err))
        return failedCheck(volumeId, label, QStringLiteral("无法确认回收站容量：%1").arg(err));
    if (!capacityExists) {
        return failedCheck(volumeId, label,
                           QStringLiteral("读不到该卷回收站容量设置，无法确认能否安全容纳文件"));
    }
    if (capacityMb == 0) {
        return failedCheck(volumeId, label, QStringLiteral("该卷回收站容量为零"),
                           RecycleCheck::Unavailable);
    }

    SHQUERYRBINFO qbi{};
    qbi.cbSize = sizeof(qbi);
    const HRESULT hr = SHQueryRecycleBinW(root, &qbi);
    if (FAILED(hr)) {
        return failedCheck(volumeId, label, QStringLiteral("无法查询回收站占用情况"));
    }
    const quint64 capacity = quint64(capacityMb) * 1024ull * 1024ull;
    const quint64 used = qbi.i64Size > 0 ? quint64(qbi.i64Size) : 0;
    const quint64 need = bytes > 0 ? quint64(bytes) : 0;
    if (used >= capacity || capacity - used < need) {
        return failedCheck(volumeId, label,
                           QStringLiteral("回收站剩余容量不足，不能保证文件进入回收站"),
                           RecycleCheck::Unavailable);
    }

    RecycleCheck c;
    c.state = RecycleCheck::Available;
    c.volumeId = volumeId;
    c.volumeLabel = label;
    return c;
}

bool WindowsFileOperations::moveToRecycleBin(const QString &path, QString *error)
{
    const QFileInfo info(path);
    if (!info.exists()) {
        if (error)
            *error = QStringLiteral("文件不存在");
        return false;
    }

    /* 执行前再检查一次：预检之后用户可能改动了回收站设置。 */
    const RecycleCheck check = recycleAvailability(path, info.size());
    if (!check.available()) {
        if (error)
            *error = check.reason;
        return false;
    }

    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool ownsCom = SUCCEEDED(init);
    if (FAILED(init) && init != RPC_E_CHANGED_MODE) {
        if (error)
            *error = QStringLiteral("无法初始化 Shell：%1").arg(winErrorText(static_cast<unsigned long>(init)));
        return false;
    }

    bool ok = false;
    QString reason;
    IFileOperation *op = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&op));
    if (FAILED(hr) || !op) {
        reason = QStringLiteral("无法创建 Shell 文件操作：%1").arg(winErrorText(static_cast<unsigned long>(hr)));
    } else {
        /* FOFX_RECYCLEONDELETE 的语义是送入回收站而非永久删除。这里不传
           FOF_ALLOWUNDO 之类的“尽量”选项，也关闭错误 UI，失败由调用方保留原文件。 */
        hr = op->SetOperationFlags(FOFX_RECYCLEONDELETE | FOF_NOCONFIRMATION
                                   | FOF_SILENT | FOF_NOERRORUI);
        if (FAILED(hr)) {
            reason = winErrorText(static_cast<unsigned long>(hr));
        } else {
            const QString native = QDir::toNativeSeparators(info.absoluteFilePath());
            IShellItem *item = nullptr;
            hr = SHCreateItemFromParsingName(reinterpret_cast<LPCWSTR>(native.utf16()), nullptr,
                                             IID_PPV_ARGS(&item));
            if (FAILED(hr) || !item) {
                reason = winErrorText(static_cast<unsigned long>(hr));
            } else {
                hr = op->DeleteItem(item, nullptr);
                item->Release();
                if (FAILED(hr)) {
                    reason = winErrorText(static_cast<unsigned long>(hr));
                }
            }
        }

        if (reason.isEmpty()) {
            hr = op->PerformOperations();
            if (FAILED(hr)) {
                reason = winErrorText(static_cast<unsigned long>(hr));
            } else {
                BOOL aborted = FALSE;
                if (SUCCEEDED(op->GetAnyOperationsAborted(&aborted)) && aborted)
                    reason = QStringLiteral("Shell 中止了回收操作");
                else if (QFileInfo::exists(path))
                    reason = QStringLiteral("操作结束后原文件仍然存在，未视为成功");
                else
                    ok = true;
            }
        }
        op->Release();
    }

    if (ownsCom)
        CoUninitialize();

    if (!ok && error)
        *error = reason.isEmpty() ? QStringLiteral("送入回收站失败") : reason;
    return ok;
}

bool WindowsFileOperations::removePermanently(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.exists()) {
        if (error)
            *error = QStringLiteral("文件不存在");
        return false;
    }
    if (file.remove())
        return true;
    if (error)
        *error = file.errorString();
    return false;
}
