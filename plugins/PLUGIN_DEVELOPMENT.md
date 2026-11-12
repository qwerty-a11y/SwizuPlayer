# Swizu Player 格式插件开发

插件只做一件事：**把一个文件解码成 PCM 帧**。

播放调度、缓冲、重采样、输出协商、音量、队列、缓存策略、界面渲染全部由宿主负责，插件不参与也无法影响。插件能表达的只有三类东西——解码能力本身、对自身格式的声明、以及它自己愿意承担的功能（上下文操作、设置项）。

内置格式与外部插件实现的是同一张 `SwizuFormatPlugin` 表，走完全相同的路由与加载流程。区别只有一处：内置格式在进程内静态注册，不经过动态加载。

---

## 一、目录与清单

一个文件夹就是一个插件。

```
formatplugins/
  midi/
    plugin.json
    swizu_format_midi.dll     ← Windows
    swizu_format_midi.so      ← Linux
    swizu_format_midi.dylib   ← macOS
    libfluidsynth-3.dll       ← 该插件的私有依赖，放同目录即可
    sndfile.dll
```

宿主只扫描 `formatplugins/` 的**直接子目录**，不递归。子目录里除主库外的任何文件都被当作该插件的私有依赖，由宿主在加载主库时把该目录放进动态库搜索路径——插件作者不需要写任何平台相关代码。

### plugin.json

```json
{
  "id": "midi",
  "name": "MIDI",
  "version": "1.0",
  "mainLibrary": "swizu_format_midi",
  "extensions": ["mid", "midi", "rmi", "kar"],
  "headers": [
    { "format": "smf",  "magic": "4D546864", "offset": 0 },
    { "format": "rmid", "magic": "52494646", "offset": 0 }
  ],
  "anyHeader": false,
  "depends": ["ffmpeg"],
  "enabled": true
}
```

| 字段 | 必填 | 说明 |
|---|---|---|
| `id` | 是 | 插件唯一标识。配置存于 `plugin/<id>/`，依赖也按它引用。 |
| `name` | 否 | 显示名。缺省用 id。 |
| `version` | 否 | 仅用于展示与排查。 |
| `mainLibrary` | 是 | 主库文件名。可带可不带平台后缀，宿主会补齐（`.dll` / `.so` / `.dylib`），也支持版本化的 `.so.N`。 |
| `extensions` | 否 | 扩展名提示，仅用于文件选择框等场景。**不参与任何路由判定。** |
| `headers` | 否 | 认识的文件头，见下节。 |
| `anyHeader` | 否 | 见「路由」一节。 |
| `depends` | 否 | 依赖的其它插件 id。 |
| `enabled` | 否 | 默认 true。为 false 时宿主只登记、不加载。 |

### headers

文件头是格式的真实身份，扩展名只是提示。

| 字段 | 说明 |
|---|---|
| `format` | 格式 id，例如 `smf`。**一个文件头对应一个格式 id。** |
| `magic` | 十六进制字节串，允许空格/冒号/短横分隔，例如 `"4D 54 68 64"`。 |
| `offset` | 该字节串在文件中的偏移，默认 0。 |

宿主启动时会检查所有插件声明的文件头，同一组 `magic@offset` 被两个插件声明会报冲突并指名到插件 id 与格式 id。

没有清单时，宿主按主库命名规则兜底：目录里以 `swizu_format_` 开头的库被当作入口，插件 id 取目录名，视为无依赖。

---

## 二、必须导出的符号

```c
SwizuFormatPlugin *swizu_plugin_entry(void);
```

返回一张静态常量表的地址，宿主只读不改。返回 NULL 或 `apiVersion != SWIZU_PLUGIN_API_VERSION` 都会被拒绝加载。

编译 Windows 插件时定义 `SWIZU_PLUGIN_BUILD`，`SWIZU_EXPORT` 才会展开成 `dllexport`。

---

## 三、解码能力（必须实现）

### probe

```c
int probe(const char *pathUtf8, SwizuMediaInfo *info);
```

判断这个文件归不归自己处理；归自己，就顺带交出它的全部元数据。

**返回 1 的语义是「这个文件由我全权负责」，不是「我支持元数据」。** 一旦返回 1，
`SwizuMediaInfo` 里的每个字段都必须是最终答案：有值就填，没有就留 NULL / 0。
宿主不会追问「这个格式支持哪些元数据」，它只逐字段看空不空。

因此下面两种情况对宿主完全等价，都是 NULL：

- 这个格式根本没有标题这个概念（如 MIDI 没有 ID3 那一套）
- 这个文件恰好没写标题

