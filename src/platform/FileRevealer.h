#pragma once

#include <QString>

#include <memory>

/*! 在系统的文件管理器里定位一个文件。

    各平台的做法不一样：Windows 用 Shell API 打开目录并选中文件，
    其它平台只能打开所在目录（能不能选中看文件管理器自己）。
    这层抽象只为一件事——让调用方写一句 reveal(path)，不必到处铺
    平台宏，也不必知道各平台具体怎么使唤文件管理器。 */
class FileRevealer
{
public:
    virtual ~FileRevealer() = default;

    /*! 定位这个路径。返回 false 表示没做成（路径不存在、系统拒绝等）。 */
    virtual bool reveal(const QString &path) = 0;

    /*! 按当前平台造一个。调用方只认这个接口，不认具体实现。 */
    static std::unique_ptr<FileRevealer> create();
};
