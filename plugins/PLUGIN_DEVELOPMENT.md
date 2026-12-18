# Swizu Player 格式插件开发规范

接口版本：**API v4**（`SWIZU_PLUGIN_API_VERSION`，定义在 `plugins/SwizuFormatPlugin.h`）

一个目录就是一个插件，放在可执行文件同级的 `formatplugins/<id>/` 下。当前所有格式
（包括 FFmpeg 与 MIDI）都是动态库插件，走同一套扫描、路由、加载代码，没有内置格式特例。

---

## 一、职责边界

插件负责：

- 识别自己认识的格式（`probe`），解析容器、编码、时长、采样规格、内嵌歌词与封面；
- 把文件解码或合成为 PCM 帧（`open / readFrame / seek / close`）；
- 宿主无法预知的格式专属能力：上下文操作菜单、专属设置项、属性窗口附加行、私有离线缓存策略。

宿主负责：

- 扫描、清单校验、依赖排序、文件头冲突检测与动态库加载；
- 播放调度、缓冲、重采样、位深转换、音量、均衡、输出、队列、数据库、界面；
- 为每个插件提供通用能力表 `SwizuHost`：私有数据目录、日志、通知刷新、借用其它解码器、
  持久化配置；把插件的设置声明渲染成控件、把操作声明渲染成菜单项、把属性行铺进属性页；
- 持久化插件配置、转发 `notifyChanged`、隔离插件数据目录。

插件不得包含宿主内部头文件（`src/` 下的任何内容），只认识 `plugins/SwizuFormatPlugin.h`
这张 C ABI 表。主程序不解释插件扩展的语义——例如“转为 FLAC 缓存”“音色库路径”都由 MIDI
插件自己定义与实现，宿主只提供承载。

---

## 二、目录与清单

```
formatplugins/
  midi/
    plugin.json
    swizu_format_midi.dll     ← Windows（Linux .so / macOS .dylib）
    libfluidsynth-3.dll       ← 私有依赖，同目录即可
    sndfile.dll
```

宿主只扫描 `formatplugins/` 的直接子目录，不递归。主库同目录下的所有文件都视为该插件的私有依赖，
加载主库时宿主会把该目录加入动态库搜索路径。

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
| `id` | 是 | 插件唯一标识。也是配置命名空间与私有数据目录名。建议只用字母、数字、`_`、`-`、`.`。 |
| `name` | 否 | 显示名，缺省用 id。 |
| `version` | 否 | 用于展示与排查，不参与加载判断。 |
| `mainLibrary` | 是 | 主库文件名，可带平台后缀；宿主会按平台补齐并识别版本化 `.so.N`。 |
| `extensions` | 否 | 文件选择框的扩展名提示，**不参与路由判定**。 |
| `headers` | 否 | 认识的文件头签名：`format` 为格式 id，`magic` 为十六进制字节串（允许空格/冒号/短横），`offset` 为文件内偏移，默认 0。 |
| `anyHeader` | 否 | 为 true 表示文件标记不在开头或没有固定魔数，只能在候选链末尾靠严格 `probe` 判定。 |
| `depends` | 否 | 依赖的插件 id；宿主拓扑排序后加载。 |
| `enabled` | 否 | 为 false 时只登记、不加载。 |

没有 `plugin.json` 时，宿主把目录下以 `swizu_format_` 开头的动态库当作主库，id 取目录名。

### 清单与接口表的字段分工

| 信息 | 唯一来源 | 备注 |
|---|---|---|
| id / 显示名 / 版本 / 主库 / 依赖 / enabled | `plugin.json` | 接口表里的 `name`、`description` 仅用于日志展示。 |
| 文件头签名 `headers`、`anyHeader` | `plugin.json` | 路由第一依据，启动时无需加载动态库即可建表。 |
| 兜底顺序 `isFallback` | 接口表 | 只有加载后才能知道。 |
| 扩展名提示 | 优先 `plugin.json.extensions` | 清单没写时才退回接口表 `extensions`（分号分隔）。 |
| `cacheFormat` | 接口表 | 仅作为能力声明保留，当前宿主不据此驱动缓存；缓存由插件自治实现。 |

