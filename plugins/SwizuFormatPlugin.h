/*
 * Swizu Player 音频格式插件接口（C ABI）
 * ------------------------------------------------------------------
 * 插件的核心契约是：把一个文件解析成元数据，并解码/合成为 PCM 帧。
 * 播放调度、缓冲、重采样、输出、队列与主界面由宿主负责。
 *
 * 除此之外，宿主无法预知每种格式需要什么专属能力，因此下面这些扩展由插件自治：
 * 上下文操作（action*）、专属设置声明（setting*）、属性行（properties）、
 * 私有缓存策略（cacheFormat + 自己的 dataDir）。宿主只提供通用承载与持久化，
 * 不解释这些扩展的语义。
 *
 * 所有格式——无论随程序内置还是以 DLL 提供——都实现同一张表。
 * 内置格式只是在进程内静态注册，不走动态加载，其余约定完全相同。
 *
 * 约定：
 *  - 所有 UTF-8 字符串由插件负责生命周期，至少在一次播放期间有效。
 *  - SwizuFrame 内的指针由插件持有，在下次调用 readFrame 之前保持有效，宿主不释放。
 *  - 宿主不修改任何输入缓冲区。
 *  - 标记为可选的成员可以留空（NULL / 0），宿主按「不支持」处理。
 */
#ifndef SWIZU_FORMAT_PLUGIN_H
#define SWIZU_FORMAT_PLUGIN_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32)
#  ifdef SWIZU_PLUGIN_BUILD
#    define SWIZU_EXPORT __declspec(dllexport)
#  else
#    define SWIZU_EXPORT __declspec(dllimport)
#  endif
#  define SWIZU_CALL __cdecl
#else
#  define SWIZU_EXPORT __attribute__((visibility("default")))
#  define SWIZU_CALL
#endif

/* 接口版本：宿主与插件必须一致 */
#define SWIZU_PLUGIN_API_VERSION 4u

/* open() 的行为标志。插件据此决定读源文件还是读宿主的缓存产物，
   具体怎么用由插件自己解释。 */
#define SWIZU_OPEN_ALLOW_CACHE 0x1u
#define SWIZU_OPEN_NO_CACHE    0x2u

/* 采样格式枚举 */
enum SwizuSampleFormat {
    SWIZU_FMT_UNKNOWN = 0,
    SWIZU_FMT_U8  = 1,
    SWIZU_FMT_S16 = 2,
    SWIZU_FMT_S32 = 3,
    SWIZU_FMT_F32 = 4,
    SWIZU_FMT_F64 = 5
};

/* 最多支持的平面数（声道数上限） */
#define SWIZU_MAX_PLANES 16

/* 探测结果。

  契约：只要 probe 返回 1，本结构就是该文件的最终答案——所有字段都已被
  插件处置过，有值就填，没有就留 NULL / 0。宿主不会再追问「这个格式支持
  哪些元数据」，它只读字段、只看空不空。

  因此「本格式没有标题这个概念」和「这个文件恰好没写标题」，对宿主是同一
  件事：都是 NULL。插件内部怎么解析、用什么库、有没有这种标签，全部关在
  插件里，不外泄成宿主的判断分支。 */
typedef struct SwizuMediaInfo {
    const char *container;     /* 容器标识，例如 "smf" */
    const char *codec;         /* 编码标识，例如 "midi" */
    const char *title;         /* 可为 NULL */
    const char *artist;        /* 可为 NULL */
    const char *album;         /* 可为 NULL */
    int64_t durationMs;
    int32_t sampleRate;        /* 0 表示由解码器决定（例如 MIDI） */
    int32_t channels;
    int32_t bitDepth;

    /* 以下字段自 API v3 起提供。文件里带的内容只有认得这个格式的插件
       才可能读全，因此这件事必须由插件处置，而不是宿主猜。
       格式本身不提供这类信息的，固定置 NULL / 0 即可。 */
    const char *lyrics;        /* 内嵌歌词原文，可为 NULL */
    const uint8_t *coverData;  /* 内嵌封面原始字节，可为 NULL */
    int32_t coverSize;         /* coverData 的字节数 */
    const char *coverExtension;/* 封面图片格式：jpg / png / bmp / gif / heic */
    /* 首个音频字节在文件中的位置。标签区在它之前，宿主从它开始取哈希，
       这样「同一段音频换个标签」仍然去重成同一首。 */
    int64_t audioDataOffset;
} SwizuMediaInfo;

/* 一帧解码输出。planeCount == 1 表示交错（packed），>1 表示分平面（planar） */
typedef struct SwizuFrame {
    const uint8_t *planes[SWIZU_MAX_PLANES];
    int32_t planeCount;
    int32_t samples;         /* 每声道采样数 */
    int32_t sampleRate;
    int32_t channels;
    int32_t sampleFormat;    /* SwizuSampleFormat */
} SwizuFrame;

