# Swizu Player

Qt 6 QML 音乐播放器界面。工程为 CMake + QML 模块（URI `SwizuPlayer`）。

## 构建

需要 Qt 6.10+（本工程在 Qt 6.12.0 / MinGW 13.1 下验证）。

```powershell
$env:PATH = "H:\Qt\Tools\mingw1310_64\bin;H:\Qt\Tools\CMake_64\bin;H:\Qt\Tools\Ninja;H:\Qt\6.12.0\mingw_64\bin;" + $env:PATH
cmake -S . -B build_ninja -G Ninja -DCMAKE_PREFIX_PATH="H:/Qt/6.12.0/mingw_64"
cmake --build build_ninja
.\build_ninja\appSwizuPlayer.exe
```

## 结构

| 文件 | 职责 |
| --- | --- |
| `Main.qml` | 窗口入口，尺寸按 `Screen.desktopAvailable*` 自适应 |
| `Constants.qml` | 设计令牌单例（`QT_QML_SINGLETON_TYPE`），深浅两套色板 + 尺寸 + 字号 |
| `MainPlayer.qml` | 主装配：内容层占满全窗，播放条以浮层压底 |
| `SideBar.qml` | 品牌、主导航（我的歌单 / 音乐库）、歌单列表、底部设置入口 |
| `PlaylistsPage.qml` | 歌单页：精选横卡 + 歌单网格 |
| `PlaylistDetailPage.qml` | 歌单详情：大封面、播放全部 / 随机、曲目表 |
| `LibraryPage.qml` | 音乐库：搜索、范围分段、曲目表 |
| `SettingsPage.qml` | 设置：播放与音质、音频输出、外观、存储、关于 |
| `PlayerBar.qml` | 常驻播放条：模糊底 + 曲目信息 + 控制 + 进度 + 音量 |
| `TrackTable.qml` | 曲目表格，音乐库与歌单详情复用 |
| `PlayerState.qml` | 播放状态机：队列、位置、音量、随机 / 循环、收藏 |
| `AlbumArt.qml` | 封面：`Image` + `MultiEffect` 圆角遮罩 |
| `IconGlyph.qml` + `IconData.js` | 24×24 矢量图标（Shape + PathSvg），无位图依赖 |
| `SeekBar.qml` / `Segmented.qml` / `ToggleSwitch.qml` / `SettingRow.qml` | 交互控件 |
| `Txt.qml` | 统一字体族的文本 |
| `MusicData.js` | 示例数据：20 首曲目、9 个歌单 |
| `covers/cover_placeholder.png` | 唯一封面占位图，512×512 |

## 封面约定

所有曲目的 `cover` 字段目前指向同一张占位图 `covers/cover_placeholder.png`。
歌单封面不是独立配置的，而是**在数据层由歌单内第一首曲目派生**：

```js
for (var i = 0; i < playlists.length; ++i) {
    var pl = playlists[i];
    var first = trackById(pl.trackIds[0]);
    pl.cover = first ? first.cover : "";
}
```

替换真实封面时，只需给每首曲目改 `cover` 字段，歌单封面自动跟随。

## 高 DPI

Qt 6 在 Windows 上默认 Per-Monitor DPI Aware V2。窗口尺寸取自桌面可用区域，不写死设计稿尺寸。
图标为矢量、封面为单张 512×512 位图，任何设备像素比下都不会发虚。

## 后端对接

`PlayerState.qml` 内用 `Timer` 按 200ms 步进模拟播放进度。接真实音频时只替换该类内部实现：
`position` 接 `QMediaPlayer.position`，`duration` 接 `mediaPlayer.duration`，
`playList` / `next` / `prev` / `seek` 转调播放器接口，界面层无需改动。