`headers` 声明只是候选依据；最终能否处理由 `probe` / `open` 回答。两个插件不能声明相同的
`magic@offset`，否则启动时报“文件头冲突”并指名双方。

---

## 三、必须导出的符号

```c
SwizuFormatPlugin *SWIZU_CALL swizu_plugin_entry(void);
```

返回一张静态常量表的地址，宿主只读不改。Windows 编译插件时定义 `SWIZU_PLUGIN_BUILD` 使
`SWIZU_EXPORT` 展开为 `dllexport`。返回 NULL 或 `apiVersion != SWIZU_PLUGIN_API_VERSION`
都会被拒绝加载。

`SwizuFormatPlugin` 必须实现的核心成员：`probe`、`open`、`readFrame`、`seek`、`close`。
其余扩展成员全部可为 NULL（表示不提供该能力）。

---

## 四、解码契约

### probe

```c
int probe(const char *pathUtf8, SwizuMediaInfo *info);
```

判断是否认领该文件并返回全部元数据。返回 1 后 `info` 非空时所有字段必须是最终答案：没有就留
NULL / 0，宿主不会再追问。返回 1 不代表“只支持元数据”，而是“这个文件归我处理”。
`info` 为 NULL 时只需回答是否认领。

| 字段 | 说明 |
|---|---|
| `container` / `codec` | 容器与编码标识（UTF-8） |
| `title` / `artist` / `album` | 标签，没有为 NULL |
| `durationMs` | 总时长（含格式自身追加的尾部静音） |
| `sampleRate` / `channels` / `bitDepth` | 解码器实际输出的规格；MIDI 这类由配置决定的格式必须在 open 之前报告最终值 |
| `lyrics` | 内嵌歌词原文，无则 NULL |
| `coverData` / `coverSize` / `coverExtension` | 内嵌封面原始字节与格式，不转码 |
| `audioDataOffset` | 首个音频字节在文件中的位置，宿主据此对音频内容算哈希（忽略标签差异） |

字符串缓冲区由插件负责生命周期，至少在下一次同类调用前有效；宿主会立刻复制走。
`anyHeader` 插件必须在这里做严格判断，不能对任意文件返回 1。

### open

```c
SwizuDecoder *open(const char *pathUtf8, uint32_t flags, char *errBuf, int32_t errBufLen);
```

打开并初始化解码器，失败返回 NULL 并尽量往 `errBuf` 写 UTF-8 错误。`flags`：

| 标志 | 含义 |
|---|---|
| `SWIZU_OPEN_ALLOW_CACHE` | 允许使用插件自己的离线缓存产物 |
| `SWIZU_OPEN_NO_CACHE` | 强制忽略缓存；离线渲染源文件时必须传它，避免读到旧产物再写回同一路径 |

`SwizuDecoder` 是不透明类型，内部布局完全由插件定义。

### readFrame

```c
int readFrame(SwizuDecoder *dec, SwizuFrame *out);
```

返回值：`1` 成功，`0` 流结束，`-1` 错误。

- `planeCount == 1`：交错（packed），`planes[0]` 为 `samples × channels × 每样本字节数`
- `planeCount > 1`：分平面（planar），每个声道一个平面
- 同一解码器的所有帧必须保持一致的 packed/planar 布局
- `planes` 指向的缓冲区由插件持有，在下次调用 `readFrame` 前保持有效；宿主不释放、不修改

**readFrame 跑在音频输出回调线程。** 它只能做内存搬运/缓冲切片：不能做重型解码、合成、
磁盘 I/O、读取宿主配置（`get*`）、加长互斥锁等待。需要预计算的格式必须维护自己的后台预渲染
缓冲或预读线程，把成品 PCM 放在内存里等 `readFrame` 取走；见“线程模型”。

### seek

```c
int seek(SwizuDecoder *dec, int64_t positionMs);
```

