# Swizu Player

Swizu Player 是一款面向本地音乐收藏的播放器，提供音乐库管理、音乐播放、歌单整理、歌词显示、音量均衡与个性化外观等功能。

**GitHub 仓库：** <https://github.com/qwerty-a11y/SwizuPlayer>

## 软件功能

### 音乐库管理

- 导入本地音频文件或整个文件夹，可选择是否递归导入子目录。
- 自动读取曲目信息、内嵌封面与内嵌歌词，重复导入自动去重。
- 按歌曲、歌手、专辑、文件夹分类浏览，并支持关键词搜索。
- 支持多选批量操作、右键快捷菜单、查看曲目属性以及定位文件位置。
- 可编辑标题、作者、专辑等曲目信息，更换封面，导入本地歌词或从内嵌元数据读取歌词。
- 音乐库文件体检：检查曲目文件是否可用，列出缺失文件，支持按文件或文件夹补充路径、更新条目、清理失效路径与不可用曲目。

### 音乐播放与队列

- 支持 MP3、FLAC、AAC、WAV、OGG 等常见本地音频格式播放。
- 带 MIDI 支持的版本支持 MIDI 音乐播放（.mid、.midi、.rmi、.kar），可配置音色库、合成缓冲、插值精度、混响、合唱与复音上限，并可将 MIDI 转为 FLAC 缓存；无 MIDI 版本不包含此功能，其余功能与 MIDI 版相同。
- 支持播放与暂停、上一首与下一首、进度跳转、音量调节与静音。
- 支持列表循环、单曲循环与随机播放。
- 支持关闭、预载与统一格式三种无缝播放方式；统一格式模式下可指定输出声道数。
- 播放队列面板：查看队列、切换曲目、移除单曲、清空队列、将曲目设为下一首播放，以及把整个队列收藏到歌单。
- 自动恢复上次的播放队列、当前曲目与播放进度。
- 曲目文件缺失时提示处理，可重新选择文件路径、暂停或跳过当前曲目。

### 音量均衡

- 提供关闭、固定目标响度与自动匹配三种模式。
- 支持整体偏移、逐曲偏移与恢复默认值，可试听并查看各曲目的响度明细。

### 歌词

- 正在播放页展示大封面、曲目信息与同步滚动的歌词。
- 支持内嵌歌词与本地歌词文件导入。
- 桌面歌词悬浮窗：始终置顶，可拖动与缩放，支持锁定后的鼠标穿透。
- 桌面歌词可自定义字体、当前句与下一句的字号及颜色、横向或纵向排版、不透明度，并可选择是否显示下一句。

### 歌单与收藏

- 新建、编辑与删除歌单，可自定义名称与封面。
- 支持播放全部、添加或移除曲目、多选管理，以及拖动调整曲目顺序。
- 支持收藏单曲到“我喜欢的音乐”，也可将整个播放队列批量收藏到指定歌单。
- 可从文件夹导入歌单；常规歌单可导出为独立歌单。
- 独立歌单以独立文件夹维护曲目，目录移动后可重新定位；可整体导入音乐库并转为常规歌单。
- 独立歌单导入或整体数据导入遇到同一首曲目的元数据冲突时，可逐首、逐字段比较当前数据与导入数据，分别选择保留当前或使用导入，也可统一应用一种处理方式。

### 外观

- 深色、浅色、跟随系统与自定义主题。
- 自定义主题支持设置背景图、前景色与背景色。
- 自定义主题可开启毛玻璃，并调整模糊半径与整体不透明度。

### 数据备份与恢复

- 将音乐库内的音频、曲目信息、歌单、歌词、封面与音量均衡数据整体导出为备份文件。
- 导入备份时与当前音乐库合并：新曲目自动入库，已有曲目保留现有路径与数据，并尽量补齐缺失内容。
- 同名歌单自动合并并追加曲目；遇到元数据冲突时逐项确认处理方式，取消不会改动当前数据。

## 开源许可与项目声明

Swizu Player 以 GNU General Public License v3.0（GPLv3）协议开源。

本软件使用了以下开源项目，在此向各项目的作者与社区致谢：

- [Qt](https://www.qt.io/) — GNU Lesser General Public License v3.0 / GNU General Public License v3.0
- [FFmpeg](https://ffmpeg.org/) — GNU General Public License v3.0
- [FluidSynth](https://www.fluidsynth.org/) — GNU Lesser General Public License v2.1 or later（仅 MIDI 版）
- [TinyMidiLoader](https://github.com/schellingb/TinySoundFont) — zlib License（仅 MIDI 版）
- [libsndfile](https://libsndfile.github.io/libsndfile/) — GNU Lesser General Public License v2.1 or later（仅 MIDI 版）
- [MuseScore General SoundFont](https://musescore.org/) — MIT License（仅 MIDI 版）
- [Material Icons](https://fonts.google.com/icons) — Apache License 2.0

曲目拖拽排序交互结构参考了 agateau 的 Drag'n'drop 系列文章，遵循 CC BY-SA 许可。

部分界面图标素材来自阿里巴巴矢量图标库：[iconfont](https://www.iconfont.cn/)。
