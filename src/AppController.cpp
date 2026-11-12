#include "AppController.h"
#include "AppControllerInternal.h"
#include "audio/AudioPlayer.h"
#include "plugin/BuiltinFormatPlugins.h"
#include "plugin/FormatPluginRegistry.h"
#include "plugin/DecoderFactory.h"
#include "core/EngineConfig.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QHash>
#include <QPair>
#include <QRegularExpression>

#include <algorithm>

#include <QtConcurrent/QtConcurrentMap>
#include <QtConcurrent/QtConcurrentRun>
#include <QFutureWatcher>

#include <QCoreApplication>
#include <QStandardPaths>
#include <QDir>
#include <QFileInfo>
#include <QDirIterator>
#include <QVariantMap>
#include <QRandomGenerator>
#include <QSettings>
#include <QUrl>
#include <QDebug>
#include <QImage>
#include <QBuffer>
#include <QFile>
#include <QCryptographicHash>
#include <QStringDecoder>

using namespace AppControllerDetail;

/* ---------------------------------------------------------------- 应用外壳 */

AppController::AppController(QObject *parent)
    : QObject(parent)
{
    /* 交给格式插件的通用能力：只有路径、日志、刷新通知与借用解码 */
    m_host.ctx = this;
    m_host.dataDir = AppControllerDetail::hostDataDir;
    m_host.notifyChanged = AppControllerDetail::hostNotifyChanged;
    m_host.log = AppControllerDetail::hostLog;
    m_host.openForeign = AppControllerDetail::hostOpenForeign;
    m_host.readForeignFrame = AppControllerDetail::hostReadForeignFrame;
    m_host.seekForeign = AppControllerDetail::hostSeekForeign;
    m_host.closeForeign = AppControllerDetail::hostCloseForeign;

    m_player = new AudioPlayer(this);
    /* 试听用第二套解码与输出：主播放器一直在放歌，试听要能和它并存 */
    m_audition = new AudioPlayer(this);

    /* 播放规格归播放器自己管，它重建完输出后通知这里重新预载下一首 */
    connect(m_player, &AudioPlayer::outputReconfigured,
            this, &AppController::prepareNextTrack);

    /* 试听播完了自己收尾，按钮不能一直停在"中止"上 */
    connect(m_audition, &AudioPlayer::reachedEnd, this, &AppController::stopAudition);
}

AppController::~AppController() = default;

int AppController::libraryCount() const
{
    return m_libraryModel.count();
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

    connect(m_player, &AudioPlayer::gaplessAdvanced, this, [this] {
        /* 播放器已在流内切到下一首，这里推进索引、补齐元数据并继续预载 */
        if (m_queueIndex + 1 < m_queueModel.count())
            ++m_queueIndex;

        if (m_queueIndex >= 0 && m_queueIndex < m_queueModel.count()) {
            const TrackRecord t = m_queueModel.trackAt(m_queueIndex);
            m_player->announceSource(
                t.path,
                t.title.isEmpty() ? QFileInfo(t.path).completeBaseName() : t.title,
                t.artist,
                t.contentHash.isEmpty() ? QString()
                                        : QStringLiteral("image://swizu-cover/") + t.contentHash,
                t.durationMs);
            loadLyricsFor(t.id);
        }

        emit queueChanged();
        prepareNextTrack();
        saveSessionState(false);
    });

    /* 音量、播放模式这类状态改动不会切歌，需要单独触发存档 */
    m_sessionSaveTimer.setSingleShot(true);
    m_sessionSaveTimer.setInterval(400);
    connect(&m_sessionSaveTimer, &QTimer::timeout, this, [this] {
        saveSessionState(false);
    });

    connect(m_player, &AudioPlayer::positionChanged, this, &AppController::updateCurrentLyric);
    connect(m_player, &AudioPlayer::volumeChanged, this, &AppController::scheduleSessionSave);
    connect(this, &AppController::repeatModeChanged, this, &AppController::scheduleSessionSave);

    connect(m_player, &AudioPlayer::reachedEnd, this, [this] {
        /* 单曲循环：回到起点重播 */
        if (m_repeatMode == RepeatOne) {
            m_player->seek(0);
            m_player->play();
            return;
        }
        playNext();
    });

    connect(&m_db, &LibraryDatabase::libraryChanged, this, &AppController::reloadLibrary);
    connect(&m_db, &LibraryDatabase::playlistsChanged, this, &AppController::reloadPlaylists);

    m_likedPlaylistId = m_db.ensureLikedPlaylist();

    reloadLibrary();
    reloadPlaylists();
    restoreSession();
}