1 成功、0 失败；成功后下一次 `readFrame` 从该位置继续。宿主在控制/界面线程调用，并保证与
`readFrame` 串行。若插件有自己的生产线程，必须先暂停/合流再重置合成器或游标，然后重新预热。

### close

```c
void close(SwizuDecoder *dec);
```

释放实例及其持有的一切。可能在任意线程调用，调用前宿主已停止对该实例的读取；插件需自行停止
并回收内部线程后再释放资源。

---

## 五、扩展能力（插件自治域）

### 5.1 上下文操作

```c
int32_t actionCount(const char *pathUtf8);
void    actionInfo(int32_t index, const char *pathUtf8, SwizuHost *host, SwizuActionInfo *out);
int     runAction(const char *actionId, const char *pathUtf8, SwizuHost *host);
```

用于让插件在曲目的右键菜单里增加自己的操作（例如 MIDI 的“转为 FLAC 缓存 / 删除 FLAC 缓存”）。
参数是文件路径而不是宿主内部曲目 id——插件只认文件，不认宿主数据库模型。

`SwizuActionInfo`：`id`（插件定义，宿主原样回传）、`label`（显示文字）、`enabled`、`danger`
（危险操作使用警示色）。`label` / `id` 的生命周期至少到下一次同类调用前。

- `actionCount` / `actionInfo`：由宿主在界面线程调用，用于构建菜单；`actionInfo` 收到的 `host`
  与 `init` 收到的是同一张完整能力表。
- `runAction`：在界面线程调用，必须立即返回（1 表示已受理/成功）。耗时任务（渲染、转码、
  删除大文件等）由插件自行扔到后台线程，完成后调用 `host->notifyChanged(host->ctx)` 通知宿主刷新。
- 同一 `id` 的含义由插件定义，宿主不解释。

### 5.2 专属设置项

```c
int32_t settingCount(void);
void    settingSpec(int32_t index, SwizuSettingSpec *out);
void    onSettingChanged(const char *key, SwizuHost *host);
```

插件只声明字段与类型，控件渲染、布局、持久化全部由宿主负责。

| 字段 | 说明 |
|---|---|
| `key` | 配置键；宿主存于 QSettings 的 `plugin/<插件 id>/<key>` |
| `label` | 显示名 |
| `type` | 见下表 |
| `defaultValue` | 字符串形式的默认值 |
| `minValue` / `maxValue` / `step` | 数值型范围与步进 |
| `options` | ENUM 用：`"值:显示名\|值:显示名"` |
| `filter` | PATH 用：文件选择过滤串，例如 `"SoundFont (*.sf2 *.sf3)"` |

| 常量 | 值 | 宿主渲染 |
|---|---|---|
| `SWIZU_SETTING_INT` | 0 | 整数输入 |
| `SWIZU_SETTING_DOUBLE` | 1 | 小数输入 |
| `SWIZU_SETTING_BOOL` | 2 | 开关 |
| `SWIZU_SETTING_ENUM` | 3 | 分段选择 |
| `SWIZU_SETTING_STRING` | 4 | 文本框 |
| `SWIZU_SETTING_PATH` | 5 | 路径文本 + 文件选择按钮 |

宿主在用户修改设置并落盘后调用 `onSettingChanged(key, host)`，传入完整能力表。插件必须：

1. 从宿主读回最新配置到自己的快照（不要在 `readFrame` 里读）；
2. 让依赖该设置的内部缓存/合成器池失效（MIDI 会清掉已加载的旧代合成器与路径缓存）；
3. 让受影响的离线缓存失效或重新计算缓存键（见 5.4）。

插件应自行把读到的数值钳制到合法范围，不能假定 QSettings 里永远是界面写出的值。

### 5.3 属性窗口附加行

```c
int properties(const char *pathUtf8, SwizuProperties *out);
```

插件决定某文件在属性窗口额外显示哪些“名称 / 值”行、顺序与措辞；宿主原样渲染，不增删、不重排、
不翻译。不适用的项不要放进列表。`SwizuProperty::label/value` 由插件持有，至少到下一次同类调用前有效。
封面、标题、文件大小、文件路径由宿主自己提供，不必重复。

