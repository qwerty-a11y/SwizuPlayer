import QtQuick

/*! 统一输入屏蔽层：吃掉鼠标全部按键、滚轮与悬停，防止操作穿透到下层界面。
    作为弹窗内容区的守卫时由内容控件优先接收；作为整窗遮罩时只把左键转成关闭请求，
    右键与中键同样被吞掉，不会唤出背景的右键菜单。 */
MouseArea {
    id: root

    anchors.fill: parent
    acceptedButtons: Qt.AllButtons
    hoverEnabled: true
    preventStealing: true

    signal leftClicked()

    onClicked: function(mouse) {
        if (mouse.button === Qt.LeftButton)
            root.leftClicked();
    }
    onWheel: function(wheel) { wheel.accepted = true }
}
