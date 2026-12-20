import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import SwizuPlayer

/*! 全歌单获取元数据：逐首检索并自动匹配，按只补缺失、覆盖指定项或全部覆盖处理。 */
Item {
    id: root

    anchors.fill: parent
    visible: opened
    z: OverlayManager.layerOf(root)
    onOpenedChanged: OverlayManager.sync(root, opened)
    Component.onCompleted: OverlayManager.sync(root, opened)
    Component.onDestruction: OverlayManager.sync(root, false)

    property bool opened: false
    property bool independent: false
    property int playlistId: -1
    property string playlistName: ""
    property int modeIndex: 0
    property int preferredSourceIndex: 0
    property bool optTitle: true
    property bool optArtist: true
    property bool optAlbum: true
    property bool optCover: false
    property bool optLyrics: false

    readonly property var modeKeys: ["missing", "selected", "all"]
    readonly property var modeLabels: ["只补缺失", "覆盖指定项", "全部覆盖"]
    readonly property var sourceKeys: ["all", "qq", "netease", "kugou"]
    readonly property var sourceLabels: ["自动", "QQ音乐", "网易云", "酷狗"]
    signal manualSearchRequested(int trackId, bool independent, int playlistId, var meta)
    readonly property var fieldModel: [
        { key: "title", label: "标题" },
        { key: "artist", label: "艺人" },
        { key: "album", label: "专辑" },
        { key: "cover", label: "封面" },
        { key: "lyrics", label: "歌词" }
    ]
    readonly property bool selectedFieldsValid: optTitle || optArtist || optAlbum || optCover || optLyrics
    readonly property bool canStart: !MetadataSearch.batchRunning
                                       && (modeIndex !== 1 || selectedFieldsValid)
                                       && playlistId > 0

    function openPlaylist(indep, plId, name) {
        independent = indep;
        playlistId = plId;
        playlistName = name ? String(name) : "";
        modeIndex = 0;
        preferredSourceIndex = 0;
        optTitle = true;
        optArtist = true;
        optAlbum = true;
        optCover = false;
        optLyrics = false;
        MetadataSearch.resetBatch();
        opened = true;
    }

    function close() {
        if (MetadataSearch.batchRunning)
            return;
        opened = false;
        MetadataSearch.resetBatch();
    }

    function optionChecked(key) {
        if (key === "title") return optTitle;
        if (key === "artist") return optArtist;
        if (key === "album") return optAlbum;
        if (key === "cover") return optCover;
        return optLyrics;
    }

    function setOption(key, value) {
        if (key === "title") optTitle = value;
        else if (key === "artist") optArtist = value;
        else if (key === "album") optAlbum = value;
        else if (key === "cover") optCover = value;
        else if (key === "lyrics") optLyrics = value;
    }

    function start() {
        if (!canStart)
            return;
        MetadataSearch.startPlaylistMetadata(independent, playlistId, modeKeys[modeIndex], {
            title: optTitle,
            artist: optArtist,
            album: optAlbum,
            cover: optCover,
            lyrics: optLyrics
        }, sourceKeys[Math.max(0, Math.min(sourceKeys.length - 1, preferredSourceIndex))]);
    }

    /*! 打开单曲检索前先暂停自动批量；后打开的单曲弹窗会由 OverlayManager 排到批量弹窗之上。 */
    function openSingleSearch(item) {
        if (!item || !item.trackId)
            return;
        if (!MetadataSearch.pausePlaylistMetadata())
            return;
        manualSearchRequested(item.trackId, root.independent, root.playlistId, item);
    }

    function statusColor(status) {
        if (status === "未匹配" || status === "应用失败")
            return Constants.danger;
        if (status === "检索中" || status === "应用中")
            return Constants.accent;
        if (status.indexOf("已") === 0 && status !== "已取消")
            return Constants.accent;
        return Constants.inkFaint;
    }

    ModalScrim {
        onDismissed: root.close()
    }

    GlassPanel {
        blursBehind: true
        anchors.centerIn: parent
        width: Math.min(840, root.width - 64)
        height: Math.min(680, root.height - 64)
        radius: Constants.radiusL
        color: Constants.surface
        border.width: 1
        border.color: Constants.line

        InputShield { }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 20
            spacing: 12

            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Txt {
                    text: "全歌单获取元数据"
                    font.pixelSize: Constants.fsH2
                    font.weight: Font.DemiBold
                }
                Txt {
                    Layout.fillWidth: true
                    text: root.playlistName.length > 0 ? "歌单：" + root.playlistName : ""
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkMuted
                    horizontalAlignment: Text.AlignRight
                    elide: Text.ElideRight
                }
                Rectangle {
                    Layout.preferredWidth: 54
                    Layout.preferredHeight: 28
                    radius: Constants.radiusS + 2
                    color: closeHover.hovered && !MetadataSearch.batchRunning
                           ? Constants.controlHover : Constants.controlHigh
                    border.width: 1
                    border.color: Constants.line
                    opacity: MetadataSearch.batchRunning ? 0.5 : 1.0

                    Txt {
                        anchors.centerIn: parent
                        text: "关闭"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.ink
                    }
                    HoverHandler {
                        id: closeHover
                        enabled: !MetadataSearch.batchRunning
                        cursorShape: Qt.PointingHandCursor
                    }
                    MouseArea {
                        anchors.fill: parent
                        enabled: !MetadataSearch.batchRunning
                        onClicked: root.close()
                    }
                }
            }

            Txt {
                Layout.fillWidth: true
                text: "逐首检索并自动匹配当前歌单曲目，按所选方式写回播放器资料；不改写原音频文件。"
                font.pixelSize: Constants.fsSmall
                color: Constants.inkMuted
                wrapMode: Text.WordWrap
                elide: Text.ElideNone
                lineHeight: 1.35
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Txt {
                    text: "处理方式"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkMuted
                }
                Segmented {
                    small: true
                    segWidth: 104
                    options: root.modeLabels
                    currentIndex: root.modeIndex
                    enabled: !MetadataSearch.batchRunning
                    onActivated: function(i) { root.modeIndex = i; }
                }
                Item { Layout.fillWidth: true }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Txt {
                    text: "优先来源"
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkMuted
                }
                Segmented {
                    small: true
                    segWidth: 88
                    options: root.sourceLabels
                    currentIndex: root.preferredSourceIndex
                    enabled: !MetadataSearch.batchRunning
                    onActivated: function(i) { root.preferredSourceIndex = i; }
                }
                Txt {
                    Layout.fillWidth: true
                    text: root.preferredSourceIndex === 0
                          ? "综合匹配，同分时按 QQ、网易云、酷狗排序"
                          : "优先采用所选平台的可信结果，没有时回退其他平台"
                    font.pixelSize: Constants.fsTiny
                    color: Constants.inkFaint
                    horizontalAlignment: Text.AlignRight
                    elide: Text.ElideRight
                }
            }

            Txt {
                Layout.fillWidth: true
                text: root.modeIndex === 0
                      ? "只检索并补全当前缺失的资料；已有内容保持不变，已完整曲目会跳过。"
                      : (root.modeIndex === 1
                         ? "只覆盖下方开启的项目，其余资料保持不变；至少选择一项。"
                         : "使用检索结果覆盖标题、艺人、专辑、封面与歌词。")
                font.pixelSize: Constants.fsSmall
                color: root.modeIndex === 2 ? Constants.danger : Constants.inkMuted
                wrapMode: Text.WordWrap
                elide: Text.ElideNone
            }

            Row {
                Layout.fillWidth: true
                visible: root.modeIndex === 1
                spacing: 18

                Repeater {
                    model: root.fieldModel

                    delegate: Row {
                        spacing: 6

                        Txt {
                            anchors.verticalCenter: parent.verticalCenter
                            text: modelData.label
                            font.pixelSize: Constants.fsSmall
                            color: Constants.ink
                        }
                        ToggleSwitch {
                            checked: root.optionChecked(modelData.key)
                            interactive: !MetadataSearch.batchRunning
                            onToggled: function(v) { root.setOption(modelData.key, v); }
                        }
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                radius: Constants.radiusM
                color: Constants.controlHigh
                border.width: 1
                border.color: Constants.lineSoft
                clip: true

                Item {
                    anchors.fill: parent
                    anchors.margins: 12

                    RowLayout {
                        id: progressHeader
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        height: 22
                        spacing: 8

                        Txt {
                            Layout.fillWidth: true
                            text: MetadataSearch.batchStatus.length > 0
                                  ? MetadataSearch.batchStatus : "点击开始后逐首检索"
                            font.pixelSize: Constants.fsSmall
                            color: MetadataSearch.batchRunning ? Constants.accent : Constants.inkMuted
                            elide: Text.ElideRight
                        }
                        Txt {
                            text: MetadataSearch.batchTotal > 0
                                  ? MetadataSearch.batchDone + " / " + MetadataSearch.batchTotal
                                  : "0 首"
                            font.pixelSize: Constants.fsTiny
                            color: Constants.inkFaint
                        }
                    }

                    Rectangle {
                        id: progressBar
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: progressHeader.bottom
                        anchors.topMargin: 6
                        height: 3
                        radius: 1.5
                        color: Constants.line

                        Rectangle {
                            width: parent.width * (MetadataSearch.batchTotal > 0
                                                   ? Math.min(1, MetadataSearch.batchDone / MetadataSearch.batchTotal)
                                                   : 0)
                            height: parent.height
                            radius: parent.radius
                            color: Constants.accent
                        }
                    }

                    ListView {
                        id: batchList
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: progressBar.bottom
                        anchors.topMargin: 10
                        anchors.bottom: parent.bottom
                        clip: true
                        spacing: 4
                        model: MetadataSearch.batchRows
                        boundsBehavior: Flickable.StopAtBounds
                        ScrollBar.vertical: AppScrollBar {}

                        delegate: Rectangle {
                            readonly property var item: modelData
                            width: batchList.width
                            height: 52
                            radius: Constants.radiusS + 2
                            color: rowHover.hovered ? Constants.controlHover
                                                    : Constants.transparentOf(Constants.controlHover)

                            HoverHandler { id: rowHover }

                            RowLayout {
                                anchors.fill: parent
                                anchors.leftMargin: 10
                                anchors.rightMargin: 10
                                spacing: 10

                                Column {
                                    Layout.fillWidth: true
                                    Layout.alignment: Qt.AlignVCenter
                                    spacing: 2

                                    Txt {
                                        width: parent.width
                                        text: modelData.title
                                        font.pixelSize: Constants.fsBody
                                        font.weight: Font.DemiBold
                                        color: Constants.ink
                                        elide: Text.ElideRight
                                    }
                                    Txt {
                                        width: parent.width
                                        text: modelData.detail.length > 0
                                              ? modelData.detail
                                              : (modelData.artist.length > 0 ? modelData.artist : "待处理")
                                        font.pixelSize: Constants.fsTiny
                                        color: Constants.inkMuted
                                        elide: Text.ElideRight
                                    }
                                }
                                Txt {
                                    Layout.alignment: Qt.AlignVCenter | Qt.AlignRight
                                    text: modelData.status
                                    font.pixelSize: Constants.fsSmall
                                    font.weight: Font.DemiBold
                                    color: root.statusColor(modelData.status)
                                }

                                /* 行内快捷入口：打开完整的单曲检索弹窗，继承当前歌单来源与曲目 id。 */
                                Rectangle {
                                    Layout.preferredWidth: 72
                                    Layout.preferredHeight: 26
                                    Layout.alignment: Qt.AlignVCenter
                                    radius: Constants.radiusS + 2
                                    color: singleHover.hovered ? Constants.control : Constants.transparentOf(Constants.control)
                                    border.width: 1
                                    border.color: Constants.line

                                    HoverHandler {
                                        id: singleHover
                                        cursorShape: Qt.PointingHandCursor
                                    }
                                    Txt {
                                        anchors.centerIn: parent
                                        text: "单独检索"
                                        font.pixelSize: Constants.fsTiny
                                        color: Constants.accent
                                    }
                                    MouseArea {
                                        anchors.fill: parent
                                        onClicked: root.openSingleSearch(modelData)
                                    }
                                }
                            }
                        }
                    }

                    Txt {
                        anchors.centerIn: parent
                        width: Math.max(120, parent.width - 60)
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        visible: MetadataSearch.batchRows.length === 0
                        text: "选择处理方式后开始获取；每首曲目会显示检索与应用结果。"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkFaint
                        lineHeight: 1.4
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Item { Layout.fillWidth: true }

                Rectangle {
                    Layout.preferredWidth: 96
                    Layout.preferredHeight: 34
                    radius: Constants.radiusS + 2
                    color: cancelHover.hovered ? Constants.controlHover : Constants.controlHigh
                    border.width: 1
                    border.color: Constants.line

                    Txt {
                        anchors.centerIn: parent
                        text: MetadataSearch.batchRunning ? "取消任务" : "关闭"
                        font.pixelSize: Constants.fsSmall
                        color: MetadataSearch.batchRunning ? Constants.danger : Constants.ink
                    }
                    HoverHandler { id: cancelHover; cursorShape: Qt.PointingHandCursor }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            if (MetadataSearch.batchRunning)
                                MetadataSearch.cancelPlaylistMetadata();
                            else
                                root.close();
                        }
                    }
                }

                Rectangle {
                    id: startButton
                    Layout.preferredWidth: 112
                    Layout.preferredHeight: 34
                    radius: Constants.radiusS + 2
                    color: startHover.hovered && root.canStart ? Constants.accentHover : Constants.accent
                    opacity: root.canStart ? 1.0 : 0.5

                    Txt {
                        anchors.centerIn: parent
                        text: MetadataSearch.batchRunning ? "正在处理…" : "开始获取"
                        font.pixelSize: Constants.fsSmall
                        font.weight: Font.DemiBold
                        color: Constants.accentInk
                    }
                    HoverHandler {
                        id: startHover
                        enabled: root.canStart
                        cursorShape: Qt.PointingHandCursor
                    }
                    MouseArea {
                        anchors.fill: parent
                        enabled: root.canStart
                        onClicked: root.start()
                    }
                }
            }
        }
    }
}