### 5.4 私有离线缓存

`cacheFormat` 只是接口表里的能力声明（例如 `"flac"`），当前宿主不参与任何缓存生成或失效逻辑。
缓存完全由插件自治：

- 缓存文件写入 `host->dataDir` 返回的插件私有目录；
- `open` 收到 `SWIZU_OPEN_NO_CACHE` 时必须忽略缓存，直接从源文件生成；
- 渲染缓存时若需要读取源文件或缓存产物，使用 `host->openForeign(...)` 借宿主的解码路由，
  不要自己加载其它格式插件；
- **缓存键必须覆盖所有会改变 PCM 输出的因素**：源文件内容、格式/渲染器版本、音色库等资源文件身份，
  以及所有影响输出的插件设置。任何设置变化后，要么生成新的键，要么在 `onSettingChanged` 中主动失效；
  不能出现“界面显示已改混响/插值/复音，实际还在播旧缓存”的情况；
- 旧键对应的遗留文件由插件自行决定清理策略；
- 建议先写临时文件再原子重命名，避免渲染中断留下可被 `open` 误认的半成品。

---

## 六、线程模型与实时约束

| 回调 | 调用线程 | 约束 |
|---|---|---|
| `probe` | 任意线程，可能并发 | 只读文件与配置快照；不得修改全局状态而不加锁 |
| `open` | 后台加载线程（离线渲染为渲染线程） | 可以加载资源、预渲染、创建后台线程；不要长时间持宿主全局锁 |
| `readFrame` | **音频输出回调线程** | 只做内存切片/拷贝；禁止重型计算、磁盘/配置 I/O、等待后台任务完成 |
| `seek` | 控制/界面线程 | 与 `readFrame` 串行；可短暂阻塞等待预热 |
| `close` | 任意线程 | 先停止并回收内部线程，再释放资源 |
| `actionCount` / `actionInfo` | 界面线程 | 只能读元数据/缓存状态，不要做耗时工作 |
| `runAction` | 界面线程 | 快速返回；耗时任务放后台，完成后 `notifyChanged` |
| `settingCount` / `settingSpec` | 界面线程 | 只返回静态声明 |
| `onSettingChanged` | 界面线程 | 读取并快照新配置、失效内部缓存/合成器；不要阻塞太久 |
| `properties` | 界面线程或调用方线程 | 只读；可能被多次调用 |

硬性规则：

1. 同一解码器实例同一时刻只能被一个线程访问；不同实例可并发。
2. `readFrame` 不得调用 `host->getInt/getDouble/getBool/getString`（它们会读宿主持久化存储），
   也不得访问磁盘或调用 `FluidSynth` 之类的实时重计算。打开/配置变更时做快照，音频线程只读快照。
3. `SwizuFrame` 的指针由插件持有到下一次 `readFrame` 前；帧缓冲必须放在解码器对象里，不能放在
   `readFrame` 的栈上。
4. `SwizuMediaInfo` / `SwizuActionInfo` / `SwizuSettingSpec` / `SwizuProperty` 的字符串由插件
   负责生命周期，至少活到下一次同类调用前；线程局部或静态缓冲是常见做法，并发调用时需自行同步。
5. 插件内部的合成器/解码器池若被播放线程与后台渲染线程共用，必须串行化；跨代配置对象要靠引用计数
   保活，不能出现“设置改了以后正在使用的对象被提前销毁”。

参考实现：MIDI 解码器在 `open` 时创建独立预渲染线程，线程独占 FluidSynth 实例与事件游标，持续把
PCM 垫到配置的领先量；`readFrame` 只在互斥锁内从已备好的缓冲切片拷贝并唤醒生产线程；`seek` 先
停线程、重置合成器与游标、重新预热再启动；`close` 先回收线程再释放资源。配置在 `init` 与
`onSettingChanged` 时快照进插件内存，音频回调不再访问宿主配置。

---

## 七、宿主能力表 `SwizuHost`

