pragma Singleton
import QtQuick

/*! 弹出层栈：所有自定义弹窗打开时登记、关闭时注销，由这里统一分配层级。

    层级按打开顺序递增，后打开的弹窗始终压在前面，例如从批量结果里打开的单曲检索
    会盖住批量弹窗，关闭后批量弹窗恢复为最上层。底层输入屏蔽由各弹窗使用
    ModalScrim / InputShield 完成，右键、滚轮与指针事件不会再穿透到页面或全局菜单。 */
QtObject {
    id: root

    readonly property int baseZ: 400
    readonly property int layerStep: 20

    /*! 按打开顺序保存的弹窗根对象；每次变更都替换整个数组以触发层级绑定。 */
    property var stack: []
    readonly property int count: stack.length
    readonly property bool modalOpen: count > 0
    readonly property var top: count > 0 ? stack[count - 1] : null

    function indexOf(item) {
        for (var i = 0; i < stack.length; ++i) {
            if (stack[i] === item)
                return i;
        }
        return -1;
    }

    function layerOf(item) {
        var i = indexOf(item);
        return i >= 0 ? baseZ + (i + 1) * layerStep : baseZ;
    }

    function sync(item, active) {
        if (!item)
            return;
        var i = indexOf(item);
        if (active && i < 0) {
            var opened = stack.slice();
            opened.push(item);
            stack = opened;
        } else if (!active && i >= 0) {
            var closed = stack.slice();
            closed.splice(i, 1);
            stack = closed;
        }
    }
}
