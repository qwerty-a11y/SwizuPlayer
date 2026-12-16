import QtQuick
import SwizuPlayer

/*! 歌曲详情：左封面、右歌词，背景是同一张封面的大半径模糊叠加主题色。

    背景不做着色器高斯模糊：把封面降采样到 16×16 再铺满屏幕，双线性放大
    本身就是一次超大半径低通，视觉等效而开销可以忽略。

    层级压在播放条之下——详情页铺满整窗，但底部的播放控制照常可用。 */
Item {
    id: root

    property bool opened: false

    /*! 已经收起。外层据此把整个界面树销毁，不必让模糊底图常驻 */
    signal closed()
    property string coverSource: ""

    /*! 整份歌词的缓存。播放中的逐行推进只改下标、不动这个数组，
        列表因此不会因为每句歌词而重建 */
    property var lines: []

    /* 底图取封面服务端做的多级降采样版本：一次缩到 16×16 会有方块感，
       反复减半才既糊得均匀又不露格子。音乐库封面和独立歌单封面都支持
       @blur 变体，后者之前漏在这里，导致独立歌单曲目直接铺出了原图。 */
    readonly property string backdropSource:
        (coverSource.indexOf("image://swizu-cover/") === 0
         || coverSource.indexOf("image://swizu-indep/") === 0)
            ? coverSource + "@blur"
            : coverSource

    /* 深色模式压黑，浅色模式提白。

       0.62 / 0.68 只够盖住底图的亮部，遇到高对比的封面（大片白、纯色块）
       正文还是会陷进去。压到 0.74 / 0.80 之后最亮的区域也被压到 26% / 20%，
       17 px 的歌词在这层底色上始终有余量。 */
    readonly property color themeTint: Constants.dark
                                        ? Qt.rgba(0.02, 0.02, 0.02, 0.74)
                                        : Qt.rgba(1, 1, 1, 0.80)

    z: 5

    visible: opacity > 0.01
    opacity: opened ? 1 : 0

    /* 进入从底部推上来，退出原路滑回去。

       用 Translate 而不是改 y：本体靠 anchors.fill 定位，直接动 y 会与
       anchors 打架。平移只影响渲染与输入映射，不影响布局。 */
    transform: Translate {
        y: root.opened ? 0 : root.height

        Behavior on y {
            enabled: !Constants.suppressColorAnimation
            NumberAnimation {
                duration: 260
                easing.type: root.opened ? Easing.OutCubic : Easing.InCubic
            }
        }
    }

    Behavior on opacity {
        enabled: !Constants.suppressColorAnimation
        NumberAnimation { duration: 260; easing.type: Easing.OutCubic }
    }

    /*! 请求收起：先让页面自己把透明度与位移动画播起来，结束后再发 closed
        通知外层释放 Loader。外层不能直接把 Loader 的 active 关掉，否则
        页面会在动画开始前就被销毁。 */
    function close() {
        if (!opened)
            return;
        opened = false;
        closed();
    }

    function reloadLyrics() {
        lines = Lyrics.lines();
        /* 换了歌词就回到自动跟随：上一首的手动滚动位置对新歌词没有意义 */
        if (lyricView) {
            lyricView.following = true;
            resumeTimer.stop();
        }
    }

    onOpenedChanged: if (opened) reloadLyrics()

    Connections {
        target: Lyrics
        function onLyricsChanged() { root.reloadLyrics() }

        /* 换句时把当前行送到中线，前提是用户没有正在看别处 */
        function onCurrentLyricChanged() {
            if (!lyricView || !lyricView.following)
                return;
            const idx = Lyrics.currentIndex;
            if (idx >= 0 && idx < lyricView.count)
                lyricView.positionViewAtIndex(idx, ListView.Center);
        }
    }

    /* 背景：同一张封面，已经由服务端反复减半成了 20 来像素的底图。
       这里不再设 sourceSize——那会让 provider 再做一次单级缩放，
       正好把多级降采样省下来的平滑又丢掉。 */
    Image {
        anchors.fill: parent
        source: root.backdropSource
        fillMode: Image.PreserveAspectCrop
        smooth: true
        cache: true
    }

    Rectangle {
        anchors.fill: parent
        color: root.themeTint
    }

    /* 全屏拦截：详情盖住了下面的列表，点击不该穿透过去。
       收起只走左上角那一个按钮，点空白不再退出。 */
    MouseArea {
        anchors.fill: parent
    }

    /* 收起 */
    Item {
        id: collapseButton

        anchors.left: parent.left
        anchors.top: parent.top
        anchors.margins: 24
        width: 44
        height: 44

        Rectangle {
            anchors.fill: parent
            radius: width / 2
            color: collapseHover.hovered
                   ? Qt.rgba(Constants.ink.r, Constants.ink.g, Constants.ink.b, 0.12)
                   : "transparent"

            Behavior on color {
                enabled: !Constants.suppressColorAnimation
                ColorAnimation { duration: 120 }
            }
        }

        IconGlyph {
            anchors.centerIn: parent
            name: "arrowDown"
            size: 26
            color: Constants.ink
        }

        HoverHandler { id: collapseHover; cursorShape: Qt.PointingHandCursor }

        MouseArea {
            anchors.fill: parent
            onClicked: root.close()
        }
    }

    Item {
        id: content
        anchors.fill: parent
        anchors.leftMargin: 48
        anchors.rightMargin: 48
        anchors.topMargin: 40
        /* 播放条压在这一层之上，内容得把它的高度让出来 */
        anchors.bottomMargin: 40 + Constants.playerHeight

        /* 左列：封面 + 标题 + 艺人。封面是正方形，宽度定下来高度就定了，
           再给下面两行文字留出位置，整列只在纵向居中 */
        Column {
            id: leftColumn

            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(parent.width * 0.40, parent.height * 0.80 - 72)
            spacing: 18

            AlbumArt {
                width: parent.width
                height: width
                radius: Constants.radiusL
                source: root.coverSource
            }

            Column {
                width: parent.width
                spacing: 4

                Txt {
                    width: parent.width
                    text: Player ? Player.title : ""
                    visible: text.length > 0
                    font.pixelSize: Constants.fsH2
                    font.weight: Font.DemiBold
                    color: Constants.ink
                }

                Txt {
                    width: parent.width
                    text: Player ? Player.artist : ""
                    visible: text.length > 0
                    font.pixelSize: Constants.fsBody
                    color: Constants.inkMuted
                }
            }
        }

        ListView {
            id: lyricView
            anchors.left: leftColumn.right
            anchors.leftMargin: 56
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            clip: true
            spacing: 28
            boundsBehavior: Flickable.StopAtBounds
            model: root.lines
            visible: root.lines.length > 0

            /* 默认的手感偏"粘"：松手就停、滚轮一格只走三行。
               这里把减速度放小、上限速度提高，拖拽后有明显的滑行；
               滚轮改由自己接管，一格走得更远。 */
            flickDeceleration: 900
            maximumFlickVelocity: 4000

            /*! 是否跟随播放进度。用户动手之后就暂时让位给阅读 */
            property bool following: true

            /* 定位完全由这里控制，不用 highlightRangeMode：
               那一套会把当前项强行锁在范围内，用户滚一下就被拽回去，
               等于滚不动。改成「跟随开关 + 手动定位」，跟随与否只有一个来源。 */
            onMovementStarted: {
                following = false;
                resumeTimer.restart();
            }
            /* 每一次操作都重新起算三秒：滚动、惯性、拖拽各算一次 */
            onMovementEnded: resumeTimer.restart()
            onFlickingChanged: if (flicking) resumeTimer.restart()

            /* 滚轮自己处理：默认一格只走三行，读歌词太磨叽。
               接管之后 Flickable 不再重复处理同一次滚轮。 */
            WheelHandler {
                onWheel: function(event) {
                    const notches = event.angleDelta.y / 120;
                    const limit = Math.max(0, lyricView.contentHeight - lyricView.height);
                    lyricView.contentY = Math.max(0, Math.min(limit,
                                        lyricView.contentY - notches * Constants.lyricWheelStep));

                    lyricView.following = false;
                    resumeTimer.restart();
                }
            }

            /* 上下各让出半屏，第一句和最后一句也能落到中线 */
            header: Item { width: 1; height: Math.max(0, lyricView.height * 0.5 - 30) }
            footer: Item { width: 1; height: Math.max(0, lyricView.height * 0.5 - 30) }

            delegate: Item {
                id: lyricBlock

                readonly property bool current: index === Lyrics.currentIndex
                readonly property real stamp: modelData.time

                width: ListView.view.width
                height: textColumn.height

                /* 一个时间点可能有多条：原文 + 译文。它们共享同一行高亮，
                   主行大一号、译文行小一号，读起来仍是从属关系。 */
                Column {
                    id: textColumn
                    width: parent.width
                    spacing: 6

                    Repeater {
                        model: modelData.texts

                        delegate: Text {
                            readonly property bool primary: index === 0

                            width: textColumn.width
                            text: modelData
                            wrapMode: Text.WordWrap
                            horizontalAlignment: Text.AlignHCenter
                            font.family: Constants.fontFamily
                            font.pixelSize: primary
                                            ? (lyricBlock.current ? Constants.fsH2 : Constants.fsLyric)
                                            : (lyricBlock.current ? Constants.fsLyric : Constants.fsBody)
                            font.weight: primary && lyricBlock.current ? Font.DemiBold : Font.Normal
                            color: lyricBlock.current
                                   ? (primary ? Constants.ink : Constants.inkMuted)
                                   : Constants.inkFaint

                            Behavior on color {
                                enabled: !Constants.suppressColorAnimation
                                ColorAnimation { duration: 140 }
                            }
                        }
                    }
                }

                /* 双击任意一行跳到那一句。静态歌词（time = -1）没有落点，不响应。

                   用 TapHandler 而不是 MouseArea：MouseArea 会把按下事件收走，
                   上层的 Flickable 就再也收不到拖动，歌词会拖不动。 */
                TapHandler {
                    onDoubleTapped: {
                        if (lyricBlock.stamp < 0)
                            return;
                        Player.seek(lyricBlock.stamp);
                        /* 跳完立刻回到这句，不必再等三秒 */
                        lyricView.following = true;
                        resumeTimer.stop();
                    }
                }
            }
        }

        /* 手动滚动之后静置三秒，再把当前行请回中线 */
        Timer {
            id: resumeTimer
            interval: 3000
            onTriggered: {
                lyricView.following = true;
                const idx = Lyrics.currentIndex;
                if (idx >= 0 && idx < lyricView.count)
                    lyricView.positionViewAtIndex(idx, ListView.Center);
            }
        }

        /* 没有歌词时只交代状态，导入入口统一在曲目信息里 */
        Column {
            anchors.left: leftColumn.right
            anchors.leftMargin: 48
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            spacing: 4
            visible: root.lines.length === 0

            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: "暂无歌词"
                font.family: Constants.fontFamily
                font.pixelSize: Constants.fsLyric
                color: Constants.inkMuted
            }

            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: "可在曲目信息中添加"
                font.family: Constants.fontFamily
                font.pixelSize: Constants.fsTiny
                color: Constants.inkFaint
            }
        }
    }
}