宿主为每个插件 id 维护一个 `PluginContext`，并通过注册表的 `hostFor(pluginId)` 组装唯一一张完整表。
无论是 `init`、`actionInfo`、`runAction` 还是 `onSettingChanged`，插件拿到的都是同一张表、同一个
`ctx`。插件应把 `host` **按值复制保存**（例如在 `init` 里复制到自己的全局对象），不要保存指向
回调参数副本的指针；回调参数与能力都只保证在本次调用期间有效的是传参本身，而保存的副本可长期使用。

主程序运行时，表中的函数指针全部可用；诊断探针只调用 `FormatPluginRegistry::scan` 而没有安装
`PluginService` 模板时，`dataDir / log / openForeign / notifyChanged` 可能为 NULL，`get*` 仍然
可用。插件调用可选能力前应判空，或者在缺失时退回不依赖宿主的工作方式。

### dataDir

```c
void dataDir(void *ctx, char *buf, int32_t bufLen);
```

写入插件私有目录的 UTF-8 路径（以 `\0` 结尾，超长截断）。目录由宿主保证已创建，位置为
`<AppDataLocation>/plugin-data/<pluginId>/`，不同插件互相隔离，不共享宿主数据库所在根目录。
放缓存、索引、日志等都可以，但不要读写宿主根目录或别的插件目录；`buf` 为空/无效时不写。
MIDI 的音色缓存就放在这里，例如 `.../plugin-data/midi/midi-cache/`。

### notifyChanged

```c
void notifyChanged(void *ctx);
```

通知宿主“本插件状态变了，刷新与插件相关的界面”。可从任意线程调用，宿主会转成排队调用
`PluginService::formatStateChanged` 回到界面线程。典型用途：后台渲染完成、缓存删除完成。

### log

```c
void log(void *ctx, int32_t level, const char *message);
```

`level`：0 信息 / 1 警告 / 2 错误。可从任意线程调用。

### openForeign / readForeignFrame / seekForeign / closeForeign

```c
void *openForeign(void *ctx, const char *pathUtf8, uint32_t flags,
                  char *errBuf, int32_t errBufLen);
int   readForeignFrame(void *ctx, void *handle, SwizuFrame *out);
int   seekForeign(void *ctx, void *handle, int64_t positionMs);
void  closeForeign(void *ctx, void *handle);
```

借用宿主的路由与其它插件解码能力，不自己加载外部解码库、不直接调用别的插件入口。
`openForeign` 的 `flags` 与 `open` 相同，失败返回 NULL 可写 `errBuf`；返回句柄归调用方，
必须用 `closeForeign` 释放。`readForeignFrame` 返回值/帧指针生命周期与 `readFrame` 一致；
`seekForeign` 返回 1/0。渲染离线缓存这类后台工作可以安全使用；**不要从音频回调里调用这组接口**，
它们可能触发真正的解码甚至合成。

### getInt / getDouble / getBool / getString

```c
int32_t getInt(void *ctx, const char *key, int32_t fallback);
double  getDouble(void *ctx, const char *key, double fallback);
int     getBool(void *ctx, const char *key, int fallback);
int32_t getString(void *ctx, const char *key, char *buf, int32_t bufLen, const char *fallback);
```

读取本插件的持久化配置，按插件 id 隔离在 QSettings 的 `plugin/<id>/<key>` 下；`getString` 写入
UTF-8（含结尾 0），返回实际写入长度，超长截断。它们是同步存储访问，**只应在非实时路径调用**：
`init`、`open`、`onSettingChanged`、`probe` 或后台线程。禁止在 `readFrame` 里读取。

---

## 八、生命周期、加载、依赖与路由

### init

```c
int init(SwizuHost *host);
```

动态库加载并完成版本、核心成员校验后立即调用一次，调用发生在加载线程。插件保存能力表副本并初始化
自己的静态资源。返回 1 表示接受；返回其它值表示拒绝加载，宿主会卸载动态库并把它从路由表移除，同时
记录一条带插件 id 的问题信息。

### 加载顺序与错误

宿主先读取所有子目录的清单建图，再按 `depends` 拓扑排序依次加载。问题逐条归因到插件 id：

