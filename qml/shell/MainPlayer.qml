import QtQuick
import QtQuick.Dialogs
import QtQuick.Effects
import QtQuick.Window
import SwizuPlayer

/*! 主装配：内容层占满整窗，播放条作为浮层压在底部。

    页面用 Loader 按需创建。四个主页面里同时只有一个可见，全部常驻的话，
    没打开的那些也照样占着整棵对象树和各自的列表代理——实测能到一百多兆。
    切页时销毁上一页，代价是回来时列表回到顶部，这个交换划算。 */
Item {
    id: root

    property int currentPage: 0          // 0 歌单 / 1 音乐库 / 2 设置
    property int openPlaylistId: -1
    /*! 当前等待元数据冲突选择的数据来源："backup" 或 "playlist" */
    property string conflictSource: ""
    readonly property int titleBarHeight: 38

    readonly property bool detailOpen: openPlaylistId >= 0

    function isPage(p) {
        return root.currentPage === p && !root.detailOpen;
    }

    /*! 开关正在播放页。收起时不能直接改 Loader 自己的 opened：那样 active
        立刻变假，页面连同关闭动画一起被销毁。必须交给页面先收起并 emit closed，
        由 Loader.fading 在 320ms 内撑住它。收起动画途中再点开则撤回定时器，
        让页面从当前位置重新滑回来。 */
    function toggleNowPlaying() {
        if (nowPlaying.opened) {
            if (nowPlaying.item)
                nowPlaying.item.close();
            else
                nowPlaying.opened = false;
            return;
        }
        exitTimer.stop();
        nowPlaying.fading = false;
        nowPlaying.opened = true;
        if (nowPlaying.item)
            nowPlaying.item.opened = true;
    }

    function openPlaylistPicker(ids) {
        playlistPicker.invoke(function(item) { item.open(ids); });
    }

    function openTrackProperties(trackId) {
        trackProperties.invoke(function(item) {
            if (Playlists.currentIsIndependent)
                item.openInfo(Playlists.trackProperties(trackId));
            else
                item.open(trackId);
        });
    }

    function openMetadataDialog(trackId, independent, playlistId, meta) {
        metadataDialog.invoke(function(item) {
            item.openTrack(trackId, independent, playlistId, meta);
        });
    }

    function openBatchMetadataDialog(independent, playlistId, name) {
        batchMetadataDialog.invoke(function(item) {
            item.openPlaylist(independent, playlistId, name);
        });
    }

    function openPlaylistEditorCreate(trackIds) {
        playlistEditor.invoke(function(item) { item.openCreate(trackIds); });
    }

    function openPlaylistEditorImport(folder) {
        playlistEditor.invoke(function(item) { item.openImportFolder(folder); });
    }

    function openPlaylistEditorIndependent(folder) {
        playlistEditor.invoke(function(item) { item.openCreateIndependent(folder); });
    }

    function openPlaylistEditorEdit(id, name) {
        playlistEditor.invoke(function(item) { item.openEdit(id, name); });
    }

    function openLoudnessDialog() {
        loudnessDialog.invoke(function(item) { item.open(); });
    }

    function openHealthDialog() {
        healthDialog.invoke(function(item) { item.open(); });
    }

    function openDuplicateDialog() {
        duplicateDialog.invoke(function(item) { item.open(); });
    }

    function openMissingTrackDialog(title, canRepair) {
        missingTrackDialog.invoke(function(item) { item.open(title, canRepair); });
    }

    function openMissingFolderDialog(id, name, folder) {
        missingFolderDialog.invoke(function(item) { item.open(id, name, folder); });
    }

    function openConflictDialog(conflicts) {
        conflictDialog.invoke(function(item) { item.open(conflicts); });
    }

    function openBackupFeatureConfirm() {
        backupFeatureConfirm.invoke(function(item) { item.opened = true; });
    }

    Component.onCompleted: {
        /* 主题必须在其它界面初始化之前恢复 */
        Constants.customBackgroundColor = String(Ui.value("customThemeBackgroundColor", Constants.customBackgroundColor.toString()));
        Constants.customForegroundColor = String(Ui.value("customThemeForegroundColor", Constants.customForegroundColor.toString()));
        Constants.customBackgroundImage = String(Ui.value("customThemeBackgroundImage", ""));
        const savedBlur = Number(Ui.value("customThemeBackgroundBlur", 0));
        Constants.customBackgroundBlur = isNaN(savedBlur) ? 0
                                                             : Math.max(0, Math.min(Constants.customBackgroundBlurMax, savedBlur));
        const savedOpacity = Number(Ui.value("customThemeBackgroundOpacity", 1));
        Constants.customBackgroundOpacity = isNaN(savedOpacity) ? 1 : Math.max(0, Math.min(1, savedOpacity));
        const savedFrosted = Ui.value("customThemeFrosted", false);
        Constants.customFrostedEnabled = savedFrosted === true || savedFrosted === 1
                                         || String(savedFrosted).toLowerCase() === "true"
                                         || String(savedFrosted) === "1";
        Constants.themeMode = Ui.value("themeMode", 0);
    }


    /* 全窗唯一的隐藏蒙版层：所有 GlassPanel 只在这里登记形状，蒙版随滚动实时移动。 */
    GlassMaskLayer {
        id: glassMask
        anchors.fill: parent
    }

    /* 底层场景容器：模态窗口和播放队列的实时磨砂从这里捕获底图、页面、播放条等真实画面。
       会用到实时磨砂的浮层都挂在它外面，捕获时不会把浮层自己算进去。 */
    Item {
        id: sceneRoot
        objectName: "swizuScene"
        anchors.fill: parent

    Rectangle {
        anchors.fill: parent
        /* 无底图的透明玻璃只让这层底色带 alpha，之上的文字、图标和图片始终不透明。 */
        color: Constants.frostedWindowClear
               ? Constants.withAlpha(Constants.bgBase, Constants.customBackgroundOpacity)
               : Constants.bgBase
    }

    /* 自定义主题的背景图：始终作为清晰原图铺满。毛玻璃开启时，全窗只生成一张模糊
       结果，由 MultiEffect 的蒙版限定到各卡片/边栏区域；其余区域显示清晰原图。 */
    Image {
        id: backdropSource
        anchors.fill: parent
        source: Constants.hasCustomBackdrop ? Constants.customBackgroundImage : ""
        fillMode: Image.PreserveAspectCrop
        /* 背景只需要覆盖当前窗口。按 64 像素量化目标尺寸，避免拖动窗口时
           每个像素变化都触发一次大图重新解码，同时不让原始超大图直接落地。 */
        sourceSize.width: Math.max(1, Math.ceil(width / 64) * 64)
        sourceSize.height: Math.max(1, Math.ceil(height / 64) * 64)
        asynchronous: true
        cache: true
        smooth: true
        visible: false
        /* 没有自定义背景时，隐藏的 sourceItem 不需要一张全窗离屏纹理。 */
        layer.enabled: Constants.hasCustomBackdrop
    }

    /* 首次开启毛玻璃时，MultiEffect 的 blurEnabled 如果只在隐藏状态或刚显示的同
       一帧里变成 true，模糊管线不会真正作用到画面上；必须等毛玻璃层已经可见并
       完成一帧绘制后再经历一次 false→true（等价于手动把模糊半径调到 0 再调回来）。
       这里用窗口的 frameSwapped 精确等到第一帧画完，再放行 blurEnabled，不依赖
       计时器或固定延时；关闭时立即收回。 */
    property bool blurEngaged: false
    property var blurEngageCallback: null

    function engageBlur() {
        if (blurEngaged || blurEngageCallback)
            return;
        const win = Window.window;
        if (!win) {
            Qt.callLater(sceneRoot.engageBlur);
            return;
        }
        const callback = function() { sceneRoot.finishBlurEngage(); };
        blurEngageCallback = callback;
        win.frameSwapped.connect(callback);
    }

    function finishBlurEngage() {
        disarmBlur();
        if (Constants.frostedSurfaceActive)
            blurEngaged = true;
    }

    function disarmBlur() {
        const win = Window.window;
        if (win && blurEngageCallback)
            win.frameSwapped.disconnect(blurEngageCallback);
        blurEngageCallback = null;
        blurEngaged = false;
    }

    Connections {
        target: Constants
        function onFrostedSurfaceActiveChanged() {
            if (Constants.frostedSurfaceActive)
                sceneRoot.engageBlur();
            else
                sceneRoot.disarmBlur();
        }
    }

    /* 卡片/边栏内部：模糊底图，半径可调；开关关闭或无蒙版区域不显示。 */
    MultiEffect {
        id: frostedBackdrop
        anchors.fill: parent
        source: backdropSource
        visible: Constants.hasCustomBackdrop && Constants.frostedSurfaceActive
                 && Constants.customBackgroundOpacity > 0.001
        opacity: Constants.customBackgroundOpacity
        autoPaddingEnabled: false
        blurEnabled: Constants.customBackgroundBlur > 0.001 && sceneRoot.blurEngaged
        blur: Math.min(1.0, Constants.customBackgroundBlur / Constants.customBackgroundBlurQualityMax)
        blurMax: Constants.customBackgroundBlurQualityMax
        blurMultiplier: Math.max(0.0, Constants.customBackgroundBlur / Constants.customBackgroundBlurQualityMax - 1.0)
        maskEnabled: true
        maskSource: glassMask
        maskThresholdMin: 0.5
        maskSpreadAtMin: 1.0
    }

    /* 清晰底图：毛玻璃开启时只画在蒙版之外，避免与模糊层叠加双重曝光。 */
    MultiEffect {
        id: crispBackdrop
        anchors.fill: parent
        source: backdropSource
        visible: Constants.hasCustomBackdrop && Constants.customBackgroundOpacity > 0.001
        opacity: Constants.customBackgroundOpacity
        autoPaddingEnabled: false
        maskEnabled: Constants.frostedSurfaceActive
        maskInverted: Constants.frostedSurfaceActive
        maskSource: glassMask
        maskThresholdMin: 0.5
        maskSpreadAtMin: 1.0
    }

    Item {
        id: body
        anchors.fill: parent

        SideBar {
            id: sideBar
            width: Constants.sidebarWidth
            /* 让出底部播放条：两块玻璃表面首尾相接，不在左下角叠出第二层模糊。 */
            height: Math.max(0, body.height - Constants.playerHeight)
            currentPage: root.currentPage
            openPlaylistId: root.openPlaylistId

            onNavigate: function(page) {
                root.currentPage = page;
                root.openPlaylistId = -1;
                /* 音乐库均衡的设置入口在设置页；独立歌单保留自己的均衡入口 */
                if (page === 2)
                    Loudness.activate(0);
            }
            onOpenPlaylist: function(id) {
                root.currentPage = 0;
                Playlists.open(id);
                root.openPlaylistId = id;
            }
            onCreateRequested: root.openPlaylistEditorCreate()
            onImportFolderRequested: libraryFolderImportDialog.invoke(function(item) { item.open(); })
            onImportIndependentRequested: independentFolderImportDialog.invoke(function(item) { item.open(); })
            onMenuRequested: function(items, x, y) { globalMenu.openAtScene(x, y, items); }
        }

        Item {
            id: pageHost
            anchors.left: sideBar.right
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.topMargin: root.titleBarHeight
            anchors.bottom: parent.bottom

            Loader {
                anchors.fill: parent
                active: root.isPage(0)
                asynchronous: true
                sourceComponent: Component {
                    PlaylistsPage {
                        onOpenPlaylist: function(id) {
                            Playlists.open(id);
                            root.openPlaylistId = id;
                        }
                        onCreateRequested: root.openPlaylistEditorCreate()
                        onImportFolderRequestedWith: function(folder) {
                            root.openPlaylistEditorImport(folder);
                        }
                        onIndependentCreateRequestedWith: function(folder) {
                            root.openPlaylistEditorIndependent(folder);
                        }
                    }
                }
            }

            Loader {
                anchors.fill: parent
                active: root.detailOpen
                asynchronous: true
                sourceComponent: Component {
                    PlaylistDetailPage {
                        overlayHost: root
                        playlistId: root.openPlaylistId
                        onBack: root.openPlaylistId = -1
                        onMenuRequested: function(items, x, y) { globalMenu.openAtScene(x, y, items); }
                        onPickerRequested: function(ids) { root.openPlaylistPicker(ids); }
                        onLoudnessRequested: {
                            Loudness.activate(Playlists.currentIsIndependent ? Playlists.currentId : 0);
                            root.openLoudnessDialog();
                        }
                        onPropertiesRequested: function(trackId) {
                            root.openTrackProperties(trackId);
                        }
                        onMetadataSearchRequested: function(trackId, meta) {
                            root.openMetadataDialog(trackId, Playlists.currentIsIndependent,
                                                    Playlists.currentId, meta);
                        }
                        onBatchMetadataRequested: {
                            root.openBatchMetadataDialog(Playlists.currentIsIndependent,
                                                         Playlists.currentId,
                                                         Playlists.currentName);
                        }
                        onEditRequested: root.openPlaylistEditorEdit(root.openPlaylistId,
                                                                     Playlists.currentName)
                    }
                }
            }

            Loader {
                anchors.fill: parent
                active: root.isPage(1)
                asynchronous: true
                sourceComponent: Component {
                    LibraryPage {
                        overlayHost: root
                        onMenuRequested: function(items, x, y) { globalMenu.openAtScene(x, y, items); }
                        onPickerRequested: function(ids) { root.openPlaylistPicker(ids); }
                        onPropertiesRequested: function(trackId) { root.openTrackProperties(trackId); }
                        onMetadataSearchRequested: function(trackId, meta) {
                            root.openMetadataDialog(trackId, false, -1, meta);
                        }
                    }
                }
            }

            Loader {
                anchors.fill: parent
                active: root.isPage(2)
                asynchronous: true
                sourceComponent: Component {
                    SettingsPage {
                        onLoudnessRequested: { Loudness.activate(0); root.openLoudnessDialog(); }
                        onHealthRequested: root.openHealthDialog()
                        onDuplicateRequested: root.openDuplicateDialog()
                    }
                }
            }
        }
    }

    /* 播放条身后的内容一起磨砂：页面可以延伸到播放条后面，但进入这条带之后，
       底图和页面内容必须一起模糊，不能再露出清晰的行文字。
       这里把条带重新合成一遍：模糊后的底图条带垫底，再叠模糊后的页面内容条带，
       盖住原来的清晰绘制；播放条自身的半透明玻璃仍按原样叠在最上面。 */
    Item {
        id: barFrost
        /* 多取一截上方内容作为模糊采样的余量，只显示播放条范围内的部分。 */
        readonly property real bleed: Constants.customBackgroundBlurMax
        visible: Constants.frostedSurfaceActive && Constants.customBackgroundBlur > 0.001
        x: pageHost.x
        y: root.height - Constants.playerHeight
        width: pageHost.width
        height: Constants.playerHeight
        clip: true

        ShaderEffectSource {
            id: barBackdropSource
            sourceItem: backdropSource
            /* 只取页面这一列的底图，和下方条带等宽，避免整窗底图被横向压扁。 */
            sourceRect: Qt.rect(pageHost.x, backdropSource.height - barFrost.height - barFrost.bleed,
                                pageHost.width, barFrost.height + barFrost.bleed)
            live: false
            recursive: true
        }

        ShaderEffectSource {
            id: barContentSource
            sourceItem: pageHost
            sourceRect: Qt.rect(0, pageHost.height - barFrost.height - barFrost.bleed,
                                pageHost.width, barFrost.height + barFrost.bleed)
            live: false
            recursive: true
        }

        /* 两个源都不常驻 live：live 会让它们每帧重录条带并重算两次模糊，空闲时也在持续占 GPU。
           改为只在窗口本来就有帧要出（滚动、悬停动画、图片加载等）时补录一次，
           窗口静止后不再调度任何新帧，GPU 占用自然回落到零。 */
        function refreshCapture() {
            barBackdropSource.scheduleUpdate();
            barContentSource.scheduleUpdate();
        }

        property bool selfScheduled: false
        property var watchedWindow: null
        property var frameCallback: null

        /* 手动补录一帧并记下这一帧是自己排的，避免帧回调再次排帧形成自激循环。 */
        function requestCapture() {
            refreshCapture();
            selfScheduled = true;
        }

        /* 仅在窗口因为别的内容变化正在出帧时跟随刷新。自己排出的那一帧直接跳过，
           后续没有真实变化就再也没有新帧，空闲时不会持续重录。 */
        function onFrameAnimating() {
            if (!visible)
                return;
            if (selfScheduled) {
                selfScheduled = false;
                return;
            }
            refreshCapture();
            selfScheduled = true;
        }

        Component.onCompleted: {
            if (visible)
                Qt.callLater(requestCapture);
            watchedWindow = Window.window;
            frameCallback = onFrameAnimating;
            if (watchedWindow)
                watchedWindow.afterAnimating.connect(frameCallback);
        }
        Component.onDestruction: {
            if (watchedWindow && frameCallback)
                watchedWindow.afterAnimating.disconnect(frameCallback);
        }
        onVisibleChanged: {
            if (!visible) {
                selfScheduled = false;
                return;
            }
            Qt.callLater(requestCapture);
        }
        onWidthChanged: if (visible) requestCapture()
        onHeightChanged: if (visible) requestCapture()

        /* 底图强度低于 100% 时，这里与全窗底色保持一致。 */
        Rectangle {
            anchors.fill: parent
            color: Constants.bgBase
        }

        MultiEffect {
            x: 0
            y: -barFrost.bleed
            width: barFrost.width
            height: barFrost.height + barFrost.bleed
            source: barBackdropSource
            opacity: Constants.customBackgroundOpacity
            autoPaddingEnabled: false
            blurEnabled: Constants.customBackgroundBlur > 0.001
            blur: Math.min(1.0, Constants.customBackgroundBlur / Constants.customBackgroundBlurQualityMax)
            blurMax: Constants.customBackgroundBlurQualityMax
            blurMultiplier: Math.max(0.0, Constants.customBackgroundBlur / Constants.customBackgroundBlurQualityMax - 1.0)
        }

        MultiEffect {
            x: 0
            y: -barFrost.bleed
            width: barFrost.width
            height: barFrost.height + barFrost.bleed
            source: barContentSource
            autoPaddingEnabled: false
            blurEnabled: Constants.customBackgroundBlur > 0.001
            blur: Math.min(1.0, Constants.customBackgroundBlur / Constants.customBackgroundBlurQualityMax)
            blurMax: Constants.customBackgroundBlurQualityMax
            blurMultiplier: Math.max(0.0, Constants.customBackgroundBlur / Constants.customBackgroundBlurQualityMax - 1.0)
        }
    }

    PlayerBar {
        id: playerBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: Constants.playerHeight
        z: 10

        onQueueRequested: queuePanel.opened = !queuePanel.opened
        /* 播放条那块封面是同一个开关：开着时走页面的收起动画，不直接销毁 Loader */
        onCoverRequested: root.toggleNowPlaying()
        /* 播放条「词」按钮右键菜单，复用全局上下文菜单 */
        onMenuRequested: function(items, x, y) { globalMenu.openAtScene(x, y, items); }
    }

    /* 正在播放：封面大图 + 歌词。关掉时整个界面树一并销毁，
       模糊底图和歌词列表都不必在看不见的时候占着内存。 */
    Loader {
        id: nowPlaying
        anchors.fill: parent

        property bool opened: false
        /*! 界面还在，但已经在收起了。

            收起时不能立刻销毁：组件内部的滑出动画要播完才有动画可看。
            先挂着，等定时器到点再拆。 */
        property bool fading: false

        active: opened || fading
        asynchronous: true
        /* 实例化完成的这一刻把 opened 置真，内部的滑入动画才会起播；
           若加载期间用户已经收起则不再打开 */
        onLoaded: {
            if (nowPlaying.opened)
                item.opened = true;
        }
        sourceComponent: Component {
            NowPlayingPage {
                coverSource: Player.coverPath && Player.coverPath.length > 0
                             ? Player.coverPath : Constants.coverPlaceholder
                onClosed: {
                    /* 先把 alive 挂住，再触发收起。
                       顺序反过来的话，opened 置假的那一瞬间 active 就变假，
                       界面当场销毁，紧接着 fading 又把它拉回来重建——
                       看到的就是「消失一下，再滑进来」。 */
                    nowPlaying.fading = true;
                    nowPlaying.opened = false;
                    exitTimer.restart();
                }
            }
        }
    }

    /* 等滑出动画播完再销毁。时长比组件里的过渡略长，留一点余量。 */
    Timer {
        id: exitTimer
        interval: 320
        onTriggered: nowPlaying.fading = false
    }

    }

    /* 队列面板要捕获身后的真实画面做磨砂，所以不能放在 sceneRoot 里，否则会拍到
       自己。在这里它与标题栏仍是 sceneRoot 的兄弟，z 值保证页面 < 队列 < 标题栏。 */
    Loader {
        id: queuePanel
        anchors.fill: parent
        z: 20

        property bool opened: false
        /*! 同正在播放页：收起动画播完之前不能拆 */
        property bool fading: false

        active: opened || fading
        asynchronous: true
        onLoaded: item.opened = true
        sourceComponent: Component {
            QueuePanel {
                onClosed: {
                    /* 同正在播放页：先挂住再用 opened 触发收起 */
                    queuePanel.fading = true;
                    queuePanel.opened = false;
                    queueExitTimer.restart();
                }
                /* 队列整批收藏：面板只管发出请求，挑歌单是外层的活 */
                onCollectRequested: {
                    queuePanel.fading = true;
                    queuePanel.opened = false;
                    queueExitTimer.restart();
                    if (Playback.queueCollectible)
                        root.openPlaylistPicker(Playback.queueTrackIds());
                }
            }
        }
    }

    Timer {
        id: queueExitTimer
        interval: 220
        onTriggered: queuePanel.fading = false
    }

    /* 透明自绘标题栏直接浮在界面之上：左侧叠在侧栏玻璃上，右侧叠在内容背景上，
       没有独立底色与分隔线，整窗像一块连续的表面。 */
    WindowTitleBar {
        id: windowTitleBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        height: root.titleBarHeight
        z: 300
        targetWindow: Window.window
    }

    /* 全局上下文菜单：始终位于播放条、队列面板之上 */
    ActionMenu {
        id: globalMenu
        z: 1000
    }

    /* 挑歌单：居中弹出，各页面通过 pickerRequested 唤起 */
    LazyDialogLoader {
        id: playlistPicker
        sourceComponent: Component {
            PlaylistPickerDialog {
                onCreateRequested: function(trackIds) {
                    playlistPicker.item.close();
                    root.openPlaylistEditorCreate(trackIds);
                }
            }
        }
    }

    /* 曲目属性：只读信息 + 文件位置 */
    LazyDialogLoader {
        id: trackProperties
        sourceComponent: Component { TrackPropertiesDialog {} }
    }

    /* 在线音乐信息检索：音乐库与独立歌单的曲目右键入口共用 */
    LazyDialogLoader {
        id: metadataDialog
        sourceComponent: Component {
            OnlineMetadataDialog {
                onClosed: MetadataSearch.resumePlaylistMetadata()
            }
        }
    }

    /* 全歌单获取元数据：歌单详情菜单进入，支持只补缺失、覆盖指定项与全部覆盖 */
    LazyDialogLoader {
        id: batchMetadataDialog
        sourceComponent: Component {
            BatchMetadataDialog {
                onManualSearchRequested: function(trackId, independent, playlistId, meta) {
                    root.openMetadataDialog(trackId, independent, playlistId, meta);
                }
            }
        }
    }

    /* 歌单编辑：新建与编辑共用同一个框 */
    LazyDialogLoader {
        id: playlistEditor
        sourceComponent: Component { PlaylistEditorDialog {} }
    }

    /* 侧栏加号菜单的目录选择：与歌单页顶部按钮走同一套编辑器流程 */
    LazyDialogLoader {
        id: libraryFolderImportDialog
        sourceComponent: Component {
            FolderDialog {
                title: "选择要导入的文件夹"
                onAccepted: root.openPlaylistEditorImport(selectedFolder)
            }
        }
    }

    LazyDialogLoader {
        id: independentFolderImportDialog
        sourceComponent: Component {
            FolderDialog {
                title: "选择独立歌单所在的文件夹"
                onAccepted: root.openPlaylistEditorIndependent(selectedFolder)
            }
        }
    }

    /* 音量均衡：音乐库入口在设置页，独立歌单从自己的详情页唤起同一个对话框 */
    LazyDialogLoader {
        id: loudnessDialog
        sourceComponent: Component { LoudnessDialog {} }
    }

    /* 缺失文件弹窗：曲目统一描述 + 来源决定能否另选新路径 */
    LazyDialogLoader {
        id: missingTrackDialog
        sourceComponent: Component { MissingTrackDialog {} }
    }

    /* 独立歌单目录不存在弹窗 */
    LazyDialogLoader {
        id: missingFolderDialog
        sourceComponent: Component {
            MissingFolderDialog {
                onPlaylistRemoved: {
                    if (root.openPlaylistId === missingFolderDialog.item.playlistId) {
                        root.openPlaylistId = -1;
                        root.currentPage = 0;
                    }
                }
            }
        }
    }

    /* 音乐库文件检查结果 */
    LazyDialogLoader {
        id: healthDialog
        sourceComponent: Component { LibraryHealthDialog {} }
    }

    /* 音乐特征查重结果；全盘查重结束且存在重复组时自动打开 */
    LazyDialogLoader {
        id: duplicateDialog
        sourceComponent: Component { DuplicateDialog {} }
    }

    /* 系统回收站不可安全使用时按卷询问：默认应用回收站，绝不自动永久删除 */
    DuplicateVolumeDialog {
        id: duplicateVolumeDialog
        opened: Duplicate.pendingVolume.count > 0
    }

    Connections {
        target: Duplicate
        function onScanCompleted(groups, presentWindow) {
            /* 启动时后台续跑不自动弹窗；用户在界面主动发起或重试扫描才展示结果。 */
            if (presentWindow && (groups > 0 || Duplicate.fingerprintFailureCount > 0 || Duplicate.mismatches.length > 0))
                root.openDuplicateDialog();
        }
    }

    /* 桌面歌词悬浮窗：置顶透明窗口，显示状态由 DesktopLyrics 持久化管理 */
    Loader {
        id: desktopLyrics
        active: DesktopLyrics.enabled
        asynchronous: true
        sourceComponent: Component { DesktopLyricsWindow {} }
    }

    /* 一次性结果提示 */
    Toast {
        id: toast
        z: 950
    }

    /* 元数据冲突：整体数据导入与独立歌单导入共用同一个逐项比对对话框 */
    LazyDialogLoader {
        id: conflictDialog
        sourceComponent: Component {
            MetadataConflictDialog {
                onResolved: function(choices) {
                    if (root.conflictSource === "backup")
                        Backup.resolveImportConflicts(choices);
                    else
                        Playlists.resolveImportConflicts(choices);
                    root.conflictSource = "";
                }
                onCancelled: {
                    if (root.conflictSource === "backup")
                        Backup.cancelImportConflicts();
                    else
                        Playlists.cancelImportConflicts();
                    root.conflictSource = "";
                }
            }
        }
    }

    /* 备份带特征去重而本机未开启时询问；关闭/取消按不开启处理，不会自动永久删除任何文件。 */
    LazyDialogLoader {
        id: backupFeatureConfirm
        sourceComponent: Component {
            ConfirmDialog {
                title: "是否为当前软件开启特征去重？"
                message: "这份备份包含音乐特征指纹，说明备份端开启了特征去重；当前软件尚未开启。\n\n开启后可以复用备份内的指纹，把剩余音乐与音乐库及彼此做严格比对，并按高音质、音乐库原有内容、压缩包内音频的优先顺序管理重复项。开启后也会按设置建立本机特征库。"
                confirmText: "开启并复用"
                cancelText: "不开启"
                danger: false
                onConfirmed: Backup.resolveImportFeatureDecision(true)
                onCancelled: Backup.resolveImportFeatureDecision(false)
            }
        }
    }

    Connections {
        target: Backup
        function onImportFeatureDecisionRequested() { root.openBackupFeatureConfirm(); }
    }

    Connections {
        target: App
        /* 各服务的提示都汇总到组合根这一个出口 */
        function onNotice(text) { toast.show(text); }
    }

    Connections {
        target: Playback
        function onFileMissing(title, canRepair) { root.openMissingTrackDialog(title, canRepair); }
    }

    Connections {
        target: Backup
        function onImportConflictsRequested(conflicts) {
            root.conflictSource = "backup";
            root.openConflictDialog(conflicts);
        }
    }

    Connections {
        target: Playlists
        function onMetadataConflictsRequested(conflicts) {
            root.conflictSource = "playlist";
            root.openConflictDialog(conflicts);
        }
    }

    Connections {
        target: Playlists
        function onDirectoryMissing(playlistId, name, folder) {
            root.openMissingFolderDialog(playlistId, name, folder);
        }
    }
}