怎么解析、用哪个库、有没有这种标签，全部关在插件内部，不外泄成宿主的判断分支。

`info` 为 NULL 时宿主只想问「是不是你的」，可以不填；只要 `info` 非 NULL 且返回 1，
就必须把结构填成一个合法值——哪怕全是 NULL / 0，也要是明确的「没有」，不能是未初始化。

v3 新增的四项是宿主自己拿不到的东西：

| 字段 | 含义 | 没有时 |
|---|---|---|
| `lyrics` | 内嵌歌词原文。带 `[mm:ss]` 的按 LRC 解析，否则当整篇文本 | `NULL` |
| `coverData` / `coverSize` | 内嵌封面原始字节，原样交出，不要转码 | `NULL` / `0` |
| `coverExtension` | 封面图片格式 `jpg` / `png` / `bmp` / `gif` / `heic` | `NULL` |
| `audioDataOffset` | 首个音频字节在文件里的位置 | `0` |

`audioDataOffset` 是给宿主算内容哈希用的：标签区在它之前，从它开始取哈希，
同一段音频换了标签仍然去重成同一首。**标签区有多长只有你知道**，所以这一项必须由插件给；
哈希怎么算不是格式知识，宿主自己负责。

`durationMs` / `sampleRate` / `channels` / `bitDepth` 同样在 open 之前就会被用到
（例如给编码器配参数）。规格由解码器决定、文件里并不携带的格式（如 MIDI），
在这里填解码器实际会输出的值，不要留 0。

**这是插件唯一的合法性检查入口。** `anyHeader` 插件必须在这里做严格判断，不能对任意文件返回 1。

**职责边界：插件只负责把一个文件解析成结构化的元数据和 PCM 帧。**
写入数据库、去重、封面缓存、歌词排版、播放调度、缓冲与重采样全部由宿主完成，
插件不碰、也无法影响。

### open

```c
SwizuDecoder *open(const char *pathUtf8, uint32_t flags, char *errBuf, int32_t errBufLen);
```

打开并初始化解码器。失败返回 NULL，可向 `errBuf` 写 UTF-8 错误信息。

`flags` 取值：

| 标志 | 含义 |
|---|---|
| `SWIZU_OPEN_ALLOW_CACHE` | 允许使用插件自己的缓存产物 |
| `SWIZU_OPEN_NO_CACHE` | 强制忽略缓存。宿主在离线渲染时会传它，避免读到上一次渲染的结果再写回同一路径 |

`SwizuDecoder` 是不透明类型，内部结构完全由插件定义。

### readFrame

```c
int readFrame(SwizuDecoder *dec, SwizuFrame *out);
```

1 = 读到一帧，0 = 流结束，-1 = 错误。

输出布局：

- `planeCount == 1`：交错（packed），`planes[0]` 含 `samples × channels` 个采样
- `planeCount > 1`：分平面（planar），每个声道一个平面

**同一解码器的所有帧必须保持一致的 packed/planar 布局**——宿主在首帧时就定下了重采样器的输入格式。

### seek

```c
int seek(SwizuDecoder *dec, int64_t positionMs);
```

1 = 成功，0 = 失败。成功后下一次 `readFrame` 必须从该位置继续。

### close

```c
void close(SwizuDecoder *dec);
```

释放实例及其持有的一切。

---

## 四、能力声明

### isFallback

```c
int32_t isFallback;
```

置 1 时本插件排在路由链最后，只有其它插件都不认才轮到它。通用容器解码器（FFmpeg）就该这么声明。

### cacheFormat

```c
const char *cacheFormat;
```

填编码格式名（如 `"flac"`）表示这个格式值得离线渲染，NULL 表示不值得。

这只是给宿主的提示。**缓存怎么生成、存在哪、什么时候失效、怎么读，全部由插件自己实现**——宿主不参与，也不提供任何缓存相关接口。插件用 `host->dataDir()` 拿自己的可写目录，用 `host->openForeign()` 借别的插件解码自己产出的文件。

---

## 五、上下文操作

插件在自己身上长出来的功能，宿主只负责显示与回调。

```c
int32_t actionCount(const char *pathUtf8);
void    actionInfo(int32_t index, const char *pathUtf8, SwizuHost *host, SwizuActionInfo *out);
int     runAction(const char *actionId, const char *pathUtf8, SwizuHost *host);
```

参数是**文件路径**而不是宿主内部的曲目 id——插件只认文件，不认宿主的数据模型。

