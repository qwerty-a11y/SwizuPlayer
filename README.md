# Swizu Player

Swizu Player 是一款面向本地音乐收藏的播放器，注重音乐库管理、播放体验与个性化外观。

**GitHub 仓库：** <https://github.com/qwerty-a11y/SwizuPlayer>

## 功能概览

**音乐库**  
导入本地音频文件或文件夹，自动整理曲目信息、封面与歌词；支持分类浏览、搜索、元数据编辑、多选管理与文件可用性检查。

**在线检索**  
右键曲目可检索多个音乐平台的曲目资料，默认只补全缺失项，并可对照现有与新资料后选择应用；歌单菜单支持整张歌单批量补全、覆盖指定项或全部覆盖，可指定优先来源平台、按状态筛选结果，并可从结果行直接打开单曲检索。

**音乐查重与安全清理**  
可选的本机声学指纹查重，只认完整解码时长相差小于 2 秒且整曲特征严格相似的录音；开启后导入音乐时在后台逐首与音乐库比对，界面显示处理进度而不阻塞，命中则并入已有曲目的路径列表，同一曲目的多条路径表示同一音乐的不同存储位置。关闭时重复列表仍可查看字节级相同的重复文件。全盘查重结束后列出重复组，按音质规格和可排序的目录优先级自动建议保留项；条目内部特征不一致的路径单独提醒试听核实，可选择拆分为独立曲目，不会自动拆分或删除。可一键将其余文件移入系统回收站；回收站被 Windows 策略或按卷设置禁用、介质不支持或容量不足时逐卷询问，可选择应用数据目录内可还原的回收站、明确彻底删除或跳过，程序不会自动彻底删除。

**音乐播放**  
支持常见音频格式；MIDI 版额外支持 MIDI 音乐及音色库配置。提供无缝播放、播放队列、循环与随机模式、播放进度恢复，以及缺失文件处理。

**音量均衡**  
可按固定目标或自动匹配统一不同曲目的响度，支持微调、试听与响度明细查看。

**歌词**  
正在播放页同步展示歌词，并提供可拖动、可锁定且支持字体、配色、排版与透明度自定义的桌面歌词。

**歌单与收藏**  
支持常规歌单、收藏与独立歌单；可拖拽排序、批量管理、导入导出及整体转入音乐库，遇到元数据冲突时可逐项选择处理方式。

**外观**  
提供深色、浅色、跟随系统与自定义主题；自定义主题支持背景图、前景与背景配色、毛玻璃效果。

**数据备份**  
可将音乐库音频、曲目信息、歌单、歌词、封面、音量均衡数据、全部软件设置与第三方格式插件整体导出备份（内置 FFmpeg/MIDI 插件不重复打包）；导入时先按哈希复用音乐库已有内容，不再解压对应音频，其余音频依据备份端与当前软件的特征去重开关复用备份指纹或补算后严格去重，并按高音质、音乐库原有内容、压缩包内音频的优先顺序管理重复项。

## 开源许可与项目声明

Swizu Player 以 GNU General Public License v3.0（GPLv3）协议开源。

本软件使用了以下开源项目，在此向各项目的作者与社区致谢：

- [Qt](https://www.qt.io/) — GNU Lesser General Public License v3.0 / GNU General Public License v3.0
- [FFmpeg](https://ffmpeg.org/) — GNU General Public License v3.0
- [Chromaprint](https://github.com/acoustid/chromaprint) — GNU Lesser General Public License v2.1（音频指纹提取；源码位于 `vendor/chromaprint`）
- [Music Tag Web](https://github.com/xhongc/music-tag-web) — GNU General Public License v3.0（多源音乐信息检索设计参考）
- [FluidSynth](https://www.fluidsynth.org/) — GNU Lesser General Public License v2.1 or later（仅 MIDI 版）
- [TinyMidiLoader](https://github.com/schellingb/TinySoundFont) — zlib License（仅 MIDI 版）
- [libsndfile](https://libsndfile.github.io/libsndfile/) — GNU Lesser General Public License v2.1 or later（仅 MIDI 版）
- [MuseScore General SoundFont](https://musescore.org/) — MIT License（仅 MIDI 版）
- [Material Icons](https://fonts.google.com/icons) — Apache License 2.0

曲目拖拽排序交互结构参考了 agateau 的 Drag'n'drop 系列文章，遵循 CC BY-SA 许可。

部分界面图标素材来自阿里巴巴矢量图标库：[iconfont](https://www.iconfont.cn/)。
