import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import SwizuPlayer

/*! 在线音乐信息检索：右键曲目打开，检索多个音乐源并把选中的资料写回播放器曲库。 */
Item {
    id: root

    anchors.fill: parent
    visible: opened
    z: OverlayManager.layerOf(root)
    onOpenedChanged: OverlayManager.sync(root, opened)
    Component.onCompleted: OverlayManager.sync(root, opened)
    Component.onDestruction: OverlayManager.sync(root, false)

    property bool opened: false
    property int trackId: -1
    property bool independent: false
    property int playlistId: -1
    property string trackTitle: ""
    property string trackArtist: ""
    property string trackAlbum: ""
    property string initialQuery: ""
    property int sourceIndex: 0
    property int selectedIndex: -1
    property bool optTitle: true
    property bool optArtist: true
    property bool optAlbum: true
    property bool optCover: true
    property bool optLyrics: true
    property string currentTitle: ""
    property string currentArtist: ""
    property string currentAlbum: ""
    property bool hasTitle: false
    property bool hasArtist: false
    property bool hasAlbum: false
    property bool hasCover: false
    property bool hasLyrics: false
    signal closed()

    readonly property bool anyOptionSelected: optTitle || optArtist || optAlbum || optCover || optLyrics
    readonly property var sourceKeys: ["all", "qq", "netease", "kugou"]
    readonly property var sourceLabels: ["全部", "QQ音乐", "网易云", "酷狗"]
    readonly property var results: MetadataSearch.results
    readonly property var selected: (selectedIndex >= 0 && selectedIndex < results.length)
                                             ? results[selectedIndex] : null

    function openTrack(id, indep, plId, meta) {
        const fallback = meta || {};
        const info = MetadataSearch.trackInfo(indep, plId, id) || {};
        const rawTitle = info.title !== undefined && info.title !== null ? String(info.title) : "";
        const rawArtist = info.artist !== undefined && info.artist !== null ? String(info.artist) : "";
        const rawAlbum = info.album !== undefined && info.album !== null ? String(info.album) : "";
        trackId = id;
        independent = indep;
        playlistId = plId;
        currentTitle = rawTitle;
        currentArtist = rawArtist;
        currentAlbum = rawAlbum;
        hasTitle = rawTitle.trim().length > 0;
        hasArtist = rawArtist.trim().length > 0;
        hasAlbum = rawAlbum.trim().length > 0;
        hasCover = info.hasCover === true;
        hasLyrics = info.hasLyrics === true;
        trackTitle = hasTitle ? rawTitle : (fallback.title ? String(fallback.title) : "");
        trackArtist = hasArtist ? rawArtist : (fallback.artist ? String(fallback.artist) : "");
        trackAlbum = hasAlbum ? rawAlbum : (fallback.album ? String(fallback.album) : "");
        initialQuery = trackTitle;
        if (trackArtist.length > 0) {
            if (initialQuery.length > 0)
                initialQuery += " ";
            initialQuery += trackArtist;
        }
        queryInput.text = initialQuery;
        sourceIndex = 0;
        selectedIndex = -1;
        /* 默认只勾选当前缺失的项目；已有项目保持关闭，需要覆盖时由用户手动开启 */
        optTitle = !hasTitle;
        optArtist = !hasArtist;
        optAlbum = !hasAlbum;
        optCover = !hasCover;
        optLyrics = !hasLyrics;
        opened = true;
        MetadataSearch.reset();
        Qt.callLater(root.startSearch);
    }

    function startSearch() {
        const q = queryInput.text.trim();
        if (q.length === 0)
            return;
        const matchedInitial = q === initialQuery.trim();
        MetadataSearch.search(q, sourceKeys[Math.max(0, Math.min(sourceKeys.length - 1, sourceIndex))],
                              matchedInitial ? trackTitle : "",
                              matchedInitial ? trackArtist : "",
                              matchedInitial ? trackAlbum : "");
    }

    function close() {
        if (MetadataSearch.applying)
            return;
        const wasOpen = opened;
        opened = false;
        MetadataSearch.reset();
        if (wasOpen)
            closed();
    }

    function formatDuration(seconds) {
        const total = Math.max(0, Math.floor(Number(seconds) || 0));
        const minutes = Math.floor(total / 60);
        const rest = total % 60;
        return minutes + ":" + (rest < 10 ? "0" : "") + rest;
    }

    function fieldPresent(key) {
        if (key === "title") return hasTitle;
        if (key === "artist") return hasArtist;
        if (key === "album") return hasAlbum;
        if (key === "cover") return hasCover;
        return hasLyrics;
    }

    function currentFieldText(key) {
        if (key === "title") return hasTitle ? currentTitle : "无";
        if (key === "artist") return hasArtist ? currentArtist : "无";
        if (key === "album") return hasAlbum ? currentAlbum : "无";
        if (key === "cover") return hasCover ? "已有封面" : "无封面";
        return hasLyrics ? "已有歌词" : "无歌词";
    }

    function newFieldText(item, key) {
        if (!item)
            return "";
        if (key === "cover")
            return item.coverUrl && String(item.coverUrl).length > 0 ? "使用检索封面" : "检索结果未提供";
        if (key === "lyrics")
            return "在线获取（含可用翻译）";
        const value = item[key];
        return value !== undefined && value !== null && String(value).trim().length > 0
                ? String(value) : "检索结果未提供";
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

    function applySelected() {
        if (!selected)
            return;
        MetadataSearch.applyToTrack(trackId, independent, playlistId, selected, {
            title: optTitle,
            artist: optArtist,
            album: optAlbum,
            cover: optCover,
            lyrics: optLyrics
        });
    }

    Connections {
        target: MetadataSearch
        function onResultsChanged() {
            root.selectedIndex = MetadataSearch.results.length > 0 ? 0 : -1;
        }
        function onApplied(independent, playlistId, trackId) {
            if (root.opened && independent === root.independent && trackId === root.trackId
                && (!independent || playlistId === root.playlistId))
                root.close();
        }
    }

    ModalScrim {
        onDismissed: root.close()
    }

    GlassPanel {
        blursBehind: true
        anchors.centerIn: parent
        width: Math.min(940, root.width - 64)
        height: Math.min(720, root.height - 64)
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
                    text: "检索音乐信息"
                    font.pixelSize: Constants.fsH2
                    font.weight: Font.DemiBold
                }

                Txt {
                    Layout.fillWidth: true
                    text: root.trackTitle.length > 0
                          ? "当前曲目：" + root.trackTitle
                            + (root.trackArtist.length > 0 ? " · " + root.trackArtist : "")
                          : ""
                    font.pixelSize: Constants.fsSmall
                    color: Constants.inkMuted
                    horizontalAlignment: Text.AlignRight
                    elide: Text.ElideRight
                }

                Rectangle {
                    Layout.preferredWidth: 54
                    Layout.preferredHeight: 28
                    radius: Constants.radiusS + 2
                    color: closeHover.hovered && !MetadataSearch.applying
                           ? Constants.controlHover : Constants.controlHigh
                    border.width: 1
                    border.color: Constants.line
                    opacity: MetadataSearch.applying ? 0.5 : 1.0

                    Txt {
                        anchors.centerIn: parent
                        text: "关闭"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.ink
                    }
                    HoverHandler {
                        id: closeHover
                        enabled: !MetadataSearch.applying
                        cursorShape: Qt.PointingHandCursor
                    }
                    MouseArea {
                        anchors.fill: parent
                        enabled: !MetadataSearch.applying
                        onClicked: root.close()
                    }
                }
            }

            Txt {
                Layout.fillWidth: true
                text: "搜索在线音乐平台中的曲目资料。默认只选择当前缺失的项目，已有项目可手动开启覆盖。"
                font.pixelSize: Constants.fsSmall
                color: Constants.inkMuted
                wrapMode: Text.WordWrap
                elide: Text.ElideNone
                lineHeight: 1.35
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 38
                    radius: Constants.radiusM
                    color: Constants.control
                    border.width: 1
                    border.color: queryInput.activeFocus ? Constants.accent : Constants.line

                    TextInput {
                        id: queryInput
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 12
                        verticalAlignment: TextInput.AlignVCenter
                        color: Constants.ink
                        font.family: Constants.fontFamily
                        font.pixelSize: 13
                        selectionColor: Constants.accent
                        selectByMouse: true
                        clip: true
                        enabled: !MetadataSearch.applying
                        onAccepted: root.startSearch()
                    }

                    Txt {
                        anchors.left: parent.left
                        anchors.leftMargin: 12
                        anchors.verticalCenter: parent.verticalCenter
                        text: "输入歌名、歌手或专辑"
                        font.pixelSize: 13
                        color: Constants.inkFaint
                        visible: queryInput.text.length === 0
                    }
                }

                Rectangle {
                    id: searchButton
                    readonly property bool canSearch: !MetadataSearch.searching
                                                      && !MetadataSearch.applying
                                                      && queryInput.text.trim().length > 0
                    Layout.preferredWidth: 86
                    Layout.preferredHeight: 38
                    radius: Constants.radiusM
                    color: searchHover.hovered && canSearch ? Constants.accentHover : Constants.accent
                    opacity: canSearch ? 1.0 : 0.55

                    Txt {
                        anchors.centerIn: parent
                        text: MetadataSearch.searching ? "检索中…" : "检索"
                        font.pixelSize: Constants.fsSmall
                        font.weight: Font.DemiBold
                        color: Constants.accentInk
                    }
                    HoverHandler {
                        id: searchHover
                        enabled: searchButton.canSearch
                        cursorShape: Qt.PointingHandCursor
                    }
                    MouseArea {
                        anchors.fill: parent
                        enabled: searchButton.canSearch
                        onClicked: root.startSearch()
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10

                Segmented {
                    small: true
                    options: root.sourceLabels
                    currentIndex: root.sourceIndex
                    enabled: !MetadataSearch.applying
                    onActivated: function(i) {
                        root.sourceIndex = i;
                        if (root.opened)
                            root.startSearch();
                    }
                }

                Txt {
                    Layout.fillWidth: true
                    text: MetadataSearch.status.length > 0 ? MetadataSearch.status : "选择来源后自动检索"
                    font.pixelSize: Constants.fsSmall
                    color: MetadataSearch.searching ? Constants.accent : Constants.inkMuted
                    horizontalAlignment: Text.AlignRight
                    elide: Text.ElideRight
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 14

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 480
                    Layout.fillHeight: true
                    radius: Constants.radiusM
                    color: Constants.controlHigh
                    border.width: 1
                    border.color: Constants.lineSoft
                    clip: true

                    Item {
                        anchors.fill: parent
                        anchors.margins: 10

                        RowLayout {
                            id: listHeader
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            height: 22

                            Txt {
                                text: "检索结果"
                                font.pixelSize: Constants.fsSmall
                                font.weight: Font.DemiBold
                            }
                            Item { Layout.fillWidth: true }
                            Txt {
                                text: MetadataSearch.results.length + " 条"
                                font.pixelSize: Constants.fsTiny
                                color: Constants.inkFaint
                            }
                        }

                        ListView {
                            id: resultList
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: listHeader.bottom
                            anchors.topMargin: 8
                            anchors.bottom: parent.bottom
                            clip: true
                            spacing: 4
                            model: MetadataSearch.results
                            boundsBehavior: Flickable.StopAtBounds
                            ScrollBar.vertical: AppScrollBar {}

                            delegate: Rectangle {
                                id: resultRow
                                readonly property var item: modelData
                                readonly property bool picked: index === root.selectedIndex

                                width: resultList.width
                                height: 70
                                radius: Constants.radiusS + 2
                                color: picked ? Constants.accentSoft
                                              : (rowHover.hovered ? Constants.controlHover
                                                                  : Constants.transparentOf(Constants.controlHover))

                                HoverHandler { id: rowHover; cursorShape: Qt.PointingHandCursor }
                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: root.selectedIndex = index
                                }

                                Column {
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 10
                                    anchors.topMargin: 7
                                    anchors.bottomMargin: 7
                                    spacing: 2

                                    Txt {
                                        width: parent.width
                                        text: resultRow.item.title
                                        font.pixelSize: Constants.fsBody
                                        font.weight: Font.DemiBold
                                        color: Constants.ink
                                        elide: Text.ElideRight
                                    }
                                    Txt {
                                        width: parent.width
                                        text: resultRow.item.artist
                                        font.pixelSize: Constants.fsSmall
                                        color: Constants.inkMuted
                                        elide: Text.ElideRight
                                    }
                                    Txt {
                                        width: parent.width
                                        text: resultRow.item.sourceName
                                              + (resultRow.item.album.length > 0 ? " · " + resultRow.item.album : "")
                                              + (resultRow.item.durationSec > 0 ? " · " + root.formatDuration(resultRow.item.durationSec) : "")
                                        font.pixelSize: Constants.fsTiny
                                        color: Constants.inkFaint
                                        elide: Text.ElideRight
                                    }
                                }
                            }
                        }

                        Txt {
                            anchors.centerIn: parent
                            width: Math.max(120, parent.width - 48)
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.WordWrap
                            visible: MetadataSearch.results.length === 0
                            text: MetadataSearch.searching ? "正在检索多个音乐源…"
                                  : (MetadataSearch.status.length > 0 ? "暂无检索结果" : "输入关键词开始检索")
                            font.pixelSize: Constants.fsSmall
                            color: Constants.inkMuted
                        }
                    }
                }

                Rectangle {
                    Layout.preferredWidth: 392
                    Layout.fillHeight: true
                    radius: Constants.radiusM
                    color: Constants.control
                    border.width: 1
                    border.color: Constants.lineSoft
                    clip: true

                    Txt {
                        anchors.centerIn: parent
                        width: parent.width - 48
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        visible: root.selected === null
                        text: "从左侧选择一条检索结果\n对照当前资料并选择要应用的项目"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkFaint
                        lineHeight: 1.5
                    }

                    Item {
                        id: detailBody
                        anchors.fill: parent
                        anchors.margins: 14
                        visible: root.selected !== null
                        readonly property var item: root.selected

                        Column {
                            id: detailColumn
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.bottom: actions.top
                            anchors.bottomMargin: 8
                            spacing: 6

                            Row {
                                width: parent.width
                                height: 78
                                spacing: 12

                                AlbumArt {
                                    width: 78
                                    height: 78
                                    radius: Constants.radiusM
                                    source: detailBody.item && detailBody.item.coverUrl
                                            ? detailBody.item.coverUrl : Constants.coverPlaceholder
                                }

                                Column {
                                    width: parent.width - 90
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: 3

                                    Txt {
                                        width: parent.width
                                        text: detailBody.item ? detailBody.item.title : ""
                                        font.pixelSize: Constants.fsBody
                                        font.weight: Font.DemiBold
                                        color: Constants.ink
                                    }
                                    Txt {
                                        width: parent.width
                                        text: detailBody.item ? detailBody.item.artist : ""
                                        font.pixelSize: Constants.fsSmall
                                        color: Constants.inkMuted
                                    }
                                    Txt {
                                        width: parent.width
                                        text: detailBody.item && detailBody.item.album.length > 0
                                              ? detailBody.item.album : "未知专辑"
                                        font.pixelSize: Constants.fsSmall
                                        color: Constants.inkMuted
                                    }
                                    Txt {
                                        width: parent.width
                                        text: detailBody.item
                                              ? detailBody.item.sourceName
                                                + (detailBody.item.durationSec > 0
                                                   ? " · " + root.formatDuration(detailBody.item.durationSec) : "")
                                              : ""
                                        font.pixelSize: Constants.fsTiny
                                        color: Constants.accent
                                    }
                                }
                            }

                            Rectangle {
                                width: parent.width
                                height: 1
                                color: Constants.lineSoft
                            }

                            Txt {
                                text: "资料对照 · 默认只勾选缺失项"
                                font.pixelSize: Constants.fsSmall
                                color: Constants.inkMuted
                            }

                            Repeater {
                                model: [
                                    { key: "title", label: "标题" },
                                    { key: "artist", label: "艺人" },
                                    { key: "album", label: "专辑" },
                                    { key: "cover", label: "封面" },
                                    { key: "lyrics", label: "歌词" }
                                ]

                                delegate: Item {
                                    width: detailColumn.width
                                    height: 52

                                    Row {
                                        anchors.left: parent.left
                                        anchors.top: parent.top
                                        height: 24
                                        spacing: 6

                                        Txt {
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: modelData.label
                                            font.pixelSize: Constants.fsSmall
                                            font.weight: Font.DemiBold
                                            color: Constants.ink
                                        }
                                        Txt {
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: root.fieldPresent(modelData.key) ? "已有" : "缺失"
                                            font.pixelSize: Constants.fsTiny
                                            font.weight: root.fieldPresent(modelData.key) ? Font.Normal : Font.DemiBold
                                            color: root.fieldPresent(modelData.key) ? Constants.inkFaint : Constants.accent
                                        }
                                    }

                                    ToggleSwitch {
                                        id: optionToggle
                                        anchors.right: parent.right
                                        anchors.top: parent.top
                                        checked: root.optionChecked(modelData.key)
                                        interactive: !MetadataSearch.applying
                                        onToggled: function(v) { root.setOption(modelData.key, v); }
                                    }

                                    Txt {
                                        y: 22
                                        width: Math.max(0, parent.width - 52)
                                        text: "当前：" + root.currentFieldText(modelData.key)
                                        font.pixelSize: Constants.fsTiny
                                        color: Constants.inkFaint
                                        elide: Text.ElideRight
                                    }
                                    Txt {
                                        y: 36
                                        width: Math.max(0, parent.width - 52)
                                        text: "新的：" + root.newFieldText(detailBody.item, modelData.key)
                                        font.pixelSize: Constants.fsTiny
                                        color: Constants.inkMuted
                                        elide: Text.ElideRight
                                    }
                                }
                            }

                            Txt {
                                width: parent.width
                                text: "仅更新播放器内的曲目资料，不改写原音频文件。"
                                font.pixelSize: Constants.fsTiny
                                color: Constants.inkFaint
                                wrapMode: Text.WordWrap
                                elide: Text.ElideNone
                                lineHeight: 1.3
                            }
                        }

                        Row {
                            id: actions
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            height: 34
                            spacing: 8

                            Rectangle {
                                width: 74
                                height: parent.height
                                radius: Constants.radiusS + 2
                                color: cancelHover.hovered && !MetadataSearch.applying
                                       ? Constants.controlHover : Constants.controlHigh
                                border.width: 1
                                border.color: Constants.line
                                opacity: MetadataSearch.applying ? 0.5 : 1.0

                                Txt {
                                    anchors.centerIn: parent
                                    text: "取消"
                                    font.pixelSize: Constants.fsSmall
                                    color: Constants.ink
                                }
                                HoverHandler {
                                    id: cancelHover
                                    enabled: !MetadataSearch.applying
                                    cursorShape: Qt.PointingHandCursor
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    enabled: !MetadataSearch.applying
                                    onClicked: root.close()
                                }
                            }

                            Rectangle {
                                id: applyButton
                                readonly property bool canApply: root.selected !== null
                                                                  && root.anyOptionSelected
                                                                  && !MetadataSearch.searching
                                                                  && !MetadataSearch.applying
                                width: parent.width - 82
                                height: parent.height
                                radius: Constants.radiusS + 2
                                color: applyHover.hovered && canApply ? Constants.accentHover : Constants.accent
                                opacity: canApply ? 1.0 : 0.5

                                Txt {
                                    anchors.centerIn: parent
                                    text: MetadataSearch.applying ? "正在应用…" : "应用所选项目"
                                    font.pixelSize: Constants.fsSmall
                                    font.weight: Font.DemiBold
                                    color: Constants.accentInk
                                }
                                HoverHandler {
                                    id: applyHover
                                    enabled: applyButton.canApply
                                    cursorShape: Qt.PointingHandCursor
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    enabled: applyButton.canApply
                                    onClicked: root.applySelected()
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
