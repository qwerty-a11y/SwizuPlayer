import QtQuick
import QtQuick.Window
import SwizuPlayer

/*! 桌面歌词：独立于主窗口的置顶透明浮窗。

    只使用 LRC 的整行时间轴：当前句用「当前句颜色」加粗放大，下一句用「下一句颜色」
    缩小淡显，不做逐字染色。支持横向两行排版与纵向排版（字从上到下、列从右到左）。
    字体、当前句/下一句各自的字号与颜色、排版方向、透明度和是否显示下一句均可调整并持久化。
    歌词显示在独立舞台里：未锁定且悬停/打开面板时舞台铺半透明黑底并显示工具条；
    按住空白处拖动窗口，拖四边或四角改舞台尺寸（横纵各自持久化，可恢复默认）；
    锁定后鼠标穿透。 */
Window {
    id: root
    objectName: "desktopLyricsWindow"
    title: "Swizu 桌面歌词"

    /* 挂接 layer-shell 必须在首次显示之前完成；windowMapped 在组件完成并尝试挂接后置 true。 */
    visible: DesktopLyrics.enabled && root.windowMapped
    color: "transparent"
    /* 独立顶层窗口，不跟随主窗口最小化；Qt.Tool 不占任务栏，也不出现在切换列表。
       平时用 WindowDoesNotAcceptFocus，点工具条不抢主窗口输入焦点；设置面板打开
       期间撤掉该标志并激活本窗，这样面板取色器可接收键盘输入，且窗口失活即可
       判断用户在桌面任意位置点了面板之外。WindowTransparentForInput 让锁定状态
       下的鼠标事件穿透到下层窗口。 */
    transientParent: null
    flags: root.layerShellActive
           ? (Qt.FramelessWindowHint
              | (root.settingsOpen ? 0 : Qt.WindowDoesNotAcceptFocus)
              | (root.locked ? Qt.WindowTransparentForInput : 0))
           : (Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint
              | (root.settingsOpen ? 0 : Qt.WindowDoesNotAcceptFocus)
              | (root.locked ? Qt.WindowTransparentForInput : 0))

    readonly property bool locked: DesktopLyrics.locked
    readonly property bool verticalMode: DesktopLyrics.verticalLayout
    readonly property int currentFontSize: DesktopLyrics.currentFontSize
    readonly property int nextFontSize: DesktopLyrics.nextFontSize
    /* 与 DesktopLyricsService 的取值范围保持一致。 */
    readonly property int minCurrentFontSize: 24
    readonly property int minNextFontSize: 14
    readonly property int maxFontSize: 96
    /* 用户没自选过歌词颜色时（服务端 alpha=0 哨兵），跟随主题推导：
       当前句取强调色的悬停亮阶，下一句取由背景推导的亮色墨色。 */
    readonly property color currentColor: DesktopLyrics.currentColor.a > 0.001
                                          ? DesktopLyrics.currentColor : Constants.accentHover
    readonly property color nextColor: DesktopLyrics.nextColor.a > 0.001
                                       ? DesktopLyrics.nextColor : Constants.contrastLight
    readonly property string lyricFontFamily: DesktopLyrics.fontFamily.length > 0
                                              ? DesktopLyrics.fontFamily : Constants.fontFamily
    readonly property real textOpacity: DesktopLyrics.opacity
    readonly property bool showNextLine: DesktopLyrics.showNextLine

    /* 工具条收在歌词舞台内部顶端靠右：Inset 是上/右留白，Gap 是工具条与
       歌词内容区之间的间隔。这段头部高度始终保留，悬停显隐工具条时歌词不跳。 */
    readonly property real toolbarInset: 8
    readonly property real toolbarGap: 6
    readonly property real toolbarHeight: 34
    readonly property real settingsPanelWidth: 520
    readonly property real settingsGap: 8
    readonly property real resizeMargin: 6
    readonly property real stageHeaderHeight: root.toolbarInset + root.toolbarHeight + root.toolbarGap
    readonly property int panelPadV: 14
    readonly property var lyricColorPresets: Constants.lyricColorPresets

    /* ── 歌词舞台与窗口尺寸 ───────────────────────────────────
       歌词显示区（舞台）是窗口顶部一块独立于逐句内容的矩形：换句、换行不再
       改变窗口大小。未拖过尺寸时，默认舞台随当前字号按比例伸缩——横排约
       5:1 宽幅，纵排约 0.56:1 竖幅，并受屏幕可用区域约束；一旦拖拽边缘调过
       尺寸就固定下来并按横/纵分别持久化，之后字号变化也不动它。
       工具条收在舞台内部右上角；设置面板挂在舞台下方，打开面板只把窗口向下、
       必要时向两侧撑开，舞台本身和它的底部中心锚点保持不动。 */
    readonly property real settingsOpenWidth: root.settingsPanelWidth + 24
    readonly property real minStageWidth: Math.max(240, Math.ceil(toolbarRow.implicitWidth) + 36)
    readonly property real minStageHeight: root.verticalMode ? 200 : 110
    readonly property int largestFontSize: Math.max(root.currentFontSize, root.nextFontSize)
    /* 默认尺寸随当前字号成比例伸缩：横排约 5:1 宽幅，高度容纳当前句与下一句
      两行并留上下呼吸；纵排约 0.56:1 竖幅，高度随字号增长并在屏幕内封顶。
       没有拖过尺寸时改字号，舞台围绕底部锚点伸缩，设置面板位置不动，工具条
       贴着舞台顶边一起伸缩。 */
    readonly property real horizontalDefaultHeight: Math.max(root.minStageHeight,
                                                             Math.round(root.currentFontSize * 1.6 + root.nextFontSize * 1.15 + 48))
    readonly property real horizontalDefaultWidth: Math.round(Math.max(root.minStageWidth,
                                    Math.min(960, Screen.desktopAvailableWidth - 80, root.horizontalDefaultHeight * 5)))
    readonly property real verticalDefaultHeight: Math.max(320,
                                                           Math.min(560, Math.round(Screen.desktopAvailableHeight * 0.54),
                                                                    Math.round(root.largestFontSize * 13 + 80)))
    readonly property real verticalDefaultWidth: Math.round(Math.max(root.minStageWidth, root.verticalDefaultHeight * 0.56))
    readonly property real defaultStageWidth: Math.max(root.minStageWidth,
                                                       root.verticalMode ? root.verticalDefaultWidth : root.horizontalDefaultWidth)
    readonly property real defaultStageHeight: root.verticalMode ? root.verticalDefaultHeight : root.horizontalDefaultHeight
    property bool sizeCustomized: false
    property real customStageWidth: 0
    property real customStageHeight: 0
    readonly property real stageWidth: root.sizeCustomized ? root.customStageWidth : root.defaultStageWidth
    readonly property real stageHeight: root.sizeCustomized ? root.customStageHeight : root.defaultStageHeight
    /* 工具条已经在舞台内部，不再占外框高度。只有设置面板打开时外框才向下
       长出面板、并在舞台比面板窄时向两侧对称撑开。 */
    readonly property real chromeBelow: (root.locked ? 0
                                                      : (root.settingsOpen ? root.settingsGap + settingsPanel.height : 0))
    readonly property real outerWidth: Math.max(root.stageWidth, root.settingsOpen ? root.settingsOpenWidth : 0)
    readonly property real outerHeight: root.stageHeight + root.chromeBelow
    readonly property real stageLeft: Math.round((root.width - root.stageWidth) / 2)
    /* 歌词内容只排在舞台头部（工具条预留区）下方，底边留 stageInsetV。 */
    readonly property real hPad: Math.max(20, Math.round(root.stageWidth * 0.04))
    readonly property real stageInsetV: Math.max(8, Math.min(20, Math.round(root.stageHeight * 0.05)))
    readonly property real stageContentHeight: Math.max(1, root.stageHeight - root.stageHeaderHeight - root.stageInsetV)
    width: 720
    height: 200
    minimumWidth: root.settingsOpen ? Math.max(root.minStageWidth, root.settingsOpenWidth) : root.minStageWidth
    minimumHeight: root.minStageHeight + root.chromeBelow

    property var lines: []
    property bool geometryReady: false
    /* layer-shell 模式：合成器按锚点 + 输出相对边距摆放窗口，不读写屏幕绝对坐标。 */
    property bool windowMapped: false
    property bool layerShellActive: false
    readonly property bool waylandPlatform: (typeof Platform !== "undefined")
                                            && Platform !== null && Platform.isWayland === true
    property real layerMarginLeft: 0
    property real layerMarginTop: 0
    property real layerGrabLocalX: 0
    property real layerGrabLocalY: 0
    property real layerDragLocalX: 0
    property real layerDragLocalY: 0
    property bool layerDragHasMoved: false
    /* 位置锚点：歌词舞台的底部中心。切换横纵排版、打开设置面板、恢复默认尺寸
       或重置屏幕约束时窗口围绕它伸缩；换句不改舞台尺寸，调字号只在尚未自定
       尺寸时按默认规则伸缩舞台。 */
    property real lyricsAnchorX: 0
    property real lyricsAnchorY: 0
    /* 只有用户按住空白处拖动窗口时才从实际 x/y 反推锚点；程序改写尺寸/位置
       产生的坐标变化（包括原生窗口延迟回报的）一律不回头改锚点，避免累积漂移。 */
    property bool draggingByUser: false
    /* 边缘缩放由 pointer 自己驱动（不交给 startSystemResize/startSystemMove），
       避免无边框工具窗在 Windows 上被系统缩放路径或搬窗逻辑抢走。 */
    property bool resizingByUser: false
    property bool resizeDirty: false
    property int hoveredResizeEdges: 0
    property int activeResizeEdges: 0
    property real resizeStartPointerX: 0
    property real resizeStartPointerY: 0
    property real resizeStartX: 0
    property real resizeStartY: 0
    property real resizeStartWidth: 0
    property real resizeStartHeight: 0
    property string hoveredButton: ""
    property string pressedButton: ""
    property bool settingsOpen: false
    property string hoveredControl: ""
    property string pressedControl: ""
    property bool sliderDragging: false
    readonly property bool colorPickerOpen: currentColorField.popupVisible || nextColorField.popupVisible
    /* ── 自定义字体选择器（内嵌在设置面板里，不弹系统原生对话框） ── */
    property bool fontPickerOpen: false
    property bool fontScrollDragging: false
    property var fontFamilies: []
    property int fontSelectedIndex: 0
    property int fontFirstVisible: 0
    readonly property int fontRowHeight: 34
    readonly property int fontVisibleRows: 7
    readonly property real fontListWidth: 326
    readonly property real fontPreviewWidth: 150
    readonly property real fontListHeight: root.fontRowHeight * root.fontVisibleRows
    readonly property int fontMaxFirstIndex: Math.max(0, root.fontFamilies.length - root.fontVisibleRows)
    readonly property string fontCandidate: (root.fontSelectedIndex >= 0 && root.fontSelectedIndex < root.fontFamilies.length)
                                              ? String(root.fontFamilies[root.fontSelectedIndex]) : ""
    readonly property string activeLyricFontFamily: (root.fontPickerOpen && root.fontCandidate.length > 0)
                                                     ? root.fontCandidate : root.lyricFontFamily
    readonly property real fontScrollThumbHeight: root.fontMaxFirstIndex <= 0
                                                  ? root.fontListHeight - 8
                                                  : Math.max(28, (root.fontListHeight - 8) * root.fontVisibleRows
                                                              / Math.max(1, root.fontFamilies.length))
    readonly property var visibleFonts: {
        var out = [];
        var start = root.fontFirstVisible;
        var end = Math.min(root.fontFamilies.length, start + root.fontVisibleRows);
        for (var i = start; i < end; ++i)
            out.push({ name: String(root.fontFamilies[i]), index: i });
        return out;
    }

    readonly property bool hasTrack: Player.sourceFile.length > 0
    readonly property bool timed: lines.length > 0 && lines[0].time >= 0
    readonly property int currentIndex: Lyrics.currentIndex
    readonly property bool hint: lines.length === 0
    /* 时间轴还没走到首句（前奏、开头或回退到首句之前）时，当前句位置没有可高亮的
       歌词：主位用音符占位，首句退到下一句位按「下一句颜色」预告。占位符沿用
       当前句的配色，这样前奏里调「当前句颜色」也能立刻看到效果。 */
    readonly property string pendingText: "♪"
    readonly property bool waitingFirstLine: root.timed && root.currentIndex < 0

    readonly property string primaryText: {
        if (root.lines.length === 0)
            return root.hasTrack ? "暂无歌词" : "未在播放";
        if (!root.timed)
            return root.lineText(0);
        if (root.waitingFirstLine)
            return root.pendingText;
        return root.lineText(root.currentIndex);
    }
    readonly property string secondaryText: {
        if (!root.showNextLine || root.lines.length === 0)
            return "";
        if (!root.timed)
            return root.lineText(1);
        if (root.waitingFirstLine)
            return root.lineText(0);
        return root.lineText(root.currentIndex + 1);
    }
    readonly property int primaryPixelSize: hint ? Math.max(16, Math.round(currentFontSize * 0.6))
                                                 : currentFontSize
    readonly property int secondaryPixelSize: nextFontSize
    readonly property color primaryColor: root.hint ? Constants.contrastLight : root.currentColor
    readonly property real primaryFillOpacity: root.textOpacity
                                               * (root.hint || root.waitingFirstLine ? 0.72 : 1.0)
    readonly property int primaryWeight: root.hint || root.waitingFirstLine ? Font.Normal : Font.Bold
    readonly property bool toolbarShown: !root.locked && (pointer.containsMouse || root.settingsOpen)

    /* ── 纵向排版 ─────────────────────────────────────────────
       每列放一段文字，超过屏幕可用高度的长句自动拆成多列。
       列顺序：当前句的列在右，下一句的列排在左边（传统竖排从右向左读）。
       列内每个字占一行，行高用固定像素而不是字体的自然行距（自然行距本身
       带很大的行间留白，再乘 1.05 会显得字与字之间空得厉害）。 */
    readonly property real vLineHeightFactor: 1.08
    readonly property int vPrimaryAdvance: Math.max(1, Math.round(root.primaryPixelSize * root.vLineHeightFactor))
    readonly property int vNextAdvance: Math.max(1, Math.round(root.secondaryPixelSize * root.vLineHeightFactor))
    readonly property real vColumnGap: Math.max(8, Math.round(Math.max(root.primaryPixelSize, root.secondaryPixelSize) * 0.28))
    readonly property real vColumnWidth: Math.ceil(root.primaryPixelSize * 1.18)
    readonly property real vNextColumnWidth: Math.ceil(root.secondaryPixelSize * 1.25)
    /* 列容量由工具条头部以下的舞台可用高度决定，当前句与下一句各按自己的字号
       列内换行，保证每列都落在舞台内容区内；舞台变高逐字加长列、变矮多拆列。 */
    readonly property int vAvailableHeight: Math.max(1, Math.floor(root.stageContentHeight))
    readonly property int vPrimaryMaxChars: Math.max(1, Math.floor(root.vAvailableHeight / root.vPrimaryAdvance))
    readonly property int vNextMaxChars: Math.max(1, Math.floor(root.vAvailableHeight / root.vNextAdvance))
    readonly property var verticalColumns: {
        if (!root.verticalMode)
            return [];
        var result = [];
        var addText = function(text, isPrimary) {
            var maxChars = isPrimary ? root.vPrimaryMaxChars : root.vNextMaxChars;
            if (!text || text.length === 0)
                return;
            var paragraphs = String(text).split("\n");
            for (var p = 0; p < paragraphs.length; ++p) {
                var chars = [];
                for (var k = 0; k < paragraphs[p].length; ++k)
                    chars.push(paragraphs[p].charAt(k));
                if (chars.length === 0)
                    continue;
                for (var i = 0; i < chars.length; i += maxChars) {
                    var chunk = chars.slice(i, i + maxChars);
                    result.push({ columnText: chunk.join("\n"), primary: isPrimary });
                }
            }
        };
        addText(root.primaryText, true);
        if (root.showNextLine && root.secondaryText.length > 0)
            addText(root.secondaryText, false);
        return result;
    }

    function lineText(i) {
        if (i < 0 || i >= root.lines.length)
            return "";
        const item = root.lines[i];
        if (!item || !item.texts || item.texts.length === 0)
            return "";
        const parts = [];
        for (let k = 0; k < item.texts.length; ++k) {
            const s = String(item.texts[k]);
            if (s.length > 0)
                parts.push(s);
        }
        return parts.join("\n");
    }

    function reloadLyrics() {
        root.lines = Lyrics.lines();
    }

    /* ── 窗口位置：舞台底部中心锚点、屏幕约束与持久化 ─────────
       舞台在窗口顶部；外框多出来的宽度用于两侧对称容纳设置面板，多出来的
       高度只容纳下方的设置面板。锚点固定在屏幕坐标上：x 由外框居中反算，
       y 由舞台高度反算，所以舞台始终钉在锚点上方。 */
    function captureAnchor() {
        if (root.layerShellActive) {
            root.lyricsAnchorX = root.layerMarginLeft + root.width / 2;
            root.lyricsAnchorY = root.layerMarginTop + root.stageHeight;
            return;
        }
        /* 普通 Wayland 窗口位置由合成器管理，程序不保存任何屏幕坐标。 */
        if (root.waylandPlatform)
            return;
        root.lyricsAnchorX = root.x + root.width / 2;
        root.lyricsAnchorY = root.y + root.stageHeight;
    }

    function repositionFromAnchor() {
        if (root.layerShellActive) {
            const sw = Screen.desktopAvailableWidth > 0 ? Screen.desktopAvailableWidth : 1920;
            const sh = Screen.desktopAvailableHeight > 0 ? Screen.desktopAvailableHeight : 1080;
            const w = Math.round(root.width);
            const minX = w / 2;
            const maxX = Math.max(minX, sw - w / 2);
            const minY = root.stageHeight;
            const maxY = Math.max(minY, sh);
            root.lyricsAnchorX = Math.max(minX, Math.min(maxX, root.lyricsAnchorX));
            root.lyricsAnchorY = Math.max(minY, Math.min(maxY, root.lyricsAnchorY));
            root.layerMarginLeft = Math.round(root.lyricsAnchorX - w / 2);
            root.layerMarginTop = Math.round(root.lyricsAnchorY - root.stageHeight);
            if (typeof LyricsShell !== "undefined" && LyricsShell) {
                LyricsShell.setMargins(root.layerMarginLeft, root.layerMarginTop, 0, 0);
                LyricsShell.requestCommit();
            }
            return;
        }
        if (root.waylandPlatform)
            return;
        const nx = Math.round(root.lyricsAnchorX - root.width / 2);
        const ny = Math.round(root.lyricsAnchorY - root.stageHeight);
        const p = DesktopLyrics.clampedPosition(nx, ny, Math.round(root.width), Math.round(root.height));
        root.x = Math.round(p.x);
        root.y = Math.round(p.y);
    }

    function saveAnchor() {
        if (!root.geometryReady)
            return;
        if (root.layerShellActive) {
            DesktopLyrics.saveLayerMargins(root.layerMarginLeft, root.layerMarginTop);
            return;
        }
        if (root.waylandPlatform)
            return;
        DesktopLyrics.saveAnchor(root.lyricsAnchorX, root.lyricsAnchorY);
    }

    function tryAttachLayerShell() {
        if (typeof LyricsShell === "undefined" || !LyricsShell)
            return false;
        if (typeof Platform === "undefined" || !Platform || !Platform.layerShellAvailable) {
            if (typeof Platform !== "undefined" && Platform && Platform.isWayland
                    && Platform.layerShellUnavailableReason)
                console.info("[desktop-lyrics] layer-shell 不可用: " + Platform.layerShellUnavailableReason);
            return false;
        }
        const ok = LyricsShell.attach(root);
        if (!ok) {
            console.warn("[desktop-lyrics] layer-shell 挂接失败，回退普通窗口");
            return false;
        }
        return true;
    }

    function initLayerPosition() {
        const sw = Screen.desktopAvailableWidth > 0 ? Screen.desktopAvailableWidth : 1920;
        const sh = Screen.desktopAvailableHeight > 0 ? Screen.desktopAvailableHeight : 1080;
        let left;
        let top;
        if (DesktopLyrics.hasSavedLayerMargins()) {
            const m = DesktopLyrics.restoredLayerMargins();
            left = m.x;
            top = m.y;
        } else {
            left = (sw - Math.round(root.width)) / 2;
            top = sh * 0.72 - root.stageHeight;
        }
        root.layerMarginLeft = Math.max(0, Math.min(Math.max(0, sw - Math.round(root.width)), Math.round(left)));
        root.layerMarginTop = Math.max(0, Math.min(Math.max(0, sh - Math.round(root.height)), Math.round(top)));
        root.lyricsAnchorX = root.layerMarginLeft + root.width / 2;
        root.lyricsAnchorY = root.layerMarginTop + root.stageHeight;
        root.geometryReady = true;
        if (typeof LyricsShell !== "undefined" && LyricsShell) {
            LyricsShell.setMargins(root.layerMarginLeft, root.layerMarginTop, 0, 0);
            LyricsShell.requestCommit();
        }
    }

    function updateLayerDrag(localX, localY) {
        root.layerDragLocalX = localX;
        root.layerDragLocalY = localY;
        root.layerDragHasMoved = true;
    }

    /* 每次只处理“当前指针到抓取点的剩余距离”，并等下一帧提交边距后再处理下一次；
       不能用逐事件增量，否则还没落地的移动会被重复计入导致窗口加速乱飞。 */
    function applyLayerDragTick() {
        if (!root.layerShellActive || !root.draggingByUser || !root.layerDragHasMoved)
            return;
        root.layerDragHasMoved = false;
        const dx = root.layerDragLocalX - root.layerGrabLocalX;
        const dy = root.layerDragLocalY - root.layerGrabLocalY;
        if (Math.abs(dx) < 0.5 && Math.abs(dy) < 0.5)
            return;
        const sw = Screen.desktopAvailableWidth > 0 ? Screen.desktopAvailableWidth : 1920;
        const sh = Screen.desktopAvailableHeight > 0 ? Screen.desktopAvailableHeight : 1080;
        const w = Math.round(root.width);
        const h = Math.round(root.height);
        const left = Math.max(0, Math.min(Math.max(0, sw - w), Math.round(root.layerMarginLeft + dx)));
        const top = Math.max(0, Math.min(Math.max(0, sh - h), Math.round(root.layerMarginTop + dy)));
        root.layerMarginLeft = left;
        root.layerMarginTop = top;
        root.lyricsAnchorX = left + root.width / 2;
        root.lyricsAnchorY = top + root.stageHeight;
        if (typeof LyricsShell !== "undefined" && LyricsShell) {
            LyricsShell.setMargins(left, top, 0, 0);
            LyricsShell.requestCommit();
        }
    }

    /* 把舞台尺寸与下方 chrome 合成外框宽高。手动缩放进行中由
       performManualResize 直接写 x/y/width/height，这里不参与。 */
    function syncOuterSize() {
        if (root.resizingByUser)
            return;
        /* 直接由原始状态计算：stageWidth/stageHeight 改变时，依赖它们的 outerWidth/
           outerHeight 绑定可能还没重新求值，读缓存值会拿到上一帧的高度。 */
        const chrome = root.locked ? 0
                         : (root.settingsOpen ? root.settingsGap + settingsPanel.height : 0);
        const w = Math.round(Math.max(root.stageWidth, root.settingsOpen ? root.settingsOpenWidth : 0));
        const h = Math.round(root.stageHeight + chrome);
        if (Math.round(root.width) !== w)
            root.width = w;
        if (Math.round(root.height) !== h)
            root.height = h;
    }

    /* 从持久化偏好载入当前排版方向的尺寸：有自定义用自定义，否则用默认。 */
    function loadStageSize() {
        const vertical = root.verticalMode;
        /* 不读 minStageHeight 绑定：方向刚切换时它可能还是另一方向的值。 */
        const minHeight = vertical ? 200 : 110;
        if (DesktopLyrics.hasSavedSize(vertical)) {
            const s = DesktopLyrics.restoredSize(vertical);
            root.customStageWidth = Math.max(root.minStageWidth, Math.round(s.x));
            root.customStageHeight = Math.max(minHeight, Math.round(s.y));
            root.sizeCustomized = true;
        } else {
            root.sizeCustomized = false;
            root.customStageWidth = 0;
            root.customStageHeight = 0;
        }
        root.syncOuterSize();
    }

    function resetStageSize() {
        root.sizeCustomized = false;
        root.customStageWidth = 0;
        root.customStageHeight = 0;
        DesktopLyrics.clearSize(root.verticalMode);
        root.syncOuterSize();
    }

    function saveCustomSizeNow() {
        if (!root.sizeCustomized)
            return;
        DesktopLyrics.saveSize(root.verticalMode, Math.round(root.customStageWidth), Math.round(root.customStageHeight));
    }

    /* ── 边缘缩放：由 pointer 自己跟踪鼠标，不调用 startSystemResize ──────
       四个热区都贴着歌词舞台（文本框）本身，而不是窗口外框或工具条。按下时记下
       舞台的起始屏幕矩形与指针位置；移动时按指针增量算出新舞台矩形并固定对边，
       再由舞台尺寸反推外框：面板打开时外框可以比舞台宽/高，但舞台仍按自己的
       左右/上下边缩放并按锚点定位。 */
    function beginManualResize(edges, localX, localY) {
        root.activeResizeEdges = edges;
        root.resizeStartX = root.layerShellActive ? root.layerMarginLeft + root.stageLeft
                                                  : root.x + root.stageLeft;
        root.resizeStartY = root.layerShellActive ? root.layerMarginTop : root.y;
        root.resizeStartWidth = root.stageWidth;
        root.resizeStartHeight = root.stageHeight;
        root.resizeStartPointerX = root.layerShellActive ? root.layerMarginLeft + localX
                                                         : root.x + localX;
        root.resizeStartPointerY = root.layerShellActive ? root.layerMarginTop + localY
                                                         : root.y + localY;
        root.resizeDirty = false;
        root.resizingByUser = true;
    }

    function performManualResize(localX, localY) {
        if (!root.resizingByUser)
            return;
        const edges = root.activeResizeEdges;
        const pointerX = root.layerShellActive ? root.layerMarginLeft + localX
                                               : root.x + localX;
        const pointerY = root.layerShellActive ? root.layerMarginTop + localY
                                               : root.y + localY;
        const dx = pointerX - root.resizeStartPointerX;
        const dy = pointerY - root.resizeStartPointerY;
        const minW = Math.round(root.minStageWidth);
        const minH = Math.round(root.minStageHeight);
        let nx = root.resizeStartX;
        let ny = root.resizeStartY;
        let nw = root.resizeStartWidth;
        let nh = root.resizeStartHeight;

        if (edges & Qt.LeftEdge) {
            const rightBoundary = root.resizeStartX + root.resizeStartWidth;
            nx = Math.round(root.resizeStartX + dx);
            if (nx > rightBoundary - minW)
                nx = rightBoundary - minW;
            nw = rightBoundary - nx;
        } else if (edges & Qt.RightEdge) {
            nw = Math.max(minW, Math.round(root.resizeStartWidth + dx));
        }
        if (edges & Qt.TopEdge) {
            const bottomBoundary = root.resizeStartY + root.resizeStartHeight;
            ny = Math.round(root.resizeStartY + dy);
            if (ny > bottomBoundary - minH)
                ny = bottomBoundary - minH;
            nh = bottomBoundary - ny;
        } else if (edges & Qt.BottomEdge) {
            nh = Math.max(minH, Math.round(root.resizeStartHeight + dy));
        }

        /* nx/ny/nw/nh 是舞台的屏幕矩形；外框按舞台居中、面板向下挂在舞台底边：
           外框宽=max(舞台宽, 面板宽)，舞台水平居中；外框高=舞台高+面板区。 */
        const panelWidth = root.settingsOpen ? Math.round(root.settingsOpenWidth) : 0;
        const outerW = Math.max(nw, panelWidth);
        const outerX = Math.round(nx - Math.round((outerW - nw) / 2));
        const outerY = Math.round(ny);
        const chrome = root.locked ? 0 : (root.settingsOpen ? root.settingsGap + settingsPanel.height : 0);
        const outerH = Math.round(nh + chrome);
        if (outerX === root.x && outerY === root.y && outerW === root.width && outerH === root.height
                && nw === root.stageWidth && nh === root.stageHeight)
            return;
        /* 先记舞台尺寸，再改外框；resizingByUser 期间 onWidth/onHeightChanged
           不再把程序回写当成搬窗或重新约束。 */
        root.customStageWidth = nw;
        root.customStageHeight = nh;
        root.sizeCustomized = true;
        root.resizeDirty = true;
        root.width = outerW;
        root.height = outerH;
        if (root.layerShellActive) {
            const sw = Screen.desktopAvailableWidth > 0 ? Screen.desktopAvailableWidth : 1920;
            const sh = Screen.desktopAvailableHeight > 0 ? Screen.desktopAvailableHeight : 1080;
            const left = Math.max(0, Math.min(Math.max(0, sw - outerW), Math.round(outerX)));
            const top = Math.max(0, Math.min(Math.max(0, sh - outerH), Math.round(outerY)));
            root.layerMarginLeft = left;
            root.layerMarginTop = top;
            if (typeof LyricsShell !== "undefined" && LyricsShell) {
                LyricsShell.setMargins(left, top, 0, 0);
                LyricsShell.requestCommit();
            }
        } else {
            root.x = outerX;
            root.y = outerY;
        }
        root.captureAnchor();
        sizeSaveTimer.restart();
        savePosTimer.restart();
    }

    function finishUserResize() {
        if (!root.resizingByUser)
            return;
        root.resizingByUser = false;
        sizeSaveTimer.stop();
        if (root.resizeDirty) {
            root.customStageWidth = Math.max(root.minStageWidth, Math.round(root.customStageWidth));
            root.customStageHeight = Math.max(root.minStageHeight, Math.round(root.customStageHeight));
            root.syncOuterSize();
            root.captureAnchor();
            root.saveCustomSizeNow();
            root.saveAnchor();
        }
        root.activeResizeEdges = 0;
        root.resizeDirty = false;
        root.hoveredResizeEdges = root.visible ? root.resizeEdgesAt(pointer.mouseX, pointer.mouseY) : 0;
    }

    /* 未锁定时，热区贴着歌词舞台（文本框）的四边与四角各 6px；工具条已在
       舞台内部顶端，下边只对应舞台底边，设置面板打开时也仍拖舞台自己的边。 */
    function resizeEdgesAt(px, py) {
        if (root.locked)
            return 0;
        const m = root.resizeMargin;
        let edges = 0;
        const left = root.stageLeft;
        const right = left + root.stageWidth;
        if (px >= left - m && px <= left + m)
            edges |= Qt.LeftEdge;
        else if (px >= right - m && px <= right + m)
            edges |= Qt.RightEdge;
        if (py <= m)
            edges |= Qt.TopEdge;
        else if (py >= root.stageHeight - m && py <= root.stageHeight + m)
            edges |= Qt.BottomEdge;
        return edges;
    }

    function cursorForEdges(edges) {
        const horizontal = (edges & (Qt.LeftEdge | Qt.RightEdge)) !== 0;
        const vertical = (edges & (Qt.TopEdge | Qt.BottomEdge)) !== 0;
        if (horizontal && vertical) {
            const mainDiagonal = edges === (Qt.LeftEdge | Qt.TopEdge) || edges === (Qt.RightEdge | Qt.BottomEdge);
            return mainDiagonal ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor;
        }
        if (horizontal)
            return Qt.SizeHorCursor;
        if (vertical)
            return Qt.SizeVerCursor;
        return Qt.ArrowCursor;
    }

    /* 悬浮窗内左键按下：缩放热区 → 设置面板控件 → 面板外点击收起 → 工具条按钮 → 搬窗。 */
    function handlePointerPress(px, py, button) {
        if (button !== Qt.LeftButton)
            return;
        root.draggingByUser = false;
        dragSettleTimer.stop();
        const edges = root.resizeEdgesAt(px, py);
        root.hoveredResizeEdges = edges;
        if (edges !== 0) {
            root.pressedButton = "";
            root.hoveredButton = "";
            root.pressedControl = "";
            root.hoveredControl = "";
            /* 普通 Wayland 窗口交给合成器做原生边缘缩放；layer-shell 窗口
               合成器不提供交互缩放，走下面的手动缩放。 */
            if (root.waylandPlatform && !root.layerShellActive) {
                root.startSystemResize(edges);
                return;
            }
            root.beginManualResize(edges, px, py);
            dragSettleTimer.restart();
            return;
        }
        const control = root.panelControlAt(px, py);
        if (control.length > 0) {
            root.pressedControl = control;
            root.hoveredControl = control;
            if (control === "opacity") {
                root.sliderDragging = true;
                root.setOpacityFromX(px);
            } else if (control === "fontScroll") {
                root.fontScrollDragging = true;
                root.setFontFirstFromY(py);
            }
            return;
        }
        const hit = root.buttonAt(px, py);
        /* 点在设置面板之外：歌词舞台、面板周围留白、工具条空白都直接收起
           面板，且不再进入搬窗；工具条上的按钮仍照常执行自己的动作。 */
        if (root.settingsOpen && hit.length === 0
                && !root.insideItem(settingsPanel, px, py)) {
            root.pressedButton = "";
            root.hoveredButton = "";
                    root.setSettingsOpen(false);
                    return;
                }
                /* 字体选择器自己的空白区只吞掉点击，不拿来做搬窗手柄。 */
                if (root.fontPickerOpen && hit.length === 0)
                    return;
                root.pressedButton = hit;
        root.hoveredButton = hit;
        if (hit.length === 0) {
            /* layer-shell 没有交互移动请求，用相对输出边距跟随指针；
               其他窗口交给合成器 startSystemMove。 */
            root.draggingByUser = true;
            if (root.layerShellActive) {
                root.layerGrabLocalX = px;
                root.layerGrabLocalY = py;
                root.layerDragLocalX = px;
                root.layerDragLocalY = py;
                root.layerDragHasMoved = false;
                layerDragTimer.start();
            } else {
                root.startSystemMove();
            }
        }
    }

    function restorePosition() {
        if (root.layerShellActive) {
            root.initLayerPosition();
            return;
        }
        if (root.waylandPlatform) {
            root.geometryReady = true;
            return;
        }
        const w = Math.round(root.width);
        const h = Math.round(root.height);
        if (DesktopLyrics.hasSavedAnchor()) {
            const a = DesktopLyrics.restoredAnchor();
            root.lyricsAnchorX = a.x;
            root.lyricsAnchorY = a.y;
            root.geometryReady = true;
            root.repositionFromAnchor();
        } else {
            /* 旧版本只存过左上角，按当时的窗口尺寸恢复后换算成锚点。 */
            const p = DesktopLyrics.restoredPosition(w, h);
            root.x = Math.round(p.x);
            root.y = Math.round(p.y);
            root.geometryReady = true;
        }
        root.captureAnchor();
        DesktopLyrics.saveAnchor(root.lyricsAnchorX, root.lyricsAnchorY);
    }

    /* 屏幕拓扑/可用区域变化后重新约束，并把约束后的位置作为新锚点。 */
    function ensureOnScreen() {
        if (!root.geometryReady)
            return;
        root.repositionFromAnchor();
        root.captureAnchor();
        root.saveAnchor();
    }

    /* ── 字体选择器：列表滚动、选中与确认/取消 ─────────────── */
    function openFontPicker() {
        if (root.locked)
            return;
        const raw = Qt.fontFamilies();
        const list = [];
        for (let i = 0; i < raw.length; ++i)
            list.push(String(raw[i]));
        const current = DesktopLyrics.fontFamily.length > 0 ? DesktopLyrics.fontFamily : Constants.fontFamily;
        let index = list.indexOf(current);
        if (index < 0) {
            /* 已保存的字体可能刚从系统卸载：仍让它作为首项可预览/保留。 */
            list.unshift(current);
            index = 0;
        }
        root.fontFamilies = list;
        root.fontSelectedIndex = index;
        root.fontFirstVisible = 0;
        root.fontScrollDragging = false;
        root.sliderDragging = false;
        root.hoveredControl = "";
        root.pressedControl = "";
        root.fontPickerOpen = true;
        root.ensureFontSelectionVisible();
        root.syncOuterSize();
        Qt.callLater(root.syncOuterSize);
    }

    function closeFontPicker() {
        if (!root.fontPickerOpen)
            return;
        root.fontPickerOpen = false;
        root.fontScrollDragging = false;
        root.hoveredControl = "";
        root.pressedControl = "";
        root.syncOuterSize();
        Qt.callLater(root.syncOuterSize);
    }

    function applyFontPicker() {
        const chosen = root.fontCandidate;
        root.closeFontPicker();
        if (chosen.length > 0)
            DesktopLyrics.fontFamily = chosen;
    }

    function ensureFontSelectionVisible() {
        let first = root.fontFirstVisible;
        if (root.fontSelectedIndex < first)
            first = root.fontSelectedIndex;
        else if (root.fontSelectedIndex >= first + root.fontVisibleRows)
            first = root.fontSelectedIndex - root.fontVisibleRows + 1;
        root.fontFirstVisible = Math.max(0, Math.min(root.fontMaxFirstIndex, first));
    }

    function scrollFontRows(deltaRows) {
        root.fontFirstVisible = Math.max(0, Math.min(root.fontMaxFirstIndex,
                                                     root.fontFirstVisible + deltaRows));
    }

    function setFontFirstFromY(py) {
        if (root.fontMaxFirstIndex <= 0) {
            root.fontFirstVisible = 0;
            return;
        }
        const origin = fontScrollTrackArea.mapToItem(frame, 0, 0);
        const usable = Math.max(1, root.fontListHeight - 8 - root.fontScrollThumbHeight);
        const ratio = Math.max(0, Math.min(1, (py - origin.y - root.fontScrollThumbHeight / 2) / usable));
        root.fontFirstVisible = Math.round(ratio * root.fontMaxFirstIndex);
    }

    /* 打开 / 关闭内嵌设置面板：只改外框，舞台和锚点不动。 */
    function setSettingsOpen(open) {
        const next = open && !root.locked;
        if (root.settingsOpen === next)
            return;
        if (!next) {
            root.fontPickerOpen = false;
            root.fontScrollDragging = false;
        }
        root.settingsOpen = next;
        root.syncOuterSize();
        if (root.layerShellActive && typeof LyricsShell !== "undefined" && LyricsShell)
            LyricsShell.setKeyboardInteractive(next);
        root.hoveredControl = "";
        root.pressedControl = "";
        root.sliderDragging = false;
        /* 切换可聚焦标志会重建原生窗口：按锚点摆回。打开时主动取得激活，之后
           任意应用或桌面的点击都会让 active 变假，由 onActiveChanged 收起面板。 */
        if (root.geometryReady && root.visible)
            lockTimer.restart();
        if (next) {
            Qt.callLater(function() {
                if (root.settingsOpen && !root.locked && root.visible)
                    root.requestActivate();
            });
        }
    }

    function toggleSettings() {
        root.setSettingsOpen(!root.settingsOpen);
    }

    function sameColor(a, b) {
        return Math.abs(a.r - b.r) < 0.002 && Math.abs(a.g - b.g) < 0.002 && Math.abs(a.b - b.b) < 0.002;
    }

    function insideItem(item, px, py) {
        if (!item || !item.visible)
            return false;
        const p = item.mapToItem(frame, 0, 0);
        return px >= p.x && px <= p.x + item.width && py >= p.y && py <= p.y + item.height;
    }

    /* 内嵌设置面板的控件命中检测（控件只是视觉件，交互统一走 pointer）。 */
    function panelControlAt(px, py) {
        if (!root.settingsOpen || root.locked)
            return "";
        if (root.fontPickerOpen) {
            if (root.insideItem(fontCancelButton, px, py))
                return "fontCancel";
            if (root.insideItem(fontApplyButton, px, py))
                return "fontApply";
            if (root.fontMaxFirstIndex > 0 && root.insideItem(fontScrollTrackArea, px, py))
                return "fontScroll";
            for (let r = 0; r < root.visibleFonts.length; ++r) {
                const row = fontListRows.itemAt(r);
                if (root.insideItem(row, px, py))
                    return "fontRow" + (root.fontFirstVisible + r);
            }
            return "";
        }
        if (root.insideItem(fontButton, px, py))
            return "font";
        if (root.insideItem(layoutHorizontalButton, px, py))
            return "layoutH";
        if (root.insideItem(layoutVerticalButton, px, py))
            return "layoutV";
        if (currentFontDownButton.available && root.insideItem(currentFontDownButton, px, py))
            return "curFontDown";
        if (currentFontUpButton.available && root.insideItem(currentFontUpButton, px, py))
            return "curFontUp";
        if (nextFontDownButton.available && root.insideItem(nextFontDownButton, px, py))
            return "nextFontDown";
        if (nextFontUpButton.available && root.insideItem(nextFontUpButton, px, py))
            return "nextFontUp";
        if (resetSizeButton.actionable && root.insideItem(resetSizeButton, px, py))
            return "resetSize";
        for (let i = 0; i < root.lyricColorPresets.length; ++i) {
            if (root.insideItem(currentSwatches.itemAt(i), px, py))
                return "current" + i;
            if (root.insideItem(nextSwatches.itemAt(i), px, py))
                return "next" + i;
        }
        if (root.insideItem(opacitySlider, px, py))
            return "opacity";
        if (root.insideItem(nextLineToggle, px, py))
            return "nextLine";
        return "";
    }

    function invokePanelControl(ctl) {
        if (ctl === "font") {
            root.openFontPicker();
        } else if (root.fontPickerOpen && ctl === "fontCancel") {
            root.closeFontPicker();
        } else if (root.fontPickerOpen && ctl === "fontApply") {
            root.applyFontPicker();
        } else if (root.fontPickerOpen && ctl.indexOf("fontRow") === 0) {
            const chosen = parseInt(ctl.substring(7), 10);
            if (!isNaN(chosen) && chosen >= 0 && chosen < root.fontFamilies.length) {
                root.fontSelectedIndex = chosen;
                root.ensureFontSelectionVisible();
            }
        } else if (root.fontPickerOpen) {
            return;
        } else if (ctl === "layoutH") {
            DesktopLyrics.verticalLayout = false;
        } else if (ctl === "layoutV") {
            DesktopLyrics.verticalLayout = true;
        } else if (ctl === "curFontDown") {
            DesktopLyrics.setCurrentFontSize(root.currentFontSize - 2);
        } else if (ctl === "curFontUp") {
            DesktopLyrics.setCurrentFontSize(root.currentFontSize + 2);
        } else if (ctl === "nextFontDown") {
            DesktopLyrics.setNextFontSize(root.nextFontSize - 2);
        } else if (ctl === "nextFontUp") {
            DesktopLyrics.setNextFontSize(root.nextFontSize + 2);
        } else if (ctl === "resetSize") {
            root.resetStageSize();
        } else if (ctl === "nextLine") {
            DesktopLyrics.showNextLine = !DesktopLyrics.showNextLine;
        } else if (ctl.indexOf("current") === 0) {
            const i = parseInt(ctl.substring(7), 10);
            if (!isNaN(i) && i >= 0 && i < root.lyricColorPresets.length)
                DesktopLyrics.currentColor = root.lyricColorPresets[i];
        } else if (ctl.indexOf("next") === 0) {
            const i = parseInt(ctl.substring(4), 10);
            if (!isNaN(i) && i >= 0 && i < root.lyricColorPresets.length)
                DesktopLyrics.nextColor = root.lyricColorPresets[i];
        }
    }

    function setOpacityFromX(px) {
        const origin = opacitySlider.mapToItem(frame, 0, 0);
        const ratio = (px - origin.x) / Math.max(1, opacitySlider.width);
        DesktopLyrics.opacity = 0.2 + Math.max(0, Math.min(1, ratio)) * 0.8;
    }

    onXChanged: {
        if (root.waylandPlatform)
            return;
        if (!geometryReady || !visible)
            return;
        if (resizingByUser || draggingByUser) {
            captureAnchor();
            savePosTimer.restart();
            dragSettleTimer.restart();
        }
    }
    onYChanged: {
        if (root.waylandPlatform)
            return;
        if (!geometryReady || !visible)
            return;
        if (resizingByUser || draggingByUser) {
            captureAnchor();
            savePosTimer.restart();
            dragSettleTimer.restart();
        }
    }
    /* 手动缩放期间宽高由 performManualResize 直接写入；其余情况（切横纵、
       开关面板、锁解锁、重置尺寸）是程序改外框，只需保持锚点。 */
    onWidthChanged: {
        if (!resizingByUser && geometryReady)
            repositionFromAnchor();
    }
    onHeightChanged: {
        if (!resizingByUser && geometryReady)
            repositionFromAnchor();
    }
    onStageWidthChanged: if (!resizingByUser) syncOuterSize()
    onStageHeightChanged: if (!resizingByUser) syncOuterSize()
    onVerticalModeChanged: loadStageSize()

    /* 设置面板打开时本窗持有激活；点桌面、其它应用或主界面都会先让本窗失活。
       范围覆盖整个桌面，不再只依赖面板外那圈窗口内鼠标区。取色器是独立弹窗，
       它打开期间激活属于弹窗本身，关闭后再由下面的定时检查决定是否收起。 */
    onActiveChanged: {
        if (!active && root.settingsOpen && !root.locked && !root.colorPickerOpen)
            root.setSettingsOpen(false);
    }
    onColorPickerOpenChanged: {
        if (root.colorPickerOpen)
            colorPickerCloseTimer.stop();
        else if (root.settingsOpen)
            colorPickerCloseTimer.restart();
    }

    onLockedChanged: {
        hoveredButton = "";
        pressedButton = "";
        hoveredControl = "";
        pressedControl = "";
        sliderDragging = false;
        fontPickerOpen = false;
        fontScrollDragging = false;
        draggingByUser = false;
        resizingByUser = false;
        resizeDirty = false;
        activeResizeEdges = 0;
        hoveredResizeEdges = 0;
        dragSettleTimer.stop();
        if (locked && settingsOpen)
            setSettingsOpen(false);
        syncOuterSize();
        if (geometryReady)
            saveAnchor();
        /* 切换穿透标志会重建原生窗口；锚点已保存，稍等片刻由它把窗口摆回去。 */
        if (geometryReady && visible)
            lockTimer.restart();
    }

    onVisibleChanged: {
        if (visible) {
            reloadLyrics();
            if (!geometryReady)
                Qt.callLater(root.restorePosition);
            else
                Qt.callLater(root.ensureOnScreen);
        } else {
            savePosTimer.stop();
            sizeSaveTimer.stop();
            draggingByUser = false;
            resizingByUser = false;
            resizeDirty = false;
            activeResizeEdges = 0;
            hoveredResizeEdges = 0;
            hoveredButton = "";
            pressedButton = "";
            hoveredControl = "";
            pressedControl = "";
            sliderDragging = false;
            fontPickerOpen = false;
            fontScrollDragging = false;
            if (geometryReady)
                saveAnchor();
        }
    }

    Component.onCompleted: {
        reloadLyrics();
        loadStageSize();
        syncOuterSize();
        root.layerShellActive = root.tryAttachLayerShell();
        root.windowMapped = true;
        if (root.layerShellActive)
            root.initLayerPosition();
        else
            Qt.callLater(root.restorePosition);
    }

    Connections {
        target: Lyrics
        function onLyricsChanged() { root.reloadLyrics(); }
    }

    Connections {
        target: DesktopLyrics
        function onScreensChanged() {
            if (root.visible)
                Qt.callLater(root.ensureOnScreen);
        }
    }

    Timer {
        id: savePosTimer
        interval: 250
        repeat: false
        onTriggered: root.saveAnchor()
    }

    /* 原生拖动若没有回传释放事件，靠静止超时兜底结束拖动状态。 */
    Timer {
        id: layerDragTimer
        interval: 16
        repeat: true
        onTriggered: root.applyLayerDragTick()
    }

    Timer {
        id: dragSettleTimer
        interval: 3000
        repeat: false
        onTriggered: {
            if (root.resizingByUser) {
                if (pointer.pressed) {
                    dragSettleTimer.restart();
                    return;
                }
                root.finishUserResize();
            }
            if (root.layerShellActive)
                layerDragTimer.stop();
            root.draggingByUser = false;
        }
    }

    Timer {
        id: sizeSaveTimer
        interval: 250
        repeat: false
        onTriggered: root.saveCustomSizeNow()
    }

    Timer {
        id: lockTimer
        interval: 40
        repeat: false
        onTriggered: {
            if (!root.visible)
                return;
            root.repositionFromAnchor();
        }
    }

    /* 原生弹窗关闭后宿主可能晚一帧才重新激活；给激活消息留一点时间再判断。 */
    Timer {
        id: colorPickerCloseTimer
        interval: 40
        repeat: false
        onTriggered: {
            if (root.settingsOpen && !root.locked && !root.colorPickerOpen && !root.active)
                root.setSettingsOpen(false);
        }
    }

    /* ── 工具条命中检测与动作 ───────────────────────────────── */
    readonly property var buttonList: [
        { name: "prev", item: prevButton },
        { name: "toggle", item: toggleButton },
        { name: "next", item: nextButton },
        { name: "settings", item: settingsButton },
        { name: "lock", item: lockButton },
        { name: "close", item: closeButton }
    ]

    function buttonAt(px, py) {
        if (root.locked || !pointer.containsMouse)
            return "";
        for (let i = 0; i < root.buttonList.length; ++i) {
            const entry = root.buttonList[i];
            const it = entry.item;
            if (!it || !it.visible)
                continue;
            const origin = it.mapToItem(frame, 0, 0);
            if (px >= origin.x && px <= origin.x + it.width
                    && py >= origin.y && py <= origin.y + it.height)
                return entry.name;
        }
        return "";
    }

    function invokeButton(name) {
        switch (name) {
        case "prev": Playback.playPrevious(); break;
        case "toggle": Player.toggle(); break;
        case "next": Playback.playNext(); break;
        case "settings": root.toggleSettings(); break;
        case "lock":
            root.hoveredButton = "";
            if (root.settingsOpen)
                root.setSettingsOpen(false);
            root.saveAnchor();
            DesktopLyrics.locked = true;
            break;
        case "close":
            root.hoveredButton = "";
            DesktopLyrics.enabled = false;
            break;
        }
    }

    /* 工具条按钮只是视觉件：全部点击 / 悬停 / 拖动都由同一个鼠标区按命中结果处理，
       避免按钮自己的 MouseArea 与背景悬停区互相抢事件。 */
    component LyricToolButton: Item {
        id: button

        property string glyph: ""
        property string caption: ""
        property bool hovered: false
        property bool active: false

        width: caption.length > 0 ? 32 : 30
        height: 32

        Rectangle {
            anchors.fill: parent
            radius: 16
            color: button.hovered
                   ? Constants.withAlpha(Constants.lyricsChromeInk, 0.22)
                   : (button.active ? Constants.withAlpha(Constants.lyricsChromeInk, 0.16) : "transparent")
            Behavior on color { ColorAnimation { duration: 90 } }
        }

        IconGlyph {
            visible: button.glyph.length > 0
            anchors.centerIn: parent
            name: button.glyph
            size: 17
            color: button.active ? Constants.lyricsChromePrimary : Constants.lyricsChromeInk
        }

        Text {
            visible: button.caption.length > 0
            anchors.centerIn: parent
            text: button.caption
            font.family: Constants.fontFamily
            font.pixelSize: 12
            font.weight: Font.DemiBold
            color: Constants.lyricsChromeInk
            horizontalAlignment: Text.AlignHCenter
        }
    }

    /* 设置面板里的步进按钮（A- / A+）：和面板其它控件一样只负责显示，
       命中与点击由 pointer 统一处理。 */
    component PanelStepButton: Rectangle {
        id: step

        property string controlName: ""
        property string label: ""
        property bool available: true
        readonly property bool hovered: step.available && root.hoveredControl === step.controlName
        readonly property bool pressed: step.hovered && root.pressedControl === step.controlName

        width: 36
        height: 28
        radius: 8
        color: !step.available ? Constants.withAlpha(Constants.lyricsChromeInk, 0.05)
                               : (step.pressed ? Constants.withAlpha(Constants.lyricsChromeInk, 0.26) : (step.hovered ? Constants.withAlpha(Constants.lyricsChromeInk, 0.18) : Constants.withAlpha(Constants.lyricsChromeInk, 0.09)))
        border.width: 1
        border.color: step.hovered ? Constants.withAlpha(Constants.lyricsChromeInk, 0.42) : Constants.withAlpha(Constants.lyricsChromeInk, 0.16)
        opacity: step.available ? 1.0 : 0.38
        Behavior on color { ColorAnimation { duration: 70 } }

        Text {
            anchors.centerIn: parent
            text: step.label
            font.family: Constants.fontFamily
            font.pixelSize: 12
            font.weight: Font.DemiBold
            color: Constants.lyricsChromeInk
        }
    }

    /* 与主设置页完全共用的 HSV 取色器，只把配色换成歌词面板的固定黑灰白。 */
    component LyricColorField: ThemeColorField {
        width: 168
        height: 28
        surfaceColor: Constants.withAlpha(Constants.lyricsChromeInk, 0.09)
        surfaceHoverColor: Constants.withAlpha(Constants.lyricsChromeInk, 0.18)
        panelColor: Constants.lyricsChromeBg
        outlineColor: Constants.withAlpha(Constants.lyricsChromeInk, 0.18)
        accentColor: Constants.lyricsChromePrimary
        accentHoverColor: Constants.lyricsChromePrimaryHover
        accentInkColor: Constants.lyricsChromePrimaryInk
        textColor: Constants.lyricsChromeInk
        textMutedColor: Constants.lyricsChromeInkMuted
        invalidColor: Constants.lyricsChromeInvalid
    }

    Rectangle {
        id: frame
        anchors.fill: parent
        color: "transparent"

        /* 歌词舞台：独立的歌词显示矩形。悬停/面板打开且未锁定时铺半透明黑底，
           标出歌词实际占用的范围；工具条叠在舞台内部右上角，设置面板在舞台下方。 */
        Rectangle {
            id: stage
            objectName: "desktopLyricsStage"
            x: root.stageLeft
            y: 0
            width: root.stageWidth
            height: root.stageHeight
            color: "transparent"
            clip: true

            Rectangle {
                id: stageBackdrop
                objectName: "desktopLyricsStageBackdrop"
                anchors.fill: parent
                radius: 18
                color: Constants.lyricsStageBackdrop
                opacity: root.toolbarShown ? 1 : 0
                visible: opacity > 0.01
                Behavior on opacity {
                    NumberAnimation { duration: 130; easing.type: Easing.OutCubic }
                }
            }

        /* 横向排版：当前句在上，下一句在下；在舞台内水平居中、纵向居中，超长自动折行 */
        Column {
            id: lyricColumn
            visible: !root.verticalMode
            x: root.hPad
            y: root.stageHeaderHeight
               + Math.max(0, Math.round((root.stageContentHeight - lyricColumn.implicitHeight) / 2))
            width: root.stageWidth - root.hPad * 2
            spacing: Math.max(4, Math.round(Math.max(root.currentFontSize, root.nextFontSize) * 0.16))

            Text {
                id: primaryText
                objectName: "desktopPrimaryText"
                width: parent.width
                visible: text.length > 0
                text: root.primaryText
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                lineHeight: 1.12
                font.family: root.activeLyricFontFamily
                font.pixelSize: root.primaryPixelSize
                font.weight: root.primaryWeight
                color: root.primaryColor
                opacity: root.primaryFillOpacity
                style: Text.Outline
                styleColor: Constants.textShadowStrong
                Behavior on color {
                    enabled: !Constants.suppressColorAnimation
                    ColorAnimation { duration: 130 }
                }
            }

            Text {
                id: secondaryText
                objectName: "desktopSecondaryText"
                width: parent.width
                visible: text.length > 0
                text: root.secondaryText
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                lineHeight: 1.12
                font.family: root.activeLyricFontFamily
                font.pixelSize: root.secondaryPixelSize
                font.weight: Font.DemiBold
                color: root.nextColor
                opacity: root.textOpacity * 0.78
                style: Text.Outline
                styleColor: Constants.textShadowSoft
            }
        }

        /* 纵向排版：每个 Text 是一列，字符用换行符纵向堆叠；列在舞台内居中，行方向从右到左 */
        Row {
            id: verticalRow
            objectName: "desktopLyricsVerticalRow"
            visible: root.verticalMode
            anchors.horizontalCenter: parent.horizontalCenter
            y: root.stageHeaderHeight
               + Math.max(0, Math.round((root.stageContentHeight - verticalRow.implicitHeight) / 2))
            layoutDirection: Qt.RightToLeft
            spacing: root.vColumnGap

            Repeater {
                model: root.verticalColumns

                delegate: Text {
                    readonly property bool isPrimary: modelData.primary
                    readonly property int pixelSize: isPrimary ? root.primaryPixelSize : root.secondaryPixelSize

                    width: isPrimary ? root.vColumnWidth : root.vNextColumnWidth
                    text: modelData.columnText
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.NoWrap
                    /* 固定像素行高：字距只跟字号挂钩，不受字体自然行距里的额外留白影响。 */
                    lineHeightMode: Text.FixedHeight
                    lineHeight: isPrimary ? root.vPrimaryAdvance : root.vNextAdvance
                    font.family: root.activeLyricFontFamily
                    font.pixelSize: pixelSize
                    font.weight: isPrimary ? root.primaryWeight : Font.DemiBold
                    color: isPrimary ? root.primaryColor : root.nextColor
                    opacity: isPrimary ? root.primaryFillOpacity : root.textOpacity * 0.78
                    style: Text.Outline
                    styleColor: isPrimary ? Constants.textShadowStrong : Constants.textShadowSoft
                }
            }
        }
        }

        Rectangle {
            id: toolbar
            objectName: "desktopLyricsToolbar"
            /* 参考桌面歌词工具条：悬停时浮在歌词框内部右上角，不占框外空间。 */
            x: Math.round(root.stageLeft + root.stageWidth - toolbar.width - root.toolbarInset)
            y: root.toolbarInset
            width: toolbarRow.implicitWidth + 20
            height: root.toolbarHeight
            radius: height / 2
            color: Constants.lyricsChromeBg
            border.width: 1
            border.color: Constants.withAlpha(Constants.lyricsChromeInk, 0.25)

            opacity: root.toolbarShown ? 1 : 0
            visible: opacity > 0.01
            Behavior on opacity {
                NumberAnimation { duration: 130; easing.type: Easing.OutCubic }
            }

            Row {
                id: toolbarRow
                anchors.centerIn: parent
                spacing: 2

                LyricToolButton {
                    id: prevButton
                    glyph: "prev"
                    hovered: root.hoveredButton === "prev"
                }

                LyricToolButton {
                    id: toggleButton
                    glyph: Player.playing ? "pause" : "play"
                    hovered: root.hoveredButton === "toggle"
                }

                LyricToolButton {
                    id: nextButton
                    glyph: "next"
                    hovered: root.hoveredButton === "next"
                }

                LyricToolButton {
                    id: settingsButton
                    glyph: "settings"
                    active: root.settingsOpen
                    hovered: root.hoveredButton === "settings"
                }

                LyricToolButton {
                    id: lockButton
                    glyph: "lock"
                    hovered: root.hoveredButton === "lock"
                }

                LyricToolButton {
                    id: closeButton
                    glyph: "close"
                    hovered: root.hoveredButton === "close"
                }
            }
        }

        /* ── 内嵌设置面板：桌面歌词的选项全部在这里直接调，不进入应用设置页 ── */
        Rectangle {
            id: settingsPanel
            objectName: "desktopLyricsSettingsPanel"
            anchors.horizontalCenter: parent.horizontalCenter
            y: root.stageHeight + root.settingsGap
            width: root.settingsPanelWidth
            height: (root.fontPickerOpen ? fontPickerColumn.implicitHeight : panelColumn.implicitHeight)
                    + root.panelPadV * 2
            /* 高于全窗 pointer：内嵌取色器自己接收鼠标；其余控件只是视觉件，
               鼠标事件仍会落到底下的 pointer 统一处理。 */
            z: 11
            radius: 16
            color: Constants.lyricsChromeBg
            border.width: 1
            border.color: Constants.withAlpha(Constants.lyricsChromeInk, 0.25)
            visible: root.settingsOpen && !root.locked
            onHeightChanged: if (root.settingsOpen && !root.resizingByUser) root.syncOuterSize()

            Column {
                id: panelColumn
                visible: !root.fontPickerOpen
                x: 16
                y: root.panelPadV
                width: parent.width - 32
                spacing: 10

                /* 字体 + 排版 */
                Row {
                    height: 28
                    spacing: 18

                    Row {
                        height: 28
                        spacing: 8

                        Text { width: 32; height: 28; verticalAlignment: Text.AlignVCenter; text: "字体"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: Constants.lyricsChromeInkSoft }
                        Text { width: 120; height: 28; verticalAlignment: Text.AlignVCenter; text: root.lyricFontFamily; elide: Text.ElideRight; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: Constants.lyricsChromeInk }
                        Rectangle {
                            id: fontButton
                            width: 86; height: 28; radius: 8
                            color: root.hoveredControl === "font" ? Constants.withAlpha(Constants.lyricsChromeInk, 0.25) : Constants.withAlpha(Constants.lyricsChromeInk, 0.10)
                            border.width: 1
                            border.color: root.hoveredControl === "font" ? Constants.withAlpha(Constants.lyricsChromeInk, 0.60) : Constants.withAlpha(Constants.lyricsChromeInk, 0.20)
                            Text { anchors.centerIn: parent; text: "选择字体…"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: Constants.lyricsChromeInk }
                        }
                    }

                    Row {
                        height: 28
                        spacing: 6

                        Text { width: 32; height: 28; verticalAlignment: Text.AlignVCenter; text: "排版"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: Constants.lyricsChromeInkSoft }
                        Rectangle {
                            id: layoutHorizontalButton
                            width: 58; height: 28; radius: 8
                            readonly property bool selected: !DesktopLyrics.verticalLayout
                            color: selected ? Constants.lyricsChromePrimary : (root.hoveredControl === "layoutH" ? Constants.withAlpha(Constants.lyricsChromeInk, 0.25) : Constants.withAlpha(Constants.lyricsChromeInk, 0.10))
                            Text { anchors.centerIn: parent; text: "横向"; font.family: Constants.fontFamily; font.pixelSize: 12; font.weight: Font.DemiBold; color: parent.selected ? Constants.lyricsChromePrimaryInk : Constants.lyricsChromeInk }
                        }
                        Rectangle {
                            id: layoutVerticalButton
                            width: 58; height: 28; radius: 8
                            readonly property bool selected: DesktopLyrics.verticalLayout
                            color: selected ? Constants.lyricsChromePrimary : (root.hoveredControl === "layoutV" ? Constants.withAlpha(Constants.lyricsChromeInk, 0.25) : Constants.withAlpha(Constants.lyricsChromeInk, 0.10))
                            Text { anchors.centerIn: parent; text: "纵向"; font.family: Constants.fontFamily; font.pixelSize: 12; font.weight: Font.DemiBold; color: parent.selected ? Constants.lyricsChromePrimaryInk : Constants.lyricsChromeInk }
                        }
                    }
                }

                /* 字号：当前句与下一句各自独立步进。按钮留在面板内；未自定义
                   舞台时改字号只围绕底部锚点伸缩舞台，设置面板在屏幕上不动。 */
                Row {
                    height: 28
                    spacing: 18

                    Row {
                        height: 28
                        spacing: 6

                        Text { width: 64; height: 28; verticalAlignment: Text.AlignVCenter; text: "当前句字号"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: Constants.lyricsChromeInkSoft }
                        PanelStepButton {
                            id: currentFontDownButton
                            controlName: "curFontDown"
                            label: "A-"
                            available: root.currentFontSize > root.minCurrentFontSize
                        }
                        Text { width: 34; height: 28; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; text: root.currentFontSize; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; font.weight: Font.DemiBold; color: Constants.lyricsChromeInk }
                        PanelStepButton {
                            id: currentFontUpButton
                            controlName: "curFontUp"
                            label: "A+"
                            available: root.currentFontSize < root.maxFontSize
                        }
                    }

                    Row {
                        height: 28
                        spacing: 6

                        Text { width: 64; height: 28; verticalAlignment: Text.AlignVCenter; text: "下一句字号"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: Constants.lyricsChromeInkSoft }
                        PanelStepButton {
                            id: nextFontDownButton
                            controlName: "nextFontDown"
                            label: "A-"
                            available: root.nextFontSize > root.minNextFontSize
                        }
                        Text { width: 34; height: 28; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; text: root.nextFontSize; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; font.weight: Font.DemiBold; color: Constants.lyricsChromeInk }
                        PanelStepButton {
                            id: nextFontUpButton
                            controlName: "nextFontUp"
                            label: "A+"
                            available: root.nextFontSize < root.maxFontSize
                        }
                    }
                }

                /* 窗口尺寸：显示当前舞台大小；拖过边缘后出现可用的恢复默认按钮。 */
                Row {
                    height: 28
                    spacing: 8

                    Text { width: 64; height: 28; verticalAlignment: Text.AlignVCenter; text: "窗口尺寸"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: Constants.lyricsChromeInkSoft }
                    Text {
                        width: 138; height: 28; verticalAlignment: Text.AlignVCenter
                        text: Math.round(root.stageWidth) + " × " + Math.round(root.stageHeight)
                              + (root.sizeCustomized ? "  自定义" : "  默认")
                        font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall
                        color: root.sizeCustomized ? Constants.lyricsChromeInk : Constants.lyricsChromeInkMuted
                    }
                    Rectangle {
                        id: resetSizeButton
                        width: 104; height: 28; radius: 8
                        readonly property bool actionable: root.sizeCustomized
                        opacity: actionable ? 1.0 : 0.4
                        color: !actionable ? Constants.withAlpha(Constants.lyricsChromeInk, 0.05)
                                           : (root.hoveredControl === "resetSize" ? Constants.withAlpha(Constants.lyricsChromeInk, 0.25) : Constants.withAlpha(Constants.lyricsChromeInk, 0.10))
                        border.width: 1
                        border.color: actionable && root.hoveredControl === "resetSize" ? Constants.withAlpha(Constants.lyricsChromeInk, 0.60) : Constants.withAlpha(Constants.lyricsChromeInk, 0.20)
                        Text { anchors.centerIn: parent; text: "恢复默认尺寸"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: Constants.lyricsChromeInk }
                    }
                }

                /* 当前句颜色：预设色块 + 自定义取色 */
                Row {
                    height: 28
                    spacing: 8

                    Text { width: 64; height: 28; verticalAlignment: Text.AlignVCenter; text: "当前句颜色"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: Constants.lyricsChromeInkSoft }

                    Row {
                        height: 28
                        spacing: 6
                        Repeater {
                            id: currentSwatches
                            model: root.lyricColorPresets
                            delegate: Item {
                                width: 26; height: 28
                                readonly property bool selected: root.sameColor(root.currentColor, modelData)
                                Rectangle {
                                    anchors.centerIn: parent
                                    width: 20; height: 20; radius: 10
                                    color: modelData
                                    border.width: selected ? 2 : 1
                                    border.color: selected ? Constants.lyricsChromeInk : Constants.withAlpha(Constants.lyricsChromeInk, 0.25)
                                    scale: root.hoveredControl === "current" + index ? 1.15 : 1.0
                                    Behavior on scale { NumberAnimation { duration: 90; easing.type: Easing.OutCubic } }
                                }
                            }
                        }
                    }

                    LyricColorField {
                        id: currentColorField
                        value: root.currentColor
                        onPicked: function(c) { DesktopLyrics.currentColor = c; }
                    }
                }

                /* 下一句颜色 */
                Row {
                    height: 28
                    spacing: 8

                    Text { width: 64; height: 28; verticalAlignment: Text.AlignVCenter; text: "下一句颜色"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: Constants.lyricsChromeInkSoft }

                    Row {
                        height: 28
                        spacing: 6
                        Repeater {
                            id: nextSwatches
                            model: root.lyricColorPresets
                            delegate: Item {
                                width: 26; height: 28
                                readonly property bool selected: root.sameColor(root.nextColor, modelData)
                                Rectangle {
                                    anchors.centerIn: parent
                                    width: 20; height: 20; radius: 10
                                    color: modelData
                                    border.width: selected ? 2 : 1
                                    border.color: selected ? Constants.lyricsChromeInk : Constants.withAlpha(Constants.lyricsChromeInk, 0.25)
                                    scale: root.hoveredControl === "next" + index ? 1.15 : 1.0
                                    Behavior on scale { NumberAnimation { duration: 90; easing.type: Easing.OutCubic } }
                                }
                            }
                        }
                    }

                    LyricColorField {
                        id: nextColorField
                        value: root.nextColor
                        onPicked: function(c) { DesktopLyrics.nextColor = c; }
                    }
                }

                /* 不透明度 + 是否显示下一句 */
                Row {
                    height: 28
                    spacing: 18

                    Row {
                        height: 28
                        spacing: 8

                        Text { width: 64; height: 28; verticalAlignment: Text.AlignVCenter; text: "不透明度"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: Constants.lyricsChromeInkSoft }
                        Item {
                            id: opacitySlider
                            width: 150; height: 28
                            readonly property real ratio: Math.max(0, Math.min(1, (DesktopLyrics.opacity - 0.2) / 0.8))
                            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 4; radius: 2; color: Constants.withAlpha(Constants.lyricsChromeInk, 0.25) }
                            Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width * opacitySlider.ratio; height: 4; radius: 2; color: Constants.lyricsChromePrimary }
                            Rectangle {
                                anchors.verticalCenter: parent.verticalCenter
                                x: opacitySlider.ratio * (parent.width - width)
                                width: 12; height: 12; radius: 6; color: Constants.lyricsChromeInk
                                border.width: (root.sliderDragging || root.hoveredControl === "opacity") ? 2 : 0
                                border.color: Constants.lyricsChromePrimary
                            }
                        }
                        Text { width: 40; height: 28; verticalAlignment: Text.AlignVCenter; horizontalAlignment: Text.AlignRight; text: Math.round(DesktopLyrics.opacity * 100) + "%"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: Constants.lyricsChromeInkSoft }
                    }

                    Row {
                        height: 28
                        spacing: 8

                        Text { width: 64; height: 28; verticalAlignment: Text.AlignVCenter; text: "显示下一句"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: Constants.lyricsChromeInkSoft }
                        Item {
                            id: nextLineToggle
                            width: 44; height: 28
                            Rectangle {
                                anchors.centerIn: parent
                                width: 40; height: 22; radius: 11
                                color: DesktopLyrics.showNextLine ? Constants.lyricsChromePrimary : Constants.lyricsChromeInkFaint
                                border.width: 1
                                border.color: root.hoveredControl === "nextLine" ? Constants.lyricsChromePrimary : "transparent"
                                Rectangle {
                                    y: 3
                                    x: DesktopLyrics.showNextLine ? parent.width - width - 3 : 3
                                    width: 16; height: 16; radius: 8; color: DesktopLyrics.showNextLine ? Constants.lyricsChromePrimaryInk : Constants.lyricsChromeInk
                                    Behavior on x { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
                                }
                            }
                        }
                    }
                }
            }

            /* 自定义深色字体选择器：与设置面板同底同圆角，不唤起原生 FontDialog。 */
            Column {
                id: fontPickerColumn
                objectName: "desktopFontPicker"
                visible: root.fontPickerOpen
                x: 16
                y: root.panelPadV
                width: parent.width - 32
                spacing: 10

                /* 标题 + 当前候选字体 */
                Row {
                    width: parent.width
                    height: 26
                    spacing: 8
                    Text { width: 64; height: 26; verticalAlignment: Text.AlignVCenter; text: "选择字体"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsBody; font.weight: Font.DemiBold; color: Constants.lyricsChromeInk }
                    Text { width: 272; height: 26; verticalAlignment: Text.AlignVCenter; text: root.fontCandidate; elide: Text.ElideRight; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: Constants.lyricsChromeInk }
                    Text { width: parent.width - 64 - 272 - 16; height: 26; verticalAlignment: Text.AlignVCenter; horizontalAlignment: Text.AlignRight; text: root.fontFamilies.length + " 款可用字体"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsTiny; color: Constants.lyricsChromeInkMuted }
                }

                /* 列表 + 右侧实时预览 */
                Row {
                    width: parent.width
                    height: root.fontListHeight
                    spacing: 12

                    Rectangle {
                        id: fontListViewport
                        objectName: "desktopFontList"
                        width: root.fontListWidth
                        height: root.fontListHeight
                        radius: 12
                        color: Constants.lyricsChromeWell
                        border.width: 1
                        border.color: Constants.withAlpha(Constants.lyricsChromeInk, 0.15)
                        clip: true

                        Column {
                            x: 0; y: 0
                            width: parent.width
                            Repeater {
                                id: fontListRows
                                model: root.visibleFonts
                                delegate: Item {
                                    id: fontRow
                                    objectName: "desktopFontRow" + modelData.index
                                    readonly property bool selected: root.fontSelectedIndex === modelData.index
                                    readonly property bool hovered: root.hoveredControl === ("fontRow" + modelData.index)
                                    width: fontListViewport.width
                                    height: root.fontRowHeight
                                    Rectangle {
                                        anchors.fill: parent
                                        color: fontRow.selected ? Constants.withAlpha(Constants.lyricsChromeInk, 0.17) : (fontRow.hovered ? Constants.withAlpha(Constants.lyricsChromeInk, 0.08) : "transparent")
                                        Behavior on color { ColorAnimation { duration: 70 } }
                                    }
                                    Rectangle {
                                        visible: fontRow.selected
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 3; height: 18; radius: 1.5
                                        color: Constants.lyricsChromePrimary
                                    }
                                    Text {
                                        anchors.left: parent.left; anchors.leftMargin: 14
                                        anchors.right: parent.right; anchors.rightMargin: 30
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: modelData.name
                                        elide: Text.ElideRight
                                        font.family: modelData.name
                                        font.pixelSize: 16
                                        color: fontRow.selected ? Constants.lyricsChromeInk : Constants.lyricsChromeInk
                                    }
                                }
                            }
                        }

                        Item {
                            id: fontScrollTrackArea
                            objectName: "desktopFontScrollTrack"
                            visible: root.fontMaxFirstIndex > 0
                            anchors.right: parent.right
                            anchors.rightMargin: 4
                            y: 4
                            width: 16
                            height: root.fontListHeight - 8
                            Rectangle { anchors.horizontalCenter: parent.horizontalCenter; width: 4; anchors.top: parent.top; anchors.bottom: parent.bottom; radius: 2; color: Constants.withAlpha(Constants.lyricsChromeInk, 0.12) }
                            Rectangle {
                                id: fontScrollThumb
                                objectName: "desktopFontScrollThumb"
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: root.fontScrollDragging ? 6 : 4
                                height: root.fontScrollThumbHeight
                                radius: width / 2
                                y: root.fontMaxFirstIndex <= 0 ? 0 : (parent.height - height) * root.fontFirstVisible / root.fontMaxFirstIndex
                                color: (root.fontScrollDragging || root.hoveredControl === "fontScroll") ? Constants.lyricsChromePrimary : Constants.withAlpha(Constants.lyricsChromeInk, 0.50)
                            }
                        }
                    }

                    Rectangle {
                        id: fontPreviewCard
                        objectName: "desktopFontPreview"
                        width: root.fontPreviewWidth
                        height: root.fontListHeight
                        radius: 12
                        /* 预览模拟真实歌词舞台的深色半透明底，彩色歌词字在浅色主题也清晰。 */
                        color: Constants.lyricsChromePreview
                        border.width: 1
                        border.color: Constants.withAlpha(Constants.lyricsChromeInk, 0.16)

                        Column {
                            anchors.centerIn: parent
                            width: parent.width - 16
                            spacing: 6
                            Text { width: parent.width; horizontalAlignment: Text.AlignHCenter; text: "实时预览"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsTiny; color: Constants.lyricsChromeInk; opacity: 0.72 }
                            Text {
                                width: parent.width
                                horizontalAlignment: Text.AlignHCenter
                                text: "晚风吹过\n安静的街"
                                wrapMode: Text.Wrap
                                lineHeight: 1.12
                                font.family: root.activeLyricFontFamily
                                font.pixelSize: Math.max(18, Math.min(28, root.currentFontSize))
                                font.weight: Font.Bold
                                color: root.currentColor
                            }
                            Text {
                                width: parent.width
                                horizontalAlignment: Text.AlignHCenter
                                text: "把歌写给明天"
                                wrapMode: Text.Wrap
                                lineHeight: 1.12
                                font.family: root.activeLyricFontFamily
                                font.pixelSize: Math.max(13, Math.min(20, root.nextFontSize))
                                font.weight: Font.DemiBold
                                color: root.nextColor
                                opacity: 0.78
                            }
                            Item { width: 1; height: 2 }
                            Text { width: parent.width; horizontalAlignment: Text.AlignHCenter; text: root.fontCandidate; elide: Text.ElideMiddle; font.family: Constants.fontFamily; font.pixelSize: Constants.fsTiny; color: Constants.lyricsChromeInk; opacity: 0.62 }
                        }
                    }
                }

                /* 提示 + 取消 / 应用 */
                Row {
                    width: parent.width
                    height: 30
                    spacing: 10
                    Text { width: 200; height: 30; verticalAlignment: Text.AlignVCenter; text: "滚轮或拖动滑块浏览字体"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsTiny; color: Constants.lyricsChromeInkMuted }
                    Item { width: Math.max(0, parent.width - 200 - 72 - 84 - 30); height: 1 }
                    Rectangle {
                        id: fontCancelButton
                        objectName: "desktopFontCancel"
                        width: 72; height: 30; radius: 8
                        color: root.hoveredControl === "fontCancel" ? Constants.withAlpha(Constants.lyricsChromeInk, 0.25) : Constants.withAlpha(Constants.lyricsChromeInk, 0.10)
                        border.width: 1
                        border.color: root.hoveredControl === "fontCancel" ? Constants.withAlpha(Constants.lyricsChromeInk, 0.60) : Constants.withAlpha(Constants.lyricsChromeInk, 0.20)
                        Text { anchors.centerIn: parent; text: "取消"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; color: Constants.lyricsChromeInk }
                    }
                    Rectangle {
                        id: fontApplyButton
                        objectName: "desktopFontApply"
                        width: 84; height: 30; radius: 8
                        color: root.hoveredControl === "fontApply" ? Constants.lyricsChromePrimaryHover : Constants.lyricsChromePrimary
                        Text { anchors.centerIn: parent; text: "应用"; font.family: Constants.fontFamily; font.pixelSize: Constants.fsSmall; font.weight: Font.DemiBold; color: Constants.lyricsChromePrimaryInk }
                    }
                }
            }
        }

        /* 唯一的交互入口：覆盖整个悬浮窗（含工具条与内嵌设置面板），置于最上层。 */
        MouseArea {
            id: pointer
            objectName: "desktopLyricsPointer"
            anchors.fill: parent
            z: 10
            enabled: !root.locked
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton
            preventStealing: true
            cursorShape: {
                if (root.locked)
                    return Qt.ArrowCursor;
                if (root.resizingByUser)
                    return root.cursorForEdges(root.activeResizeEdges);
                if (root.hoveredResizeEdges !== 0)
                    return root.cursorForEdges(root.hoveredResizeEdges);
                if (root.hoveredButton.length > 0 || root.hoveredControl.length > 0)
                    return Qt.PointingHandCursor;
                return Qt.OpenHandCursor;
            }

            onContainsMouseChanged: {
                if (!containsMouse) {
                    root.hoveredButton = "";
                    root.pressedButton = "";
                    root.hoveredControl = "";
                    root.pressedControl = "";
                    root.sliderDragging = false;
                    root.fontScrollDragging = false;
                    root.hoveredResizeEdges = 0;
                    if (!pointer.pressed && root.draggingByUser) {
                        root.draggingByUser = false;
                        dragSettleTimer.stop();
                        root.captureAnchor();
                        root.saveAnchor();
                    }
                    if (!pointer.pressed && root.resizingByUser)
                        root.finishUserResize();
                }
            }

            onPositionChanged: function(mouse) {
                /* 缩放中鼠标可能已拖出窗口，MouseArea 仍持有按下抓取，继续按
                   屏幕指针增量改外框；这里绝不能回落成 startSystemMove。 */
                if (root.resizingByUser) {
                    if (pointer.pressed) {
                        root.performManualResize(mouse.x, mouse.y);
                        dragSettleTimer.restart();
                    }
                    return;
                }
                if (root.layerShellActive && root.draggingByUser && pointer.pressed) {
                    root.updateLayerDrag(mouse.x, mouse.y);
                }
                if (!containsMouse)
                    return;
                if (root.sliderDragging && pointer.pressed) {
                    root.setOpacityFromX(mouse.x);
                    return;
                }
                if (root.fontScrollDragging && pointer.pressed) {
                    root.setFontFirstFromY(mouse.y);
                    return;
                }
                /* 拖动途中长时间停住导致兜底计时器先收起标记时，移动鼠标即恢复采集。 */
                if (pointer.pressed && root.pressedButton.length === 0
                        && root.pressedControl.length === 0) {
                    root.draggingByUser = true;
                    dragSettleTimer.restart();
                }
                root.hoveredButton = root.buttonAt(mouse.x, mouse.y);
                root.hoveredControl = root.panelControlAt(mouse.x, mouse.y);
                root.hoveredResizeEdges = root.resizeEdgesAt(mouse.x, mouse.y);
            }

            onPressed: function(mouse) {
                root.handlePointerPress(mouse.x, mouse.y, mouse.button);
            }

            onClicked: function(mouse) {
                if (mouse.button !== Qt.LeftButton)
                    return;
                const control = root.pressedControl;
                if (control.length > 0) {
                    root.pressedControl = "";
                    if (control !== "opacity" && control !== "fontScroll")
                        root.invokePanelControl(control);
                    return;
                }
                const hit = root.pressedButton;
                root.pressedButton = "";
                if (hit.length > 0)
                    root.invokeButton(hit);
            }

            onReleased: {
                if (root.resizingByUser) {
                    dragSettleTimer.stop();
                    root.finishUserResize();
                }
                if (root.draggingByUser) {
                    if (root.layerShellActive) {
                        root.applyLayerDragTick();
                        layerDragTimer.stop();
                    }
                    root.draggingByUser = false;
                    dragSettleTimer.stop();
                    root.captureAnchor();
                    root.saveAnchor();
                }
                if (root.sliderDragging) {
                    root.sliderDragging = false;
                    if (root.pressedControl === "opacity")
                        root.pressedControl = "";
                }
                if (root.fontScrollDragging) {
                    root.fontScrollDragging = false;
                    if (root.pressedControl === "fontScroll")
                        root.pressedControl = "";
                }
            }

            onCanceled: {
                root.pressedButton = "";
                root.hoveredButton = "";
                root.pressedControl = "";
                root.hoveredControl = "";
                root.sliderDragging = false;
                root.fontScrollDragging = false;
                if (root.resizingByUser) {
                    dragSettleTimer.stop();
                    root.finishUserResize();
                }
                if (root.draggingByUser) {
                    if (root.layerShellActive) {
                        root.applyLayerDragTick();
                        layerDragTimer.stop();
                    }
                    root.draggingByUser = false;
                    dragSettleTimer.stop();
                    root.captureAnchor();
                    root.saveAnchor();
                }
            }

            onWheel: function(wheel) {
                if (root.fontPickerOpen && !root.locked && wheel.angleDelta.y !== 0) {
                    root.scrollFontRows(wheel.angleDelta.y > 0 ? -3 : 3);
                    root.hoveredControl = root.panelControlAt(pointer.mouseX, pointer.mouseY);
                    wheel.accepted = true;
                }
            }
        }

    }
}