| 情况 | 报出内容（示意） |
|---|---|
| 依赖缺失 | `插件 midi 依赖 ffmpeg，但找不到 ffmpeg` |
| 循环依赖 | `检测到循环依赖，涉及插件: a、b` |
| id 重复 | `插件 id 重复: midi` |
| 文件头冲突 | `文件头冲突: A(x) 与 B(y) 都声明了 4d544864@0` |
| 清单损坏 / 缺主库 / 版本不符 / 接口不完整 | 分别指名插件 id 与原因 |
| `init` 返回非 1 | `插件 <id>: init 拒绝加载` |

依赖不满足的插件不会带着残缺状态启动。

### 路由

解码器创建（`DecoderFactory::create`）与元数据探测共用同一候选顺序：

1. **文件头命中**：清单声明了 `headers`、`isFallback == 0` 且 `magic@offset` 与文件前 64 字节匹配；
2. **无文件头专用格式**：`headers` 为空、`anyHeader == false`、非兜底；
3. **兜底格式**：`isFallback == 1`（如 FFmpeg）；
4. **`anyHeader` 格式**：`anyHeader == true` 且非兜底，只能靠 `probe` 严格识别。

解码时按候选顺序逐个尝试 `open`，第一个成功返回解码器的胜出；一个候选打开失败就换下一个。
只读元数据（`readMetadata`）时按候选顺序逐个尝试 `probe(info)`，第一个返回 1 的提供答案。
属性窗口与上下文操作通过同一顺序的 `probe(path, NULL)` 找到归属插件。

扩展名的提示代码为：优先 `plugin.json.extensions`，清单没有时才用接口表 `extensions`（分号分隔）。
扩展名从不参与路由。

---

## 九、最小示例骨架

```c
static int SWIZU_CALL probeImpl(const char *path, SwizuMediaInfo *info) {
    /* 检查文件头；认领则填满 info 或明确留空 */
    return 0;
}
static SwizuDecoder *SWIZU_CALL openImpl(const char *path, uint32_t flags,
                                         char *err, int32_t errLen) { return NULL; }
static int SWIZU_CALL readFrameImpl(SwizuDecoder *d, SwizuFrame *out) { return 0; }
static int SWIZU_CALL seekImpl(SwizuDecoder *d, int64_t ms) { return 0; }
static void SWIZU_CALL closeImpl(SwizuDecoder *d) {}

static const SwizuFormatPlugin kPlugin = {
    SWIZU_PLUGIN_API_VERSION,
    "MyFormat", "示例格式", nullptr,
    probeImpl, openImpl, readFrameImpl, seekImpl, closeImpl,
    /* isFallback */ 0,
    /* cacheFormat */ nullptr,
    /* actions */ nullptr, nullptr, nullptr,
    /* init */ nullptr,
    /* settings */ nullptr, nullptr, nullptr,
    /* properties */ nullptr
};

extern "C" SWIZU_EXPORT SwizuFormatPlugin *SWIZU_CALL swizu_plugin_entry(void) {
    return const_cast<SwizuFormatPlugin *>(&kPlugin);
}
```

需要扩展能力时再实现对应成员；不需要的留空即可。

---

## 十、接口维护清单（提交插件改动前）

- `swizu_plugin_entry` 返回的 `apiVersion` 与宿主一致。
- `probe` 返回 1 时 `SwizuMediaInfo` 字段完整且为最终值；`anyHeader` 插件做了严格判定。
- `readFrame` 路径中没有配置读取、磁盘访问、重型合成；预渲染线程与 `seek/close` 正确停启。
- `init`、`runAction`、`onSettingChanged` 使用的是宿主传入的完整 `host` 副本，`ctx` 原样回传。
- 设置变化后音色库路径、合成器配置、离线缓存键全部同步；缓存键包含所有影响输出的设置和版本号。
- 私有文件只写 `host->dataDir` 返回的目录。
- 后台线程触发界面刷新用 `host->notifyChanged`，不要直接碰宿主对象。
