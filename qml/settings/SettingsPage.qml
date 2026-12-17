import QtQuick
import QtQuick.Dialogs
import SwizuPlayer

/*! 设置 */
Item {
    id: root

    /* 全部从持久化存储初始化 */
    property int fadeMode: Ui.value("fadeMode", 1)
    property int density: Ui.value("density", 1)
    property int outputDevice: Ui.value("outputDevice", 0)
    property bool exclusive: Ui.value("exclusive", false)
    property bool autoScan: Ui.value("autoScan", true)
    property bool dynamicCover: Ui.value("dynamicCover", true)
    readonly property var lyricColorPresets: ["#FFFFFF", "#38BDF8", "#FDE047", "#F9A8D4", "#86EFAC", "#FB923C"]

    /*! 请求打开全局均衡视图 */
    signal loudnessRequested()
    /*! 请求打开音乐库文件检查结果窗口 */
    signal healthRequested()

    readonly property real pad: Constants.pagePadding
    readonly property real contentWidth: width - pad * 2

    /* 选项卡：固定三页 + 每个声明了设置项的插件各占一页 + 外观 + 关于 */
    property int currentTab: 0

    readonly property var pluginTabs: Plugins.settingOwners()
    readonly property int pluginTabBase: 7          // 主程序固定七页，插件页追加在后面

    readonly property var tabTitles: {
        var titles = ["播放", "音频输出", "外观", "音量均衡", "存储", "曲目检查", "关于"];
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
                        color: active ? Constants.accent : Constants.surfaceHigh
                        border.width: 1
                        border.color: active ? Constants.accent : Constants.line

                        Txt {
                            id: tabLabel
                            anchors.centerIn: parent
                            text: modelData
                            font.pixelSize: Constants.fsSmall
                            color: parent.active ? "#FFFFFF" : Constants.ink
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
            Rectangle {
                visible: root.currentTab === 0
                width: body.width
                height: playCard.height + 36
                radius: Constants.radiusL
                color: Constants.surface
                border.width: 1
                border.color: Constants.lineSoft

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

                    Rectangle {
                        width: parent.width
                        height: 1
                        color: Constants.lineSoft
                        visible: Player.gaplessMode === Constants.GaplessMode.UnifyFormat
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

                    Rectangle {
                        width: parent.width
                        height: 1
                        color: Constants.lineSoft
                        visible: Player.gaplessMode === Constants.GaplessMode.UnifyFormat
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

                    Rectangle { width: parent.width; height: 1; color: Constants.lineSoft }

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
            Rectangle {
                visible: root.currentTab === 1
                width: body.width
                height: outCard.height + 36
                radius: Constants.radiusL
                color: Constants.surface
                border.width: 1
                border.color: Constants.lineSoft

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

                    SettingRow {
                        width: parent.width
                        title: "输出设备"

                        Rectangle {
                            width: 176
                            height: 32
                            radius: Constants.radiusS + 2
                            color: Constants.surfaceHigh
                            border.width: 1
                            border.color: Constants.line

                            Row {
                                anchors.fill: parent
                                anchors.leftMargin: 11
                                anchors.rightMargin: 9
                                spacing: 6

                                Txt {
                                    text: root.outputDevice === 0 ? "默认扬声器" : "外接耳机"
                                    font.pixelSize: Constants.fsSmall
                                    color: Constants.ink
                                    width: parent.width - 24
                                    anchors.verticalCenter: parent.verticalCenter
                                }
                                IconGlyph {
                                    name: "arrowDown"
                                    size: 15
                                    color: Constants.inkMuted
                                    anchors.verticalCenter: parent.verticalCenter
                                }
                            }

                            HoverHandler { cursorShape: Qt.PointingHandCursor }
                            MouseArea {
                                anchors.fill: parent
                                onClicked: {
                                    var v = root.outputDevice === 0 ? 1 : 0;
                                    root.outputDevice = v;
                                    Ui.setValue("outputDevice", v);
                                }
                            }
                        }
                    }

                    Rectangle { width: parent.width; height: 1; color: Constants.lineSoft }

                    SettingRow {
                        width: parent.width
                        title: "独占输出模式"

                        ToggleSwitch {
                            checked: root.exclusive
                            onToggled: function(v) { root.exclusive = v; Ui.setValue("exclusive", v); }
                        }
                    }
                }
            }

            /* ── 格式插件声明的设置 ── */
            Repeater {
                model: Plugins.settingOwners()

                delegate: Rectangle {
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
                    border.width: 1
                    border.color: Constants.lineSoft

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
                                        color: Constants.surfaceHigh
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
                                        color: Constants.surfaceHigh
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
                    }
                }
            }

            /* ── 外观 ── */
            Rectangle {
                visible: root.currentTab === 2
                width: body.width
                height: lookCard.height + 36
                radius: Constants.radiusL
                color: Constants.surface
                border.width: 1
                border.color: Constants.lineSoft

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
                            options: ["深色", "浅色", "跟随系统"]
                            currentIndex: Constants.themeMode
                            small: true
                            onActivated: function(i) { Constants.switchTheme(i); Ui.setValue("themeMode", i); }
                        }
                    }

                    Rectangle { width: parent.width; height: 1; color: Constants.lineSoft }

                    SettingRow {
                        width: parent.width
                        title: "列表密度"

                        Segmented {
                            options: ["紧凑", "标准", "宽松"]
                            currentIndex: root.density
                            small: true
                            onActivated: function(i) { root.density = i; Ui.setValue("density", i); }
                        }
                    }

                    Rectangle { width: parent.width; height: 1; color: Constants.lineSoft }

                    /* ── 桌面歌词 ── */
                    SettingRow {
                        width: parent.width
                        title: "桌面歌词"
                        subtitle: "独立置顶悬浮窗，主窗口最小化后仍然显示；播放条右侧歌词图标也可开关"

                        ToggleSwitch {
                            checked: DesktopLyrics.enabled
                            onToggled: function(v) { DesktopLyrics.enabled = v; }
                        }
                    }

                    SettingRow {
                        visible: DesktopLyrics.enabled
                        width: parent.width
                        title: "锁定歌词窗口"
                        subtitle: DesktopLyrics.locked
                                  ? "已锁定：鼠标穿透歌词，只能在这里或播放条歌词图标右键菜单解锁"
                                  : "锁定后鼠标穿透歌词，不能拖动或点击；解锁后可拖动浮窗、使用悬停工具条"

                        ToggleSwitch {
                            checked: DesktopLyrics.locked
                            onToggled: function(v) { DesktopLyrics.locked = v; }
                        }
                    }

                    SettingRow {
                        visible: DesktopLyrics.enabled
                        width: parent.width
                        title: "字号"
                        subtitle: "也可以把鼠标移到歌词上按 Ctrl + 滚轮调节"

                        Row {
                            spacing: 8

                            Rectangle {
                                width: 30; height: 30; radius: Constants.radiusS + 2
                                color: dlFontDecHover.hovered && DesktopLyrics.fontSize > 24 ? Constants.surfaceHover : Constants.surfaceHigh
                                border.width: 1; border.color: Constants.line
                                opacity: DesktopLyrics.fontSize > 24 ? 1 : 0.4

                                IconGlyph { anchors.centerIn: parent; name: "remove"; size: 15; color: Constants.ink }
                                HoverHandler { id: dlFontDecHover; enabled: DesktopLyrics.fontSize > 24; cursorShape: Qt.PointingHandCursor }
                                MouseArea {
                                    anchors.fill: parent
                                    enabled: DesktopLyrics.fontSize > 24
                                    onClicked: DesktopLyrics.setFontSize(DesktopLyrics.fontSize - 2)
                                }
                            }
                            Txt {
                                width: 56; height: 30
                                horizontalAlignment: Text.AlignHCenter
                                text: DesktopLyrics.fontSize + " px"
                                font.pixelSize: Constants.fsSmall
                            }
                            Rectangle {
                                width: 30; height: 30; radius: Constants.radiusS + 2
                                color: dlFontIncHover.hovered && DesktopLyrics.fontSize < 96 ? Constants.surfaceHover : Constants.surfaceHigh
                                border.width: 1; border.color: Constants.line
                                opacity: DesktopLyrics.fontSize < 96 ? 1 : 0.4

                                IconGlyph { anchors.centerIn: parent; name: "add"; size: 15; color: Constants.ink }
                                HoverHandler { id: dlFontIncHover; enabled: DesktopLyrics.fontSize < 96; cursorShape: Qt.PointingHandCursor }
                                MouseArea {
                                    anchors.fill: parent
                                    enabled: DesktopLyrics.fontSize < 96
                                    onClicked: DesktopLyrics.setFontSize(DesktopLyrics.fontSize + 2)
                                }
                            }
                        }
                    }

                    SettingRow {
                        visible: DesktopLyrics.enabled
                        width: parent.width
                        title: "字体"
                        subtitle: "只改变歌词文字的字体，不影响软件界面字体"

                        Row {
                            spacing: 10

                            Txt {
                                width: 170; height: 28
                                horizontalAlignment: Text.AlignRight
                                font.pixelSize: Constants.fsSmall
                                color: Constants.inkMuted
                                text: DesktopLyrics.fontFamily
                            }
                            Rectangle {
                                width: 88; height: 28; radius: Constants.radiusS + 2
                                color: dlFontPickHover.hovered ? Constants.surfaceHover : Constants.surfaceHigh
                                border.width: 1; border.color: Constants.line
                                Txt { anchors.centerIn: parent; text: "选择字体…"; font.pixelSize: Constants.fsSmall; color: Constants.ink }
                                HoverHandler { id: dlFontPickHover; cursorShape: Qt.PointingHandCursor }
                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: {
                                        lyricsFontDialog.selectedFont = Qt.font({ family: DesktopLyrics.fontFamily });
                                        lyricsFontDialog.open();
                                    }
                                }
                            }
                        }
                    }

                    SettingRow {
                        visible: DesktopLyrics.enabled
                        width: parent.width
                        title: "排版方向"
                        subtitle: DesktopLyrics.verticalLayout
                                  ? "纵向：文字从上到下排列，超长句自动分成多列，按从右向左顺序阅读"
                                  : "横向：当前句在上、下一句在下，超长句自动折行"

                        Segmented {
                            options: ["横向", "纵向"]
                            small: true
                            currentIndex: DesktopLyrics.verticalLayout ? 1 : 0
                            onActivated: function(i) { DesktopLyrics.verticalLayout = (i === 1); }
                        }
                    }

                    SettingRow {
                        visible: DesktopLyrics.enabled
                        width: parent.width
                        title: "当前句颜色"
                        subtitle: "正在播放的这一句的高亮色；前奏里的预告句仍为白色"

                        Row {
                            spacing: 9

                            Repeater {
                                model: root.lyricColorPresets

                                delegate: Item {
                                    width: 24; height: 28
                                    readonly property color swatchColor: modelData
                                    readonly property bool selected: root.isSameColor(DesktopLyrics.currentColor, swatchColor)

                                    Rectangle {
                                        anchors.centerIn: parent
                                        width: 22; height: 22; radius: 11
                                        color: swatchColor
                                        border.width: selected ? 2 : 1
                                        border.color: selected ? Constants.accent : Constants.line
                                        scale: currentSwatchHover.hovered ? 1.12 : 1.0
                                        Behavior on scale { NumberAnimation { duration: 100; easing.type: Easing.OutCubic } }
                                    }
                                    HoverHandler { id: currentSwatchHover; cursorShape: Qt.PointingHandCursor }
                                    MouseArea {
                                        anchors.fill: parent
                                        onClicked: DesktopLyrics.currentColor = swatchColor
                                    }
                                }
                            }

                            Rectangle {
                                width: 68; height: 28; radius: Constants.radiusS + 2
                                color: dlCurrentColorHover.hovered ? Constants.surfaceHover : Constants.surfaceHigh
                                border.width: 1; border.color: Constants.line
                                Txt { anchors.centerIn: parent; text: "自定义…"; font.pixelSize: Constants.fsSmall; color: Constants.ink }
                                HoverHandler { id: dlCurrentColorHover; cursorShape: Qt.PointingHandCursor }
                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: {
                                        lyricsCurrentColorDialog.selectedColor = DesktopLyrics.currentColor;
                                        lyricsCurrentColorDialog.open();
                                    }
                                }
                            }
                        }
                    }

                    SettingRow {
                        visible: DesktopLyrics.enabled
                        width: parent.width
                        title: "下一句颜色"
                        subtitle: "预览的下一句文字颜色，字号比当前句小"

                        Row {
                            spacing: 9

                            Repeater {
                                model: root.lyricColorPresets

                                delegate: Item {
                                    width: 24; height: 28
                                    readonly property color swatchColor: modelData
                                    readonly property bool selected: root.isSameColor(DesktopLyrics.nextColor, swatchColor)

                                    Rectangle {
                                        anchors.centerIn: parent
                                        width: 22; height: 22; radius: 11
                                        color: swatchColor
                                        border.width: selected ? 2 : 1
                                        border.color: selected ? Constants.accent : Constants.line
                                        scale: nextSwatchHover.hovered ? 1.12 : 1.0
                                        Behavior on scale { NumberAnimation { duration: 100; easing.type: Easing.OutCubic } }
                                    }
                                    HoverHandler { id: nextSwatchHover; cursorShape: Qt.PointingHandCursor }
                                    MouseArea {
                                        anchors.fill: parent
                                        onClicked: DesktopLyrics.nextColor = swatchColor
                                    }
                                }
                            }

                            Rectangle {
                                width: 68; height: 28; radius: Constants.radiusS + 2
                                color: dlNextColorHover.hovered ? Constants.surfaceHover : Constants.surfaceHigh
                                border.width: 1; border.color: Constants.line
                                Txt { anchors.centerIn: parent; text: "自定义…"; font.pixelSize: Constants.fsSmall; color: Constants.ink }
                                HoverHandler { id: dlNextColorHover; cursorShape: Qt.PointingHandCursor }
                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: {
                                        lyricsNextColorDialog.selectedColor = DesktopLyrics.nextColor;
                                        lyricsNextColorDialog.open();
                                    }
                                }
                            }
                        }
                    }

                    SettingRow {
                        visible: DesktopLyrics.enabled
                        width: parent.width
                        title: "不透明度"

                        Row {
                            spacing: 10

                            SeekBar {
                                width: 150; height: 20
                                anchors.verticalCenter: parent.verticalCenter
                                value: (DesktopLyrics.opacity - 0.2) / 0.8
                                onScrubbed: function(ratio) { DesktopLyrics.opacity = 0.2 + ratio * 0.8 }
                            }
                            Txt {
                                width: 42; height: 20
                                horizontalAlignment: Text.AlignRight
                                text: Math.round(DesktopLyrics.opacity * 100) + "%"
                                font.pixelSize: Constants.fsSmall
                                color: Constants.inkMuted
                            }
                        }
                    }

                    SettingRow {
                        visible: DesktopLyrics.enabled
                        width: parent.width
                        title: "显示下一句"
                        subtitle: "在当前句下方淡色预览下一句；关闭后只显示当前句"

                        ToggleSwitch {
                            checked: DesktopLyrics.showNextLine
                            onToggled: function(v) { DesktopLyrics.showNextLine = v; }
                        }
                    }
                }
            }

            /* ── 存储 ── */
            Rectangle {
                visible: root.currentTab === 4
                width: body.width
                height: storeCard.height + 36
                radius: Constants.radiusL
                color: Constants.surface
                border.width: 1
                border.color: Constants.lineSoft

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

                    Rectangle { width: parent.width; height: 1; color: Constants.lineSoft }

                    SettingRow {
                        width: parent.width
                        title: "自动扫描音乐文件夹"

                        ToggleSwitch {
                            checked: root.autoScan
                            onToggled: function(v) { root.autoScan = v; Ui.setValue("autoScan", v); }
                        }
                    }
                }
            }

            /* ── 音量均衡 ── */
            Rectangle {
                visible: root.currentTab === 3
                width: body.width
                height: loudCard.height + 36
                radius: Constants.radiusL
                color: Constants.surface
                border.width: 1
                border.color: Constants.lineSoft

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

                    Rectangle {
                        width: parent.width
                        height: 1
                        color: Constants.lineSoft
                        visible: Loudness.mode === 1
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
                                color: Constants.surfaceHigh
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

                    Rectangle {
                        width: parent.width
                        height: 1
                        color: Constants.lineSoft
                        visible: Loudness.mode === 2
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
                                    color: Constants.surface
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

                    Rectangle {
                        width: parent.width
                        height: 1
                        color: Constants.lineSoft
                        visible: Loudness.mode === 2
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
                                color: recalcHover.hovered ? Constants.surfaceHover : Constants.surfaceHigh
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
                                color: detailHover.hovered ? Constants.surfaceHover : Constants.surfaceHigh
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

            /* ── 曲目检查：音乐库文件体检入口 ── */
            Rectangle {
                visible: root.currentTab === 5
                width: body.width
                height: checkCard.height + 36
                radius: Constants.radiusL
                color: Constants.surface
                border.width: 1
                border.color: Constants.lineSoft

                Column {
                    id: checkCard
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 18
                    spacing: 10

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
                                color: "#FFFFFF"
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
            }

            /* ── 关于 ── */
            Rectangle {
                visible: root.currentTab === 6
                width: body.width
                height: 84
                radius: Constants.radiusL
                color: Constants.surface
                border.width: 1
                border.color: Constants.lineSoft

                Row {
                    anchors.fill: parent
                    anchors.margins: 18
                    spacing: 12

                    IconGlyph {
                        name: "info"
                        size: 18
                        color: Constants.inkMuted
                        anchors.verticalCenter: parent.verticalCenter
                    }

                    Txt {
                        anchors.verticalCenter: parent.verticalCenter
                        text: "Swizu Player 0.1.0"
                        font.pixelSize: Constants.fsBody
                        font.weight: Font.DemiBold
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

    ColorDialog {
        id: lyricsCurrentColorDialog
        title: "选择当前句颜色"
        onAccepted: DesktopLyrics.currentColor = selectedColor
    }

    ColorDialog {
        id: lyricsNextColorDialog
        title: "选择下一句颜色"
        onAccepted: DesktopLyrics.nextColor = selectedColor
    }

    FontDialog {
        id: lyricsFontDialog
        title: "选择桌面歌词字体"
        onAccepted: DesktopLyrics.fontFamily = selectedFont.family
    }

    function isSameColor(a, b) {
        return Math.abs(a.r - b.r) < 0.002 && Math.abs(a.g - b.g) < 0.002 && Math.abs(a.b - b.b) < 0.002;
    }
}
