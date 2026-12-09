#pragma once

#include "FileRevealer.h"

/*! Windows 上的定位实现。

    explorer /select, 那条命令行靠不住：QProcess 会按自己的规则给参数
    加引号，explorer 收到 "\"/select,C:\\dir\\a.mp3\"" 这种形态会当成
    一个参数解析失败，结果只打开「此电脑」这类默认位置。

    Shell API 没有这个问题——把路径转成 PIDL 交给 SHOpenFolderAndSelectItems，
    选中哪个文件由系统自己判断，不经过命令行解析。 */
class WindowsFileRevealer : public FileRevealer
{
public:
    WindowsFileRevealer();
    bool reveal(const QString &path) override;
};
