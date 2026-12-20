import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import SwizuPlayer

/*! 元数据冲突对话框：导入数据与当前音乐库对同一首曲目给出不同的元数据时，
    逐项展示差异，用户可对每个冲突单独选择保留当前或使用导入，也可一键全部采用同一种处理。 */
Item {
    id: root

    property bool opened: false
    property var conflicts: []
    property var choices: []

    anchors.fill: parent
    visible: opened
    z: OverlayManager.layerOf(root)
    onOpenedChanged: OverlayManager.sync(root, opened)
    Component.onCompleted: OverlayManager.sync(root, opened)
    Component.onDestruction: OverlayManager.sync(root, false)

    signal resolved(var choices)
    signal cancelled()

    function open(items) {
        conflicts = items || [];
        var initial = [];
        for (var i = 0; i < conflicts.length; ++i)
            initial.push(false);
        choices = initial;
        opened = true;
    }

    function setChoice(index, useImported) {
        var copy = choices.slice();
        copy[index] = useImported;
        choices = copy;
    }

    function setAll(useImported) {
        var copy = [];
        for (var i = 0; i < conflicts.length; ++i)
            copy.push(useImported);
        choices = copy;
    }

    ModalScrim { }

    GlassPanel {
        blursBehind: true
        anchors.centerIn: parent
        width: Math.min(900, root.width - 64)
        height: Math.min(760, root.height - 72)
        radius: Constants.radiusL
        color: Constants.surface
        border.width: 1
        border.color: Constants.line

        InputShield { }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 22
            spacing: 12

            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Txt {
                    text: "数据冲突"
                    font.pixelSize: Constants.fsH2
                    font.weight: Font.DemiBold
                }
                Txt {
                    Layout.fillWidth: true
                    text: "共 " + root.conflicts.length + " 首曲目的元数据与当前音乐库不同"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkMuted
                }
            }

            Txt {
                Layout.fillWidth: true
                text: "请逐首比较当前与导入的元数据，选择保留当前还是使用导入；也可以对全部冲突统一应用一种处理方式。"
                font.pixelSize: Constants.fsSmall
                color: Constants.inkMuted
                wrapMode: Text.WordWrap
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Rectangle {
                    width: allKeepLabel.implicitWidth + 26
                    height: 30
                    radius: Constants.radiusS + 2
                    color: allKeepHover.hovered ? Constants.controlHover : Constants.controlHigh
                    border.width: 1
                    border.color: Constants.line

                    Txt {
                        id: allKeepLabel
                        anchors.centerIn: parent
                        text: "全部保留当前"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.ink
                    }
                    HoverHandler { id: allKeepHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea { anchors.fill: parent; onClicked: root.setAll(false) }
                }

                Rectangle {
                    width: allImportLabel.implicitWidth + 26
                    height: 30
                    radius: Constants.radiusS + 2
                    color: allImportHover.hovered ? Constants.controlHover : Constants.controlHigh
                    border.width: 1
                    border.color: Constants.line

                    Txt {
                        id: allImportLabel
                        anchors.centerIn: parent
                        text: "全部使用导入"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.ink
                    }
                    HoverHandler { id: allImportHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea { anchors.fill: parent; onClicked: root.setAll(true) }
                }

                Item { Layout.fillWidth: true }
            }

            ListView {
                id: conflictList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 10
                model: root.conflicts
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: AppScrollBar {}

                delegate: Rectangle {
                    id: conflictCard

                    readonly property bool useImported: root.choices[rowIndex] === true

                    width: conflictList.width - 12
                    height: cardColumn.implicitHeight + 24
                    radius: Constants.radiusM
                    color: Constants.bgDeep
                    border.width: 1
                    border.color: Constants.lineSoft

                    property int rowIndex: index

                    ColumnLayout {
                        id: cardColumn
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 12
                        spacing: 6

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8

                            Txt {
                                Layout.fillWidth: true
                                text: (rowIndex + 1) + ". " + (modelData.title || "")
                                font.pixelSize: Constants.fsBody
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                            }
                            Txt {
                                text: modelData.subtitle || ""
                                font.pixelSize: Constants.fsTiny
                                color: Constants.inkMuted
                                elide: Text.ElideRight
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Txt { Layout.preferredWidth: 78; text: "字段"; font.pixelSize: Constants.fsTiny; color: Constants.inkFaint }
                            Txt { Layout.fillWidth: true; text: "当前音乐库"; font.pixelSize: Constants.fsTiny; color: Constants.inkFaint }
                            Txt { Layout.fillWidth: true; text: "导入数据"; font.pixelSize: Constants.fsTiny; color: Constants.inkFaint }
                        }

                        Repeater {
                            model: modelData.rows

                            delegate: RowLayout {
                                Layout.fillWidth: true
                                spacing: 8

                                Txt {
                                    Layout.preferredWidth: 78
                                    text: modelData.label
                                    font.pixelSize: Constants.fsTiny
                                    color: Constants.inkMuted
                                    wrapMode: Text.WordWrap
                                }
                                Txt {
                                    Layout.fillWidth: true
                                    text: modelData.current
                                    font.pixelSize: Constants.fsTiny
                                    color: conflictCard.useImported ? Constants.inkMuted : Constants.ink
                                    wrapMode: Text.WordWrap
                                }
                                Txt {
                                    Layout.fillWidth: true
                                    text: modelData.imported
                                    font.pixelSize: Constants.fsTiny
                                    color: conflictCard.useImported ? Constants.ink : Constants.inkMuted
                                    wrapMode: Text.WordWrap
                                }
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            Layout.topMargin: 4
                            spacing: 8

                            Item { Layout.fillWidth: true }

                            Rectangle {
                                width: keepLabel.implicitWidth + 24
                                height: 30
                                radius: Constants.radiusS + 2
                                color: conflictCard.useImported
                                       ? (keepHover.hovered ? Constants.controlHover : Constants.controlHigh)
                                       : (keepHover.hovered ? Constants.accentHover : Constants.accent)
                                border.width: conflictCard.useImported ? 1 : 0
                                border.color: Constants.line

                                Txt {
                                    id: keepLabel
                                    anchors.centerIn: parent
                                    text: "保留当前"
                                    font.pixelSize: Constants.fsSmall
                                    font.weight: conflictCard.useImported ? Font.Normal : Font.DemiBold
                                    color: conflictCard.useImported ? Constants.ink : Constants.accentInk
                                }
                                HoverHandler { id: keepHover; cursorShape: Qt.PointingHandCursor }
                                MouseArea { anchors.fill: parent; onClicked: root.setChoice(rowIndex, false) }
                            }

                            Rectangle {
                                width: importLabel.implicitWidth + 24
                                height: 30
                                radius: Constants.radiusS + 2
                                color: !conflictCard.useImported
                                       ? (importHover.hovered ? Constants.controlHover : Constants.controlHigh)
                                       : (importHover.hovered ? Constants.accentHover : Constants.accent)
                                border.width: conflictCard.useImported ? 0 : 1
                                border.color: Constants.line

                                Txt {
                                    id: importLabel
                                    anchors.centerIn: parent
                                    text: "使用导入"
                                    font.pixelSize: Constants.fsSmall
                                    font.weight: conflictCard.useImported ? Font.DemiBold : Font.Normal
                                    color: conflictCard.useImported ? Constants.accentInk : Constants.ink
                                }
                                HoverHandler { id: importHover; cursorShape: Qt.PointingHandCursor }
                                MouseArea { anchors.fill: parent; onClicked: root.setChoice(rowIndex, true) }
                            }
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Item { Layout.fillWidth: true }

                Rectangle {
                    width: 82
                    height: 32
                    radius: Constants.radiusS + 2
                    color: cancelHover.hovered ? Constants.controlHover : Constants.controlHigh
                    border.width: 1
                    border.color: Constants.line

                    Txt {
                        anchors.centerIn: parent
                        text: "取消"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.ink
                    }
                    HoverHandler { id: cancelHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            root.opened = false;
                            root.cancelled();
                        }
                    }
                }

                Rectangle {
                    width: 82
                    height: 32
                    radius: Constants.radiusS + 2
                    color: okHover.hovered ? Constants.accentHover : Constants.accent

                    Txt {
                        anchors.centerIn: parent
                        text: "确定"
                        font.pixelSize: Constants.fsSmall
                        font.weight: Font.DemiBold
                        color: Constants.accentInk
                    }
                    HoverHandler { id: okHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            const result = root.choices.slice();
                            root.opened = false;
                            root.resolved(result);
                        }
                    }
                }
            }
        }
    }
}