void AppController::saveSession()
{
    /* 正常退出路径：连同播放进度一起保存 */
    saveSessionState(true);
}

void AppController::scheduleSessionSave()
{
    m_sessionSaveTimer.start();   // 重新计时，连续改动只落一次
}

void AppController::saveSessionState(bool includePosition)
{
    QSettings s;
    s.beginGroup(QStringLiteral("session"));

    QStringList paths;
    const auto tracks = m_queueModel.tracks();
    paths.reserve(tracks.size());
    for (const TrackRecord &t : tracks)
        paths << t.path;

    s.setValue(QStringLiteral("queue"), paths);
    s.setValue(QStringLiteral("queueIndex"), m_queueIndex);
    /* 队列是从哪张歌单起播的。均衡增益挂在这一层：不记下来的话，重启后
       队列还在、均衡却没了，界面上的开关和实际听到的对不上。 */
    s.setValue(QStringLiteral("queuePlaylistId"), m_queuePlaylistId);
    s.setValue(QStringLiteral("volume"), double(m_player->volume()));
    s.setValue(QStringLiteral("repeatMode"), int(m_repeatMode));

    if (includePosition)
        s.setValue(QStringLiteral("positionMs"), m_player->position());
    else
        s.setValue(QStringLiteral("positionMs"), qint64(0));   // 切歌快照：进度作废

    s.endGroup();
}

void AppController::restoreSession()
{
    QSettings s;
    s.beginGroup(QStringLiteral("session"));

    m_player->setVolume(qreal(s.value(QStringLiteral("volume"), 1.0).toDouble()));
    setRepeatMode(RepeatMode(qBound(int(RepeatMode::RepeatAll),
                                    s.value(QStringLiteral("repeatMode"), int(RepeatMode::RepeatAll)).toInt(),
                                    int(RepeatMode::Shuffle))));

    const QStringList paths = s.value(QStringLiteral("queue")).toStringList();
    const int savedIndex = s.value(QStringLiteral("queueIndex"), -1).toInt();
    const qint64 savedPos = s.value(QStringLiteral("positionMs"), 0).toLongLong();
    const qint64 savedPlaylistId = s.value(QStringLiteral("queuePlaylistId"), -1).toLongLong();
    s.endGroup();

    /* 恢复队列的来源歌单。歌单可能已经被删掉，或者均衡后来被关掉了，
       两种情况都按「没有均衡」处理，不留下半套状态。 */
    m_queuePlaylistId = -1;
    m_playlistGains.clear();
    if (savedPlaylistId > 0 && m_db.playlist(savedPlaylistId).id > 0
        && m_db.loudnessOf(savedPlaylistId).enabled) {
        m_queuePlaylistId = savedPlaylistId;
        m_playlistGains = m_db.gainsOf(savedPlaylistId);
        qInfo().noquote() << QStringLiteral("[session] 恢复均衡：歌单 %1，增益 %2 条")
                                 .arg(savedPlaylistId).arg(m_playlistGains.size());
    }

    qInfo().noquote() << "[session] 恢复队列" << paths.size() << "项，索引" << savedIndex;

    if (paths.isEmpty())
        return;

    /* 重建队列：曲目可能已被删除或被移动，按路径逐个校验 */
    QVector<TrackRecord> queue;
    queue.reserve(paths.size());
    int newIndex = 0;
    for (int i = 0; i < paths.size(); ++i) {
        const TrackRecord t = m_db.trackByPath(paths.at(i));
        if (t.id <= 0)
            continue;
        if (i <= savedIndex)
            newIndex = int(queue.size());
        queue.append(t);
    }

    qInfo().noquote() << "[session] 有效曲目" << queue.size() << "首，将加载" << newIndex;

    if (queue.isEmpty())
        return;

    m_queueSource = queue;
    m_queueModel.setTracks(queue);
    m_queueIndex = qBound(0, newIndex, int(queue.size()) - 1);
    emit queueChanged();

    /* 载入但不自动播放，进度恢复到上次位置。

       这里同样不能同步加载：启动瞬间界面还没画出来，解析音色库会把
       窗口冻住。放到后台准备，准备好再接管。 */
    const TrackRecord current = queue.at(m_queueIndex);
    const QString path = current.path;
    const quint64 token = ++m_loadToken;

    /* 标题、封面这些立刻到位，不必等音色库解析完 */
    m_player->announceSource(
        current.path,
        current.title.isEmpty() ? QFileInfo(current.path).completeBaseName() : current.title,
        current.artist,
        current.contentHash.isEmpty() ? QString()
                                      : QStringLiteral("image://swizu-cover/") + current.contentHash,
        current.durationMs);
    loadLyricsFor(current.id);

    QtConcurrent::run([this, path, token, savedPos] {
        auto decoder = DecoderFactory::create(path);
        QString error;
        AudioFrame first;
        if (!decoder || !decoder->open(path, &error) || !decoder->readFrame(first)) {
            qWarning() << "[session] 恢复曲目失败:" << path << error;
            return;
        }

        QMetaObject::invokeMethod(
            this,
            [this, path, token, savedPos, decoder = std::move(decoder), first]() mutable {
                if (token != m_loadToken)
                    return;
                QString adoptError;
                if (!m_player->adoptPrepared(path, std::move(decoder), first, &adoptError)) {
                    qWarning() << "[session] 接管失败:" << adoptError;
                    return;
                }
                /* 恢复队列时没人调过 applyQueueGain，这里补一次，
                   否则重启后歌单的均衡不会作用到这首曲目上 */
                applyQueueGain();
                if (savedPos > 0)
                    m_player->seek(savedPos);
            },
            Qt::QueuedConnection);
    });
}