/* 解码器实例，由插件定义内部结构 */
typedef struct SwizuDecoder SwizuDecoder;

/* 一条上下文操作。id 由插件定义，宿主只负责原样回传。 */
typedef struct SwizuActionInfo {
    const char *id;
    const char *label;
    int32_t enabled;
    int32_t danger;
} SwizuActionInfo;

/* 设置项类型。宿主据此决定渲染什么控件。 */
enum SwizuSettingType {
    SWIZU_SETTING_INT = 0,
    SWIZU_SETTING_DOUBLE = 1,
    SWIZU_SETTING_BOOL = 2,
    SWIZU_SETTING_ENUM = 3,
    SWIZU_SETTING_STRING = 4,
    SWIZU_SETTING_PATH = 5   /* 字符串 + 文件选择按钮 */
};

/* 一条设置项的声明。插件只描述字段与类型，界面由宿主渲染。 */
typedef struct SwizuSettingSpec {
    const char *key;
    const char *label;
    int32_t type;              /* SwizuSettingType */
    const char *defaultValue;  /* 统一按字符串给出，宿主按 type 解析 */
    double minValue;           /* INT / DOUBLE 用 */
    double maxValue;
    double step;
    /* ENUM 用："值:显示名|值:显示名"，值按 INT 解析 */
    const char *options;
    /* PATH 用：文件过滤器，例如 "SoundFont (*.sf2 *.sf3)" */
    const char *filter;
} SwizuSettingSpec;

/* 一条属性：显示名 + 显示值，都是 UTF-8。

   两项都由插件负责生命周期，至少在下一次同类调用之前有效。
   用线程局部或静态缓冲是常见做法。

   宿主只把它们画成「名字 / 值」两列，不理解任何一项的含义：
   哪些值得显示、叫什么名字、按什么顺序排，全由插件决定。 */
typedef struct SwizuProperty {
    const char *label;
    const char *value;
} SwizuProperty;

/* 属性集。items 指向插件持有的数组，count 是条数。

   count 为 0 表示「这个格式没有额外信息要说」，不是错误。
   封面、标题、文件大小、文件路径由宿主自己提供，不必在这里重复。 */
typedef struct SwizuProperties {
    const SwizuProperty *items;
    int32_t count;
} SwizuProperties;

/* 宿主提供的通用能力。这里只有「插件做自己的事需要什么」，
   没有任何针对某个功能特化的接口——宿主不知道插件拿这些去干什么。 */
typedef struct SwizuHost {
    void *ctx;

    /*! 插件私有的数据目录，宿主保证该目录已创建且按插件 id 隔离
        （<AppDataLocation>/plugin-data/<pluginId>）。插件自己决定往里放什么，
        不要读写宿主的数据根目录。 */
    void (SWIZU_CALL *dataDir)(void *ctx, char *buf, int32_t bufLen);

    /*! 插件自身状态变了，通知宿主刷新界面。可从任意线程调用，宿主排队回界面线程。 */
    void (SWIZU_CALL *notifyChanged)(void *ctx);

    /*! 日志：level 0=信息 1=警告 2=错误 */
    void (SWIZU_CALL *log)(void *ctx, int32_t level, const char *message);

    /* ---- 借别人的解码能力 ----

       插件想读一个自己不该认识的文件（例如自己渲染出来的缓存产物）时，
       不需要知道该由谁解码、更不应该自己去加载任何库：把路径交给宿主，
       宿主按正常路由挑一个插件打开，句柄原样还给调用方。

       调用方自身不需要被排除：路由按文件头判定，插件对自己不认识的格式
       本来就不会匹配，天然不会递归。 */

    void *(SWIZU_CALL *openForeign)(void *ctx, const char *pathUtf8, uint32_t flags,
                                    char *errBuf, int32_t errBufLen);
    int (SWIZU_CALL *readForeignFrame)(void *ctx, void *handle, SwizuFrame *out);
    int (SWIZU_CALL *seekForeign)(void *ctx, void *handle, int64_t positionMs);
    void (SWIZU_CALL *closeForeign)(void *ctx, void *handle);

    /* ---- 插件自己的配置 ----

       宿主持久化这些值，并按插件 id 隔离；插件只提供 key，不需要知道
       存哪、怎么存。文件路径类型的值由宿主负责让用户挑选。

       重要：get* 会读取宿主的持久化存储，只允许在 init、设置变更、open 等
       非实时路径调用。readFrame 跑在音频回调线程，插件必须在 open 或配置
       变更时把需要的值快照到自己的内存中，之后不得再通过 get* 读取。 */

    int32_t (SWIZU_CALL *getInt)(void *ctx, const char *key, int32_t fallback);
    double  (SWIZU_CALL *getDouble)(void *ctx, const char *key, double fallback);
    int     (SWIZU_CALL *getBool)(void *ctx, const char *key, int fallback);
    /*! 写入 buf（UTF-8，含结尾 0）。返回值实际写入长度。 */
    int32_t (SWIZU_CALL *getString)(void *ctx, const char *key, char *buf, int32_t bufLen,
                                    const char *fallback);
} SwizuHost;

