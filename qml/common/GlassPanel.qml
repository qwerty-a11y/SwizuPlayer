import QtQuick
import QtQuick.Window
import SwizuPlayer

/*! 玻璃表面只负责半透明底色和内容，不保存任何背景副本。
    开启有底图毛玻璃时，它在隐藏的 GlassMaskLayer 中维护一个同位置、同大小的圆角蒙版，
    由 MainPlayer 的单个 MultiEffect 对所有蒙版区域背后的底图做模糊。 */
Rectangle {
    id: root

    property var maskShape: null
    property var maskLayer: null
    property string maskSignature: ""
    readonly property bool glassActive: Constants.frostedSurfaceActive && root.width > 0 && root.height > 0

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
            if (shape.opacity !== 0) { shape.opacity = 0; root.maskSignature = ""; if (root.maskLayer) root.maskLayer.invalidate(); }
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
            if (shape.opacity !== 0) { shape.opacity = 0; root.maskSignature = ""; if (root.maskLayer) root.maskLayer.invalidate(); }
            return;
        }
        shape.x = Math.round(r.x);
        shape.y = Math.round(r.y);
        shape.width = Math.round(r.width);
        shape.height = Math.round(r.height);
        shape.radius = root.radius;
        shape.opacity = 1;
        const sig = [shape.x, shape.y, shape.width, shape.height, shape.radius, shape.opacity].join(",");
        if (sig !== root.maskSignature) {
            root.maskSignature = sig;
            if (root.maskLayer)
                root.maskLayer.invalidate();
        }
    }

    function attachMask() {
        if (root.maskShape)
            return;
        const win = Window.window;
        if (!win)
            return;
        const layer = root.locateLayer(win.contentItem);
        if (!layer)
            return;
        root.maskShape = layer.createShape();
        root.maskLayer = layer;
        root.syncMask();
    }

    /* 异步 Loader 中的面板可能在窗口/蒙版尚未就绪时完成创建；延后一帧再试一次。 */
    Component.onCompleted: { root.attachMask(); Qt.callLater(root.attachMask); }
    Component.onDestruction: if (root.maskShape) root.maskShape.destroy()
    onGlassActiveChanged: { root.attachMask(); if (root.maskShape) root.syncMask(); }
    onVisibleChanged: { root.attachMask(); root.syncMask(); }
    onParentChanged: root.attachMask()
    onWidthChanged: root.syncMask()
    onHeightChanged: root.syncMask()
    onRadiusChanged: root.syncMask()
    onXChanged: root.syncMask()
    onYChanged: root.syncMask()

    /* mapToItem 不是响应式绑定，用轻量定时同步几何；只更新几个矩形坐标，不重算底图。 */
    Timer {
        interval: 16
        repeat: true
        running: root.maskShape !== null && Constants.frostedSurfaceActive && root.visible
        onTriggered: root.syncMask()
    }

    /* 兜底重试：已切到设置页等异步页面但形状尚未登记时，不让蒙版永久缺失。 */
    Timer {
        interval: 80
        repeat: true
        running: root.maskShape === null && Constants.frostedSurfaceActive && root.visible
        onTriggered: root.attachMask()
    }
}