QString AppController::groupKeyOf(const TrackRecord &t, LibraryGroup group)
{
    switch (group) {
    case GroupArtist: return t.artist.trimmed();
    case GroupAlbum:  return t.album.trimmed();
    case GroupFolder: return QFileInfo(t.path).path();
    case GroupNone:   break;
    }
    return {};
}

QString AppController::groupLabelOf(const QString &key, LibraryGroup group)
{
    if (!key.isEmpty()) {
        /* 文件夹只显示最后一段名字，完整路径留在键里做唯一标识 */
        if (group == GroupFolder) {
            const QString name = QFileInfo(key).fileName();
            return name.isEmpty() ? key : name;
        }
        return key;
    }

    switch (group) {
    case GroupArtist: return QStringLiteral("未知歌手");
    case GroupAlbum:  return QStringLiteral("未知专辑");
    case GroupFolder: return QStringLiteral("未知位置");
    case GroupNone:   break;
    }
    return {};
}

QString AppController::libraryGroupTitle() const
{
    if (m_libraryGroup == GroupNone || !m_groupOpened)
        return {};
    return groupLabelOf(m_libraryGroupKey, m_libraryGroup);
}

void AppController::setLibraryGroup(LibraryGroup group)
{
    if (m_libraryGroup == group)
        return;
    /* 换维度必然退出当前分组：旧分组键在新维度下没有意义 */
    m_libraryGroup = group;
    m_groupOpened = false;
    m_libraryGroupKey.clear();
    reloadLibrary();
}

void AppController::openLibraryGroup(const QString &key)
{
    m_groupOpened = true;
    m_libraryGroupKey = key;
    reloadLibrary();
}

void AppController::closeLibraryGroup()
{
    if (!m_groupOpened)
        return;
    m_groupOpened = false;
    m_libraryGroupKey.clear();
    reloadLibrary();
}

