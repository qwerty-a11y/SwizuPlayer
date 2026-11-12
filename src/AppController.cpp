#include "AppController.h"

#include "plugin/BuiltinFormatPlugins.h"
#include "plugin/FormatPluginRegistry.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QStandardPaths>

AppController::AppController(QObject *parent)
    : QObject(parent)
    , m_library(&m_db)
    , m_playlists(&m_db)
    , m_playback(&m_db)
    , m_loudness(&m_db)
    , m_lyrics(&m_db)
    , m_plugins(&m_db)
{
    /* 播放器立在这里，其余服务只持有引用：谁拥有输出通道由组合根说了算 */
    m_player = new AudioPlayer(this);
    m_playback.setPlayer(m_player);
    m_loudness.setPlayer(m_player);

    m_library.setPlayback(&m_playback);
    m_playlists.setLibrary(&m_library);
    m_playlists.setPlayback(&m_playback);

    /* 切曲后两件事必须跟着换：歌词与均衡增益 */
    connect(&m_playback, &PlaybackService::trackChanged, this, [this](qint64 trackId) {
        m_lyrics.load(trackId);
        m_loudness.applyTo(trackId);
    });
    connect(m_player, &AudioPlayer::positionChanged, this, [this] {
        m_lyrics.updatePosition(m_player->position());
    });

    /* 均衡配置变了，当前曲目立刻按新增益走 */
    connect(&m_loudness, &LoudnessService::gainChanged, this, [this] {
        m_loudness.applyTo(m_playback.currentTrackId());
    });

    /* 播放规格归播放器自己管，它重建完输出后通知预载下一首 */
    connect(m_player, &AudioPlayer::outputReconfigured, this, [this] {
        QMetaObject::invokeMethod(&m_playback, [] {}, Qt::QueuedConnection);
    });

    /* 音量变化不进队列，但要落盘 */
    connect(m_player, &AudioPlayer::volumeChanged, this, [this] {
        m_playback.saveSession(false);
    });

    /* 播完了：单曲循环回起点，否则下一首 */
    connect(m_player, &AudioPlayer::reachedEnd, this, [this] {
        if (m_playback.repeatMode() == PlaybackService::RepeatOne) {
            m_player->seek(0);
            m_player->play();
            return;
        }
        m_playback.playNext();
    });

    forwardNotices();
}

AppController::~AppController() = default;

void AppController::forwardNotices()
{
    connect(&m_library, &LibraryService::notice, this, &AppController::notice);
    connect(&m_playlists, &PlaylistService::notice, this, &AppController::notice);
    connect(&m_loudness, &LoudnessService::notice, this, &AppController::notice);
    connect(&m_lyrics, &LyricsService::notice, this, &AppController::notice);
}

void AppController::initialize()
{
    const QString dbDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dbDir);
    const QString dbPath = dbDir + QStringLiteral("/library.db");

    QString error;
    if (!m_db.open(dbPath, &error))
        qWarning() << "[db] 打开失败:" << error;

    /* 内置格式与外部插件登记在同一张表里，此后路由完全一致 */
    FormatPluginRegistry::instance().registerBuiltin(swizuMidiFormatPlugin(), swizuMidiManifest());
    FormatPluginRegistry::instance().registerBuiltin(swizuFfmpegFormatPlugin(), swizuFfmpegManifest());

    /* 扫描格式插件目录（可执行文件同级 formatplugins/）。
       依赖在清单里声明，注册表按依赖排出加载顺序；有问题会在这里被告知。 */
    const QString pluginDir = QCoreApplication::applicationDirPath() + QStringLiteral("/formatplugins");
    FormatPluginRegistry::instance().scan(pluginDir);
    for (const QString &problem : FormatPluginRegistry::instance().problems())
        emit notice(problem);

    for (const QString &id : FormatPluginRegistry::instance().settingOwners()) {
        qInfo().noquote() << "[plugin]" << id << "声明了"
                          << FormatPluginRegistry::instance().settingsOf(id).size() << "项设置";
    }

    m_loudness.loadSettings();
    m_library.reload();
    m_playlists.reload();
    m_playback.restoreSession();
}

void AppController::saveSession()
{
    m_playback.saveSession(true);
}
