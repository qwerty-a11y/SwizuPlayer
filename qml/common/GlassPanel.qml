import QtQuick
import QtQuick.Effects
import QtQuick.Window
import SwizuPlayer

/*! 玻璃表面只负责半透明底色和内容，不保存任何背景副本。
    开启有底图毛玻璃时，它在隐藏的 GlassMaskLayer 中维护一个同位置、同大小的圆角蒙版，
    由 MainPlayer 的单个 MultiEffect 对所有蒙版区域背后的底图做模糊。

    浮在其它内容之上的模态面板（blursBehind: true）背后不只是底图，还有页面、侧栏、
    播放条等内容，单靠底图蒙版挡不住清晰的前景。这时额外实时捕获窗口底层场景
    （swizuScene）中与面板重合的区域，按同一组全局模糊参数处理后盖在面板里，
    再叠回半透明表面色与描边，得到与全局一致的磨砂玻璃。 */
Rectangle {
    id: root

    property var maskShape: null
    property var maskLayer: null
    readonly property bool glassActive: Constants.frostedSurfaceActive && root.width > 0 && root.height > 0

    /*! 浮层/模态窗口设为 true，把身后的实际画面一起磨砂。 */
    property bool blursBehind: false
    property Item sceneSource: null
    property bool liveWanted: false
    property rect liveCaptureRect: Qt.rect(0, 0, 0, 0)
    readonly property real liveBleed: Constants.customBackgroundBlurMax
    readonly property bool liveBlurActive: root.blursBehind && root.liveWanted
                                               && Constants.customBackgroundBlur > 0.001
    property var watchedWindow: null
    property var frameCallback: null

    function locateLayer(node) {
        if (!node)
            return null;
        if (node.objectName === "swizuGlassMaskLayer")
            return node;
        const kids = node.children;
        if (!kids)
            return null;
        for (let i = 0; i < kids.length; ++i) {
            const found = locateLayer(kids[i]);
            if (found)
                return found;
        }
        return null;
    }

    function locateScene(node) {
        if (!node)
            return null;
        if (node.objectName === "swizuScene")
            return node;
        const kids = node.children;
        if (!kids)
            return null;
        for (let i = 0; i < kids.length; ++i) {
            const found = root.locateScene(kids[i]);
            if (found)
                return found;
        }
        return null;
    }

    function effectivelyVisible() {
        let item = root;
        while (item) {
            if (!item.visible || item.opacity <= 0.001)
                return false;
            if (item === Window.window)
                break;
            item = item.parent;
        }
        return true;
    }

    function syncMask() {
        const shape = root.maskShape;
        if (!shape)
            return;
        if (!Constants.frostedSurfaceActive || !root.effectivelyVisible() || root.width <= 0 || root.height <= 0) {
            shape.opacity = 0;
            return;
        }
        const origin = root.mapToItem(null, 0, 0);
        let r = Qt.rect(origin.x, origin.y, root.width, root.height);
        /* 被 Flickable / GridView 视口裁掉的部分不能留下蒙版。 */
        let ancestor = root.parent;
        while (ancestor) {
            if (ancestor.clip === true) {
                const ao = ancestor.mapToItem(null, 0, 0);
                const a = Qt.rect(ao.x, ao.y, ancestor.width, ancestor.height);
                const x1 = Math.max(r.x, a.x), y1 = Math.max(r.y, a.y);
                const x2 = Math.min(r.x + r.width, a.x + a.width);
                const y2 = Math.min(r.y + r.height, a.y + a.height);
                r = Qt.rect(x1, y1, Math.max(0, x2 - x1), Math.max(0, y2 - y1));
            }
            ancestor = ancestor.parent;
        }
        const win = Window.window;
        if (win) {
            const x1 = Math.max(r.x, 0), y1 = Math.max(r.y, 0);
            const x2 = Math.min(r.x + r.width, win.width);
            const y2 = Math.min(r.y + r.height, win.height);
            r = Qt.rect(x1, y1, Math.max(0, x2 - x1), Math.max(0, y2 - y1));
        }
        if (r.width < 1 || r.height < 1) {
            shape.opacity = 0;
            return;
        }
        shape.x = Math.round(r.x);
        shape.y = Math.round(r.y);
        shape.width = Math.round(r.width);
        shape.height = Math.round(r.height);
        shape.radius = root.radius;
        shape.opacity = 1;
    }

    function attachMask() {
        const win = Window.window;
        if (!win)
            return;
        const layer = root.locateLayer(win.contentItem);
        if (!layer)
            return;
        if (root.maskShape && root.maskLayer === layer)
            return;
        /* 蒙版层随毛玻璃开关销毁/新建：旧形状已随旧层销毁，需要在新层重新登记。 */
        root.maskLayer = layer;
        root.maskShape = layer.createShape();
        layer.layerDestroyed.connect(function() {
            if (root.maskLayer === layer) {
                root.maskShape = null;
                root.maskLayer = null;
            }
        });
        root.syncMask();
    }

    function attachScene() {
        if (!root.blursBehind || root.sceneSource)
            return;
        const win = Window.window;
        if (!win)
            return;
        root.sceneSource = root.locateScene(win.contentItem);
    }

    /* 捕获范围比面板四周各多一截，给模糊采样留余量，只把面板范围内的结果裁出来。 */
    function syncBackdrop() {
        if (!root.blursBehind || Constants.customBackgroundBlur <= 0.001) {
            if (root.liveWanted)
                root.liveWanted = false;
            return;
        }
        if (!Constants.frostedSurfaceActive || !root.sceneSource || root.width <= 0 || root.height <= 0
                || !root.effectivelyVisible()) {
            if (root.liveWanted)
                root.liveWanted = false;
            return;
        }
        const origin = root.mapToItem(root.sceneSource, 0, 0);
        const b = root.liveBleed;
        const nx = Math.round(origin.x - b);
        const ny = Math.round(origin.y - b);
        const nw = Math.round(root.width + b * 2);
        const nh = Math.round(root.height + b * 2);
        const rc = root.liveCaptureRect;
        let dirty = false;
        if (rc.x !== nx || rc.y !== ny || rc.width !== nw || rc.height !== nh) {
            root.liveCaptureRect = Qt.rect(nx, ny, nw, nh);
            dirty = true;
        }
        if (!root.liveWanted) {
            root.liveWanted = true;
            dirty = true;
        }
        /* 快照只在弹窗出现或几何变化时录一次，之后空闲不再重录；
           模态框打开期间底层本来就被遮住，不需要跟着后台画面逐帧更新。 */
        if (dirty)
            liveSnapshot.scheduleUpdate();
    }

    /*! 底层内容发生换曲、换词等真实变化时补录一次；不跟随逐帧动画刷新。
        播放均衡器等无限动画会让窗口持续出帧，逐帧捕获整块底层场景会把 GPU 拖满。 */
    function refreshLiveSnapshot() {
        if (root.liveWanted && root.blursBehind && root.sceneSource)
            liveSnapshot.scheduleUpdate();
    }

    /* 祖先滚动或动画会改变 mapToItem() 的结果，但静止窗口没有必要每 16ms
       轮询一次。afterAnimating 只在 Qt Quick 真正准备绘制动画帧时触发，
       因此滚动时仍能跟手，静止时不再产生定时器事件和蒙版重绘。 */
    function syncAnimatedGeometry() {
        if (!root.visible || !Constants.frostedSurfaceActive)
            return;
        root.syncMask();
        if (root.blursBehind)
            root.syncBackdrop();
    }

    function attachFrameWatcher() {
        if (root.watchedWindow)
            return;
        const win = Window.window;
        if (!win)
            return;
        root.watchedWindow = win;
        root.frameCallback = root.syncAnimatedGeometry;
        root.watchedWindow.afterAnimating.connect(root.frameCallback);
    }

    /* 异步 Loader 中的面板可能在窗口/蒙版尚未就绪时完成创建；延后一帧再试一次。 */
    Component.onCompleted: {
        root.attachMask();
        Qt.callLater(root.attachMask);
        root.attachScene();
        Qt.callLater(root.attachScene);
        root.syncBackdrop();
        root.attachFrameWatcher();
        Qt.callLater(root.attachFrameWatcher);
    }
    Component.onDestruction: {
        if (root.maskShape)
            root.maskShape.destroy();
        if (root.watchedWindow && root.frameCallback)
            root.watchedWindow.afterAnimating.disconnect(root.frameCallback);
    }
    onGlassActiveChanged: { root.attachMask(); if (root.maskShape) root.syncMask(); root.attachScene(); root.syncBackdrop(); }
    onBlursBehindChanged: { root.attachScene(); root.syncBackdrop(); }
    onSceneSourceChanged: root.syncBackdrop()
    onVisibleChanged: { root.attachMask(); root.syncMask(); root.attachScene(); root.syncBackdrop(); root.attachFrameWatcher(); }
    onParentChanged: { root.attachMask(); root.attachScene(); root.syncBackdrop(); root.attachFrameWatcher(); }
    onWidthChanged: { root.syncMask(); root.syncBackdrop(); }
    onHeightChanged: { root.syncMask(); root.syncBackdrop(); }
    onRadiusChanged: root.syncMask()
    onXChanged: { root.syncMask(); root.syncBackdrop(); }
    onYChanged: { root.syncMask(); root.syncBackdrop(); }

    Connections {
        target: Constants
        function onCustomBackgroundBlurChanged() { root.syncBackdrop(); }
    }

    /* 兜底重试：已切到设置页等异步页面但形状尚未登记时，不让蒙版永久缺失。 */
    Timer {
        interval: 40
        repeat: true
        running: (root.maskShape === null || root.maskLayer === null || (root.blursBehind && root.sceneSource === null))
                 && Constants.frostedSurfaceActive && root.visible
        onTriggered: {
            root.attachMask();
            root.attachScene();
            root.syncBackdrop();
        }
    }

    /* 仅 blursBehind 面板在运行时合成；普通卡片/边栏不创建任何额外纹理。 */
    Item {
        id: liveFrost
        anchors.fill: parent
        visible: root.liveBlurActive

        ShaderEffectSource {
            id: liveSnapshot
            sourceItem: root.sceneSource
            sourceRect: root.liveCaptureRect
            /* 不用 live：这里的源是整窗底层场景，live 会让它与所有动画一起持续重录。 */
            live: false
            recursive: true
        }

        MultiEffect {
            x: -root.liveBleed
            y: -root.liveBleed
            width: root.width + root.liveBleed * 2
            height: root.height + root.liveBleed * 2
            source: liveSnapshot
            autoPaddingEnabled: false
            blurEnabled: Constants.customBackgroundBlur > 0.001
            blur: Math.min(1.0, Constants.customBackgroundBlur / Constants.customBackgroundBlurQualityMax)
            blurMax: Constants.customBackgroundBlurQualityMax
            blurMultiplier: Math.max(0.0, Constants.customBackgroundBlur / Constants.customBackgroundBlurQualityMax - 1.0)
            maskEnabled: true
            maskSource: liveMask
            maskThresholdMin: 0.5
            maskSpreadAtMin: 1.0
        }

        /* 蒙版纹理比面板大一圈，只在面板轮廓内留下白色圆角矩形。 */
        Rectangle {
            id: liveMask
            x: -root.liveBleed
            y: -root.liveBleed
            width: root.width + root.liveBleed * 2
            height: root.height + root.liveBleed * 2
            color: "transparent"
            visible: false
            layer.enabled: true

            Rectangle {
                x: root.liveBleed
                y: root.liveBleed
                width: root.width
                height: root.height
                radius: root.radius
                color: Constants.maskColor
                antialiasing: true
            }
        }

        /* 模糊快照把原来的清晰内容整个盖住，这里把表面着色和描边重新叠回去。 */
        Rectangle {
            anchors.fill: parent
            radius: root.radius
            antialiasing: true
            color: root.color
            border.width: root.border.width
            border.color: root.border.color
        }
    }
}
