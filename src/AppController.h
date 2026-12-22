#pragma once

#include "audio/AudioPlayer.h"
#include "core/EngineConfig.h"
#include "library/LibraryDatabase.h"
#include "services/LibraryHealthService.h"
#include "services/LibraryService.h"
#include "services/BackupService.h"
#include "services/LoudnessService.h"
#include "services/LyricsService.h"
#include "services/DesktopLyricsService.h"
#include "services/PlaybackService.h"
#include "services/PlaylistService.h"
#include "services/PluginService.h"
#include "services/OnlineMetadataService.h"
#include "services/DuplicateService.h"
#include "services/UiSettings.h"

#include <QObject>

/*! 组合根。

    只做三件事：装配服务、把它们暴露给界面、把跨服务的连线接起来。
    任何一项具体职责都不在这里实现——库在 LibraryService，播放队列在
    PlaybackService，歌单在 PlaylistService，其余同理。 */
class AppController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(LibraryService *library READ library CONSTANT)
    Q_PROPERTY(PlaylistService *playlists READ playlists CONSTANT)
    Q_PROPERTY(PlaybackService *playback READ playback CONSTANT)
    Q_PROPERTY(LoudnessService *loudness READ loudness CONSTANT)
    Q_PROPERTY(LyricsService *lyrics READ lyrics CONSTANT)
    Q_PROPERTY(DesktopLyricsService *desktopLyrics READ desktopLyrics CONSTANT)
    Q_PROPERTY(PluginService *plugins READ plugins CONSTANT)
    Q_PROPERTY(UiSettings *settings READ settings CONSTANT)
    Q_PROPERTY(AudioPlayer *player READ player CONSTANT)
    Q_PROPERTY(LibraryDatabase *database READ database CONSTANT)
    Q_PROPERTY(LibraryHealthService *health READ health CONSTANT)
    Q_PROPERTY(BackupService *backup READ backup CONSTANT)
    Q_PROPERTY(OnlineMetadataService *metadataSearch READ metadataSearch CONSTANT)
    Q_PROPERTY(DuplicateService *duplicates READ duplicates CONSTANT)
public:
    explicit AppController(QObject *parent = nullptr);
    ~AppController() override;

    LibraryService *library() { return &m_library; }
    PlaylistService *playlists() { return &m_playlists; }
    PlaybackService *playback() { return &m_playback; }
    LoudnessService *loudness() { return &m_loudness; }
    LyricsService *lyrics() { return &m_lyrics; }
    DesktopLyricsService *desktopLyrics() { return &m_desktopLyrics; }
    PluginService *plugins() { return &m_plugins; }
    UiSettings *settings() { return &m_settings; }
    AudioPlayer *player() const { return m_player; }
    LibraryDatabase *database() { return &m_db; }
    LibraryHealthService *health() { return &m_health; }
    BackupService *backup() { return &m_backup; }
    OnlineMetadataService *metadataSearch() { return &m_metadataSearch; }
    DuplicateService *duplicates() { return &m_duplicates; }

public slots:
    /*! 打开数据库、登记格式插件、重读库与歌单、恢复上次会话 */
    void initialize();
    /*! 退出时保存队列与播放进度 */
    void saveSession();

signals:
    /*! 需要让用户看到的一句话结果 */
    void notice(const QString &text);

private:
    /*! 把各服务的提示汇总成一条出口 */
    void forwardNotices();

    LibraryDatabase m_db;

    UiSettings m_settings;
    LibraryService m_library;
    PlaylistService m_playlists;
    BackupService m_backup;
    PlaybackService m_playback;
    LoudnessService m_loudness;
    LyricsService m_lyrics;
    DesktopLyricsService m_desktopLyrics;
    PluginService m_plugins;
    LibraryHealthService m_health;
    OnlineMetadataService m_metadataSearch;

    AudioPlayer *m_player = nullptr;
    DuplicateService m_duplicates;
};