typedef struct SwizuFormatPlugin {
    uint32_t apiVersion;          /* 必须为 SWIZU_PLUGIN_API_VERSION */

    const char *name;             /* 插件名，用于日志与界面显示 */
    const char *description;      /* 可选，可为 NULL */
    const char *extensions;       /* 分号分隔的扩展名提示，可为 NULL */

    /* 判断能否处理：返回 1 表示支持。用于按文件头路由，不依赖扩展名。
       info 允许为 NULL。 */
    int (SWIZU_CALL *probe)(const char *pathUtf8, SwizuMediaInfo *info);

    /* 打开并初始化解码器。flags 取 SWIZU_OPEN_* 的组合。
       失败返回 NULL，可选写入错误信息。 */
    SwizuDecoder *(SWIZU_CALL *open)(const char *pathUtf8, uint32_t flags,
                                     char *errBuf, int32_t errBufLen);

    /* 读取下一帧：1 = 成功，0 = 流结束，-1 = 错误。 */
    int (SWIZU_CALL *readFrame)(SwizuDecoder *dec, SwizuFrame *out);

    /* 跳转到指定毫秒位置：1 = 成功，0 = 失败。 */
    int (SWIZU_CALL *seek)(SwizuDecoder *dec, int64_t positionMs);

    /* 释放解码器实例。 */
    void (SWIZU_CALL *close)(SwizuDecoder *dec);

    /* ================= 以下只是能力声明，宿主据此决定自己的行为 ================= */

    /* 路由兜底：为 1 时只有其它插件都不认才轮到它。 */
    int32_t isFallback;

    /* 该格式是否值得离线渲染。填编码格式名（例如 "flac"）表示支持，
       NULL 表示不支持。当前宿主只把它作为能力声明保留，不据此驱动任何缓存；
       具体的缓存怎么生成、存在哪、什么时候失效，全由插件自己实现（通常通过
       上下文操作暴露给用户）。 */
    const char *cacheFormat;

    /* 上下文操作：插件在自己身上长出来的功能，宿主只负责显示与回调。
       宿主不理解这些操作的含义，也不需要理解。

       参数是文件路径而不是 trackId——插件只认文件，不认宿主的数据库。 */
    int32_t (SWIZU_CALL *actionCount)(const char *pathUtf8);
    void (SWIZU_CALL *actionInfo)(int32_t index, const char *pathUtf8, SwizuHost *host,
                                  SwizuActionInfo *out);
    int (SWIZU_CALL *runAction)(const char *actionId, const char *pathUtf8, SwizuHost *host);

    /* 宿主在加载后立即调用一次，把能力表交给插件保存。返回 1 表示接受，
       返回其它值表示拒绝加载；宿主会卸载该插件并从路由表移除。
       插件应把 host 按值复制保存（或放进自己的全局对象），不要保存
       指向这个参数副本的指针；同一插件的所有回调都会拿到同一张完整能力表
       与同一个 ctx。 */
    int (SWIZU_CALL *init)(SwizuHost *host);

    /* ---- 设置页声明 ----

       插件只描述「有哪些设置项、什么类型」，控件长什么样、放在哪、
       怎么持久化全部由宿主决定。没有设置项的插件留空即可。 */

    int32_t (SWIZU_CALL *settingCount)(void);
    void (SWIZU_CALL *settingSpec)(int32_t index, SwizuSettingSpec *out);

    /*! 某个设置被用户改动后调用，插件据此重建内部状态（清缓存、重载等） */
    void (SWIZU_CALL *onSettingChanged)(const char *key, SwizuHost *host);

    /* ---- 属性窗口 ----

       这个文件在属性窗口里该显示哪些附加信息。按希望的顺序填进 out，
       宿主原样铺开，不增删、不重排、不翻译。

       哪些项适用只有插件自己知道：有损格式没有位深，合成格式没有码率，
       容器里未必为音频单独记录尺寸。不适用的项直接别放进列表，
       不要塞一个「未知」占位——那只是噪声。

       封面、标题、文件大小、文件路径由宿主提供，这里不必重复。
       可以为 NULL，等同于没有附加信息。 */
    int (SWIZU_CALL *properties)(const char *pathUtf8, SwizuProperties *out);
} SwizuFormatPlugin;

/* 动态插件必须导出的入口；内置格式直接以静态实例登记，不需要它。 */
SWIZU_EXPORT SwizuFormatPlugin *SWIZU_CALL swizu_plugin_entry(void);

#ifdef __cplusplus
}
#endif

#endif /* SWIZU_FORMAT_PLUGIN_H */
