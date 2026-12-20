import QtQuick
import SwizuPlayer

/*! 模态弹窗统一遮罩：显示主题遮罩色，并用 InputShield 拦住左键、右键、中键与滚轮。
    点击遮罩只会通过 dismissed 请求关闭；弹窗本体放在遮罩之后即可正常盖在它上方。 */
Item {
    id: root

    anchors.fill: parent
    signal dismissed()

    Rectangle {
        anchors.fill: parent
        color: Constants.scrim
    }

    InputShield {
        onLeftClicked: root.dismissed()
    }
}
