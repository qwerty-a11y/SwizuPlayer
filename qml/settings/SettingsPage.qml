import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import SwizuPlayer

/*! 设置 —— 方案 A：双栏工作台。左侧分类导航，右侧分组卡片；只保留标题、控件与必要的状态文字。 */
Item {
    id: root

    /* 全部从持久化存储初始化 */
    property int fadeMode: Ui.value("fadeMode", 1)
    property bool dynamicCover: Ui.value("dynamicCover", true)

    /* 自定义主题：颜色改动实时预览，短暂合并后写盘；背景图直接存文件 URL。 */
    function setCustomForeground(c) {
        Constants.customForegroundColor = c;
        themeSaveTimer.restart();
    }
    function setCustomBackground(c) {
        Constants.customBackgroundColor = c;
        themeSaveTimer.restart();
    }
    function setCustomBackgroundImage(url) {
        Constants.customBackgroundImage = String(url);
        Ui.setValue("customThemeBackgroundImage", Constants.customBackgroundImage);
    }
    function setCustomBackgroundBlur(v) {
        const blur = Math.max(0, Math.min(Constants.customBackgroundBlurMax, v));
        if (blur === Constants.customBackgroundBlur)
            return;
        Constants.customBackgroundBlur = blur;
        themeSaveTimer.restart();
    }
    function setCustomFrostedEnabled(on) {
        if (Constants.customFrostedEnabled === on)
            return;
        /* 先准备模糊半径，再打开毛玻璃：让 MultiEffect 在仍处于隐藏状态时完成
           blurEnabled / blur 的管线切换，与重启恢复时的属性顺序一致。
           反过来先显示再首次启用 blur，子项不会生效，必须把半径拨到 0 再调回来。 */
        if (on && Constants.customBackgroundBlur < 0.5)
            Constants.customBackgroundBlur = 24;
        Constants.customFrostedEnabled = on;
        themeSaveTimer.restart();
    }
    function setCustomBackgroundOpacity(v) {
        const opacity = Math.max(0, Math.min(1, v));
        if (opacity === Constants.customBackgroundOpacity)
            return;
        Constants.customBackgroundOpacity = opacity;
        themeSaveTimer.restart();
    }
    function activateTheme(i) {
        /* 第一次进入自定义：从当前预设的前景/背景起调，不突然跳成另一套颜色。 */
        if (i === 3 && !Ui.value("customThemeInitialized", false)) {
            Constants.customBackgroundColor = Constants.backgroundSource;
            Constants.customForegroundColor = Constants.foregroundSource;
            Ui.setValue("customThemeBackgroundColor", Constants.customBackgroundColor.toString());
            Ui.setValue("customThemeForegroundColor", Constants.customForegroundColor.toString());
            Ui.setValue("customThemeInitialized", true);
        }
        Constants.switchTheme(i);
        Ui.setValue("themeMode", i);
    }
    Timer {
        id: themeSaveTimer
        interval: 180
        repeat: false
        onTriggered: {
            Ui.setValue("customThemeForegroundColor", Constants.customForegroundColor.toString());
            Ui.setValue("customThemeBackgroundColor", Constants.customBackgroundColor.toString());
            Ui.setValue("customThemeBackgroundBlur", Constants.customBackgroundBlur);
            Ui.setValue("customThemeBackgroundOpacity", Constants.customBackgroundOpacity);
            Ui.setValue("customThemeFrosted", Constants.customFrostedEnabled);
        }
    }

    /*! 请求打开全局均衡视图 */
    signal loudnessRequested()
    /*! 请求打开音乐库文件检查结果窗口 */
    signal healthRequested()
    /*! 请求打开音乐特征查重结果窗口 */
    signal duplicateRequested()

    readonly property real pad: Constants.pagePadding
    readonly property real contentWidth: width - pad * 2

    /* 选项卡：主程序固定 0～5 页 + 每个声明了设置项的插件各占一页 */
    property int currentTab: 0
    property string searchText: ""

    readonly property var pluginTabs: Plugins.settingOwners()
    readonly property int pluginTabBase: 6

    /* 左侧导航：分组 + 可搜索标题/关键词 */
    readonly property var navGroups: {
        var groups = [
            { title: "播放", items: [
                { tab: 0, title: "播放", icon: "equalizer", keywords: "播放 无缝 预载 统一格式 声道 淡入淡出 采样率 位深" },
                { tab: 1, title: "音频输出", icon: "devices", keywords: "音频 输出 后端 设备 pulseaudio alsa wasapi 扬声器 耳机 默认" },
                { tab: 3, title: "音量均衡", icon: "volume", keywords: "音量 均衡 响度 lufs 偏移 目标 不削波 明细 固定值 自动" }
            ] },
            { title: "个性化", items: [
                { tab: 2, title: "外观", icon: "palette", keywords: "外观 主题 深色 浅色 跟随系统 自定义 背景图 毛玻璃 模糊 半径 不透明度 前景色 背景色 颜色 配色" }
            ] }
        ];
        if (pluginTabs.length > 0) {
            var pluginItems = [];
            for (var i = 0; i < pluginTabs.length; ++i) {
                var id = pluginTabs[i];
                pluginItems.push({ tab: pluginTabBase + i, title: Plugins.displayName(id), icon: "note",
                                   keywords: id + " 插件 " + Plugins.displayName(id) + " midi 音色库 合成 缓冲 插值 混响 合唱 复音" });
            }
            groups.push({ title: "格式插件", items: pluginItems });
        }
        groups.push({ title: "数据", items: [
            { tab: 4, title: "存储与备份", icon: "folder", keywords: "存储 导入 递归 子目录 检查 音乐库 查重 重复 特征 指纹 备份 导出" },
            { tab: 5, title: "关于", icon: "info", keywords: "关于 版本 开源 许可 github gpl 声明" }
        ] });
        return groups;
    }

    readonly property var visibleGroups: {
        var q = root.searchText;
        var out = [];
        for (var g = 0; g < root.navGroups.length; ++g) {
            var group = root.navGroups[g];
            var items = [];
            for (var i = 0; i < group.items.length; ++i) {
                var it = group.items[i];
                if (q.length === 0 || it.title.toLowerCase().indexOf(q) >= 0 || it.keywords.toLowerCase().indexOf(q) >= 0)
                    items.push(it);
            }
            if (items.length > 0)
                out.push({ title: group.title, items: items });
        }
        return out;
    }

    function selectTab(tab) {
        root.currentTab = tab;
        contentFlick.contentY = 0;
    }

    component PageHeading: Item {
        property string title: ""
        width: parent ? parent.width : 0
        height: 28
        Txt {
            anchors.left: parent.left
            anchors.leftMargin: 2
            anchors.verticalCenter: parent.verticalCenter
            text: parent.title
            font.pixelSize: Constants.fsH2
            font.weight: Font.DemiBold
            font.letterSpacing: 0.2
        }
    }

    /* ── 顶栏：标题 + 搜索（过滤左侧导航） ── */
    Item {
        id: header
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.leftMargin: root.pad + 4
        anchors.rightMargin: root.pad + 4
        anchors.topMargin: 24
        height: 44

        Txt {
            anchors.left: parent.left
            anchors.leftMargin: 2
            anchors.verticalCenter: parent.verticalCenter
            text: "设置"
            font.pixelSize: Constants.fsH1
            font.weight: Font.DemiBold
            font.letterSpacing: 0.5
        }

        Rectangle {
            id: searchBox
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            width: 250
            height: 36
            radius: Constants.radiusM
            /* 自定义底图/透明玻璃下用干净的中性玻璃色，避免实色灰块压在壁纸上。 */
            color: (Constants.hasCustomBackdrop || Constants.frostedWindowClear)
                   ? (Constants.dark ? Qt.rgba(0.043, 0.075, 0.133, 0.46) : Qt.rgba(1, 1, 1, 0.70))
                   : Constants.glassFill
            border.width: 1
            border.color: searchInput.activeFocus
                          ? Constants.accent
                          : ((Constants.hasCustomBackdrop || Constants.frostedWindowClear)
                             ? (Constants.dark ? Qt.rgba(1, 1, 1, 0.14) : Qt.rgba(0.059, 0.09, 0.165, 0.10))
                             : Constants.line)

            IconGlyph {
                id: searchIcon
                anchors.left: parent.left
                anchors.leftMargin: 11
                anchors.verticalCenter: parent.verticalCenter
                name: "search"
                size: 16
                color: Constants.inkMuted
            }

            Txt {
                anchors.left: parent.left
                anchors.leftMargin: 35
                anchors.right: parent.right
                anchors.rightMargin: 34
                anchors.verticalCenter: parent.verticalCenter
                visible: searchInput.text.length === 0
                text: "搜索设置项…"
                font.pixelSize: Constants.fsSmall
                color: Constants.inkFaint
            }

            TextInput {
                id: searchInput
                anchors.left: searchIcon.right
                anchors.leftMargin: 8
                anchors.right: searchClear.left
                anchors.rightMargin: 4
                anchors.verticalCenter: parent.verticalCenter
                verticalAlignment: TextInput.AlignVCenter
                color: Constants.ink
                font.family: Constants.fontFamily
                font.pixelSize: Constants.fsSmall
                selectByMouse: true
                clip: true
                selectionColor: Constants.withAlpha(Constants.accent, 0.4)
                selectedTextColor: Constants.ink
                onTextChanged: root.searchText = text.trim().toLowerCase()
                Keys.onEscapePressed: function(event) {
                    text = "";
                    event.accepted = true;
                }
                onAccepted: {
                    const groups = root.visibleGroups;
                    if (groups.length > 0 && groups[0].items.length > 0)
                        root.selectTab(groups[0].items[0].tab);
                }
            }

            Item {
                id: searchClear
                visible: searchInput.text.length > 0
                anchors.right: parent.right
                anchors.rightMargin: 6
                anchors.verticalCenter: parent.verticalCenter
                width: 24
                height: 24

                IconGlyph {
                    anchors.centerIn: parent
                    name: "close"
                    size: 13
                    color: searchClearMouse.containsMouse ? Constants.ink : Constants.inkMuted
                }
                MouseArea {
                    id: searchClearMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: {
                        searchInput.text = "";
                        searchInput.forceActiveFocus();
                    }
                }
            }
        }
    }

    /* ── 左侧二级导航 ── */
    Column {
        id: navColumn
        anchors.left: parent.left
        anchors.leftMargin: root.pad + 4
        anchors.top: header.bottom
        anchors.topMargin: 18
        width: 196
        spacing: 18

        Repeater {
            model: root.visibleGroups

            delegate: Column {
                id: navGroupColumn
                readonly property var groupData: modelData
                width: navColumn.width
                spacing: 2

                Item {
                    width: parent.width
                    height: 24

                    Txt {
                        anchors.left: parent.left
                        anchors.leftMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        text: navGroupColumn.groupData.title
                        font.pixelSize: Constants.fsTiny
                        font.weight: Font.DemiBold
                        font.letterSpacing: 1.4
                        color: Constants.inkFaint
                    }
                }

                Repeater {
                    model: navGroupColumn.groupData.items

                    delegate: Rectangle {
                        id: navItem
                        readonly property bool active: root.currentTab === modelData.tab

                        width: navGroupColumn.width
                        height: 38
                        radius: Constants.radiusS + 4
                        color: "transparent"

                        /* 底色用独立图层做 opacity 过渡，不再对 color 从 transparent(0,0,0,0) 插值；
                           后者会在渐变途中混入黑色通道。 */
                        Rectangle {
                            anchors.fill: parent
                            radius: parent.radius
                            color: Constants.glassHover
                            opacity: (!navItem.active && navMouse.containsMouse) ? 1 : 0
                            Behavior on opacity { NumberAnimation { duration: 110; easing.type: Easing.OutCubic } }
                        }
                        Rectangle {
                            anchors.fill: parent
                            radius: parent.radius
                            color: Constants.withAlpha(Constants.accent, 0.16)
                            opacity: navItem.active ? 1 : 0
                            Behavior on opacity { NumberAnimation { duration: 130; easing.type: Easing.OutCubic } }
                        }

                        Rectangle {
                            visible: parent.active
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            width: 3
                            height: 18
                            radius: 1.5
                            color: Constants.accent
                        }

                        Row {
                            anchors.left: parent.left
                            anchors.leftMargin: 12
                            anchors.right: parent.right
                            anchors.rightMargin: 8
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 10

                            IconGlyph {
                                anchors.verticalCenter: parent.verticalCenter
                                name: modelData.icon
                                size: 17
                                color: navItem.active ? Constants.accent : Constants.inkMuted
                            }
                            Txt {
                                anchors.verticalCenter: parent.verticalCenter
                                width: parent.width - 27
                                text: modelData.title
                                font.pixelSize: Constants.fsBody
                                font.weight: navItem.active ? Font.DemiBold : Font.Normal
                                color: navItem.active ? Constants.ink : Constants.inkSoft
                            }
                        }

                        MouseArea {
                            id: navMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.selectTab(modelData.tab)
                        }
                    }
                }
            }
        }

        Txt {
            visible: root.visibleGroups.length === 0
            width: parent.width
            text: "没有匹配的设置项"
            font.pixelSize: Constants.fsSmall
            color: Constants.inkFaint
            wrapMode: Text.WordWrap
        }
    }

    Row {
        anchors.left: parent.left
        anchors.leftMargin: root.pad + 14
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Constants.playerHeight + 18
        spacing: 7

        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: 5
            height: 5
            radius: 2.5
            color: Constants.accent
            opacity: 0.8
        }
        Txt {
            anchors.verticalCenter: parent.verticalCenter
            text: "更改自动保存"
            font.pixelSize: Constants.fsTiny
            color: Constants.inkFaint
        }
    }

    /* ── 右侧内容 ── */
    Flickable {
        id: contentFlick
        anchors.left: navColumn.right
        anchors.leftMargin: 26
        anchors.right: parent.right
        anchors.rightMargin: root.pad + 4
        anchors.top: header.bottom
        anchors.topMargin: 18
        anchors.bottom: parent.bottom
        clip: true
        contentWidth: width
        contentHeight: pagesColumn.height + Constants.playerHeight + root.pad + 16
        boundsBehavior: Flickable.StopAtBounds

        ScrollBar.vertical: AppScrollBar {
            trackBottomMargin: Constants.playerHeight + 6
        }

        Column {
            id: pagesColumn
            width: contentFlick.width
            spacing: 14

            /* ══ 播放 ══ */
            Column {
                visible: root.currentTab === 0
                width: pagesColumn.width
                spacing: 14

                PageHeading { title: "播放" }

                SettingsCard {
                    title: "播放体验"
                    icon: "equalizer"

                    SettingRow {
                        width: parent.width
                        title: "无缝播放"

                        Segmented {
                            options: ["关闭", "预载", "统一格式"]
                            currentIndex: Player.gaplessMode
                            small: true
                            onActivated: function(i) { Player.gaplessMode = i; }
                        }
                    }

                    SettingRow {
                        visible: Player.gaplessMode === Constants.GaplessMode.UnifyFormat
                        width: parent.width
                        title: "目标声道数"

                        Segmented {
                            options: ["设备", "单声道", "立体声"]
                            small: true
                            currentIndex: {
                                if (Player.unifiedChannels === Constants.ChannelMode.Mono)
                                    return 1;
                                if (Player.unifiedChannels === Constants.ChannelMode.Stereo)
                                    return 2;
                                return 0;
                            }
                            onActivated: function(i) {
                                Player.unifiedChannels = i === 1 ? Constants.ChannelMode.Mono
                                                   : (i === 2 ? Constants.ChannelMode.Stereo
                                                              : Constants.ChannelMode.Follow);
                            }
                        }
                    }

                    SettingRow {
                        width: parent.width
                        title: "歌曲淡入淡出"

                        Segmented {
                            options: ["关闭", "1 秒", "3 秒", "5 秒"]
                            currentIndex: root.fadeMode
                            small: true
                            onActivated: function(i) { root.fadeMode = i; Ui.setValue("fadeMode", i); }
                        }
                    }
                }
            }

            /* ══ 音频输出 ══ */
            Column {
                visible: root.currentTab === 1
                width: pagesColumn.width
                spacing: 14

                PageHeading { title: "音频输出" }

                SettingsCard {
                    title: "输出"
                    icon: "devices"

                    /* Linux 可选输出后端；其他平台由各自固定后端提供，不显示该选项。 */
                    SettingRow {
                        visible: Qt.platform.os === "linux"
                        width: parent.width
                        title: "音频输出后端"

                        Segmented {
                            options: Player.audioBackendLabels
                            currentIndex: Math.max(0, Player.audioBackendIds.indexOf(Player.audioBackend))
                            small: true
                            segWidth: 110
                            onActivated: function(i) {
                                const ids = Player.audioBackendIds;
                                if (i >= 0 && i < ids.length)
                                    Player.audioBackend = ids[i];
                            }
                        }
                    }

                    SettingRow {
                        visible: Qt.platform.os !== "linux"
                        width: parent.width
                        title: "输出设备"

                        /* 真下拉：展开当前系统实际枚举到的渲染端点，选中项带勾，点击外部/Esc 关闭。 */
                        Item {
                            id: outputDeviceField
                            width: 248
                            height: 32

                            readonly property int currentIndex: Player.outputDeviceIds.indexOf(Player.outputDevice)
                            readonly property bool selectedMissing: Player.outputDevice.length > 0 && currentIndex < 0

                            Rectangle {
                                anchors.fill: parent
                                radius: Constants.radiusS + 2
                                color: (deviceMouse.containsMouse || devicePopup.visible) ? Constants.glassFillHover : Constants.glassFill
                                border.width: 1
                                border.color: devicePopup.visible ? Constants.accent : Constants.line

                                Txt {
                                    anchors.left: parent.left
                                    anchors.leftMargin: 11
                                    anchors.right: deviceArrow.left
                                    anchors.rightMargin: 6
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: outputDeviceField.selectedMissing
                                          ? "所选设备已断开，使用系统默认"
                                          : Player.outputDeviceLabels[Math.max(0, outputDeviceField.currentIndex)]
                                    font.pixelSize: Constants.fsSmall
                                    color: outputDeviceField.selectedMissing ? Constants.inkMuted : Constants.ink
                                }
                                IconGlyph {
                                    id: deviceArrow
                                    name: "arrowDown"
                                    size: 15
                                    color: Constants.inkMuted
                                    anchors.right: parent.right
                                    anchors.rightMargin: 9
                                    anchors.verticalCenter: parent.verticalCenter
                                }
                            }

                            MouseArea {
                                id: deviceMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    Player.refreshOutputDevices();
                                    devicePopup.open();
                                }
                            }

                            Popup {
                                id: devicePopup
                                popupType: Popup.Window
                                x: outputDeviceField.width - width
                                y: outputDeviceField.height + 8
                                width: 264
                                height: Math.max(48, Math.min(deviceList.contentHeight + 12, 332))
                                padding: 0
                                modal: false
                                focus: true
                                closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

                                background: Rectangle {
                                    radius: 14
                                    color: Constants.surfaceSolid
                                    border.width: 1
                                    border.color: Constants.line
                                }

                                contentItem: ListView {
                                    id: deviceList
                                    y: 6
                                    height: Math.min(contentHeight, 320)
                                    clip: true
                                    boundsBehavior: Flickable.StopAtBounds
                                    model: Player.outputDeviceIds
                                    ScrollBar.vertical: ScrollBar {
                                        policy: deviceList.contentHeight > deviceList.height ? ScrollBar.AsNeeded : ScrollBar.AlwaysOff
                                    }

                                    delegate: Rectangle {
                                        readonly property bool current: modelData === Player.outputDevice
                                        width: deviceList.width
                                        height: 36
                                        radius: Constants.radiusS
                                        color: deviceItemMouse.containsMouse ? Constants.glassFillHover : "transparent"

                                        Txt {
                                            anchors.left: parent.left
                                            anchors.leftMargin: 12
                                            anchors.right: deviceCheck.left
                                            anchors.rightMargin: 8
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: Player.outputDeviceLabels[index]
                                            font.pixelSize: 13
                                            color: parent.current ? Constants.accent : Constants.ink
                                        }
                                        IconGlyph {
                                            id: deviceCheck
                                            visible: parent.current
                                            name: "check"
                                            size: 14
                                            color: Constants.accent
                                            anchors.right: parent.right
                                            anchors.rightMargin: 12
                                            anchors.verticalCenter: parent.verticalCenter
                                        }
                                        MouseArea {
                                            id: deviceItemMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: {
                                                Player.outputDevice = modelData;
                                                devicePopup.close();
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            /* ══ 外观 ══ */
            Column {
                visible: root.currentTab === 2
                width: pagesColumn.width
                spacing: 14

                PageHeading { title: "外观" }

                SettingsCard {
                    title: "主题"
                    icon: "palette"

                    Row {
                        id: themeRow
                        width: parent.width
                        spacing: 14

                        Repeater {
                            model: ["深色", "浅色", "跟随系统", "自定义"]

                            delegate: Rectangle {
                                id: themeTile
                                readonly property bool active: Constants.themeMode === index
                                readonly property color pvBg: index === 0 ? Constants.presetDarkBackground
                                                             : index === 1 ? Constants.presetLightBackground
                                                             : index === 2 ? Constants.presetDarkBackground
                                                             : Constants.customBackgroundColor
                                readonly property color pvInk: index === 0 ? Constants.presetDarkForeground
                                                             : index === 1 ? Constants.presetLightForeground
                                                             : index === 2 ? Constants.presetDarkForeground
                                                             : Constants.customForegroundColor
                                readonly property color pvSide: index === 1 ? "#E9EEF6"
                                                             : index === 3 ? Constants.withAlpha(Constants.customForegroundColor, 0.18)
                                                             : "#111827"

                                width: (themeRow.width - themeRow.spacing * 3) / 4
                                height: 116
                                radius: Constants.radiusM + 2
                                color: active ? Constants.withAlpha(Constants.accent, 0.12)
                                              : (themeMouse.containsMouse
                                                 ? Constants.withAlpha(Constants.ink, Constants.dark ? 0.06 : 0.05)
                                                 : "transparent")
                                border.width: active ? 2 : 1
                                border.color: active ? Constants.accent : Constants.line

                                Rectangle {
                                    x: 12
                                    y: 12
                                    width: parent.width - 24
                                    height: 66
                                    radius: 8
                                    clip: true
                                    color: themeTile.pvBg
                                    border.width: 1
                                    border.color: Constants.withAlpha(Constants.ink, 0.08)

                                    Rectangle {
                                        visible: index === 2
                                        anchors.right: parent.right
                                        width: parent.width / 2
                                        height: parent.height
                                        color: Constants.presetLightBackground
                                    }
                                    Rectangle {
                                        width: parent.width * 0.27
                                        height: parent.height
                                        color: themeTile.pvSide
                                    }
                                    Rectangle {
                                        x: parent.width * 0.36
                                        y: 13
                                        width: parent.width * 0.26
                                        height: 5
                                        radius: 2.5
                                        color: themeTile.pvInk
                                        opacity: 0.9
                                    }
                                    Rectangle {
                                        x: parent.width * 0.36
                                        y: 25
                                        width: parent.width * 0.44
                                        height: 4
                                        radius: 2
                                        color: themeTile.pvInk
                                        opacity: 0.32
                                    }
                                    Rectangle {
                                        x: parent.width * 0.36
                                        y: 35
                                        width: parent.width * 0.32
                                        height: 4
                                        radius: 2
                                        color: themeTile.pvInk
                                        opacity: 0.32
                                    }
                                    Rectangle {
                                        x: parent.width * 0.36
                                        y: 46
                                        width: parent.width * 0.5
                                        height: 10
                                        radius: 4
                                        color: themeTile.pvInk
                                        opacity: 0.85
                                    }
                                }

                                Txt {
                                    anchors.left: parent.left
                                    anchors.leftMargin: 12
                                    anchors.bottom: parent.bottom
                                    anchors.bottomMargin: 11
                                    text: modelData
                                    font.pixelSize: Constants.fsSmall
                                    font.weight: themeTile.active ? Font.DemiBold : Font.Normal
                                    color: themeTile.active ? Constants.ink : Constants.inkMuted
                                }
                                IconGlyph {
                                    visible: themeTile.active
                                    anchors.right: parent.right
                                    anchors.rightMargin: 11
                                    anchors.bottom: parent.bottom
                                    anchors.bottomMargin: 11
                                    name: "check"
                                    size: 14
                                    color: Constants.accent
                                }

                                MouseArea {
                                    id: themeMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.activateTheme(index)
                                }
                            }
                        }
                    }
                }

                /* 自定义主题设置：只在主题为「自定义」时出现 */
                SettingsCard {
                    visible: Constants.themeMode === 3
                    title: "背景与毛玻璃"
                    icon: "settings"

                    SettingRow {
                        width: parent.width
                        title: "背景图"

                        Row {
                            spacing: 10

                            Rectangle {
                                width: 96; height: 52; radius: Constants.radiusM
                                color: Constants.glassFill
                                border.width: 1
                                border.color: Constants.line
                                clip: true

                                Image {
                                    anchors.fill: parent
                                    source: Constants.hasCustomBackdrop ? Constants.customBackgroundImage : ""
                                    fillMode: Image.PreserveAspectCrop
                                    sourceSize.width: 192
                                    sourceSize.height: 104
                                    asynchronous: true
                                    cache: true
                                }
                                Txt {
                                    anchors.centerIn: parent
                                    visible: !Constants.hasCustomBackdrop
                                    text: "未选择"
                                    font.pixelSize: Constants.fsTiny
                                    color: Constants.inkFaint
                                }
                            }

                            Rectangle {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 96; height: 32; radius: Constants.radiusS + 2
                                color: imgPickHover.hovered ? Constants.accentHover : Constants.accent

                                Txt {
                                    anchors.centerIn: parent
                                    text: Constants.customBackgroundImage.length > 0 ? "更换图片…" : "选择图片…"
                                    font.pixelSize: Constants.fsSmall
                                    font.weight: Font.DemiBold
                                    color: Constants.accentInk
                                }
                                HoverHandler { id: imgPickHover; cursorShape: Qt.PointingHandCursor }
                                MouseArea { anchors.fill: parent; onClicked: themeBackgroundDialog.open() }
                            }

                            Rectangle {
                                visible: Constants.customBackgroundImage.length > 0
                                anchors.verticalCenter: parent.verticalCenter
                                width: 72; height: 32; radius: Constants.radiusS + 2
                                color: imgClearHover.hovered ? Constants.glassFillHover : Constants.glassFill
                                border.width: 1
                                border.color: Constants.line

                                Txt { anchors.centerIn: parent; text: "清除底图"; font.pixelSize: Constants.fsSmall; color: Constants.ink }
                                HoverHandler { id: imgClearHover; cursorShape: Qt.PointingHandCursor }
                                MouseArea { anchors.fill: parent; onClicked: root.setCustomBackgroundImage("") }
                            }
                        }
                    }

                    SettingRow {
                        width: parent.width
                        title: "毛玻璃"
                        subtitle: (!Constants.hasCustomBackdrop && !Platform.blurAvailable)
                                  ? Platform.blurUnavailableReason
                                  : ""

                        ToggleSwitch {
                            enabled: Constants.hasCustomBackdrop || Platform.blurAvailable
                            checked: Constants.customFrostedEnabled
                            onToggled: function(v) { root.setCustomFrostedEnabled(v); }
                        }
                    }

                    SettingRow {
                        visible: Constants.themeMode === 3 && Constants.customFrostedEnabled
                                 && Constants.hasCustomBackdrop
                        width: parent.width
                        title: "模糊半径"

                        SettingSlider {
                            from: 0
                            to: Constants.customBackgroundBlurMax
                            stepSize: 1
                            value: Constants.customBackgroundBlur
                            text: Math.round(Constants.customBackgroundBlur) + " px"
                            onMoved: function(v) { root.setCustomBackgroundBlur(v); }
                        }
                    }

                    SettingRow {
                        visible: Constants.themeMode === 3
                                 && (Constants.hasCustomBackdrop
                                     || (Constants.customFrostedEnabled && Platform.blurAvailable))
                        width: parent.width
                        title: "不透明度"

                        SettingSlider {
                            from: 0
                            to: 100
                            stepSize: 1
                            value: Math.round(Constants.customBackgroundOpacity * 100)
                            text: Math.round(Constants.customBackgroundOpacity * 100) + "%"
                            onMoved: function(v) { root.setCustomBackgroundOpacity(v / 100); }
                        }
                    }

                    SettingRow {
                        width: parent.width
                        title: "前景色"

                        ThemeColorField {
                            value: Constants.customForegroundColor
                            onPicked: function(c) { root.setCustomForeground(c); }
                        }
                    }

                    SettingRow {
                        width: parent.width
                        title: "背景色"

                        ThemeColorField {
                            value: Constants.customBackgroundColor
                            onPicked: function(c) { root.setCustomBackground(c); }
                        }
                    }
                }
            }

            /* ══ 音量均衡 ══ */
            Column {
                visible: root.currentTab === 3
                width: pagesColumn.width
                spacing: 14

                PageHeading { title: "音量均衡" }

                SettingsCard {
                    title: "均衡策略"
                    icon: "volume"

                    SettingRow {
                        width: parent.width
                        title: "模式"

                        Segmented {
                            options: ["关闭", "固定值", "自动"]
                            currentIndex: Loudness.mode
                            small: true
                            onActivated: function(i) { Loudness.mode = i; }
                        }
                    }

                    SettingRow {
                        width: parent.width
                        title: "目标响度"
                        visible: Loudness.mode === 1

                        Row {
                            spacing: 6

                            Rectangle {
                                width: 76
                                height: 30
                                radius: Constants.radiusS + 2
                                color: Constants.glassFill
                                border.width: 1
                                border.color: fixedInput.activeFocus ? Constants.accent : Constants.line

                                TextInput {
                                    id: fixedInput
                                    anchors.fill: parent
                                    anchors.leftMargin: 8
                                    anchors.rightMargin: 8
                                    verticalAlignment: TextInput.AlignVCenter
                                    horizontalAlignment: TextInput.AlignRight
                                    color: Constants.ink
                                    font.family: Constants.fontFamily
                                    font.pixelSize: Constants.fsSmall
                                    selectByMouse: true
                                    text: Loudness.fixedTargetDb.toFixed(1)
                                    onEditingFinished: {
                                        const v = parseFloat(text);
                                        if (!isNaN(v))
                                            Loudness.fixedTargetDb = v;
                                        text = Loudness.fixedTargetDb.toFixed(1);
                                    }
                                }
                            }

                            Txt {
                                anchors.verticalCenter: parent.verticalCenter
                                text: "LUFS"
                                font.pixelSize: Constants.fsTiny
                                color: Constants.inkFaint
                            }

                            Txt {
                                anchors.verticalCenter: parent.verticalCenter
                                text: "常见 -16 ~ -14"
                                font.pixelSize: Constants.fsTiny
                                color: Constants.inkFaint
                            }
                        }
                    }

                    SettingRow {
                        width: parent.width
                        title: "偏移"
                        visible: Loudness.mode === 2

                        Row {
                            spacing: 8

                            Item {
                                id: deltaSlider
                                width: 150
                                height: 22
                                anchors.verticalCenter: parent.verticalCenter

                                readonly property real span: 24
                                readonly property real current: Loudness.globalDeltaDb
                                readonly property real ratio: Math.max(0, Math.min(1, (current + 12) / span))

                                Rectangle {
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    height: 3
                                    radius: 1.5
                                    color: Constants.line

                                    Rectangle {
                                        width: parent.width * deltaSlider.ratio
                                        height: parent.height
                                        radius: parent.radius
                                        color: Constants.accent
                                    }
                                }

                                Rectangle {
                                    x: deltaSlider.ratio * (deltaSlider.width - width)
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 16
                                    height: 16
                                    radius: 8
                                    color: Constants.control
                                    border.width: 2
                                    border.color: Constants.accent
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor

                                    function commit(x) {
                                        const r = Math.max(0, Math.min(1, x / width));
                                        const v = Math.round((-12 + r * deltaSlider.span) * 2) / 2;
                                        if (v !== Loudness.globalDeltaDb)
                                            Loudness.globalDeltaDb = v;
                                    }

                                    onPressed: function(mouse) { commit(mouse.x); }
                                    onPositionChanged: function(mouse) {
                                        if (pressed)
                                            commit(mouse.x);
                                    }
                                }
                            }

                            /* 定宽右对齐：这一格宽度一变，整行跟着变宽，
                               右锚之后左边的滑条就会左右跳 */
                            Txt {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 58
                                horizontalAlignment: Text.AlignRight
                                elide: Text.ElideNone
                                readonly property real d: Loudness.globalDeltaDb
                                text: (d >= 0 ? "+" : "") + d.toFixed(1) + " dB"
                                font.pixelSize: Constants.fsSmall
                                color: Constants.ink
                            }

                            Txt {
                                anchors.verticalCenter: parent.verticalCenter
                                text: "> 0 可能损失音质"
                                font.pixelSize: Constants.fsTiny
                                color: Loudness.globalDeltaDb > 0
                                       ? Constants.danger : Constants.inkFaint
                            }
                        }
                    }

                    SettingRow {
                        width: parent.width
                        title: "目标"
                        visible: Loudness.mode === 2

                        Row {
                            spacing: 10

                            Txt {
                                anchors.verticalCenter: parent.verticalCenter
                                text: Loudness.hasUpper
                                      ? Loudness.targetDb.toFixed(1) + " LUFS"
                                      : "尚未测量"
                                font.pixelSize: Constants.fsSmall
                                color: Loudness.hasUpper ? Constants.ink : Constants.inkFaint
                            }

                            Rectangle {
                                width: 76
                                height: 30
                                radius: Constants.radiusS + 2
                                color: recalcHover.hovered ? Constants.glassFillHover : Constants.glassFill
                                border.width: 1
                                border.color: Constants.line

                                readonly property bool busy: Loudness.analyzing

                                Txt {
                                    anchors.centerIn: parent
                                    text: parent.busy
                                          ? Loudness.done + " / " + Loudness.total
                                          : "重新推算"
                                    font.pixelSize: Constants.fsSmall
                                    color: Constants.ink
                                }

                                HoverHandler { id: recalcHover; cursorShape: Qt.PointingHandCursor }
                                MouseArea {
                                    anchors.fill: parent
                                    enabled: !Loudness.analyzing
                                    onClicked: Loudness.recomputeUpper()
                                }
                            }

                            Rectangle {
                                width: 76
                                height: 30
                                radius: Constants.radiusS + 2
                                color: detailHover.hovered ? Constants.glassFillHover : Constants.glassFill
                                border.width: 1
                                border.color: Constants.line

                                Txt {
                                    anchors.centerIn: parent
                                    text: "查看明细"
                                    font.pixelSize: Constants.fsSmall
                                    color: Constants.ink
                                }

                                HoverHandler { id: detailHover; cursorShape: Qt.PointingHandCursor }
                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: root.loudnessRequested()
                                }
                            }
                        }
                    }
                }
            }

            /* ══ 存储与备份 ══ */
            Column {
                visible: root.currentTab === 4
                width: pagesColumn.width
                spacing: 14

                PageHeading { title: "存储与备份" }

                SettingsCard {
                    title: "导入"
                    icon: "folder"

                    SettingRow {
                        width: parent.width
                        title: "导入时递归子目录"

                        ToggleSwitch {
                            checked: Ui.recursiveScan
                            onToggled: function(v) { Ui.recursiveScan = v; }
                        }
                    }
                }

                SettingsCard {
                    title: "音乐库文件检查"
                    icon: "search"

                    SettingRow {
                        width: parent.width
                        title: "检查音乐库中音乐的可用性"
                        subtitle: Health.hasReport ? Health.lastSummary : "尚未检查"

                        Rectangle {
                            width: 132
                            height: 34
                            radius: Constants.radiusS + 2
                            color: checkHover.hovered && !Health.checking ? Constants.accentHover : Constants.accent
                            opacity: Health.checking ? 0.55 : 1.0

                            Txt {
                                anchors.centerIn: parent
                                text: Health.checking ? "正在检查…" : "一键检查"
                                font.pixelSize: Constants.fsSmall
                                font.weight: Font.DemiBold
                                color: Constants.accentInk
                            }
                            HoverHandler { id: checkHover; cursorShape: Qt.PointingHandCursor }
                            MouseArea {
                                anchors.fill: parent
                                enabled: !Health.checking
                                onClicked: {
                                    Health.check();
                                    root.healthRequested();
                                }
                            }
                        }
                    }
                }

                /* 音乐特征查重：可选，默认关闭；识别结果只读，清理走受控回收站流程。 */
                SettingsCard {
                    title: "音乐特征查重"
                    icon: "checklist"

                    SettingRow {
                        width: parent.width
                        title: "启用音乐特征查重"
                        subtitle: {
                            if (Duplicate.importMerging)
                                return "正在比对导入音乐特征 " + Math.min(Duplicate.importDone, Duplicate.importTotal) + " / " + Duplicate.importTotal;
                            if (Duplicate.scanning) {
                                if (Duplicate.stage === "comparing")
                                    return "正在全库比对 " + Duplicate.compared + " / " + Duplicate.compareTotal;
                                return "正在分析 " + Duplicate.analyzed + " / " + Duplicate.analyzeTotal;
                            }
                            if (Duplicate.cleanupRunning)
                                return "正在执行清理…";
                            if (Duplicate.groups.length > 0)
                                return "发现 " + Duplicate.groups.length + " 组重复音乐";
                            if (Duplicate.mismatches.length > 0)
                                return "有 " + Duplicate.mismatches.length + " 条路径待试听核实";
                            if (Duplicate.fingerprintFailureCount > 0)
                                return Duplicate.fingerprintFailureCount + " 条音频无法分析特征，已跳过；可在重复列表查看原因或重试";
                            return Duplicate.enabled ? "已开启" : "默认关闭";
                        }

                        ToggleSwitch {
                            checked: Duplicate.enabled
                            onToggled: function(v) { Duplicate.enabled = v; }
                        }
                    }

                    Row {
                        spacing: 10

                        Rectangle {
                            width: 148
                            height: 32
                            radius: Constants.radiusS + 2
                            color: scanHover.hovered && !Duplicate.busy ? Constants.accentHover : Constants.accent
                            opacity: Duplicate.enabled && !Duplicate.busy ? 1.0 : 0.5
                            Txt { anchors.centerIn: parent; text: "开始全盘查重"; font.pixelSize: Constants.fsSmall; font.weight: Font.DemiBold; color: Constants.accentInk }
                            HoverHandler { id: scanHover; cursorShape: Qt.PointingHandCursor }
                            MouseArea {
                                anchors.fill: parent
                                enabled: Duplicate.enabled && !Duplicate.busy
                                onClicked: Duplicate.startScan()
                            }
                        }

                        Rectangle {
                            width: 132
                            height: 32
                            radius: Constants.radiusS + 2
                            color: resultHover.hovered ? Constants.glassFillHover : Constants.glassFill
                            border.width: 1
                            border.color: Constants.line
                            opacity: 1.0
                            Txt { anchors.centerIn: parent; text: "查看重复列表 (" + Duplicate.groups.length + ")"; font.pixelSize: Constants.fsSmall; color: Constants.ink }
                            HoverHandler { id: resultHover; cursorShape: Qt.PointingHandCursor }
                            MouseArea {
                                anchors.fill: parent
                                /* 没有重复组时也允许打开：可能仍有待试听核实或无法分析特征的路径。 */
                                enabled: true
                                onClicked: root.duplicateRequested()
                            }
                        }

                        Rectangle {
                            width: 112
                            height: 32
                            radius: Constants.radiusS + 2
                            color: clearHover.hovered ? Constants.glassFillHover : Constants.glassFill
                            border.width: 1
                            border.color: Constants.line
                            opacity: !Duplicate.busy && Duplicate.enabled ? 1.0 : 0.5
                            Txt { anchors.centerIn: parent; text: "清除查重数据"; font.pixelSize: Constants.fsSmall; color: Constants.inkMuted }
                            HoverHandler { id: clearHover; cursorShape: Qt.PointingHandCursor }
                            MouseArea {
                                anchors.fill: parent
                                enabled: !Duplicate.busy && Duplicate.enabled
                                onClicked: Duplicate.clearFingerprintCache()
                            }
                        }
                    }
                }

                /* 整体备份：数据库 + 音乐库全部音频，仅存储（不压缩）打包 */
                SettingsCard {
                    title: "所有数据备份"
                    icon: "download"

                    Row {
                        spacing: 10

                        Rectangle {
                            width: 136
                            height: 34
                            radius: Constants.radiusS + 2
                            opacity: Backup.busy ? 0.55 : 1.0
                            color: exportHover.hovered && !Backup.busy ? Constants.accentHover : Constants.accent

                            Txt {
                                anchors.centerIn: parent
                                text: "导出所有数据…"
                                font.pixelSize: Constants.fsSmall
                                font.weight: Font.DemiBold
                                color: Constants.accentInk
                            }
                            HoverHandler { id: exportHover; cursorShape: Qt.PointingHandCursor }
                            MouseArea {
                                anchors.fill: parent
                                enabled: !Backup.busy
                                onClicked: backupExportDialog.open()
                            }
                        }

                        Rectangle {
                            width: 136
                            height: 34
                            radius: Constants.radiusS + 2
                            opacity: Backup.busy ? 0.55 : 1.0
                            color: importHover.hovered && !Backup.busy ? Constants.glassFillHover : Constants.glassFill
                            border.width: 1
                            border.color: Constants.line

                            Txt {
                                anchors.centerIn: parent
                                text: "导入所有数据…"
                                font.pixelSize: Constants.fsSmall
                                color: Constants.ink
                            }
                            HoverHandler { id: importHover; cursorShape: Qt.PointingHandCursor }
                            MouseArea {
                                anchors.fill: parent
                                enabled: !Backup.busy
                                onClicked: backupImportDialog.open()
                            }
                        }

                        Txt {
                            anchors.verticalCenter: parent.verticalCenter
                            text: Backup.status
                            visible: text.length > 0
                            font.pixelSize: Constants.fsSmall
                            color: Constants.inkMuted
                        }
                    }
                }
            }

            /* ══ 关于 ══ */
            Column {
                visible: root.currentTab === 5
                width: pagesColumn.width
                spacing: 14

                PageHeading { title: "关于" }

                SettingsCard {
                    title: "Swizu Player 0.2"
                    icon: "info"

                    Row {
                        spacing: 8

                        Txt {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "GNU GPL v3 开源许可"
                            font.pixelSize: Constants.fsSmall
                            color: Constants.inkMuted
                        }
                    }

                    Row {
                        width: parent.width
                        spacing: 8

                        Txt {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "GitHub"
                            font.pixelSize: Constants.fsSmall
                            color: Constants.inkMuted
                        }

                        Txt {
                            id: githubLink
                            anchors.verticalCenter: parent.verticalCenter
                            textFormat: Text.StyledText
                            linkColor: githubHover.hovered ? Constants.accentHover : Constants.accent
                            text: '<a href="https://github.com/qwerty-a11y/SwizuPlayer">https://github.com/qwerty-a11y/SwizuPlayer</a>'
                            font.pixelSize: Constants.fsSmall
                            onLinkActivated: function(link) { Qt.openUrlExternally(link); }

                            HoverHandler { id: githubHover; cursorShape: Qt.PointingHandCursor }
                        }
                    }

                    Rectangle {
                        width: parent.width
                        height: 1
                        color: Constants.lineSoft
                    }

                    Txt {
                        width: parent.width
                        text: "开源项目声明"
                        font.pixelSize: Constants.fsBody
                        font.weight: Font.DemiBold
                    }

                    Txt {
                        width: parent.width
                        text: "本软件以 GNU General Public License v3.0 协议开源，并使用了以下开源项目：\n"
                            + "• Qt — GNU Lesser General Public License v3.0 / GNU General Public License v3.0\n"
                            + "• FFmpeg — GNU General Public License v3.0\n"
                            + "• Music Tag Web — GNU General Public License v3.0（多源音乐信息检索参考）\n"
                            + "• Material Icons — Apache License 2.0\n"
                            + "• 拖拽排序结构参考 agateau 的 Drag'n'drop 系列 — CC BY-SA"
                            + "\n• 部分图标素材：阿里巴巴矢量图标库（iconfont）— https://www.iconfont.cn/"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkMuted
                        wrapMode: Text.WordWrap
                        elide: Text.ElideNone
                        lineHeight: 1.5
                    }
                }
            }

            /* ══ 格式插件声明的设置 ══ */
            Repeater {
                model: root.pluginTabs

                delegate: Column {
                    id: pluginPage
                    visible: root.currentTab === root.pluginTabBase + index
                    width: pagesColumn.width
                    spacing: 14

                    readonly property string pluginId: modelData
                    property var items: Plugins.settings(pluginId)

                    function enumValues(options) {
                        if (!options || options.length === 0)
                            return [];
                        var parts = options.split("|");
                        var out = [];
                        for (var i = 0; i < parts.length; ++i)
                            out.push(parseInt(parts[i].split(":")[0], 10));
                        return out;
                    }

                    function enumLabels(options) {
                        if (!options || options.length === 0)
                            return [];
                        var parts = options.split("|");
                        var out = [];
                        for (var i = 0; i < parts.length; ++i) {
                            var named = parts[i].split(":");
                            out.push(named.length > 1 ? named[1] : named[0]);
                        }
                        return out;
                    }

                    Connections {
                        target: Plugins
                        function onSettingsChanged(id) {
                            if (id === pluginPage.pluginId)
                                pluginPage.items = Plugins.settings(pluginPage.pluginId);
                        }
                    }

                    PageHeading { title: Plugins.displayName(pluginPage.pluginId) }

                    SettingsCard {
                        title: "插件设置"
                        icon: "note"

                        Repeater {
                            model: pluginPage.items

                            delegate: SettingRow {
                                readonly property var spec: modelData

                                width: parent.width
                                title: spec.label

                                Row {
                                    spacing: 8

                                    /* INT / DOUBLE / STRING */
                                    Rectangle {
                                        visible: spec.type === 0 || spec.type === 1 || spec.type === 4
                                        width: 96
                                        height: 30
                                        radius: Constants.radiusS + 2
                                        color: Constants.glassFill
                                        border.width: 1
                                        border.color: specInput.activeFocus ? Constants.accent : Constants.line

                                        TextInput {
                                            id: specInput
                                            anchors.fill: parent
                                            anchors.leftMargin: 8
                                            anchors.rightMargin: 8
                                            verticalAlignment: TextInput.AlignVCenter
                                            color: Constants.ink
                                            font.family: Constants.fontFamily
                                            font.pixelSize: Constants.fsSmall
                                            selectByMouse: true
                                            clip: true
                                            text: spec.value
                                            onEditingFinished: Plugins.setSetting(pluginPage.pluginId, spec.key, text)
                                        }
                                    }

                                    /* ENUM */
                                    Segmented {
                                        visible: spec.type === 3
                                        small: true
                                        options: pluginPage.enumLabels(spec.options)
                                        currentIndex: Math.max(0, pluginPage.enumValues(spec.options).indexOf(parseInt(spec.value, 10)))
                                        onActivated: function(i) {
                                            Plugins.setSetting(pluginPage.pluginId, spec.key,
                                                                 pluginPage.enumValues(spec.options)[i]);
                                        }
                                    }

                                    /* BOOL */
                                    ToggleSwitch {
                                        visible: spec.type === 2
                                        checked: spec.value === "1"
                                        onToggled: function(v) { Plugins.setSetting(pluginPage.pluginId, spec.key, v ? 1 : 0); }
                                    }

                                    /* PATH */
                                    Rectangle {
                                        visible: spec.type === 5
                                        width: 200
                                        height: 30
                                        radius: Constants.radiusS + 2
                                        color: Constants.glassFill
                                        border.width: 1
                                        border.color: Constants.line

                                        Txt {
                                            anchors.fill: parent
                                            anchors.leftMargin: 10
                                            anchors.rightMargin: 10
                                            text: spec.value.length > 0 ? spec.value : "未设置"
                                            font.pixelSize: Constants.fsSmall
                                            color: spec.value.length > 0 ? Constants.ink : Constants.inkMuted
                                        }

                                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                                        MouseArea {
                                            anchors.fill: parent
                                            onClicked: {
                                                pluginFileDialog.pluginId = pluginPage.pluginId;
                                                pluginFileDialog.settingKey = spec.key;
                                                pluginFileDialog.nameFilters = spec.filter.length > 0
                                                        ? [spec.filter] : ["所有文件 (*)"];
                                                pluginFileDialog.open();
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }

                    /* MIDI 是独立格式插件，相关许可只随其设置页展示，不混入本体关于页 */
                    SettingsCard {
                        visible: pluginPage.pluginId === "midi"
                        title: "开源组件声明"
                        icon: "info"

                        Txt {
                            width: parent.width
                            text: "MIDI 支持由独立格式插件提供，使用了以下开源组件：\n"
                                + "• FluidSynth — GNU Lesser General Public License v2.1 or later\n"
                                + "• TinyMidiLoader — zlib License\n"
                                + "• libsndfile — GNU Lesser General Public License v2.1 or later\n"
                                + "• MuseScore General SoundFont — MIT License"
                            font.pixelSize: Constants.fsSmall
                            color: Constants.inkMuted
                            wrapMode: Text.WordWrap
                            elide: Text.ElideNone
                            lineHeight: 1.5
                        }
                    }
                }
            }
        }
    }

    FileDialog {
        id: pluginFileDialog
        property string pluginId: ""
        property string settingKey: ""
        title: "选择文件"
        fileMode: FileDialog.OpenFile
        onAccepted: Plugins.setSettingFromUrl(pluginId, settingKey, selectedFile)
    }

    FileDialog {
        id: themeBackgroundDialog
        title: "选择主题背景图"
        fileMode: FileDialog.OpenFile
        nameFilters: ["图片 (*.png *.jpg *.jpeg *.webp *.bmp *.gif)"]
        onAccepted: root.setCustomBackgroundImage(selectedFile)
    }

    FolderDialog {
        id: backupExportDialog
        title: "选择导出所有数据的目标目录"
        onAccepted: Backup.exportAllData(selectedFolder)
    }

    FileDialog {
        id: backupImportDialog
        title: "选择所有数据备份文件"
        fileMode: FileDialog.OpenFile
        nameFilters: ["Swizu 备份 (*.zip)", "所有文件 (*)"]
        onAccepted: Backup.importAllData(selectedFile)
    }
}
