#include "AppController.h"

#include "library/IndependentDatabase.h"
#include "platform/AppPaths.h"
#include "plugin/FormatPluginRegistry.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QStandardPaths>

AppController::AppController(QObject *parent)
    : QObject(parent)
    , m_library(&m_db)
    , m_playlists(&m_db)
    , m_backup(&m_db, &m_library, &m_playlists)
    , m_playback()
    , m_loudness(&m_db)
    , m_lyrics(&m_db)
    , m_plugins(&m_db)
    , m_health(&m_db, &m_library, &m_playback)
    , m_metadataSearch(&m_library, &m_playlists)
    , m_duplicates(&m_db, &m_library, &m_playback)
{
    /* 播放器立在这里，其余服务只持有引用：谁拥有输出通道由组合根说了算 */
    m_player = new AudioPlayer(this);
    m_playback.setPlayer(m_player);
    m_loudness.setPlayer(m_player);

    m_library.setPlayback(&m_playback);
    m_library.setDuplicates(&m_duplicates);
    m_backup.setDuplicates(&m_duplicates);
    m_playlists.setLibrary(&m_library);
    m_playlists.setPlayback(&m_playback);
    m_loudness.setPlaylists(&m_playlists);
    m_playback.setOrigins(&m_playlists);

    /* 切曲后两件事必须跟着换：歌词与均衡增益。
       增益按曲目自带的来源取对应上下文，界面正在看哪一份均衡不影响播放。 */
    connect(&m_playback, &PlaybackService::trackChanged, this, [this](qint64) {
        const PlaybackTrack t = m_playback.currentTrack();
        if (!t.origin)
            return;
        m_loudness.applyTo(t.origin->loudnessContext(), t.localId);
        /* 歌词跟曲目走同一个来源：音乐库读主库，独立歌单读它自己的数据库和目录。 */
        if (static_cast<PlaybackOrigin *>(&m_library) == t.origin) {
            m_lyrics.load(t.localId);
        } else if (auto *idb = dynamic_cast<IndependentDatabase *>(t.origin)) {
            m_lyrics.loadForIndependent(idb, t.localId, t.paths.value(0));
        } else {
            m_lyrics.load(-1);
        }
    });
    connect(m_player, &AudioPlayer::positionChanged, this, [this] {
        m_lyrics.updatePosition(m_player->position());
    });

    /* 均衡配置变了，当前曲目立刻按新增益走 */
    connect(&m_loudness, &LoudnessService::gainChanged, this, [this] {
        const PlaybackTrack t = m_playback.currentTrack();
        if (t.origin)
            m_loudness.applyTo(t.origin->loudnessContext(), t.localId);
    });

    /* 打开独立歌单就自动开始测算它自己的均衡数据；提示由均衡服务统一发出 */
    connect(&m_playlists, &PlaylistService::independentPlaylistOpened, this,
            [this](qint64 playlistId, const QString &name, int trackCount) {
                if (trackCount > 0)
                    m_loudness.analyzeIndependentPlaylist(int(playlistId), name);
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
    connect(&m_backup, &BackupService::dataReloaded, this, [this] {
        m_loudness.activate(m_loudness.context());
    });
    /* 在线检索应用了歌词后，若改的是正在播放的曲目，让歌词视图立刻刷新 */
    connect(&m_metadataSearch, &OnlineMetadataService::applied, this,
            [this](bool independent, qint64 playlistId, qint64 trackId) {
        const PlaybackTrack current = m_playback.currentTrack();
        if (!current.origin)
            return;
        if (!independent) {
            if (current.origin == static_cast<PlaybackOrigin *>(&m_library)
                && current.localId == trackId)
                m_lyrics.load(trackId);
            return;
        }
        IndependentDatabase *idb = m_playlists.independentDatabase(playlistId);
        if (idb && current.origin == static_cast<PlaybackOrigin *>(idb)
            && current.localId == trackId)
            m_lyrics.loadForIndependent(idb, trackId, current.paths.value(0));
    });
}

AppController::~AppController() = default;

void AppController::forwardNotices()
{
    connect(&m_library, &LibraryService::notice, this, &AppController::notice);
    connect(&m_playlists, &PlaylistService::notice, this, &AppController::notice);
    connect(&m_backup, &BackupService::notice, this, &AppController::notice);
    connect(&m_loudness, &LoudnessService::notice, this, &AppController::notice);
    connect(&m_lyrics, &LyricsService::notice, this, &AppController::notice);
    connect(&m_health, &LibraryHealthService::notice, this, &AppController::notice);
    connect(&m_metadataSearch, &OnlineMetadataService::notice, this, &AppController::notice);
    connect(&m_duplicates, &DuplicateService::notice, this, &AppController::notice);
    connect(&m_library, &LibraryService::changed, &m_duplicates, &DuplicateService::notifyLibraryChanged);
    connect(&m_duplicates, &DuplicateService::importTracksMerged, this,
            [this](qint64, qint64) {
                m_library.reload();
                m_playlists.reload();
            });
}

void AppController::initialize()
{
    const QString dbDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dbDir);
    const QString dbPath = dbDir + QStringLiteral("/library.db");

    QString error;
    if (!m_db.open(dbPath, &error))
        qWarning() << "[db] 打开失败:" << error;

    /* 扫描格式插件目录：内置目录（发行版数据目录 / AppImage 数据目录 / 开发构建目录）
       与用户数据目录（AppDataLocation/formatplugins）。
       依赖在清单里声明，注册表按依赖排出加载顺序；有问题会在这里被告知。
       没有任何内置格式——没扫到插件就等于没有任何格式可用。 */
    const QStringList pluginDirs = AppPaths::pluginSearchDirs();
    FormatPluginRegistry::instance().scanDirectories(pluginDirs);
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
    m_duplicates.initialize();
}

void AppController::saveSession()
{
    m_playback.saveSession(true);
}
