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
        Folder = 3,
        Adjusted = 4      // 只列出调过均衡的曲目
    }

    /* ── 主题 ─────────────────────────────────── */
    property int themeMode: 0                       // 0 深色 / 1 浅色 / 2 跟随系统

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
    readonly property bool dark: themeMode === 0 ? true
                                : themeMode === 1 ? false
                                : systemDark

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

    /* ── 色板 · 深色 / 浅色 ───────────────────── */
    readonly property color bgBase: dark ? "#0A0A0A" : "#F2F4FA"
    readonly property color bgDeep: dark ? "#050505" : "#E6EBF4"
    readonly property color sidebar: dark ? "#0F0F0F" : "#FFFFFF"
    readonly property color surface: dark ? "#161616" : "#FFFFFF"
    readonly property color surfaceHigh: dark ? "#1F1F1F" : "#EEF2F9"
    readonly property color surfaceHover: dark ? "#282828" : "#E2E8F3"
    readonly property color line: dark ? "#2C2C2C" : "#DCE3EF"
    readonly property color lineSoft: dark ? "#1C1C1C" : "#E9EEF7"

    readonly property color ink: dark ? "#F4F4F5" : "#131A26"
    readonly property color inkMuted: dark ? "#9A9A9E" : "#5A6680"
    readonly property color inkFaint: dark ? "#626266" : "#94A0B8"

    /* 强调色与语义色两套主题共用同一值，只有承载它们的底色随主题变化 */
    readonly property color accent: "#0B92DB"
    readonly property color accentHover: "#0EA5E9"
    readonly property color accentAlt: "#0D9488"
    readonly property color accentSoft: dark ? "#0E2A3D" : "#E0F2FE"
    readonly property color danger: "#F43F5E"

    /* 封面/缩略图上的叠加层，两套主题都用深色以压得住彩色 */
    readonly property color badgeBg: dark ? "#66000000" : "#990B1A24"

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

    readonly property string fontFamily: "Microsoft YaHei UI"

}