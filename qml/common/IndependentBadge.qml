import QtQuick
import QtQuick.Layouts
import SwizuPlayer

/*! 独立歌单徽标：蓝底白字的文件夹 + 镂空音符。

    文件夹里嵌一枚音符，表示这是直接读取本地目录、拥有独立数据库的
    独立歌单；常规歌单一律不带这个标记。label 非空时在图标右侧补上
    文字，变成可自解释的胶囊标签（歌单详情页使用）。 */
Rectangle {
    id: root

    /*! 徽标高度。纯图标时同时是边长；带文字时是胶囊高度 */
    property real size: 18
    /*! 可选文字，空串表示只画图标 */
    property string label: ""

    readonly property bool hasLabel: label.length > 0
    readonly property real iconSize: size * (hasLabel ? 0.74 : 0.9)
    readonly property real padH: hasLabel ? size * 0.42 : 0

    implicitWidth: width
    implicitHeight: height
    width: hasLabel ? badgeRow.implicitWidth + padH * 2 : size
    height: size
    radius: hasLabel ? size / 2 : Math.max(4, size * 0.3)
    color: Constants.accent

    RowLayout {
        id: badgeRow
        anchors.centerIn: parent
        spacing: root.hasLabel ? root.size * 0.16 : 0

        Item {
            Layout.preferredWidth: root.iconSize
            Layout.preferredHeight: root.iconSize

            /* 文件夹盖在底下，音符用徽标底色重涂成镂空效果 */
            IconGlyph {
                id: folderGlyph
                anchors.centerIn: parent
                name: "folder"
                size: root.iconSize
                color: "#FFFFFF"
            }

            IconGlyph {
                /* 音符相对文件夹居中：右移 n/24，下移到文件夹内腔中心 */
                x: root.iconSize * 0.216
                y: root.iconSize * 0.271
                name: "note"
                size: root.iconSize * 0.62
                color: root.color
            }
        }

        Txt {
            visible: root.hasLabel
            text: root.label
            font.pixelSize: Math.max(11, Math.round(root.size * 0.5))
            font.weight: Font.DemiBold
            color: "#FFFFFF"
        }
    }
}
