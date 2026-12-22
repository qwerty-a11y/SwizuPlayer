#include <QGuiApplication>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QDebug>

#include "src/AppController.h"
#include "src/audio/AudioPlayer.h"
#include "src/models/TrackModels.h"
#include "src/library/CoverImageProvider.h"
#include "src/platform/WindowEffects.h"

int main(int argc, char *argv[])
{
    /* 无控制台的 GUI 进程默认把日志交给 OutputDebugString，重定向拿不到。
       从终端或重定向启动时按控制台处理，排查才有依据。 */
    qputenv("QT_ASSUME_STDERR_HAS_CONSOLE", "1");

    /* 无底图透明玻璃需要带 alpha 的交换链；由 Qt 自己合成半透明背景。 */
    QQuickWindow::setDefaultAlphaBuffer(true);
    /* Windows 的 DWM 背后模糊只对真正带 alpha 的 OpenGL/GDI 合成表面生效；
       默认 D3D11 RHI 交换链在 Win10 上按不透明模式呈现，QML 中的 alpha 只会被
       合成为纯色。固定使用 OpenGL RHI，窗口本身仍是 Qt 渲染，不涉及抓屏。 */
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("SwizuPlayer"));
    app.setOrganizationName(QStringLiteral("Swizu"));

    qmlRegisterType<TrackListModel>("Swizu", 1, 0, "TrackListModel");
    qmlRegisterType<PlaylistListModel>("Swizu", 1, 0, "PlaylistListModel");
    qmlRegisterType<AudioPlayer>("Swizu", 1, 0, "AudioPlayer");
    qmlRegisterUncreatableType<AppController>("Swizu", 1, 0, "AppController",
                                              QStringLiteral("通过上下文属性 App 访问"));

    AppController controller;
    controller.initialize();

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

    engine.loadFromModule("SwizuPlayer", "Main");

    return QGuiApplication::exec();
}
