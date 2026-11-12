#pragma once

#include "PluginManifest.h"

struct SwizuFormatPlugin;

/*! 内置格式插件。它们实现的是与外部 DLL 插件完全相同的 SwizuFormatPlugin 表，
    并且同样带一份清单——文件头、依赖、启用状态都按同一套规则声明。 */
const SwizuFormatPlugin *swizuFfmpegFormatPlugin();
const SwizuFormatPlugin *swizuMidiFormatPlugin();

PluginManifest swizuFfmpegManifest();
PluginManifest swizuMidiManifest();