`actionInfo` 带 `host`，是为了让描述本身能反映当前状态（例如「已有缓存」和「没有缓存」显示成不同的标签）。

`SwizuActionInfo`：`id`（插件定义，宿主原样回传）、`label`（显示文字）、`enabled`、`danger`（危险操作用红色呈现）。

三项要么全填、要么全空。`runAction` 返回 1 表示已受理或成功。

耗时操作（渲染、编码）必须自己扔到后台线程，**不能在 `runAction` 里同步跑完**——它是在界面线程被调用的。完成后用 `host->notifyChanged()` 通知宿主刷新。

---

## 六、设置项

插件只描述「有哪些设置项、什么类型」，控件长什么样、放在哪、怎么持久化全部由宿主决定。

```c
int32_t settingCount(void);
void    settingSpec(int32_t index, SwizuSettingSpec *out);
void    onSettingChanged(const char *key, SwizuHost *host);
```

`SwizuSettingSpec`：

| 字段 | 说明 |
|---|---|
| `key` | 配置键。宿主按 `plugin/<插件 id>/<key>` 持久化。 |
| `label` | 显示名。 |
| `type` | 见下表。 |
| `defaultValue` | 统一按字符串给出，宿主按 type 解析。 |
| `minValue` / `maxValue` / `step` | INT / DOUBLE 用。 |
| `options` | ENUM 用，`"值:显示名\|值:显示名"`。 |
| `filter` | PATH 用，文件过滤器，如 `"SoundFont (*.sf2 *.sf3)"`。 |

类型：

| 常量 | 值 | 宿主渲染 |
|---|---|---|
| `SWIZU_SETTING_INT` | 0 | 整数输入或滑块 |
| `SWIZU_SETTING_DOUBLE` | 1 | 小数输入 |
| `SWIZU_SETTING_BOOL` | 2 | 开关 |
| `SWIZU_SETTING_ENUM` | 3 | 分段选择 |
| `SWIZU_SETTING_STRING` | 4 | 文本框 |
| `SWIZU_SETTING_PATH` | 5 | 只读文本 + 文件选择按钮 |

读取值一律走 `host->getInt/getDouble/getBool/getString`，**不要自己读写配置文件**。

`onSettingChanged` 在用户改动后被调用。插件应在此重建内部状态——清空缓存、重新加载资源、重建合成器，视自己而定。

没有设置项的插件把这三个成员留空。

---

## 七、生命周期

```c
int init(SwizuHost *host);
```

宿主在加载插件后立即调用一次，把能力表交过来。插件应保存这份副本（结构体按值复制），返回 1 表示接受。

`host` 里的 `ctx` 是宿主为**本插件**准备的上下文，配置回调靠它区分是哪个插件在问。插件不需要理解它的内容，原样传回即可。

---

## 八、宿主能力（SwizuHost）

### dataDir

```c
void dataDir(void *ctx, char *buf, int32_t bufLen);
```

插件私有的可写目录，宿主保证已创建。放缓存、日志、索引，随便。

### notifyChanged

```c
void notifyChanged(void *ctx);
```

插件自身状态变了，通知宿主刷新界面。可从任意线程调用。

### log

```c
void log(void *ctx, int32_t level, const char *message);
```

`level`：0 信息 / 1 警告 / 2 错误。

### openForeign / readForeignFrame / seekForeign / closeForeign

```c
void *openForeign(void *ctx, const char *pathUtf8, uint32_t flags,
                  char *errBuf, int32_t errBufLen);
int   readForeignFrame(void *ctx, void *handle, SwizuFrame *out);
int   seekForeign(void *ctx, void *handle, int64_t positionMs);
void  closeForeign(void *ctx, void *handle);
```

插件想读一个自己不该认识的文件（典型场景：自己渲染出来的缓存产物）时用这组接口。把路径交给宿主，宿主按正常路由挑一个插件打开，句柄原样还给调用方。

插件不需要知道对方是谁，更不应该自己去加载任何库。

调用方自身不需要被排除：路由按文件头判定，插件对自己不认识的格式本来就不会匹配，天然不会递归。

`readForeignFrame` 返回值语义与 `readFrame` 一致。`SwizuFrame` 内的指针在下次读取之前有效。

### getInt / getDouble / getBool / getString

```c
int32_t getInt(void *ctx, const char *key, int32_t fallback);
double  getDouble(void *ctx, const char *key, double fallback);
int     getBool(void *ctx, const char *key, int fallback);
int32_t getString(void *ctx, const char *key, char *buf, int32_t bufLen, const char *fallback);
```

