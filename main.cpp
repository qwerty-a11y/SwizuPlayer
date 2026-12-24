#include <QGuiApplication>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QLibraryInfo>
#include <QElapsedTimer>
#include <QTimer>
#include <QLoggingCategory>
#if defined(Q_OS_LINUX)
#  include <QApplication>
#endif

#include "src/AppController.h"
#include "src/audio/AudioPlayer.h"
#include "src/models/TrackModels.h"
#include "src/library/CoverImageProvider.h"
#include "src/platform/LayerShellController.h"
#include "src/platform/NativeFileDialogs.h"
#include "src/platform/PlatformCapabilities.h"
#include "src/platform/WindowEffects.h"

namespace {

#if defined(Q_OS_LINUX)
/*! 检查 Qt 实际会搜索的平台主题目录里是否有对应插件。内置运行时只带
    xdgdesktopportal/gtk3，不含各家桌面私有的平台主题插件；桌面会话若设了
    找不到的 QT_QPA_PLATFORMTHEME，Qt 会退到无缩略图预览的自绘对话框。 */
bool hasPlatformThemePlugin(const QByteArray &theme)
{
    if (theme.isEmpty())
        return false;
    const QString needle = QString::fromLatin1(theme).toLower();
    QStringList dirs;
    dirs << QLibraryInfo::path(QLibraryInfo::PluginsPath) + QStringLiteral("/platformthemes");
    const QString pluginPaths = QString::fromLocal8Bit(qgetenv("QT_PLUGIN_PATH"));
    for (const QString &path : pluginPaths.split(QDir::listSeparator(), Qt::SkipEmptyParts))
        dirs << path + QStringLiteral("/platformthemes");
    for (const QString &dir : dirs) {
        const QStringList files = QDir(dir).entryList(QStringList{QStringLiteral("*.so")}, QDir::Files);
        for (const QString &file : files) {
            if (file.toLower().contains(needle))
                return true;
        }
    }
    return false;
}

/*! 在 Qt 实际搜索的插件目录里查文件。内置运行时安装前缀与发行版路径不同，
    不能只看 QLibraryInfo::PluginsPath。 */
bool qtPluginExists(const QString &relativePath)
{
    QStringList dirs;
    dirs << QLibraryInfo::path(QLibraryInfo::PluginsPath);
    const QString pluginPaths = QString::fromLocal8Bit(qgetenv("QT_PLUGIN_PATH"));
    for (const QString &path : pluginPaths.split(QDir::listSeparator(), Qt::SkipEmptyParts))
        dirs << path;
    for (const QString &dir : dirs) {
        if (QFileInfo::exists(dir + QLatin1Char('/') + relativePath))
            return true;
    }
    return false;
}
#endif

/*! 诊断用帧监控：记录实际出帧间隔、渲染线程耗时和主线程事件循环延迟。
    只在用户报告卡顿时开启，定位是 GUI 线程阻塞、渲染线程慢还是合成器等待。 */
class FrameMonitor : public QObject
{
public:
    explicit FrameMonitor(QQuickWindow *window)
        : QObject(window)
        , m_window(window)
    {
        m_clock.start();
        m_reportStartNs = m_clock.nsecsElapsed();
        m_lastTickNs = m_clock.nsecsElapsed();
        connect(window, &QQuickWindow::sceneGraphInitialized, this, [this] {
            if (auto *ri = m_window->rendererInterface())
                qInfo().noquote() << "[perf-gpu] actual API" << int(ri->graphicsApi());
        }, Qt::DirectConnection);
        connect(window, &QQuickWindow::beforeRendering, this, [this] {
            m_renderStartNs = m_clock.nsecsElapsed();
        }, Qt::DirectConnection);
        connect(window, &QQuickWindow::afterRendering, this, [this] {
            m_lastRenderMs = (m_clock.nsecsElapsed() - m_renderStartNs) / 1e6;
        }, Qt::DirectConnection);
        connect(window, &QQuickWindow::frameSwapped, this, [this] { onFrame(); },
                Qt::DirectConnection);

        auto *timer = new QTimer(this);
        timer->setTimerType(Qt::PreciseTimer);
        timer->setInterval(16);
        connect(timer, &QTimer::timeout, this, [this] {
            const qint64 now = m_clock.nsecsElapsed();
            const double gap = (now - m_lastTickNs) / 1e6;
            if (m_haveTick && gap > 40.0)
                qInfo().noquote() << "[perf-gui] event-loop gap" << gap << "ms";
            m_lastTickNs = now;
            m_haveTick = true;
        });
        timer->start();
    }

private:
    void onFrame()
    {
        const qint64 now = m_clock.nsecsElapsed();
        if (m_lastFrameNs > 0) {
            const double ms = (now - m_lastFrameNs) / 1e6;
            ++m_frames;
            m_sum += ms;
            if (ms > m_max)
                m_max = ms;
            if (ms > 50.0 && ms < 1000.0)
                qInfo().noquote() << "[perf-frame] slow interval" << ms
                                  << "ms render" << m_lastRenderMs << "ms";
        }
        m_lastFrameNs = now;
        const qint64 win = now - m_reportStartNs;
        if (win >= 1000000000LL) {
            if (m_frames > 0)
                qInfo().noquote() << "[perf-frame] frames" << m_frames
                                  << "avg" << (m_sum / m_frames)
                                  << "ms max" << m_max << "ms lastRender" << m_lastRenderMs << "ms";
            m_reportStartNs = now;
            m_frames = 0;
            m_sum = 0;
            m_max = 0;
        }
    }

