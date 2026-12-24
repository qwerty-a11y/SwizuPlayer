pragma Singleton
import QtQuick
import QtQuick.Controls

/*! 全局设计令牌 —— 深浅两套色板，由 themeMode 切换 */
QtObject {
    id: constants

    /*! 无缝播放策略。数值必须与 C++ 端 EngineConfig::GaplessMode 保持一致 */
    enum GaplessMode {
        Off = 0,          // 关闭
        Preload = 1,      // 预载，按原始规格播放
        UnifyFormat = 2   // 预载并强制统一采样率/位深/声道
    }

    /*! 目标声道数 */
    enum ChannelMode {
        Follow = 0,       // 跟随源文件/设备
        Mono = 1,
        Stereo = 2
    }

    /*! 音乐库的分类维度。数值必须与 AppController::LibraryGroup 保持一致 */
    enum LibraryGroup {
        None = 0,         // 平铺全部曲目
        Artist = 1,
        Album = 2,
        Folder = 3
    }

    /* ── 主题 ───────────────────────────────────
       只有「预设的前景色/背景色」是原始输入；下面所有界面颜色都由这一对颜色
       用混色、提亮、压暗、旋转色相等方式推导。自定义主题直接把用户选的前景/
       背景色作为输入，不再有哪一层界面自己写死颜色。 */
    property int themeMode: 0                       // 0 深色 / 1 浅色 / 2 跟随系统 / 3 自定义

    readonly property color presetDarkBackground: "#0A0A0A"
    readonly property color presetDarkForeground: "#0B92DB"
    readonly property color presetLightBackground: "#F2F4FA"
    readonly property color presetLightForeground: "#0A7CC4"

    property color customBackgroundColor: presetDarkBackground
    property color customForegroundColor: presetDarkForeground
    property string customBackgroundImage: ""
    /*! 毛玻璃开关。无底图时作用于窗口背后的桌面/其它窗口；有底图时作用于
        侧栏、卡片、播放条和弹层，让它们各自模糊身后的底图。 */
    property bool customFrostedEnabled: false
    /*! 模糊半径只属于毛玻璃；0～160 px。超过 48 px 后改用 MultiEffect 的
        blurMultiplier 扩展半径，纹理采样次数不再随半径增长，自动切到低开销路径。 */
    readonly property int customBackgroundBlurMax: 160
    readonly property int customBackgroundBlurQualityMax: 48
    property real customBackgroundBlur: 0
    /*! 底图强度（有底图）或窗口整体不透明度（无底图的毛玻璃），0～1。 */
    property real customBackgroundOpacity: 1.0

    /*! 主题切换期间临时关掉颜色过渡。
        否则正在高亮的元素会从旧主题色渐变到新主题色，
        过渡途中看到的是另一套配色。 */
    property bool suppressColorAnimation: false

    /*! 取同一颜色的全透明版本。
        ColorAnimation 从 "transparent"（黑色全透明）渐变到浅色时，
        中间帧是半透明黑，叠在浅底上会变成明显的灰色。 */
    function transparentOf(c) {
        return Qt.rgba(c.r, c.g, c.b, 0);
    }

    function switchTheme(mode) {
        suppressColorAnimation = true;
        themeMode = mode;
        Qt.callLater(function() { suppressColorAnimation = false; });
    }

    readonly property bool systemDark: Application.styleHints.colorScheme === Qt.Dark
    readonly property bool presetDark: themeMode === 0 ? true
                                      : themeMode === 1 ? false
                                      : systemDark
    readonly property bool dark: themeMode === 3
                                 ? luminance(customBackgroundColor) < 0.45
                                 : presetDark

    /* ── 颜色推导工具 ─────────────────────────── */
    function clamp01(v) { return Math.max(0, Math.min(1, v)); }
    /*! 无底图玻璃表面的 alpha：滑块变低时回到保底玻璃下限而不是消失；下限需兼顾
        深色墨/浅色墨在任意背后画面上的对比度。滑块接近 100% 时平滑升向实色，
        避免在 99%→100% 突然跳成完全实色。 */
    function frostedSurfaceAlpha(minimum) {
        var p = clamp01(customBackgroundOpacity);
        return minimum + (1 - minimum) * p * p * p;
    }

    /*! 统一的表面玻璃着色入口。不论透明来自 DWM 还是任意背景图，前景都可能落在
        任意明暗上，因此都使用同一组不可低于的玻璃下限；有底图时固定使用该下限，
        DWM 透明模式则随背景不透明度平滑升向实色。普通主题保持实色。 */
    function glassSurface(solid, minimum) {
        if (frostedWindowClear)
            return withAlpha(solid, frostedSurfaceAlpha(minimum));
        if (hasCustomBackdrop)
            return withAlpha(solid, minimum);
        return solid;
    }

    function withAlpha(c, a) {
        return Qt.rgba(clamp01(c.r), clamp01(c.g), clamp01(c.b), clamp01(a));
    }

    function mix(a, b, t) {
        var k = clamp01(t);
        return Qt.rgba(clamp01(a.r + (b.r - a.r) * k),
                       clamp01(a.g + (b.g - a.g) * k),
                       clamp01(a.b + (b.b - a.b) * k), 1);
    }

    function shade(c, factor) {
        return Qt.rgba(clamp01(c.r * factor), clamp01(c.g * factor), clamp01(c.b * factor), 1);
    }

    function rgbToHsv(c) {
        var r = c.r, g = c.g, b = c.b;
        var max = Math.max(r, g, b), min = Math.min(r, g, b), d = max - min;
        var h = 0;
        if (d > 0.00001) {
            if (max === r)
                h = 60 * (((g - b) / d) % 6);
            else if (max === g)
                h = 60 * ((b - r) / d + 2);
            else
                h = 60 * ((r - g) / d + 4);
        }
        if (h < 0)
            h += 360;
        return { h: h, s: max <= 0.00001 ? 0 : d / max, v: max };
    }

    function rgbFromHsv(hue, sat, val, alpha) {
        var h = ((hue % 360) + 360) % 360;
        var s = clamp01(sat), v = clamp01(val);
        var c = v * s;
        var x = c * (1 - Math.abs(((h / 60) % 2) - 1));
        var m = v - c;
        var r = 0, g = 0, b = 0;
        if (h < 60)       { r = c; g = x; b = 0; }
        else if (h < 120) { r = x; g = c; b = 0; }
        else if (h < 180) { r = 0; g = c; b = x; }
        else if (h < 240) { r = 0; g = x; b = c; }
        else if (h < 300) { r = x; g = 0; b = c; }
        else              { r = c; g = 0; b = x; }
        return Qt.rgba(clamp01(r + m), clamp01(g + m), clamp01(b + m),
                       alpha === undefined ? 1 : clamp01(alpha));
    }

    /*! 在 RGB 空间向白线性提亮，用于由底色推导的中性表面与文字墨色。
        不走 HSV：近黑颜色的饱和度 S=(max-min)/max 会被极小的分母放大，
        #000001 直接按 HSV 提亮会得到鲜艳的蓝色文字，而 #000000 是中性白。
        RGB 线性提亮只按各通道实际增量抬升，一两个最低位的色差不会被放大。 */
    function lift(c, amount) {
        var k = clamp01(amount);
        return Qt.rgba(clamp01(c.r + (1 - c.r) * k),
                       clamp01(c.g + (1 - c.g) * k),
                       clamp01(c.b + (1 - c.b) * k), 1);
    }

    function brighten(c, amount) {
        var hsv = rgbToHsv(c);
        var k = clamp01(amount);
        return rgbFromHsv(hsv.h, hsv.s * (1 - k * 0.5), hsv.v + (1 - hsv.v) * k, 1);
    }

    function luminance(c) {
        return 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b;
    }

    function rotateHue(c, degrees) {
        var hsv = rgbToHsv(c);
        return rgbFromHsv(hsv.h + degrees, hsv.s, hsv.v, 1);
    }

    /* ── 基准尺寸 ─────────────────────────────── */
    readonly property int width: 1440
    readonly property int height: 900
    readonly property int minimumWidth: 1040
    readonly property int minimumHeight: 660

    property string relativeFontDirectory: "fonts"

    /*! 封面缺失时的占位图。

        走取图器而不是直接引 qrc 原图：占位图要按控件实际尺寸等比缩放，
        直接引原图会被 QML 硬拉进目标矩形——方形图落到宽扁的歌单卡片上
        就被横向撑开了。取图器那边对空哈希就是「给占位图并缩放到请求尺寸」。 */
    readonly property string coverPlaceholder: "image://swizu-cover/"

    /* ── 派生色板 ───────────────────────────────
       两个输入：前景色＝强调色本身，背景色＝底面。界面文字不取前景色，而是由
       背景明暗推导出高对比墨色；表面由背景向亮/暗处提面，次级文本由墨色向背景
       逐级混淡；辅助色、警告色、描边与遮罩都由强调色和底色继续推导。 */
    readonly property color backgroundSource: themeMode === 3
                                              ? customBackgroundColor
                                              : (presetDark ? presetDarkBackground : presetLightBackground)
    readonly property color foregroundSource: themeMode === 3
                                              ? customForegroundColor
                                              : (presetDark ? presetDarkForeground : presetLightForeground)

    readonly property color bgBase: backgroundSource
    readonly property color bgDeep: dark ? shade(bgBase, 0.55) : shade(bgBase, 0.955)

    readonly property color sidebarSolid: dark ? lift(bgBase, 0.025)
                                               : mix(bgBase, brighten(bgBase, 1), 0.55)
    readonly property color surfaceSolid: dark ? lift(bgBase, 0.055)
                                               : mix(bgBase, brighten(bgBase, 1), 0.72)
    readonly property color surfaceHighSolid: dark ? lift(bgBase, 0.09) : shade(bgBase, 0.965)
    readonly property color surfaceHoverSolid: dark ? lift(bgBase, 0.13) : shade(bgBase, 0.925)

    /* 自定义背景图打开时，侧栏、卡片与播放条改为半透明，让同一张底图透出来；
       透明度只作用在颜色 alpha 上，不改任何文字或强调色。 */
    readonly property bool hasCustomBackdrop: themeMode === 3 && customBackgroundImage.length > 0
    /* 有底图 + 毛玻璃：窗口保持不透明，全窗底图做一次模糊，各表面只保留统一半透明底色。 */
    readonly property bool frostedSurfaceActive: themeMode === 3 && customFrostedEnabled && hasCustomBackdrop
    /* 无底图毛玻璃依赖窗口系统/合成器提供背后模糊；不支持的桌面上关闭透明窗口路径，
       避免得到一个没有模糊的纯透明窗口。 */
    readonly property bool nativeBlurAvailable: (typeof Platform !== "undefined")
                                                && Platform !== null && Platform.blurAvailable === true
    /* 无底图 + DWM 毛玻璃：只有最底层背景底色跟随不透明度且可到 0%；侧栏、卡片、
       播放栏固定保留最低透明度，不随背景滑到 0 而消失；文字/图片始终不透明。
       不透明度到 100% 时退回普通不透明窗口，所以这里只覆盖小于 100% 的区间。 */
    readonly property bool frostedWindowClear: themeMode === 3 && customFrostedEnabled
                                               && !hasCustomBackdrop && customBackgroundOpacity < 0.999
                                               && nativeBlurAvailable
    readonly property color sidebar: glassSurface(sidebarSolid, dark ? 0.60 : 0.62)
    /* 底部播放栏是另一块独立的玻璃边栏：比左侧栏更实一些，用来区分上下层次。 */
    readonly property color playerBar: glassSurface(surfaceSolid, dark ? 0.70 : 0.72)
    readonly property color surface: glassSurface(surfaceSolid, dark ? 0.66 : 0.68)
    readonly property color surfaceHigh: glassSurface(surfaceHighSolid, dark ? 0.62 : 0.64)
    readonly property color surfaceHover: glassSurface(surfaceHoverSolid, dark ? 0.74 : 0.76)
    /* 按钮、分段指示器、滑块旋钮等交互控件永远使用实色令牌，不参与玻璃透明；
       只有大卡片、遮罩面板与边栏才使用会透出背景的 surface*。 */
    readonly property bool solidControls: hasCustomBackdrop || frostedWindowClear
    readonly property color control: solidControls ? surfaceSolid : surface
    readonly property color controlHigh: solidControls ? surfaceHighSolid : surfaceHigh
    readonly property color controlHover: solidControls ? surfaceHoverSolid : surfaceHover
    /* 交互控件（按钮、输入框、下拉框、导航选中/悬停）的中性玻璃底色。
       自定义底图或透明玻璃模式下不再用由底色压暗的实色，改用干净的半透明白色叠层；
       其他主题沿用 controlHigh / controlHover / surface，行为不变。 */
    readonly property bool glassControls: hasCustomBackdrop || frostedWindowClear
    readonly property color glassFill: glassControls
                                         ? (dark ? Qt.rgba(1, 1, 1, 0.085) : Qt.rgba(1, 1, 1, 0.55))
                                         : controlHigh
    readonly property color glassFillHover: glassControls
                                            ? (dark ? Qt.rgba(1, 1, 1, 0.15) : Qt.rgba(1, 1, 1, 0.74))
                                            : controlHover
    readonly property color glassHover: glassControls
                                        ? (dark ? Qt.rgba(1, 1, 1, 0.07) : Qt.rgba(1, 1, 1, 0.28))
                                        : controlHover
    readonly property color glassSelected: glassControls
                                           ? (dark ? Qt.rgba(1, 1, 1, 0.12) : Qt.rgba(1, 1, 1, 0.48))
                                           : controlHigh
    /* 原生窗口模糊状态键：底色、开关、透明度和半径变化时通知原生后端更新。 */
    readonly property string nativeEffectKey: [themeMode, customFrostedEnabled, hasCustomBackdrop,
                                                customBackgroundOpacity, customBackgroundBlur,
                                                customBackgroundColor.toString()].join("|")

    readonly property color line: dark ? lift(bgBase, 0.14) : shade(bgBase, 0.88)
    readonly property color lineSoft: dark ? lift(bgBase, 0.075) : shade(bgBase, 0.96)

    /* 文字不跟强调色走：从背景明暗生成高对比墨色，再逐级混向背景。 */
    readonly property color ink: dark ? lift(bgBase, 0.94) : shade(bgBase, 0.075)
    readonly property color inkSoft: mix(ink, bgBase, dark ? 0.16 : 0.20)
    readonly property color inkMuted: mix(ink, bgBase, dark ? 0.38 : 0.32)
    readonly property color inkFaint: mix(ink, bgBase, dark ? 0.66 : 0.55)

    /* 前景色就是强调色；色相用于派生辅助色与警告色，接近无彩色时回退到背景色相。 */
    readonly property real accentHue: {
        var f = rgbToHsv(foregroundSource);
        var b = rgbToHsv(backgroundSource);
        if (f.s >= 0.06)
            return f.h;
        if (b.s >= 0.06)
            return b.h;
        return 210;
    }
    readonly property color accent: foregroundSource
    readonly property color accentHover: brighten(accent, dark ? 0.26 : 0.20)
    readonly property color accentAlt: rgbFromHsv(accentHue - 45, 0.74, dark ? 0.74 : 0.64)
    readonly property color accentSoft: mix(bgBase, accent, dark ? 0.20 : 0.16)

    readonly property real dangerHue: (accentHue + 144) % 360
    readonly property color danger: rgbFromHsv(dangerHue, 0.74, dark ? 0.86 : 0.76)
    readonly property color dangerHover: shade(danger, 0.84)
    readonly property color dangerSoft: mix(bgBase, danger, dark ? 0.22 : 0.14)
    /* 实底上的文字与图标不再借用前景色：在由背景推导的亮/暗墨色中按底色亮度
       自动挑选对比更高的一个。 */
    readonly property color contrastLight: mix(bgBase, ink, luminance(ink) >= luminance(bgBase) ? 1 : 0)
    readonly property color contrastDark: mix(bgBase, ink, luminance(ink) <= luminance(bgBase) ? 1 : 0)
    readonly property color accentInk: mix(contrastLight, contrastDark, luminance(accent) > 0.55 ? 1 : 0)
    readonly property color dangerInkOn: mix(contrastLight, contrastDark, luminance(danger) > 0.55 ? 1 : 0)
    readonly property color dangerInk: mix(danger, dangerInkOn, 0.45)

    /* 遮罩、描边、图片叠层同样从背景/前景推导，不另写黑色或白色。 */
    readonly property color scrim: withAlpha(shade(backgroundSource, 0.06), dark ? 0.72 : 0.68)
    readonly property color scrimSoft: withAlpha(shade(backgroundSource, 0.06), 0.60)
    readonly property color scrimLight: withAlpha(shade(backgroundSource, 0.06), 0.40)
    readonly property color mediaTint: withAlpha(bgBase, dark ? 0.78 : 0.82)
    readonly property color maskColor: withAlpha(contrastLight, 1.0)
    readonly property color badgeBg: withAlpha(shade(backgroundSource, dark ? 0.35 : 0.12), dark ? 0.42 : 0.62)

    /* ── 桌面歌词浮层 chrome ─────────────────────
       工具条、舞台悬停底与内嵌设置面板悬浮在任意桌面和全局主题之上，不参与上面的
       颜色推导：固定为半透明黑底 + 中性白/灰前景，选中态只用明度区分，不引入
       强调色或彩色前景。歌词正文仍是独立的用户配色。 */
    readonly property color lyricsChromeBg: Qt.rgba(0, 0, 0, 0.78)
    readonly property color lyricsStageBackdrop: Qt.rgba(0, 0, 0, 0.56)
    readonly property color lyricsChromeWell: Qt.rgba(0, 0, 0, 0.34)
    readonly property color lyricsChromePreview: Qt.rgba(0, 0, 0, 0.42)
    readonly property color lyricsChromeInk: Qt.rgba(1, 1, 1, 0.92)
    readonly property color lyricsChromeInkSoft: Qt.rgba(1, 1, 1, 0.68)
    readonly property color lyricsChromeInkMuted: Qt.rgba(1, 1, 1, 0.46)
    readonly property color lyricsChromeInkFaint: Qt.rgba(1, 1, 1, 0.26)
    readonly property color lyricsChromePrimary: Qt.rgba(1, 1, 1, 0.96)
    readonly property color lyricsChromePrimaryHover: Qt.rgba(1, 1, 1, 0.99)
    readonly property color lyricsChromePrimaryInk: Qt.rgba(0.07, 0.07, 0.07, 0.96)
    readonly property color lyricsChromeInvalid: Qt.rgba(1, 0.62, 0.62, 0.92)
    /* 歌词字形描边阴影只是固定黑影，不随主题着色。 */
    readonly property color textShadowStrong: Qt.rgba(0, 0, 0, 0.85)
    readonly property color textShadowSoft: Qt.rgba(0, 0, 0, 0.70)

    /* 歌词取色板的彩色色块全部由强调色色相旋转得到，首项是亮色对比色。 */
    readonly property var lyricColorPresets: [
        contrastLight,
        rgbFromHsv(accentHue, 0.78, 0.98),
        rgbFromHsv(accentHue + 198, 0.70, 0.98),
        rgbFromHsv(accentHue + 120, 0.62, 0.98),
        rgbFromHsv(accentHue - 90, 0.64, 0.94),
        rgbFromHsv(accentHue + 175, 0.78, 0.98)
    ]

    /* ── 结构尺寸 ─────────────────────────────── */
    readonly property int sidebarWidth: 252
    readonly property int playerHeight: 96
    readonly property int pagePadding: 32
    readonly property int gap: 16
    readonly property int radiusS: 6
    readonly property int radiusM: 10
    readonly property int radiusL: 16

    /* ── 字号 ─────────────────────────────────── */
    readonly property int fsH1: 30
    readonly property int fsH2: 22
    readonly property int fsH3: 15
    /*! 歌词正文：比正文大一档，隔着房间看也认得出来 */
    readonly property int fsLyric: 17
    readonly property int fsBody: 14
    readonly property int fsSmall: 12
    readonly property int fsTiny: 11

    /*! 歌词区滚轮一格走的像素。默认的三行约 120 px，读歌词偏慢 */
    readonly property int lyricWheelStep: 170

    readonly property string fontFamily: {
        if (Qt.platform.os !== "linux")
            return "Microsoft YaHei UI";
        const families = Qt.fontFamilies();
        const preferred = ["Noto Sans CJK SC", "Noto Sans SC", "Source Han Sans SC",
                           "Source Han Sans CN", "WenQuanYi Micro Hei", "WenQuanYi Zen Hei"];
        for (let i = 0; i < preferred.length; ++i) {
            if (families.indexOf(preferred[i]) >= 0)
                return preferred[i];
        }
        return Qt.application.font.family;
    }

}
