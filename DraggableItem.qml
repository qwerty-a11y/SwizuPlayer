import QtQuick
import SwizuPlayer

/*! 可拖动排序的列表项包装器。

    结构照搬 agateau 的 Drag'n'drop 系列（CC BY-SA），因为这套结构是少数把
    「拖动」和「列表重排」彻底分开的做法：

    - 拖动时 contentItemWrapper 被 ParentChange 挂到窗口层，不受布局与裁剪影响；
    - 原位置由 wrapperParent 的高度塌陷让出空位，其余行跟着补上来；
    - 数据全程不动，松手才发一次 moveItemRequested。

    父级切换写在 State 里而不是手动赋值：状态退出时 QML 会自动恢复，
    手动赋值没有这个保障，行被回收时会直接丢失内容。 */
Item {
    id: root

    /*! 被包裹的内容，由使用者作为子项提供 */
    default property Item contentItem

    /*! 拖动期间内容的挂载点。传窗口根，拖出列表也不会被裁掉 */
    property Item draggedItemParent

    /*! 允许拖动。关掉时整行只是静态内容。
       不能叫 enabled —— 那会覆写 Item::enabled，触发属性缓存告警。 */
    property bool dragEnabled: true

    /*! 松手时的换位请求 */
    signal moveItemRequested(int from, int to)

    /* 拖动时内容脱离，占位高度按落点撑开 */
    width: contentItem ? contentItem.width : 0
    height: (contentItem ? contentItem.height : 0)
            + topPlaceholder.height + bottomPlaceholder.height

    onContentItemChanged: {
        if (contentItem)
            contentItem.parent = contentItemWrapper;
    }

    /* 透明占位：落点在上方时撑开，把下面的行推下去 */
    Rectangle {
        id: topPlaceholder
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: 0
        color: "transparent"
    }

    Item {
        id: wrapperParent
        anchors { left: parent.left; right: parent.right; top: topPlaceholder.bottom }
        height: contentItem ? contentItem.height : 0

        Item {
            id: contentItemWrapper
            anchors.fill: parent

            Drag.active: dragArea.drag.active
            Drag.hotSpot: Qt.point(width / 2, height / 2)

            MouseArea {
                id: dragArea
                anchors.fill: parent
                enabled: dragEnabled
                drag.target: parent
                drag.axis: Drag.YAxis
                /* 关掉平滑：起手时指针下的那个像素要一直留在指针下 */
                drag.smoothed: false

                onReleased: {
                    if (drag.active)
                        emitMoveItemRequested();
                }
            }
        }
    }

    Rectangle {
        id: bottomPlaceholder
        anchors { left: parent.left; right: parent.right; top: wrapperParent.bottom }
        height: 0
        color: "transparent"
    }

    /* 首项额外多一个上半区落点，这样才能把行拖到最前面 */
    Loader {
        id: topDropAreaLoader
        active: dragEnabled && model.index === 0
        anchors {
            left: parent.left
            right: parent.right
            bottom: wrapperParent.verticalCenter
        }
        height: contentItem ? contentItem.height : 0
        sourceComponent: Component {
            DropArea { property int dropIndex: 0 }
        }
    }

    DropArea {
        id: bottomDropArea
        anchors {
            left: parent.left
            right: parent.right
            top: wrapperParent.verticalCenter
        }
        enabled: dragEnabled
        /* 末项的下半区一直延伸到列表底部，空白处也能接住 */
        readonly property bool isLast: _listView && model.index === _listView.count - 1
        height: isLast ? Math.max(contentItem ? contentItem.height : 0,
                                  (_listView ? _listView.contentHeight : 0) - y)
                       : (contentItem ? contentItem.height : 0)
        property int dropIndex: model.index + 1
    }

    /* 列表引用：ListView.view 是附加属性，从这里才能拿到 */
    property ListView _listView: ListView.view

    states: [
        State {
            when: dragArea.drag.active
            name: "dragging"

            ParentChange {
                target: contentItemWrapper
                parent: root.draggedItemParent
            }
            PropertyChanges {
                target: contentItemWrapper
                opacity: 0.9
                anchors.fill: undefined
                width: contentItem ? contentItem.width : 0
                height: contentItem ? contentItem.height : 0
            }
            /* 原位置塌陷：这一格真的没了，后面的行顺势补上 */
            PropertyChanges {
                target: wrapperParent
                height: 0
            }
        },
        State {
            when: bottomDropArea.containsDrag
            name: "droppingBelow"

            PropertyChanges {
                target: bottomPlaceholder
                height: contentItem ? contentItem.height : 0
            }
            PropertyChanges {
                target: bottomDropArea
                height: (contentItem ? contentItem.height : 0) * 2
            }
        },
        State {
            when: topDropAreaLoader.item && topDropAreaLoader.item.containsDrag
            name: "droppingAbove"

            PropertyChanges {
                target: topPlaceholder
                height: contentItem ? contentItem.height : 0
            }
            PropertyChanges {
                target: topDropAreaLoader
                height: (contentItem ? contentItem.height : 0) * 2
            }
        }
    ]

    function emitMoveItemRequested() {
        const dropArea = contentItemWrapper.Drag.target;
        if (!dropArea)
            return;

        let dropIndex = dropArea.dropIndex;
        /* 自己离开原位置会让后面的下标整体前移一位 */
        if (model.index < dropIndex)
            --dropIndex;
        if (model.index === dropIndex)
            return;

        root.moveItemRequested(model.index, dropIndex);
    }
}