void AppController::rebuildGroups(const QVector<TrackRecord> &tracks)
{
    m_libraryGroups.clear();
    if (m_libraryGroup == GroupNone)
        return;

    QHash<QString, int> counts;
    for (const TrackRecord &t : tracks)
        ++counts[groupKeyOf(t, m_libraryGroup)];

    QVector<QPair<QString, int>> items;
    items.reserve(counts.size());
    for (auto it = counts.constBegin(); it != counts.constEnd(); ++it)
        items.append({ it.key(), it.value() });

    const LibraryGroup group = m_libraryGroup;
    std::sort(items.begin(), items.end(),
              [group](const QPair<QString, int> &a, const QPair<QString, int> &b) {
                  /* 未知组永远垫底，其余按显示名排 */
                  if (a.first.isEmpty() != b.first.isEmpty())
                      return !a.first.isEmpty();
                  return groupLabelOf(a.first, group)
                             .localeAwareCompare(groupLabelOf(b.first, group)) < 0;
              });

    m_libraryGroups.reserve(items.size());
    for (const QPair<QString, int> &p : items) {
        QVariantMap m;
        m.insert(QStringLiteral("key"), p.first);
        m.insert(QStringLiteral("label"), groupLabelOf(p.first, group));
        m.insert(QStringLiteral("count"), p.second);
        m_libraryGroups.append(m);
    }

    if (!m_libraryGroups.isEmpty()) {
        QStringList sample;
        for (int i = 0; i < qMin(3, int(m_libraryGroups.size())); ++i) {
            const QVariantMap m = m_libraryGroups.at(i).toMap();
            sample << QStringLiteral("%1(%2)").arg(m.value(QStringLiteral("label")).toString())
                                            .arg(m.value(QStringLiteral("count")).toInt());
        }
        qInfo().noquote() << QStringLiteral("[group] %1 组，前几项：%2")
                                 .arg(m_libraryGroups.size()).arg(sample.join(QStringLiteral("、")));
    }
}

void AppController::reloadLibrary()
{
    const QVector<TrackRecord> all = m_db.allTracks();

    /* 先按搜索条件过滤，再在这个结果里分组：分组计数与列表永远对得上 */
    QVector<TrackRecord> visible;
    const QString needle = m_searchFilter.trimmed().toLower();
    if (needle.isEmpty()) {
        visible = all;
    } else {
        visible.reserve(all.size());
        for (const TrackRecord &t : all) {
            if (t.title.toLower().contains(needle)
                || t.artist.toLower().contains(needle)
                || t.album.toLower().contains(needle)
                || t.path.toLower().contains(needle)) {
                visible.append(t);
            }
        }
    }

    rebuildGroups(visible);

    /* 已经点进某个分组时，列表只留这一组 */
    if (m_libraryGroup != GroupNone && m_groupOpened) {
        QVector<TrackRecord> inGroup;
        inGroup.reserve(visible.size());
        for (const TrackRecord &t : visible) {
            if (groupKeyOf(t, m_libraryGroup) == m_libraryGroupKey)
                inGroup.append(t);
        }
        visible = inGroup;
    }

    m_libraryModel.setTracks(visible);
    emit libraryChanged();
    emit libraryGroupChanged();
}

void AppController::setSearchFilter(const QString &text)
{
    if (m_searchFilter == text)
        return;
    m_searchFilter = text;
    reloadLibrary();
}

