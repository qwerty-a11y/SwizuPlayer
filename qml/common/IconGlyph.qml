import QtQuick
import QtQuick.Shapes
import SwizuPlayer
import "IconData.js" as IconData

/*! 单色矢量图标：size 缩放，color 着色，无需图片资源 */
Item {
    id: root

    property string name: "play"
    property color color: Constants.ink
    property real size: 24
    property real strokeWidth: 0        // >0 时用描边渲染（当前图标均为填充）

    implicitWidth: size
    implicitHeight: size

    readonly property string pathData: IconData.map[root.name] !== undefined ? IconData.map[root.name] : ""
    readonly property real viewBoxSize: IconData.viewBoxes[root.name] !== undefined ? IconData.viewBoxes[root.name] : 24

    Shape {
        anchors.centerIn: parent
        width: root.viewBoxSize
        height: root.viewBoxSize
        scale: root.size / root.viewBoxSize
        antialiasing: true

        ShapePath {
            fillColor: root.strokeWidth > 0 ? "transparent" : root.color
            strokeColor: root.strokeWidth > 0 ? root.color : "transparent"
            strokeWidth: root.strokeWidth
            fillRule: ShapePath.WindingFill
            PathSvg { path: root.pathData }
        }
    }
}
