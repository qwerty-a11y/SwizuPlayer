import QtQuick
import QtQuick.Dialogs
import SwizuPlayer

/*! 设置 */
Item {
    id: root

    /* 全部从持久化存储初始化 */
    property int fadeMode: App.setting("fadeMode", 1)
    property int density: App.setting("density", 1)
    property int outputDevice: App.setting("outputDevice", 0)
    property bool exclusive: App.setting("exclusive", false)
    property bool autoScan: App.setting("autoScan", true)
    property bool dynamicCover: App.setting("dynamicCover", true)

    readonly property real pad: Constants.pagePadding
    readonly property real contentWidth: width - pad * 2

    /* 选项卡：固定三页 + 每个声明了设置项的插件各占一页 + 外观 + 关于 */
    property int currentTab: 0

    readonly property var pluginTabs: App.pluginSettingOwners()
    readonly property int pluginTabBase: 5          // 主程序固定五页，插件页追加在后面

    readonly property var tabTitles: {
        var titles = ["播放", "音频输出", "外观", "存储", "关于"];
        for (var i = 0; i < pluginTabs.length; ++i)
            titles.push(App.pluginDisplayName(pluginTabs[i]));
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
                            onActivated: function(i) { root.fadeMode = i; App.setSetting("fadeMode", i); }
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
                                    App.setSetting("outputDevice", v);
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
                            onToggled: function(v) { root.exclusive = v; App.setSetting("exclusive", v); }
                        }
                    }
                }
            }

            /* ── 格式插件声明的设置 ── */
            Repeater {
                model: App.pluginSettingOwners()

                delegate: Rectangle {
                    id: pluginCard
                    visible: root.currentTab === root.pluginTabBase + index

                    readonly property string pluginId: modelData
                    property var items: App.pluginSettings(pluginId)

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
                        target: App
                        function onPluginSettingsChanged(id) {
                            if (id === pluginCard.pluginId)
                                pluginCard.items = App.pluginSettings(pluginCard.pluginId);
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
                            Txt { anchors.verticalCenter: parent.verticalCenter; text: App.pluginDisplayName(pluginCard.pluginId); font.pixelSize: Constants.fsH3; font.weight: Font.DemiBold }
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
                                            onEditingFinished: App.setPluginSetting(pluginCard.pluginId, spec.key, text)
                                        }
                                    }

                                    /* ENUM */
                                    Segmented {
                                        visible: spec.type === 3
                                        small: true
                                        options: pluginCard.enumLabels(spec.options)
                                        currentIndex: Math.max(0, pluginCard.enumValues(spec.options).indexOf(parseInt(spec.value, 10)))
                                        onActivated: function(i) {
                                            App.setPluginSetting(pluginCard.pluginId, spec.key,
                                                                 pluginCard.enumValues(spec.options)[i]);
                                        }
                                    }

                                    /* BOOL */
                                    ToggleSwitch {
                                        visible: spec.type === 2
                                        checked: spec.value === "1"
                                        onToggled: function(v) { App.setPluginSetting(pluginCard.pluginId, spec.key, v ? 1 : 0); }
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
                            onActivated: function(i) { Constants.switchTheme(i); App.setSetting("themeMode", i); }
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
                            onActivated: function(i) { root.density = i; App.setSetting("density", i); }
                        }
                    }
                }
            }

            /* ── 存储 ── */
            Rectangle {
                visible: root.currentTab === 3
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
                            checked: App.recursiveScan
                            onToggled: function(v) { App.recursiveScan = v; }
                        }
                    }

                    Rectangle { width: parent.width; height: 1; color: Constants.lineSoft }

                    SettingRow {
                        width: parent.width
                        title: "自动扫描音乐文件夹"

                        ToggleSwitch {
                            checked: root.autoScan
                            onToggled: function(v) { root.autoScan = v; App.setSetting("autoScan", v); }
                        }
                    }
                }
            }

            /* ── 关于 ── */
            Rectangle {
                visible: root.currentTab === 4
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
        onAccepted: App.setPluginSettingFromUrl(pluginId, settingKey, selectedFile)
    }
}
