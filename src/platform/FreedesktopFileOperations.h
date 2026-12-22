#pragma once

#include "FileOperations.h"

/*! Linux 文件系统操作：按 freedesktop.org Trash 规范实现系统回收站。

   主目录回收站位于 $XDG_DATA_HOME/Trash；跨挂载点按规范使用
   <挂载点>/.Trash/<uid> 或 <挂载点>/.Trash-<uid>。任何一步失败都保留原文件
   并写入日志/错误文本，不回退成永久删除。 */
class FreedesktopFileOperations : public FileOperations
{
public:
    RecycleCheck recycleAvailability(const QString &path, qint64 bytes) const override;
    bool moveToRecycleBin(const QString &path, QString *error = nullptr) override;
    bool removePermanently(const QString &path, QString *error = nullptr) override;
};