读自己的配置。宿主按插件 id 隔离并持久化，插件不需要知道存哪、怎么存。

`getString` 写入 UTF-8 并补结尾 0，返回实际写入长度。

---

## 九、加载、依赖与路由

### 加载顺序

宿主启动时先把所有子目录的清单读出来建图，再按 `depends` 做拓扑排序，按序加载。问题逐条归因到插件 id：

| 情况 | 报出内容 |
|---|---|
| 依赖缺失 | `插件 midi 依赖 ffmpeg，但找不到 ffmpeg` |
| 循环依赖 | `检测到循环依赖，涉及插件: a、b` |
| id 重复 | `插件 id 重复: midi` |
| 文件头冲突 | `文件头冲突: A(x) 与 B(y) 都声明了 4d544864@0` |
| 清单损坏 / 缺主库 / 版本不符 | 各自指名到插件 id |

依赖不满足的插件不会带着残缺状态跑起来。

### 路由

解码器创建时按以下顺序列出候选，**逐个尝试 `open`，第一个打开成功的胜出**：

1. 文件头命中（声明了 `headers` 且 `magic@offset` 对得上）
2. 没声明文件头的专用格式
3. `isFallback` 为 1 的兜底格式
4. `anyHeader` 为 true 的格式

文件头只是候选依据——能不能解，打开才知道。第一轮匹配上但 `open` 失败的，会被下一轮接住。

`anyHeader` 用于文件标记不在开头、或根本没有固定魔数的格式。这类插件必须让 `probe` 做严格判断。

---

## 十、线程与约束

| 回调 | 调用线程 |
|---|---|
| `probe` / `actionCount` / `actionInfo` / `settingCount` / `settingSpec` | 任意线程，可能并发 |
| `open` | 后台加载线程 |
| `close` | 可能在任意线程（实例被谁持有就在谁的线程释放） |
| `readFrame` | **音频回调线程** |
| `seek` | 界面线程 |
| `runAction` | 界面线程 |
| `init` | 加载线程 |

### 硬性约束

- **`readFrame` 必须快。** 它跑在音频回调里，单次耗时超过回调周期就会欠载出爆音。需要重计算的格式（合成、解码大块）必须自己维护预渲染缓冲，让 `readFrame` 只做内存切片。
- **同一解码器实例只被一个线程访问。** 不同实例可以并发。
- **`SwizuFrame` 内的指针由插件持有**，在下次 `readFrame` 之前必须保持有效，宿主不释放、不修改。

  这条不是形式要求。把帧数据放在 `readFrame` 的栈上，函数一返回内存就还给了
  分配器，宿主拷到的是已经回收的内容。症状极具迷惑性：大部分帧碰巧还对，
  少数整段变成别的数据（典型的是某个声道变成另一个声道的复制）。音频上听
  不出来是数据错，只会听到随机位置的爆音。帧缓冲要放进开到 `close` 为止的
  句柄对象里。
- **`SwizuMediaInfo` / `SwizuActionInfo` / `SwizuSettingSpec` 里的字符串由插件负责生命周期**，至少在下一次同类调用之前有效。用线程局部或静态缓冲是常见做法。
- **宿主不修改任何输入缓冲区。**
- 不要在插件里加载其它格式插件——用 `openForeign`。

---

## 十一、能做什么，不能做什么

插件的位置只有一条：**把文件解析成宿主看得懂的结构化数据**——元数据一份，
PCM 帧一串。除此之外的一切都是宿主的活。

| 能做 | 不能做 |
|---|---|
| 解析自己格式的全部元数据（含封面、歌词） | 让宿主替你解析、或让宿主判断「本格式支不支持某项」 |
| 按文件头声明自己认识的格式 | 决定路由优先级（由宿主按候选链决定） |
| 完全自主地决定怎么解码、用什么库 | 决定数据怎么入库、怎么去重、缓存怎么命名之外的一切 |
| 声明值得离线缓存，并完全自主实现缓存 | 让宿主代为实现缓存逻辑 |
| 提供上下文操作菜单项 | 往主界面加任意 UI |
| 声明设置项与类型 | 决定控件样式、布局、存放位置 |
| 读写自己的配置（宿主持久化） | 读写全局配置 |
| 借宿主的路由打开其它文件 | 自己加载别的插件库 |
| 用 `dataDir` 存任何私有数据 | 往宿主目录乱写 |
| 通过 `notifyChanged` 请求刷新界面 | 直接操作宿主界面对象 |
| 通过 `openForeign` 借宿主的解码能力 | 直接写数据库、碰宿主的播放链路 |
