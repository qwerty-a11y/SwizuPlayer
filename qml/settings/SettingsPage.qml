import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import SwizuPlayer

/*! 设置 */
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
        Constants.customFrostedEnabled = on;
        /* 第一次开启给一个能看出玻璃层次的默认半径；用户仍可拖到 0。 */
        if (on && Constants.customBackgroundBlur < 0.5)
            Constants.customBackgroundBlur = 24;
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

    /* 选项卡：主程序固定页 + 每个声明了设置项的插件各占一页 */
    property int currentTab: 0

    readonly property var pluginTabs: Plugins.settingOwners()
    readonly property int pluginTabBase: 6          // 主程序固定六页，插件页追加在后面

    readonly property var tabTitles: {
        var titles = ["播放", "音频输出", "外观", "音量均衡", "存储", "关于"];
        for (var i = 0; i < pluginTabs.length; ++i)
            titles.push(Plugins.displayName(pluginTabs[i]));
        return titles;
    }

    Flickable {
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: body.height + root.pad * 2 + Constants.playerHeight
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: AppScrollBar {
            /* 轨道到播放条上沿前 6px 为止，不再伸到半透明播放条后面。 */
            trackBottomMargin: Constants.playerHeight + 6
        }

        Column {
            id: body
            x: root.pad
            y: root.pad
            width: root.contentWidth
            spacing: 18

            Item {
                width: body.width
                height: 62

                Txt {
                    anchors.verticalCenter: parent.verticalCenter
                    text: "设置"
                    font.pixelSize: Constants.fsH1
                    font.weight: Font.DemiBold
                    font.letterSpacing: 0.5
                }
            }

            /* 选项卡条 */
            Row {
                spacing: 6

                Repeater {
                    model: root.tabTitles

                    delegate: Rectangle {
                        readonly property bool active: root.currentTab === index

                        height: 32
                        width: tabLabel.implicitWidth + 30
                        radius: Constants.radiusS + 2
                        color: active ? Constants.accent : Constants.controlHigh
                        border.width: 1
                        border.color: active ? Constants.accent : Constants.line

                        Txt {
                            id: tabLabel
                            anchors.centerIn: parent
                            text: modelData
                            font.pixelSize: Constants.fsSmall
                            color: parent.active ? Constants.accentInk : Constants.ink
                        }

                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: root.currentTab = index
                        }
                    }
                }
            }

            /* ── 播放 ── */
            GlassPanel {
                visible: root.currentTab === 0
                width: body.width
                height: playCard.height + 36
                radius: Constants.radiusL
                color: Constants.surface

                Column {
                    id: playCard
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 18
                    spacing: 6

                    Row {
                        height: 26
                        spacing: 9

                        IconGlyph { anchors.verticalCenter: parent.verticalCenter; name: "equalizer"; size: 17; color: Constants.accent }
                        Txt { anchors.verticalCenter: parent.verticalCenter; text: "播放"; font.pixelSize: Constants.fsH3; font.weight: Font.DemiBold }
                    }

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

                    /* 采样率与位深不设选项：共享模式下输出规格由设备混音格式唯一决定，
                       给了也只是摆设。这里如实说明，只保留还有意义的声道数。 */
                    Txt {
                        width: parent.width
                        visible: Player.gaplessMode === Constants.GaplessMode.UnifyFormat
                        text: "统一模式下所有曲目都按设备支持的最高音质输出：采样率与位深取设备混音格式，"
                            + "源文件之间的差异由内置重采样器转换。"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkMuted
                        wrapMode: Text.WordWrap
                        elide: Text.ElideNone
                    }

                    SettingRow {
                        width: parent.width
                        title: "目标声道数"
                        visible: Player.gaplessMode === Constants.GaplessMode.UnifyFormat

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

            /* ── 音频输出 ── */
            GlassPanel {
                visible: root.currentTab === 1
                width: body.width
                height: outCard.height + 36
                radius: Constants.radiusL
                color: Constants.surface

                Column {
                    id: outCard
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 18
                    spacing: 6

                    Row {
                        height: 26
                        spacing: 9

                        IconGlyph { anchors.verticalCenter: parent.verticalCenter; name: "devices"; size: 17; color: Constants.accent }
                        Txt { anchors.verticalCenter: parent.verticalCenter; text: "音频输出"; font.pixelSize: Constants.fsH3; font.weight: Font.DemiBold }
                    }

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

                    Txt {
                        width: parent.width
                        visible: Qt.platform.os === "linux"
                        text: "选择系统层音频后端；切换会立即重建当前输出。"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkMuted
                        wrapMode: Text.WordWrap
                        elide: Text.ElideNone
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
                                color: (deviceMouse.containsMouse || devicePopup.visible) ? Constants.controlHover : Constants.controlHigh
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
                                        color: deviceItemMouse.containsMouse ? Constants.controlHover : "transparent"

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

            /* ── 格式插件声明的设置 ── */
            Repeater {
                model: Plugins.settingOwners()

                delegate: GlassPanel {
                    id: pluginCard
                    visible: root.currentTab === root.pluginTabBase + index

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
                            if (id === pluginCard.pluginId)
                                pluginCard.items = Plugins.settings(pluginCard.pluginId);
                        }
                    }

                    width: body.width
                    height: pluginBody.height + 36
                    radius: Constants.radiusL
                    color: Constants.surface

                    Column {
                        id: pluginBody
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.margins: 18
                        spacing: 6

                        Row {
                            height: 26
                            spacing: 9

                            IconGlyph { anchors.verticalCenter: parent.verticalCenter; name: "note"; size: 17; color: Constants.accent }
                            Txt { anchors.verticalCenter: parent.verticalCenter; text: Plugins.displayName(pluginCard.pluginId); font.pixelSize: Constants.fsH3; font.weight: Font.DemiBold }
                        }

                        Repeater {
                            model: pluginCard.items

                            delegate: SettingRow {
                                readonly property var spec: modelData

                                width: pluginBody.width
                                title: spec.label

                                Row {
                                    spacing: 8

                                    /* INT / DOUBLE / STRING */
                                    Rectangle {
                                        visible: spec.type === 0 || spec.type === 1 || spec.type === 4
                                        width: 96
                                        height: 30
                                        radius: Constants.radiusS + 2
                                        color: Constants.controlHigh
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
                                            onEditingFinished: Plugins.setSetting(pluginCard.pluginId, spec.key, text)
                                        }
                                    }

                                    /* ENUM */
                                    Segmented {
                                        visible: spec.type === 3
                                        small: true
                                        options: pluginCard.enumLabels(spec.options)
                                        currentIndex: Math.max(0, pluginCard.enumValues(spec.options).indexOf(parseInt(spec.value, 10)))
                                        onActivated: function(i) {
                                            Plugins.setSetting(pluginCard.pluginId, spec.key,
                                                                 pluginCard.enumValues(spec.options)[i]);
                                        }
                                    }

                                    /* BOOL */
                                    ToggleSwitch {
                                        visible: spec.type === 2
                                        checked: spec.value === "1"
                                        onToggled: function(v) { Plugins.setSetting(pluginCard.pluginId, spec.key, v ? 1 : 0); }
                                    }

                                    /* PATH */
                                    Rectangle {
                                        visible: spec.type === 5
                                        width: 200
                                        height: 30
                                        radius: Constants.radiusS + 2
                                        color: Constants.controlHigh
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
                                                pluginFileDialog.pluginId = pluginCard.pluginId;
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

                        /* MIDI 是独立格式插件，相关许可只随其设置页展示，不混入本体关于页 */
                        Column {
                            visible: pluginCard.pluginId === "midi"
                            width: pluginBody.width
                            spacing: 8

                            Rectangle {
                                width: parent.width
                                height: 1
                                color: Constants.lineSoft
                            }

                            Txt {
                                width: parent.width
                                text: "MIDI 开源组件声明"
                                font.pixelSize: Constants.fsBody
                                font.weight: Font.DemiBold
                            }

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

            /* ── 外观 ── */
            GlassPanel {
                visible: root.currentTab === 2
                width: body.width
                height: lookCard.height + 36
                radius: Constants.radiusL
                color: Constants.surface

                Column {
                    id: lookCard
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 18
                    spacing: 6

                    Row {
                        height: 26
                        spacing: 9

                        IconGlyph { anchors.verticalCenter: parent.verticalCenter; name: "palette"; size: 17; color: Constants.accent }
                        Txt { anchors.verticalCenter: parent.verticalCenter; text: "外观"; font.pixelSize: Constants.fsH3; font.weight: Font.DemiBold }
                    }

                    SettingRow {
                        width: parent.width
                        title: "主题"

                        Segmented {
                            options: ["深色", "浅色", "跟随系统", "自定义"]
                            currentIndex: Constants.themeMode
                            small: true
                            onActivated: function(i) { root.activateTheme(i); }
                        }
                    }

                    /* ── 自定义主题：背景图 + 前景色 + 背景色 ── */
                    SettingRow {
                        visible: Constants.themeMode === 3
                        width: parent.width
                        title: "背景图"

                        Row {
                            spacing: 10

                            Rectangle {
                                width: 96; height: 52; radius: Constants.radiusM
                                color: Constants.controlHigh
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
                                color: imgClearHover.hovered ? Constants.controlHover : Constants.controlHigh
                                border.width: 1
                                border.color: Constants.line

                                Txt { anchors.centerIn: parent; text: "清除底图"; font.pixelSize: Constants.fsSmall; color: Constants.ink }
                                HoverHandler { id: imgClearHover; cursorShape: Qt.PointingHandCursor }
                                MouseArea { anchors.fill: parent; onClicked: root.setCustomBackgroundImage("") }
                            }
                        }
                    }

                    SettingRow {
                        visible: Constants.themeMode === 3
                        width: parent.width
                        title: "毛玻璃"
                        subtitle: (!Constants.hasCustomBackdrop && !Platform.blurAvailable)
                                  ? Platform.blurUnavailableReason
                                  : "开启后可能影响性能"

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
                        visible: Constants.themeMode === 3
                        width: parent.width
                        title: "前景色"
                        ThemeColorField {
                            value: Constants.customForegroundColor
                            onPicked: function(c) { root.setCustomForeground(c); }
                        }
                    }

                    SettingRow {
                        visible: Constants.themeMode === 3
                        width: parent.width
                        title: "背景色"
                        ThemeColorField {
                            value: Constants.customBackgroundColor
                            onPicked: function(c) { root.setCustomBackground(c); }
                        }
                    }

                }
            }

            /* ── 存储 ── */
            GlassPanel {
                visible: root.currentTab === 4
                width: body.width
                height: storeCard.height + 36
                radius: Constants.radiusL
                color: Constants.surface

                Column {
                    id: storeCard
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 18
                    spacing: 6

                    Row {
                        height: 26
                        spacing: 9

                        IconGlyph { anchors.verticalCenter: parent.verticalCenter; name: "folder"; size: 17; color: Constants.accent }
                        Txt { anchors.verticalCenter: parent.verticalCenter; text: "存储"; font.pixelSize: Constants.fsH3; font.weight: Font.DemiBold }
                    }

                    SettingRow {
                        width: parent.width
                        title: "导入时递归子目录"

                        ToggleSwitch {
                            checked: Ui.recursiveScan
                            onToggled: function(v) { Ui.recursiveScan = v; }
                        }
                    }

                    /* 曲目检查并入存储页：导入、扫描与文件体检统一在这里管理 */
                    Column {
                        width: parent.width
                        spacing: 10

                        Item { width: 1; height: 8 }

                        Row {
                            height: 26
                            spacing: 9

                            IconGlyph { anchors.verticalCenter: parent.verticalCenter; name: "search"; size: 17; color: Constants.accent }
                            Txt { anchors.verticalCenter: parent.verticalCenter; text: "音乐库文件检查"; font.pixelSize: Constants.fsH3; font.weight: Font.DemiBold }
                        }

                        Txt {
                            width: parent.width
                            text: "逐个检查音乐库曲目登记的每一条存放路径。有多个位置的文件会依次核对；"
                                + "一个副本都找不到的曲目与至少还有一个可用副本的曲目分开列出，并可选择文件或文件夹自动补齐、更新单个条目、清理失效路径或移除不可用曲目。"
                            font.pixelSize: Constants.fsSmall
                            color: Constants.inkMuted
                            wrapMode: Text.WordWrap
                            lineHeight: 1.4
                        }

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
                    Column {
                        width: parent.width
                        spacing: 10

                        Item { width: 1; height: 8 }

                        Row {
                            height: 26
                            spacing: 9

                            IconGlyph { anchors.verticalCenter: parent.verticalCenter; name: "search"; size: 17; color: Constants.accent }
                            Txt { anchors.verticalCenter: parent.verticalCenter; text: "音乐特征查重"; font.pixelSize: Constants.fsH3; font.weight: Font.DemiBold }
                        }

                        Txt {
                            width: parent.width
                            text: "可选功能，默认关闭。开启后导入音乐时会逐首与本机声学指纹库严格比对，命中同一音乐则并入已有曲目的路径列表；关闭时仍会把字节相同的重复文件加入同一路径列表，并可在重复列表中查看。"
                                + "只认完整解码时长相差小于 2 秒且整曲特征严格相似的录音；同一条目内若有不匹配的路径，会单独提醒试听核实并允许拆分，不自动判为不同音乐。"
                                + "首次开启需要为全库建立指纹并比对，可能较慢；之后复用已有指纹。全程不联网，不自动删除或修改音频。"
                            font.pixelSize: Constants.fsSmall
                            color: Constants.inkMuted
                            wrapMode: Text.WordWrap
                            lineHeight: 1.4
                        }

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
                                return Duplicate.enabled ? "已开启，尚未发现严格匹配的重复组" : "默认关闭，不占用后台线程";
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
                                color: resultHover.hovered ? Constants.controlHover : Constants.controlHigh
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
                                color: clearHover.hovered ? Constants.controlHover : Constants.controlHigh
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
                    Column {
                        width: parent.width
                        spacing: 10

                        Item { width: 1; height: 8 }

                        Row {
                            height: 26
                            spacing: 9

                            IconGlyph { anchors.verticalCenter: parent.verticalCenter; name: "download"; size: 17; color: Constants.accent }
                            Txt { anchors.verticalCenter: parent.verticalCenter; text: "所有数据备份"; font.pixelSize: Constants.fsH3; font.weight: Font.DemiBold }
                        }

                        Txt {
                            width: parent.width
                            text: "把音乐库内的全部音乐和数据库本身打包为仅存储（不压缩）的 ZIP，包含曲目信息、歌单、歌词、封面与均衡数据。"
                                + "导入时会与当前数据库合并；同一首曲目元数据不同时可以逐项比较并选择保留当前或使用导入，也可对全部冲突统一选择一种处理方式。"
                            font.pixelSize: Constants.fsSmall
                            color: Constants.inkMuted
                            wrapMode: Text.WordWrap
                            lineHeight: 1.4
                        }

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
                                color: importHover.hovered && !Backup.busy ? Constants.controlHover : Constants.controlHigh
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
            }

            /* ── 音量均衡 ── */
            GlassPanel {
                visible: root.currentTab === 3
                width: body.width
                height: loudCard.height + 36
                radius: Constants.radiusL
                color: Constants.surface

                Column {
                    id: loudCard
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 18
                    spacing: 6

                    Row {
                        height: 26
                        spacing: 9

                        IconGlyph { anchors.verticalCenter: parent.verticalCenter; name: "equalizer"; size: 17; color: Constants.accent }
                        Txt { anchors.verticalCenter: parent.verticalCenter; text: "音量均衡"; font.pixelSize: Constants.fsH3; font.weight: Font.DemiBold }
                    }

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
                                color: Constants.controlHigh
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
                                color: recalcHover.hovered ? Constants.controlHover : Constants.controlHigh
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
                                color: detailHover.hovered ? Constants.controlHover : Constants.controlHigh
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

                    /* 推荐值下的音量为什么比在线平台小：
                       那些平台的曲目动态余量本来就被压得很小 */
                    Txt {
                        width: parent.width
                        visible: Loudness.mode !== 0
                        text: "主流在线音乐平台上的音乐响度峰值普遍可达 0 dBFS、"
                            + "平均响度在 -10 LUFS 以上，因此这些音乐的音量会明显较大，但相应的音质会降低。"
                            + "本软件默认提供的固定响度值以及自动模式下计算的响度值以音质优先，为保护音质，音乐音量可能偏低。"
                        font.pixelSize: Constants.fsSmall
                        color: Constants.inkFaint
                        wrapMode: Text.WordWrap
                        elide: Text.ElideNone
                        lineHeight: 1.4
                    }
                }
            }

            /* ── 关于 ── */
            GlassPanel {
                visible: root.currentTab === 5
                width: body.width
                height: aboutBody.height + 36
                radius: Constants.radiusL
                color: Constants.surface

                Column {
                    id: aboutBody
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 18
                    spacing: 10

                    Row {
                        height: 26
                        spacing: 9

                        IconGlyph {
                            anchors.verticalCenter: parent.verticalCenter
                            name: "info"
                            size: 18
                            color: Constants.accent
                        }

                        Txt {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "Swizu Player 0.2"
                            font.pixelSize: Constants.fsH3
                            font.weight: Font.DemiBold
                        }

                        Txt {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "GNU GPL v3 开源许可"
                            font.pixelSize: Constants.fsSmall
                            color: Constants.inkMuted
                        }
                    }

                    Row {
                        spacing: 8

                        Txt {
                            anchors.verticalCenter: parent.verticalCenter
                            text: "GitHub"
                            font.pixelSize: Constants.fsBody
                            color: Constants.inkMuted
                        }

                        Txt {
                            id: githubLink
                            anchors.verticalCenter: parent.verticalCenter
                            textFormat: Text.StyledText
                            linkColor: githubHover.hovered ? Constants.accentHover : Constants.accent
                            text: '<a href="https://github.com/qwerty-a11y/SwizuPlayer">https://github.com/qwerty-a11y/SwizuPlayer</a>'
                            font.pixelSize: Constants.fsBody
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

            Item { width: 1; height: 8 }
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
