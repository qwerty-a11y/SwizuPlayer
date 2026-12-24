import QtQuick

/*!
    按需创建一个带 opened 属性的对话框。

    对话框本身仍然是原来的 QML 组件，只有第一次调用 invoke() 时才实例化；
    关闭后释放对象树，避免所有功能弹窗在主界面闲置时常驻。
*/
Item {
    id: root

    property Component sourceComponent
    property bool active: false
    property bool autoUnload: true
    property bool openedOnce: false
    property var pendingCall: null
    readonly property var item: loader.item

    anchors.fill: parent

    function invoke(call) {
        if (typeof call !== "function")
            return;
        pendingCall = call;
        active = true;
        if (loader.item)
            runPending();
    }

    function runPending() {
        const call = pendingCall;
        pendingCall = null;
        if (!call || !loader.item)
            return;
        openedOnce = true;
        call(loader.item);
    }

    function dialogIsOpen(dialog) {
        if (!dialog)
            return false;
        return typeof dialog.opened === "boolean" ? dialog.opened : dialog.visible === true;
    }

    function unload() {
        pendingCall = null;
        openedOnce = false;
        active = false;
    }

    Loader {
        id: loader
        anchors.fill: parent
        active: root.active
        asynchronous: true
        sourceComponent: root.sourceComponent
        onLoaded: root.runPending()
    }

    Connections {
        target: loader.item
        ignoreUnknownSignals: true

        function unloadIfClosed() {
            if (!root.autoUnload || !root.openedOnce || !loader.item || root.dialogIsOpen(loader.item))
                return;
            const dialog = loader.item;
            Qt.callLater(function() {
                if (loader.item === dialog && !root.dialogIsOpen(dialog))
                    root.unload();
            });
        }

        function onOpenedChanged() { unloadIfClosed(); }
        function onVisibleChanged() { unloadIfClosed(); }
    }
}
