#pragma once

#include <QString>
#include <QStringList>

/*! 应用数据、内置资源与插件目录的统一入口。

    Linux 安装布局把内置插件/音色库放在 <prefix>/share/swizu-player，用户可写数据
    放在 QStandardPaths::AppDataLocation；二者都不在可执行文件旁边。Windows 保持
    原有“可执行文件旁 formatplugins/ 与 soundfonts/”行为不变。 */
namespace AppPaths {

QString userDataDir();
QStringList builtinDataDirs();
QStringList pluginSearchDirs();
QString pluginWriteDir();

} // namespace AppPaths