    QQuickWindow *m_window = nullptr;
    QElapsedTimer m_clock;
    qint64 m_lastFrameNs = 0;
    qint64 m_reportStartNs = 0;
    qint64 m_renderStartNs = 0;
    qint64 m_lastTickNs = 0;
    double m_lastRenderMs = 0;
    double m_sum = 0;
    double m_max = 0;
    int m_frames = 0;
    bool m_haveTick = false;
};

} // namespace

int main(int argc, char *argv[])
{
    QElapsedTimer startupTimer;
    startupTimer.start();
    /* 无控制台的 GUI 进程默认把日志交给 OutputDebugString，重定向拿不到。
       从终端或重定向启动时按控制台处理，排查才有依据。 */
    qputenv("QT_ASSUME_STDERR_HAS_CONSOLE", "1");

#if defined(Q_OS_LINUX)
    /* 文件选择器走 freedesktop 的 xdg-desktop-portal：KDE 下由 portal-kde 提供
       Dolphin 同源的 KFileWidget 对话框，GNOME 下由 portal-gnome 提供 GTK 对话框，
       不绑定任何单一桌面。Qt 自己的 QFileDialog 与 QML FileDialog/FolderDialog
       都经平台主题进入原生分支，未设置或桌面会话给了不可用主题时在此统一指定。 */
    {
        const QByteArray theme = qgetenv("QT_QPA_PLATFORMTHEME");
        if (!hasPlatformThemePlugin(theme) && hasPlatformThemePlugin("xdgdesktopportal")) {
            qputenv("QT_QPA_PLATFORMTHEME", "xdgdesktopportal");
            qInfo().noquote() << "[platform] 文件选择器改用 xdg-desktop-portal 原生对话框";
        }
    }

    /* 原生 Wayland 会话下显式选用 wayland 平台插件，避免被外部环境或默认
       平台选择落到 XWayland(xcb)，导致 layer-shell、拖动与坐标语义全部走错路径。
       只有显式设置了其他非 xcb 平台（如 offscreen）时才保留。 */
    {
        const QByteArray sessionType = qgetenv("XDG_SESSION_TYPE");
        const QByteArray waylandDisplay = qgetenv("WAYLAND_DISPLAY");
        const QByteArray qpa = qgetenv("QT_QPA_PLATFORM");
        const bool waylandSession = !waylandDisplay.isEmpty()
            && (sessionType.compare("wayland", Qt::CaseInsensitive) == 0
                || qpa.compare("xcb", Qt::CaseInsensitive) == 0);
        if (waylandSession && (qpa.isEmpty() || qpa.compare("xcb", Qt::CaseInsensitive) == 0)) {
            if (qtPluginExists(QStringLiteral("platforms/libqwayland.so"))) {
                if (!qpa.isEmpty())
                    qInfo().noquote() << "[platform] Wayland 会话下覆盖 QT_QPA_PLATFORM=xcb，改用 wayland";
                qputenv("QT_QPA_PLATFORM", "wayland");
            } else {
                qWarning().noquote() << "[platform] Wayland 会话但找不到 Wayland 平台插件，保留 Qt 默认平台选择";
            }
        }
    }
#endif

    /* 无底图透明玻璃需要带 alpha 的交换链；由 Qt 自己合成半透明背景。 */
    QQuickWindow::setDefaultAlphaBuffer(true);
    /* 只有显式诊断时才打开渲染计时；生产运行不应为每帧创建诊断日志。 */
    if (qEnvironmentVariableIsSet("SWIZU_RENDER_LOG")) {
        QLoggingCategory::setFilterRules(QStringLiteral(
            "qt.scenegraph.time.glyph=true\n"
            "qt.scenegraph.time.renderer=true\n"));
    }
    /* Windows 的 DWM 背后模糊只对真正带 alpha 的 OpenGL/GDI 合成表面生效；
       默认 D3D11 RHI 交换链在 Win10 上按不透明模式呈现，QML 中的 alpha 只会被
       合成为纯色。固定使用 OpenGL RHI，窗口本身仍是 Qt 渲染，不涉及抓屏。
       Linux Wayland 下 Qt 的 OpenGL RHI 走 OpenGL ES/EGL，NVIDIA 驱动对每行
       多个离屏 layer 的提交明显慢于 Vulkan；有 Vulkan ICD 时默认改用 Vulkan，
       SWIZU_RHI=opengl 可强制回退。 */
#if defined(Q_OS_LINUX)
    {
        const QByteArray requested = qgetenv("SWIZU_RHI");
        const bool forceOpenGL = requested.compare("opengl", Qt::CaseInsensitive) == 0;
        const QDir icdDir(QStringLiteral("/usr/share/vulkan/icd.d"));
        const bool hasVulkan = icdDir.exists()
            && !icdDir.entryList({QStringLiteral("*.json")}, QDir::Files).isEmpty();
        if (!forceOpenGL && hasVulkan) {
            QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
            qInfo().noquote() << "[perf-gpu] RHI=Vulkan";
        } else {
            QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
            qInfo().noquote() << "[perf-gpu] RHI=OpenGL"
                              << (forceOpenGL ? "(SWIZU_RHI=opengl)" : "(no Vulkan ICD)");
        }
    }
#else
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
#endif
#if defined(Q_OS_LINUX)
    /* Linux 原生文件对话框由 Qt Widgets / KDE 平台主题提供，需要 QApplication。 */
    QApplication app(argc, argv);
    /* 应用界面全部是自绘控件；KDE 平台主题会把 QtQuick.Controls 切到
       org.kde.desktop/Breeze/Kirigami QML 风格，加载大量额外模块并引入平台差异开销。
       统一固定 Basic，避免这套风格层参与列表等页面的实例化。 */
    QQuickStyle::setStyle(QStringLiteral("Basic"));
#else
    QGuiApplication app(argc, argv);
#endif
    app.setApplicationName(QStringLiteral("SwizuPlayer"));
    app.setOrganizationName(QStringLiteral("Swizu"));
#if defined(Q_OS_LINUX)
    /* Wayland app_id / X11 任务栏归组与 KWin 窗口规则匹配用；对应 desktop 文件由安装规则部署。 */
    app.setDesktopFileName(QStringLiteral("swizu-player"));
#endif

    PlatformCapabilities *platformCapabilities = PlatformCapabilities::instance();

    qmlRegisterType<TrackListModel>("Swizu", 1, 0, "TrackListModel");
    qmlRegisterType<PlaylistListModel>("Swizu", 1, 0, "PlaylistListModel");
    qmlRegisterType<AudioPlayer>("Swizu", 1, 0, "AudioPlayer");
    qmlRegisterUncreatableType<AppController>("Swizu", 1, 0, "AppController",
                                              QStringLiteral("通过上下文属性 App 访问"));

    AppController controller;
    QElapsedTimer initTimer;
    initTimer.start();
    controller.initialize();
    qInfo().noquote() << "[perf] AppController::initialize" << initTimer.elapsed() << "ms"
                      << "sinceStart" << startupTimer.elapsed() << "ms";

    /* 命令行导入模式：appSwizuPlayer --import <目录> [--quiet] */
    const QStringList args = app.arguments();
    const int importIdx = args.indexOf(QStringLiteral("--import"));
    if (importIdx >= 0 && importIdx + 1 < args.size()) {
        const QString dir = args.at(importIdx + 1);
        const int added = controller.library()->importFolder(QUrl::fromLocalFile(dir));
        qInfo().noquote() << QStringLiteral("导入完成：新增 %1 首").arg(added);
        return 0;
    }

    /* 命令行电平分析：appSwizuPlayer --loudness
       全库量一遍并推算不削波上限，结果打进日志。 */
    if (args.contains(QStringLiteral("--loudness"))) {
        controller.loudness()->analyze({});
        QObject::connect(controller.loudness(), &LoudnessService::progress, &app,
                         [&controller, &app] {
            if (!controller.loudness()->analyzing())
                app.quit();
        });
        return app.exec();
    }

    const int metadataIdx = args.indexOf(QStringLiteral("--metadata-search"));
    if (metadataIdx >= 0 && metadataIdx + 1 < args.size()) {
        OnlineMetadataService *search = controller.metadataSearch();
        const QString source = metadataIdx + 2 < args.size()
                                   && !args.at(metadataIdx + 2).startsWith(QStringLiteral("--"))
                               ? args.at(metadataIdx + 2) : QStringLiteral("all");
        QObject::connect(search, &OnlineMetadataService::searchingChanged, &app,
                         [&app, search] {
            if (search->searching())
                return;
            const QVariantList results = search->results();
            qInfo().noquote() << QStringLiteral("[metadata-search] %1 条结果").arg(results.size());
            for (int i = 0; i < results.size() && i < 6; ++i) {
                const QVariantMap item = results.at(i).toMap();
                qInfo().noquote() << QStringLiteral("[%1] %2 - %3 | %4 | cover=%5")
                                         .arg(item.value(QStringLiteral("sourceName")).toString(),
                                              item.value(QStringLiteral("title")).toString(),
                                              item.value(QStringLiteral("artist")).toString(),
                                              item.value(QStringLiteral("album")).toString(),
                                              item.value(QStringLiteral("coverUrl")).toString());
            }
            app.quit();
        });
        search->search(args.at(metadataIdx + 1), source, {}, {}, {});
        if (search->searching())
            return app.exec();
        return 0;
    }

    QObject::connect(&app, &QCoreApplication::aboutToQuit, &controller, &AppController::saveSession);

    QQmlApplicationEngine engine;
    /* 告警统一走下面的连接，避免同一条错误被打印两次 */
    engine.setOutputWarningsToStandardError(false);
    /* 取图在别的线程上跑，只把库文件路径交过去——它自己开连接 */
    engine.addImageProvider(QStringLiteral("swizu-cover"),
                            new CoverImageProvider(controller.database()->filePath()));
    engine.addImageProvider(QStringLiteral("swizu-indep"),
                            new IndependentCoverImageProvider());
    /* 界面按职责取用服务，不再对着一个全包对象点菜 */
    engine.rootContext()->setContextProperty(QStringLiteral("App"), &controller);
    engine.rootContext()->setContextProperty(QStringLiteral("Library"), controller.library());
    engine.rootContext()->setContextProperty(QStringLiteral("Playlists"), controller.playlists());
    engine.rootContext()->setContextProperty(QStringLiteral("Playback"), controller.playback());
    engine.rootContext()->setContextProperty(QStringLiteral("Loudness"), controller.loudness());
    engine.rootContext()->setContextProperty(QStringLiteral("Lyrics"), controller.lyrics());
    engine.rootContext()->setContextProperty(QStringLiteral("DesktopLyrics"), controller.desktopLyrics());
    engine.rootContext()->setContextProperty(QStringLiteral("Plugins"), controller.plugins());
    engine.rootContext()->setContextProperty(QStringLiteral("Settings"), &controller);
    engine.rootContext()->setContextProperty(QStringLiteral("Ui"), controller.settings());
    engine.rootContext()->setContextProperty(QStringLiteral("Player"), controller.player());
    engine.rootContext()->setContextProperty(QStringLiteral("Health"), controller.health());
    engine.rootContext()->setContextProperty(QStringLiteral("Backup"), controller.backup());
    engine.rootContext()->setContextProperty(QStringLiteral("MetadataSearch"), controller.metadataSearch());
    engine.rootContext()->setContextProperty(QStringLiteral("Duplicate"), controller.duplicates());
    WindowEffects windowEffects;
    engine.rootContext()->setContextProperty(QStringLiteral("WindowFx"), &windowEffects);
    LayerShellController layerShellController;
    engine.rootContext()->setContextProperty(QStringLiteral("LyricsShell"), &layerShellController);
    NativeFileDialogs nativeFileDialogs;
    engine.rootContext()->setContextProperty(QStringLiteral("NativeDialogs"), &nativeFileDialogs);
    engine.rootContext()->setContextProperty(QStringLiteral("Platform"), platformCapabilities);

    /* QML 运行期错误（未定义的 id、类型错误等）默认不会写入 stderr，
       这里统一转成日志，避免出现"点了没反应"却查不到原因的情况。 */
    QObject::connect(&engine, &QQmlApplicationEngine::warnings,
                     &app, [](const QList<QQmlError> &warnings) {
        for (const QQmlError &w : warnings)
            qWarning().noquote() << "[qml]" << w.toString();
    });

    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreationFailed,
        &app,
        []() { QCoreApplication::exit(-1); },
        Qt::QueuedConnection);

    QElapsedTimer loadTimer;
    loadTimer.start();
    engine.loadFromModule("SwizuPlayer", "Main");
    qInfo().noquote() << "[perf] engine.loadFromModule" << loadTimer.elapsed() << "ms"
                      << "sinceStart" << startupTimer.elapsed() << "ms";

    for (QObject *root : engine.rootObjects()) {
        if (auto *window = qobject_cast<QQuickWindow *>(root)) {
            if (qEnvironmentVariableIsSet("SWIZU_PERF_LOG"))
                new FrameMonitor(window);
            break;
        }
    }

    return QGuiApplication::exec();
}