qint64 AppController::importOneFile(const QString &path, bool *wasDuplicate, bool *recognized)
{
    if (wasDuplicate)
        *wasDuplicate = false;
    if (recognized)
        *recognized = false;

    /* 谁来认领这个文件由格式决定，主程序不问格式也不判断格式。
        读不出来的字段就是空的，这里逐项按空值处理。 */
    AudioMetadata meta;
    if (!DecoderFactory::readMetadata(path, meta)) {
        /* 文件夹里混着文档、图片、压缩包都是常态，认不出就静默略过，
           不当作错误上报 */
        qDebug() << "[import] 没有格式能处理" << path;
        return -1;
    }
    if (recognized)
        *recognized = true;

    const QString hash = contentHashOf(path, meta.audioDataOffset);
    if (hash.isEmpty())
        return -1;

    /* 按内容哈希去重：同一首曲子换名换路径不会重复入库 */
    /* 哈希与时长都对上才算同一首，单看哈希会把等长片段的重新编码误判成重复 */
    const qint64 existing = m_db.trackIdByHash(hash, meta.durationMs);
    if (existing > 0) {
        if (wasDuplicate)
            *wasDuplicate = true;
        return existing;
    }

    /* 封面写入缓存表：原图 + 缩略图，重复导入不会重复存 */
    if (!meta.coverData.isEmpty() && !m_db.hasCover(hash))
        m_db.saveCover(hash, meta.coverData, meta.coverExtension);

    TrackRecord rec;
    rec.path = QFileInfo(path).absoluteFilePath();
    rec.contentHash = hash;
    rec.container = meta.container;
    rec.codec = meta.codec;
    /* 没有标题的文件用文件名顶上，这是唯一一处替用户补值的地方 */
    rec.title = meta.title.isEmpty() ? QFileInfo(path).completeBaseName() : meta.title;
    rec.artist = meta.artist;
    rec.album = meta.album;
    rec.durationMs = meta.durationMs;
    rec.sampleRate = meta.sampleRate;
    rec.channels = meta.channels;
    rec.bitDepth = meta.bitDepth;
    rec.fileSize = QFileInfo(path).size();

    const qint64 id = m_db.insertTrack(rec);

    /* 文件自带歌词就一并入库：入库之后歌词只从数据库读，不再回看文件 */
    if (id > 0 && !meta.lyrics.isEmpty())
        m_db.saveLyrics(id, lyricsFormatOf(meta.lyrics), meta.lyrics);

    return id;
}

int AppController::importFiles(const QList<QUrl> &urls)
{
    int added = 0;
    int duplicates = 0;
    int failed = 0;

    for (const QUrl &url : urls) {
        if (!url.isLocalFile())
            continue;
        const QString path = url.toLocalFile();
        if (!QFileInfo(path).isFile())
            continue;

        bool dup = false;
        bool recognized = false;
        const qint64 id = importOneFile(path, &dup, &recognized);
        if (!recognized)
            continue;              // 不是音频，跳过不算失败
        if (id > 0) {
            if (dup)
                ++duplicates;
            else
                ++added;
        } else {
            ++failed;
        }
    }

    m_importSummary = QStringLiteral("新增 %1 首，跳过重复 %2 首，失败 %3 个")
                          .arg(added).arg(duplicates).arg(failed);
    reloadLibrary();
    return added;
}

int AppController::importFolder(const QUrl &folder)
{
    if (!folder.isLocalFile())
        return 0;

    /* 不按扩展名筛：目录里的文件全部交给探测器，是不是音频由文件头说了算。
       因此改过名的、没有后缀的、后缀写错的音频文件一样能进库。 */
    QList<QUrl> urls;
    const QDirIterator::IteratorFlags flags = EngineConfig::instance().import.recursiveScan
                                              ? QDirIterator::Subdirectories
                                              : QDirIterator::NoIteratorFlags;
    QDirIterator it(folder.toLocalFile(), QDir::Files, flags);
    while (it.hasNext())
        urls << QUrl::fromLocalFile(it.next());

    return importFiles(urls);
}

QVariant AppController::setting(const QString &key, const QVariant &defaultValue) const
{
    QSettings s;
    return s.value(QStringLiteral("ui/") + key, defaultValue);
}

void AppController::setSetting(const QString &key, const QVariant &value)
{
    QSettings s;
    s.setValue(QStringLiteral("ui/") + key, value);
    s.sync();
}

bool AppController::recursiveScan() const
{
    return EngineConfig::instance().import.recursiveScan;
}

void AppController::setRecursiveScan(bool on)
{
    EngineConfig &cfg = EngineConfig::instance();
    if (cfg.import.recursiveScan == on)
        return;
    cfg.import.recursiveScan = on;
    cfg.save();
    emit recursiveScanChanged();
}
