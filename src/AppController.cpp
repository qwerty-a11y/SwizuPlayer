#include "AppController.h"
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
#include <algorithm>
#include <QSettings>
#include <QUrl>
#include <QDebug>
#include <QImage>
#include <QBuffer>
#include <QFile>
#include <QCryptographicHash>
#include <QStringDecoder>

namespace {

/*! 曲目封面的图源地址。没有内容哈希就返回空，占位图由界面自行决定 */
QString coverUrlOf(const TrackRecord &t)
{
    return t.contentHash.isEmpty()
               ? QString()
               : QStringLiteral("image://swizu-cover/") + t.contentHash;
}

/*! 波形包络在库里的存储形式：96 个 float 的原始字节 */
QVector<float> unpackEnvelope(const QByteArray &raw)
{
    QVector<float> out;
    const int n = raw.size() / int(sizeof(float));
    if (n <= 0)
        return out;
    out.resize(n);
    memcpy(out.data(), raw.constData(), size_t(n) * sizeof(float));
    return out;
}

QByteArray packEnvelope(const QVector<float> &env)
{
    if (env.isEmpty())
        return {};
    return QByteArray(reinterpret_cast<const char *>(env.constData()),
                      int(env.size() * sizeof(float)));
}

/*! 歌词文件的编码不写在文件里。先按 UTF-8 解，不成就按 GB18030
    （GBK/GB2312 的超集，国内 LRC 大多是它）。 */
QString decodeLyricText(const QByteArray &data)
{
    if (data.startsWith("\xEF\xBB\xBF"))
        return QString::fromUtf8(data.mid(3));

    QStringDecoder utf8(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
    const QString text = utf8.decode(data);
    if (!utf8.hasError())
        return text;

    QStringDecoder legacy("GB18030", QStringConverter::Flag::Stateless);
    if (legacy.isValid()) {
        const QString fallback = legacy.decode(data);
        if (!legacy.hasError())
            return fallback;
    }
    return text;
}

/*! 内容哈希：从格式给出的音频数据起点取一段。

    起点是格式知识——标签区有多长只有认得这种文件的人说得清，所以由插件给；
    哈希算法不是格式知识，算在主机这边，格式插件不必各写一遍。 */
QString contentHashOf(const QString &path, qint64 offset)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};

    const qint64 start = qMax<qint64>(0, offset);
    if (start > 0 && !f.seek(start))
        return {};

    const qint64 remaining = f.size() - start;
    const qint64 window = qMin<qint64>(EngineConfig::instance().import.hashWindowBytes,
                                       qMax<qint64>(0, remaining));
    if (window <= 0)
        return {};

    return QString::fromLatin1(
        QCryptographicHash::hash(f.read(window), QCryptographicHash::Sha256).toHex());
}


/* 宿主能力表的实现放在文件末尾，这里先声明，构造函数要用 */
void SWIZU_CALL hostDataDir(void *ctx, char *buf, int32_t bufLen);
void SWIZU_CALL hostNotifyChanged(void *ctx);
void SWIZU_CALL hostLog(void *ctx, int32_t level, const char *message);
void *SWIZU_CALL hostOpenForeign(void *ctx, const char *pathUtf8, uint32_t flags,
                                 char *errBuf, int32_t errBufLen);
int SWIZU_CALL hostReadForeignFrame(void *ctx, void *handle, SwizuFrame *out);
int SWIZU_CALL hostSeekForeign(void *ctx, void *handle, int64_t positionMs);
void SWIZU_CALL hostCloseForeign(void *ctx, void *handle);

} // namespace

AppController::AppController(QObject *parent)
    : QObject(parent)
{
    /* 交给格式插件的通用能力：只有路径、日志、刷新通知与借用解码 */
    m_host.ctx = this;
    m_host.dataDir = hostDataDir;
    m_host.notifyChanged = hostNotifyChanged;
    m_host.log = hostLog;
    m_host.openForeign = hostOpenForeign;
    m_host.readForeignFrame = hostReadForeignFrame;
    m_host.seekForeign = hostSeekForeign;
    m_host.closeForeign = hostCloseForeign;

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
    s.endGroup();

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

void AppController::reloadPlaylists()
{
    m_playlistModel.setPlaylists(m_db.playlists());
    if (m_currentPlaylistId > 0)
        m_playlistModel_tracks.setTracks(m_db.playlistTracks(m_currentPlaylistId));
    emit currentPlaylistChanged();
}

void AppController::movePlaylistTrack(int from, int to)
{
    if (m_currentPlaylistId <= 0 || from == to)
        return;

    const QVector<TrackRecord> before = m_playlistModel_tracks.tracks();
    if (from < 0 || to < 0 || from >= before.size() || to >= before.size())
        return;

    /* 库里的 position 是唯一的顺序来源，整份写回最省事：
       一次事务，不用关心中间态。 */
    QVector<TrackRecord> after = before;
    after.move(from, to);

    QVector<qint64> ids;
    ids.reserve(after.size());
    for (const TrackRecord &t : after)
        ids.append(t.id);

    if (!m_db.reorderPlaylistItems(m_currentPlaylistId, ids))
        return;

    /* 界面上只挪这一行。模型发 beginMoveRows，视图据此重排，
       滚动位置不受影响。 */
    m_playlistModel_tracks.moveTrack(from, to);
}

qint64 AppController::currentTrackId() const
{
    if (m_queueIndex < 0 || m_queueIndex >= m_queueModel.count())
        return -1;
    return m_queueModel.trackAt(m_queueIndex).id;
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

bool AppController::startQueue(const QVector<TrackRecord> &tracks, int row)
{
    if (tracks.isEmpty())
        return false;
    m_queueSource = tracks;
    m_queueModel.setTracks(tracks);
    m_queueIndex = qBound(0, row, int(tracks.size()) - 1);
    emit queueChanged();
    return playQueueItem();
}

void AppController::prepareNextTrack()
{
    const int next = m_queueIndex + 1;
    const QString path = (next >= 0 && next < m_queueModel.count())
                             ? m_queueModel.trackAt(next).path
                             : QString();

    if (path.isEmpty()) {
        m_player->prepareNext(QString());
        return;
    }

    const quint64 token = ++m_nextToken;

    /* 预载同样要解析音色库，不能占着界面线程 */
    QtConcurrent::run([this, path, token] {
        auto decoder = DecoderFactory::create(path);
        QString error;
        AudioFrame first;
        if (!decoder || !decoder->open(path, &error) || !decoder->readFrame(first))
            return;

        QMetaObject::invokeMethod(
            this,
            [this, path, token, decoder = std::move(decoder), first]() mutable {
                if (token != m_nextToken)
                    return;
                m_player->adoptNextPrepared(path, std::move(decoder), first);
            },
            Qt::QueuedConnection);
    });
}

bool AppController::playQueueItem()
{
    const TrackRecord t = m_queueModel.trackAt(m_queueIndex);
    if (t.id <= 0)
        return false;

    const QString path = t.path;
    const quint64 token = ++m_loadToken;

    /* 先停掉当前输出，避免加载期间还在播上一首 */
    m_player->pause();

    /* 队列已经切到这首了，界面立刻跟上：高亮、标题、封面、时长都先到位，
       不必等后台把音色库解析完。 */
    m_player->announceSource(
        t.path,
        t.title.isEmpty() ? QFileInfo(t.path).completeBaseName() : t.title,
        t.artist,
        coverUrlOf(t),
        t.durationMs);
    loadLyricsFor(t.id);
    applyQueueGain();
    emit queueChanged();

    /* 打开文件、解析音色库这些重活都在后台做，界面线程只负责接管结果 */
    QtConcurrent::run([this, path, token] {
        auto decoder = DecoderFactory::create(path);
        QString error;
        AudioFrame first;
        bool ok = false;
        if (decoder && decoder->open(path, &error) && decoder->readFrame(first))
            ok = true;

        QMetaObject::invokeMethod(
            this,
            [this, path, token, decoder = std::move(decoder), first, ok, error]() mutable {
                if (token != m_loadToken)
                    return;   // 已被更新的播放请求取代

                if (!ok) {
                    qWarning() << "[play] 无法加载:" << path << error;
                    return;
                }

                QString adoptError;
                if (!m_player->adoptPrepared(path, std::move(decoder), first, &adoptError)) {
                    qWarning() << "[play] 接管失败:" << adoptError;
                    return;
                }

                m_player->play();
                prepareNextTrack();
                emit queueChanged();

                /* 每次切歌落一次快照，异常退出也不会丢队列与播放位置 */
                saveSessionState(false);
            },
            Qt::QueuedConnection);
    });

    return true;
}

bool AppController::playLibraryTrack(int row)
{
    /* 从音乐库直接播，不属于任何歌单的均衡 */
    m_queuePlaylistId = -1;
    m_playlistGains.clear();
    return startQueue(m_libraryModel.tracks(), row);
}

void AppController::playPlaylistTrack(int row)
{
    /* 记下来源歌单：均衡的增益就挂在这一层，之后切歌都要用 */
    m_queuePlaylistId = m_currentPlaylistId;
    m_playlistGains = (m_queuePlaylistId > 0 && m_db.loudnessOf(m_queuePlaylistId).enabled)
                          ? m_db.gainsOf(m_queuePlaylistId)
                          : QHash<qint64, double>();
    startQueue(m_playlistModel_tracks.tracks(), row);
}

void AppController::playQueueAt(int row)
{
    if (row < 0 || row >= m_queueModel.count())
        return;
    m_queueIndex = row;
    playQueueItem();
}

void AppController::playNext()
{
    const int count = m_queueModel.count();
    if (count == 0)
        return;

    int next = m_queueIndex + 1;

    if (next >= count) {
        if (m_repeatMode == Shuffle) {
            /* 一轮放完，重新洗牌。要避免新一轮首位正好是刚结束的那首，
               否则听起来像是重复播放。 */
            const TrackRecord finished = m_queueModel.trackAt(m_queueIndex);

            QVector<TrackRecord> q = m_queueModel.tracks();
            std::shuffle(q.begin(), q.end(), *QRandomGenerator::global());

            if (q.size() > 1 && finished.id > 0 && q.first().id == finished.id) {
                const int other = 1 + QRandomGenerator::global()->bounded(int(q.size()) - 1);
                q.swapItemsAt(0, other);
            }

            m_queueSource = q;
            m_queueModel.setTracks(q);
        }
        next = 0;
    }

    m_queueIndex = next;
    playQueueItem();
}

void AppController::playPrevious()
{
    const int count = m_queueModel.count();
    if (count == 0)
        return;

    /* 已播放超过阈值时，先回到本曲开头 */
    if (m_player->position() > EngineConfig::instance().playback.previousRestartThresholdMs) {
        m_player->seek(0);
        return;
    }

    int prev = m_queueIndex - 1;
    if (prev < 0)
        prev = count - 1;
    m_queueIndex = prev;
    playQueueItem();
}

void AppController::setRepeatMode(RepeatMode mode)
{
    if (m_repeatMode == mode)
        return;

    const bool enteringShuffle = (mode == Shuffle && m_repeatMode != Shuffle);
    m_repeatMode = mode;

    /* 进入随机：把实际队列打乱，当前曲目留在首位。
       之后所有编辑（含"下一首播放"）都作用于这份顺序，才会真正生效。 */
    if (enteringShuffle && m_queueModel.count() > 1) {
        QVector<TrackRecord> q = m_queueModel.tracks();
        const TrackRecord current = m_queueModel.trackAt(m_queueIndex);

        std::shuffle(q.begin(), q.end(), *QRandomGenerator::global());

        if (current.id > 0) {
            for (int i = 0; i < q.size(); ++i) {
                if (q[i].id == current.id) {
                    q.move(i, 0);
                    break;
                }
            }
        }

        m_queueSource = q;
        m_queueModel.setTracks(q);
        m_queueIndex = 0;

        prepareNextTrack();
        emit queueChanged();
    }

    emit repeatModeChanged();
}

QString AppController::repeatIcon() const
{
    switch (m_repeatMode) {
    case RepeatAll: return QStringLiteral("repeat");
    case RepeatOne: return QStringLiteral("repeatOne");
    case Shuffle:   return QStringLiteral("shuffle");
    }
    return QStringLiteral("repeat");
}

void AppController::cycleRepeatMode()
{
    switch (m_repeatMode) {
    case RepeatAll: setRepeatMode(RepeatOne); break;
    case RepeatOne: setRepeatMode(Shuffle); break;
    case Shuffle:   setRepeatMode(RepeatAll); break;
    }
}

qint64 AppController::createPlaylist(const QString &name)
{
    QString error;
    const qint64 id = m_db.createPlaylist(name.isEmpty() ? QStringLiteral("新建歌单") : name, &error);
    reloadPlaylists();
    return id;
}

QString AppController::currentPlaylistCover() const
{
    if (m_currentPlaylistId <= 0)
        return QStringLiteral("covers/cover_placeholder.png");

    const PlaylistRecord p = m_db.playlist(m_currentPlaylistId);
    if (p.coverHash.isEmpty())
        return QStringLiteral("covers/cover_placeholder.png");
    return QStringLiteral("image://swizu-cover/") + p.coverHash;
}

void AppController::removeTrackFromPlaylist(qint64 playlistId, qint64 trackId)
{
    if (!m_db.removeTrackFromPlaylist(playlistId, trackId))
        return;

    /* 从"我喜欢的音乐"移出时同步收藏标记 */
    if (playlistId == m_likedPlaylistId)
        m_db.setLiked(trackId, false);

    reloadLibrary();
    reloadPlaylists();
    if (m_currentPlaylistId == playlistId)
        m_playlistModel_tracks.setTracks(m_db.playlistTracks(playlistId));
}

void AppController::renamePlaylist(qint64 playlistId, const QString &name)
{
    if (m_db.renamePlaylist(playlistId, name)) {
        if (m_currentPlaylistId == playlistId)
            m_currentPlaylistName = name;
        reloadPlaylists();
        emit currentPlaylistChanged();
    }
}

void AppController::deletePlaylist(qint64 playlistId)
{
    if (!m_db.removePlaylist(playlistId))
        return;
    if (m_currentPlaylistId == playlistId) {
        m_currentPlaylistId = -1;
        m_currentPlaylistName.clear();
        m_currentPlaylistIsSystem = false;
        m_playlistModel_tracks.setTracks({});
    }
    reloadPlaylists();
    emit currentPlaylistChanged();
}

void AppController::openPlaylist(qint64 playlistId)
{
    m_currentPlaylistId = playlistId;
    const PlaylistRecord p = m_db.playlist(playlistId);
    m_currentPlaylistName = p.name;
    m_currentPlaylistIsSystem = p.isSystem;
    m_playlistModel_tracks.setTracks(m_db.playlistTracks(playlistId));
    emit currentPlaylistChanged();
}

QVariantMap AppController::trackMeta(qint64 trackId) const
{
    const TrackRecord t = m_db.track(trackId);
    QVariantMap m;
    m.insert(QStringLiteral("id"), t.id);
    m.insert(QStringLiteral("path"), t.path);
    m.insert(QStringLiteral("title"), t.title);
    m.insert(QStringLiteral("artist"), t.artist);
    m.insert(QStringLiteral("album"), t.album);
    /* 容器名由格式自己给出，已经是可以直接显示的形式，主程序不再二次翻译 */
    m.insert(QStringLiteral("container"), t.container);
    m.insert(QStringLiteral("codec"), t.codec);
    m.insert(QStringLiteral("sampleRate"), t.sampleRate);
    m.insert(QStringLiteral("bitDepth"), t.bitDepth);
    m.insert(QStringLiteral("durationMs"), t.durationMs);
    return m;
}

bool AppController::updateTrackMeta(qint64 trackId, const QString &title,
                                    const QString &artist, const QString &album)
{
    TrackRecord t = m_db.track(trackId);
    if (t.id <= 0)
        return false;

    t.title = title;
    t.artist = artist;
    t.album = album;

    const bool ok = m_db.updateTrackMetadata(trackId, t);
    if (ok)
        reloadLibrary();
    return ok;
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

bool AppController::updateTrackCover(qint64 trackId, const QUrl &imageUrl)
{
    const TrackRecord t = m_db.track(trackId);
    if (t.id <= 0 || t.contentHash.isEmpty() || !imageUrl.isLocalFile())
        return false;

    QFile file(imageUrl.toLocalFile());
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray raw = file.readAll();
    file.close();

    QImage cover;
    if (!cover.loadFromData(raw))
        return false;

    const bool ok = m_db.saveCover(t.contentHash, raw, QStringLiteral("jpg"));
    if (ok)
        reloadLibrary();
    return ok;
}

void AppController::dropFromQueue(const QSet<qint64> &deletedIds)
{
    if (deletedIds.isEmpty())
        return;

    const QVector<TrackRecord> before = m_queueModel.tracks();

    QVector<TrackRecord> after;
    after.reserve(before.size());

    bool currentRemoved = false;
    int newIndex = -1;

    for (int i = 0; i < before.size(); ++i) {
        if (deletedIds.contains(before.at(i).id)) {
            if (i == m_queueIndex)
                currentRemoved = true;
            continue;
        }
        /* 记下当前曲目移除后落到了第几位 */
        if (i == m_queueIndex)
            newIndex = int(after.size());
        after.append(before.at(i));
    }

    if (after.size() == before.size())
        return;                 // 队列里本来就没有这些曲目，不必惊动播放

    if (currentRemoved)
        newIndex = qMin(m_queueIndex, int(after.size()) - 1);
    else if (newIndex < 0)
        newIndex = qBound(-1, m_queueIndex, int(after.size()) - 1);

    m_queueModel.setTracks(after);
    m_queueIndex = newIndex;

    /* 随机播放的原始顺序也要跟着瘦身，否则切回列表模式会捞回已删条目 */
    QVector<TrackRecord> source;
    source.reserve(m_queueSource.size());
    for (const TrackRecord &t : m_queueSource) {
        if (!deletedIds.contains(t.id))
            source.append(t);
    }
    m_queueSource = source;

    /* 预载的是下一首，队列一动它就可能失效 */
    prepareNextTrack();

    emit queueChanged();
}

int AppController::removeTracks(const QVariantList &trackIds)
{
    int removed = 0;
    QSet<qint64> deleted;

    for (const QVariant &v : trackIds) {
        const qint64 id = v.toLongLong();
        const TrackRecord t = m_db.track(id);
        if (t.id <= 0)
            continue;

        if (m_player->sourceFile() == t.path)
            m_player->stop();

        m_db.removeTrack(id);
        m_db.removeCover(t.contentHash);
        deleted.insert(id);
        ++removed;
    }

    if (removed > 0) {
        dropFromQueue(deleted);
        reloadLibrary();
        reloadPlaylists();
    }
    return removed;
}

int AppController::addTracksToPlaylist(qint64 playlistId, const QVariantList &trackIds)
{
    int added = 0;
    for (const QVariant &v : trackIds) {
        const qint64 id = v.toLongLong();
        if (id <= 0)
            continue;
        if (m_db.addTrackToPlaylist(playlistId, id))
            ++added;
    }
    if (added > 0)
        reloadPlaylists();
    return added;
}

bool AppController::isLiked(qint64 trackId) const
{
    if (m_likedPlaylistId <= 0)
        return false;
    return m_db.isTrackInPlaylist(m_likedPlaylistId, trackId);
}

void AppController::removeFromQueue(int row)
{
    if (row < 0 || row >= m_queueModel.count())
        return;

    QVector<TrackRecord> q = m_queueModel.tracks();
    const bool removingCurrent = (row == m_queueIndex);

    /* 删除前的播放状态，切歌后原样还原 */
    const bool wasPlaying = m_player->isPlaying();

    q.removeAt(row);

    if (q.isEmpty()) {
        m_queueSource.clear();
        m_queueModel.setTracks({});
        m_queueIndex = -1;
        m_player->unload();
        prepareNextTrack();
        emit queueChanged();
        saveSessionState(false);
        return;
    }

    m_queueSource = q;
    m_queueModel.setTracks(q);

    if (removingCurrent) {
        /* 下一首顶到当前位置；若删的是末尾，则回退到新的末尾 */
        m_queueIndex = qBound(0, row, int(q.size()) - 1);

        QString error;
        if (m_player->load(q.at(m_queueIndex).path, &error)) {
            if (wasPlaying)
                m_player->play();       // 原先在播就继续播，否则保持暂停
        } else {
            qWarning() << "[queue] 删除当前曲目后加载失败:" << error;
        }
    } else if (row < m_queueIndex) {
        --m_queueIndex;
    }

    prepareNextTrack();
    emit queueChanged();
    saveSessionState(false);
}

void AppController::clearQueue()
{
    if (m_queueModel.count() == 0)
        return;

    /* 先把声音停掉再拆队列：否则解码器还在往输出里塞数据，
       队列已经空了，回调里取不到当前曲目 */
    m_player->stop();
    m_player->unload();

    m_queueSource.clear();
    m_queueModel.setTracks({});
    m_queueIndex = -1;
    m_queuePlaylistId = -1;
    m_playlistGains.clear();

    prepareNextTrack();
    emit queueChanged();
    saveSessionState(false);
}

void AppController::toggleLike(qint64 trackId)
{
    if (m_likedPlaylistId <= 0)
        m_likedPlaylistId = m_db.ensureLikedPlaylist();
    if (m_likedPlaylistId <= 0)
        return;

    if (m_db.isTrackInPlaylist(m_likedPlaylistId, trackId)) {
        m_db.removeTrackFromPlaylist(m_likedPlaylistId, trackId);
        m_db.setLiked(trackId, false);
    } else {
        m_db.addTrackToPlaylist(m_likedPlaylistId, trackId);
        m_db.setLiked(trackId, true);
    }

    reloadLibrary();
    reloadPlaylists();
}

void AppController::enqueueNext(qint64 trackId)
{
    const TrackRecord t = m_db.track(trackId);
    if (t.id <= 0)
        return;

    /* 对当前正在播放的曲目无意义 */
    const TrackRecord current = m_queueModel.trackAt(m_queueIndex);
    if (current.id == trackId)
        return;

    /* 队列为空时直接作为首项 */
    if (m_queueModel.count() == 0) {
        m_queueSource = {t};
        m_queueModel.setTracks(m_queueSource);
        m_queueIndex = 0;
        emit queueChanged();
        playQueueItem();
        return;
    }

    QVector<TrackRecord> q = m_queueModel.tracks();
    int currentPos = m_queueIndex;

    /* 去重：已存在则先摘掉原位置，后续歌曲自然顺延 */
    for (int i = int(q.size()) - 1; i >= 0; --i) {
        if (q.at(i).id == trackId) {
            q.removeAt(i);
            if (i < currentPos)
                --currentPos;
        }
    }

    const int insertAt = qBound(0, currentPos + 1, int(q.size()));
    q.insert(insertAt, t);

    m_queueSource = q;
    m_queueModel.setTracks(q);
    m_queueIndex = currentPos;

    prepareNextTrack();
    emit queueChanged();
}

void AppController::removeTrack(qint64 trackId)
{
    const TrackRecord t = m_db.track(trackId);
    if (t.id <= 0)
        return;

    /* 正在播放的曲目被移除时停止播放 */
    if (m_player->sourceFile() == t.path)
        m_player->stop();

    m_db.removeTrack(trackId);
    m_db.removeCover(t.contentHash);

    dropFromQueue({trackId});
    reloadLibrary();
    reloadPlaylists();
}

/* ---------------------------------------------------------------- MIDI */








namespace {

/*! 借给插件的解码句柄：插件只看得到不透明指针 */
struct ForeignHandle {
    std::unique_ptr<AudioDecoder> decoder;
    AudioFrame frame;
};

void writeHostError(char *errBuf, int32_t errBufLen, const QString &message)
{
    if (!errBuf || errBufLen <= 0)
        return;
    const QByteArray utf8 = message.toUtf8();
    const int n = qMin(int(errBufLen) - 1, int(utf8.size()));
    std::memcpy(errBuf, utf8.constData(), size_t(n));
    errBuf[n] = '\0';
}

void SWIZU_CALL hostDataDir(void *ctx, char *buf, int32_t bufLen)
{
    Q_UNUSED(ctx)
    if (!buf || bufLen <= 0)
        return;
    const QByteArray dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation).toUtf8();
    const int n = qMin(int(bufLen) - 1, int(dir.size()));
    std::memcpy(buf, dir.constData(), size_t(n));
    buf[n] = '\0';
}

void SWIZU_CALL hostNotifyChanged(void *ctx)
{
    auto *self = static_cast<AppController *>(ctx);
    if (self)
        QMetaObject::invokeMethod(self, [self] { self->notifyFormatStateChanged(); },
                                  Qt::QueuedConnection);
}

void SWIZU_CALL hostLog(void *ctx, int32_t level, const char *message)
{
    Q_UNUSED(ctx)
    if (!message)
        return;
    if (level >= 1)
        qWarning().noquote() << "[format]" << message;
    else
        qInfo().noquote() << "[format]" << message;
}

void *SWIZU_CALL hostOpenForeign(void *ctx, const char *pathUtf8, uint32_t flags,
                                 char *errBuf, int32_t errBufLen)
{
    Q_UNUSED(ctx)
    if (!pathUtf8) {
        writeHostError(errBuf, errBufLen, QStringLiteral("路径为空"));
        return nullptr;
    }

    const QString path = QString::fromUtf8(pathUtf8);

    DecodeOptions options;
    options.allowCache = (flags & SWIZU_OPEN_NO_CACHE) == 0;

    auto decoder = DecoderFactory::create(path, options);
    if (!decoder) {
        writeHostError(errBuf, errBufLen, QStringLiteral("没有能处理该文件的格式"));
        return nullptr;
    }

    QString error;
    if (!decoder->open(path, &error)) {
        writeHostError(errBuf, errBufLen, error);
        return nullptr;
    }

    auto *handle = new ForeignHandle();
    handle->decoder = std::move(decoder);
    return handle;
}

int SWIZU_CALL hostReadForeignFrame(void *ctx, void *handle, SwizuFrame *out)
{
    Q_UNUSED(ctx)
    auto *h = static_cast<ForeignHandle *>(handle);
    if (!h || !out)
        return -1;

    if (!h->decoder->readFrame(h->frame))
        return 0;

    const AudioFrame &f = h->frame;
    out->planeCount = qMin(f.planes.size(), int(SWIZU_MAX_PLANES));
    for (int i = 0; i < out->planeCount; ++i)
        out->planes[i] = reinterpret_cast<const uint8_t *>(f.planes.at(i).constData());
    out->samples = f.samples;
    out->sampleRate = f.sampleRate;
    out->channels = f.channels;

    switch (f.format) {
    case SampleFormat::U8:  out->sampleFormat = SWIZU_FMT_U8;  break;
    case SampleFormat::S16: out->sampleFormat = SWIZU_FMT_S16; break;
    case SampleFormat::S32: out->sampleFormat = SWIZU_FMT_S32; break;
    case SampleFormat::F32: out->sampleFormat = SWIZU_FMT_F32; break;
    case SampleFormat::F64: out->sampleFormat = SWIZU_FMT_F64; break;
    default:                out->sampleFormat = SWIZU_FMT_UNKNOWN; break;
    }
    return 1;
}

int SWIZU_CALL hostSeekForeign(void *ctx, void *handle, int64_t positionMs)
{
    Q_UNUSED(ctx)
    auto *h = static_cast<ForeignHandle *>(handle);
    if (!h)
        return 0;
    return h->decoder->seek(positionMs) ? 1 : 0;
}

void SWIZU_CALL hostCloseForeign(void *ctx, void *handle)
{
    Q_UNUSED(ctx)
    delete static_cast<ForeignHandle *>(handle);
}

} // namespace

QStringList AppController::pluginSettingOwners() const
{
    return FormatPluginRegistry::instance().settingOwners();
}

QString AppController::pluginDisplayName(const QString &pluginId) const
{
    return FormatPluginRegistry::instance().displayNameOf(pluginId);
}

QVariantList AppController::pluginSettings(const QString &pluginId) const
{
    QVariantList out;
    for (const PluginSetting &s : FormatPluginRegistry::instance().settingsOf(pluginId)) {
        QVariantMap m;
        m.insert(QStringLiteral("key"), s.key);
        m.insert(QStringLiteral("label"), s.label);
        m.insert(QStringLiteral("type"), s.type);
        m.insert(QStringLiteral("value"), s.value);
        m.insert(QStringLiteral("min"), s.minValue);
        m.insert(QStringLiteral("max"), s.maxValue);
        m.insert(QStringLiteral("step"), s.step);
        m.insert(QStringLiteral("options"), s.options);
        m.insert(QStringLiteral("filter"), s.filter);
        out.append(m);
    }
    return out;
}

void AppController::setPluginSetting(const QString &pluginId, const QString &key,
                                     const QVariant &value)
{
    FormatPluginRegistry::instance().setSetting(pluginId, key, value);
    emit pluginSettingsChanged(pluginId);
}

void AppController::setPluginSettingFromUrl(const QString &pluginId, const QString &key,
                                            const QUrl &url)
{
    if (!url.isLocalFile())
        return;
    setPluginSetting(pluginId, key, url.toLocalFile());
}

QVariantList AppController::trackActions(qint64 trackId)
{
    QVariantList out;
    const TrackRecord t = m_db.track(trackId);
    if (t.id <= 0)
        return out;

    const SwizuFormatPlugin *iface = FormatPluginRegistry::instance().findFor(t.path);
    if (!iface)
        return out;

    /* 宿主只做转换与显示，操作的含义完全属于插件 */
    const QVector<TrackAction> actions = FormatPluginRegistry::actionsOf(iface, t.path, &m_host);
    for (const TrackAction &action : actions) {
        QVariantMap m;
        m.insert(QStringLiteral("id"), action.id);
        m.insert(QStringLiteral("label"), action.label);
        m.insert(QStringLiteral("enabled"), action.enabled);
        m.insert(QStringLiteral("danger"), action.danger);
        out.append(m);
    }
    return out;
}

bool AppController::runTrackAction(qint64 trackId, const QString &actionId)
{
    if (trackId <= 0)
        return false;

    const TrackRecord t = m_db.track(trackId);
    if (t.id <= 0)
        return false;

    const SwizuFormatPlugin *iface = FormatPluginRegistry::instance().findFor(t.path);
    if (!iface || !iface->runAction)
        return false;

    return iface->runAction(actionId.toUtf8().constData(), t.path.toUtf8().constData(),
                            &m_host) == 1;
}


/* ---------------------------------------------------------------- 音量均衡 */

void AppController::analyzePlaylistLoudness(qint64 playlistId)
{
    if (playlistId <= 0 || m_analyzing)
        return;

    const QVector<TrackRecord> tracks = m_db.playlistTracks(playlistId);
    if (tracks.isEmpty()) {
        emit notice(QStringLiteral("这个歌单还没有曲目"));
        return;
    }

    m_analyzing = true;
    m_loudnessData.clear();
    m_loudnessRows.clear();
    emit loudnessReady();

    /* 已经测过的直接复用：测量结果跟着内容哈希走，内容没动就不该重算 */
    const QHash<qint64, LoudnessRecord> cached = m_db.trackLoudnessOfPlaylist(playlistId);

    QVector<LoudnessRow> known;
    QVector<TrackRecord> pending;
    for (const TrackRecord &t : tracks) {
        const LoudnessRecord rec = cached.value(t.id);

        /* 版本不符的旧数据必须重测：口径一变，旧值就不能再拿来算增益 */
        if (rec.valid && rec.version == LoudnessAnalyzer::kVersion) {
            LoudnessRow row;
            row.trackId = t.id;
            row.title = t.title.isEmpty() ? QFileInfo(t.path).completeBaseName() : t.title;
            row.coverPath = coverUrlOf(t);
            row.peakDb = rec.peakDb;
            row.lufsBs1770 = rec.lufsBs1770;
            row.lufsSparsity = rec.lufsSparsity;
            row.sparsityDb = rec.sparsityDb;
            row.envelope = unpackEnvelope(rec.envelope);
            known.append(row);
        } else {
            pending.append(t);
        }
    }

    /* 全命中缓存时什么都不说：用户点开只是想看结果，不需要被告知"没算" */
    if (!pending.isEmpty())
        emit notice(QStringLiteral("正在测量 %1 首曲目的电平…").arg(pending.size()));

    if (pending.isEmpty()) {
        finishLoudness(known);
        return;
    }

    /* 整曲解码是纯 CPU 活，扔进线程池并行跑；每个任务互不相干，
       结果按输入顺序回来。 */
    m_loudnessTotal = pending.size();
    m_loudnessDone = 0;
    emit loudnessProgress();

    auto *watcher = new QFutureWatcher<LoudnessRow>(this);

    /* mapped 会把完成项数报给 watcher，直接拿来做进度，
       不必自己在每个任务里数 */
    connect(watcher, &QFutureWatcherBase::progressValueChanged, this, [this](int value) {
        m_loudnessDone = value;
        emit loudnessProgress();
    });

    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, known] {
        QVector<LoudnessRow> rows = known;
        const QList<LoudnessRow> done = watcher->future().results();
        rows.reserve(rows.size() + done.size());
        for (const LoudnessRow &r : done)
            rows.append(r);

        watcher->deleteLater();
        finishLoudness(rows);
    });

    watcher->setFuture(QtConcurrent::mapped(pending, [](const TrackRecord &t) {
        LoudnessRow row;
        row.trackId = t.id;
        row.title = t.title.isEmpty() ? QFileInfo(t.path).completeBaseName() : t.title;
        row.coverPath = coverUrlOf(t);

        TrackLoudness m;
        if (LoudnessAnalyzer::measure(t.path, m)) {
            row.peakDb = m.peakDb;
            row.lufsBs1770 = m.lufsBs1770;
            row.lufsSparsity = m.lufsSparsity;
            row.sparsityDb = m.sparsityDb;
            row.envelope = m.envelope;
        }
        return row;
    }));
}

void AppController::finishLoudness(const QVector<LoudnessRow> &rows)
{
    /* 新测到的写回库：下次打开这个歌单，这些曲目直接取记录，不再解码 */
    for (const LoudnessRow &r : rows) {
        if (r.lufsBs1770 <= -199.0)
            continue;

        LoudnessRecord rec;
        rec.peakDb = r.peakDb;
        rec.lufsBs1770 = r.lufsBs1770;
        rec.lufsSparsity = r.lufsSparsity;
        rec.sparsityDb = r.sparsityDb;
        rec.envelope = packEnvelope(r.envelope);
        rec.version = LoudnessAnalyzer::kVersion;
        rec.valid = true;
        m_db.saveTrackLoudness(r.trackId, rec);
    }

    m_loudnessData = rows;
    m_analyzing = false;
    m_loudnessDone = m_loudnessTotal;
    /* 传一个不可能的值表示"给我建议值" */
    rebuildLoudnessRows(-999.0);
    emit loudnessReady();

    qInfo().noquote() << QStringLiteral("[loudness] %1 首，建议目标 %2 LUFS，削波 %3 首")
                             .arg(rows.size())
                             .arg(m_suggestedLufs, 0, 'f', 1)
                             .arg(std::count_if(m_loudnessData.cbegin(), m_loudnessData.cend(),
                                                [](const LoudnessRow &r) { return r.clipped; }));
}

void AppController::rebuildLoudnessRows(double targetLufs)
{
    constexpr double kCeiling = -1.0;
    /* 恰好落在 -1 dB 上是允许的，只有真的越过去才算削波。
       留 0.0001 dB 的余量吸收浮点误差，否则 -1.0 会被判成 -0.9999999。 */
    constexpr double kClipMargin = 1e-4;

    /* 先按当前口径把每首的取值填好：后面的中位数、增益、削波判断全都读 r.lufs */
    for (LoudnessRow &r : m_loudnessData) {
        r.lufs = (m_loudnessAlgorithm == int(LoudnessAlgorithm::Sparsity))
                     ? r.lufsSparsity
                     : r.lufsBs1770;
    }

    /* 各曲响度的中位数：中位数比均值抗离群，一两首特别响的不会把整张带偏 */
    QVector<double> levels;
    levels.reserve(m_loudnessData.size());
    for (const LoudnessRow &r : m_loudnessData) {
        if (r.lufs > -199.0)
            levels.append(r.lufs);
    }
    if (levels.isEmpty())
        return;

    std::sort(levels.begin(), levels.end());
    const double median = levels.at(levels.size() / 2);

    /* 峰值给出的上界：谁最"尖"（峰均比最大），就由谁决定整张能抬多高。
       把它的响度抬到 target，峰会落在 target + (peak - lufs)，不得超过 kCeiling。 */
    double headroom = median;
    bool first = true;
    for (const LoudnessRow &r : m_loudnessData) {
        if (r.lufs <= -199.0)
            continue;
        const double limit = kCeiling - (r.peakDb - r.lufs);
        if (first || limit < headroom) {
            headroom = limit;
            first = false;
        }
    }

    /* 建议值：抬到中位数，但不超过任何一首的可行上界 */
    m_suggestedLufs = qMin(median, headroom);

    /* 小于 -199 表示让本函数自己决定；否则就是用户手动指定的值，
       哪怕会削波也照算——削波的曲目会在下面被标出来。 */
    const double target = (targetLufs < -199.0) ? m_suggestedLufs : targetLufs;

    m_loudnessRows.clear();
    m_loudnessRows.reserve(m_loudnessData.size());

    for (LoudnessRow &r : m_loudnessData) {
        if (r.lufs <= -199.0) {
            r.gainDb = 0.0;
            r.clipped = false;
        } else {
            r.gainDb = target - r.lufs;
            r.clipped = (r.peakDb + r.gainDb) > kCeiling + kClipMargin;
        }

        QVariantMap m;
        m.insert(QStringLiteral("trackId"), r.trackId);
        m.insert(QStringLiteral("title"), r.title);
        m.insert(QStringLiteral("coverPath"), r.coverPath);
        m.insert(QStringLiteral("peakDb"), r.peakDb);
        m.insert(QStringLiteral("sparsityDb"), r.sparsityDb);
        m.insert(QStringLiteral("lufs"), r.lufs);
        m.insert(QStringLiteral("lufsBs1770"), r.lufsBs1770);
        m.insert(QStringLiteral("lufsSparsity"), r.lufsSparsity);
        m.insert(QStringLiteral("gainDb"), r.gainDb);
        m.insert(QStringLiteral("clipped"), r.clipped);

        QVariantList env;
        env.reserve(r.envelope.size());
        for (float v : r.envelope)
            env.append(double(v));
        m.insert(QStringLiteral("envelope"), env);

        m_loudnessRows.append(m);
    }

    sortLoudnessRows();
}

void AppController::sortLoudnessRows()
{
    if (m_loudnessRows.isEmpty())
        return;

    switch (m_loudnessSort) {
    case SortByPeak:
        std::stable_sort(m_loudnessRows.begin(), m_loudnessRows.end(),
                         [](const QVariant &a, const QVariant &b) {
                             return a.toMap().value(QStringLiteral("peakDb")).toDouble()
                                    > b.toMap().value(QStringLiteral("peakDb")).toDouble();
                         });
        break;

    case SortByLufs:
        std::stable_sort(m_loudnessRows.begin(), m_loudnessRows.end(),
                         [](const QVariant &a, const QVariant &b) {
                             return a.toMap().value(QStringLiteral("lufs")).toDouble()
                                    > b.toMap().value(QStringLiteral("lufs")).toDouble();
                         });
        break;

    default:
        /* 默认：会削波的置顶，用户一眼看到要先处理的那几首 */
        std::stable_sort(m_loudnessRows.begin(), m_loudnessRows.end(),
                         [](const QVariant &a, const QVariant &b) {
                             return a.toMap().value(QStringLiteral("clipped")).toBool()
                                    && !b.toMap().value(QStringLiteral("clipped")).toBool();
                         });
        break;
    }
}

void AppController::setLoudnessAlgorithm(int algo)
{
    const int clamped = qBound(int(LoudnessAlgorithm::Bs1770),
                               algo, int(LoudnessAlgorithm::Sparsity));
    if (clamped == m_loudnessAlgorithm)
        return;

    m_loudnessAlgorithm = clamped;

    /* 两种值测量时都已经算好存下了，切换口径只要重新取一次，不必重测 */
    if (!m_loudnessData.isEmpty())
        rebuildLoudnessRows(-999.0);

    emit loudnessAlgorithmChanged();
    emit loudnessReady();
}

void AppController::setLoudnessSort(int mode)
{
    const int clamped = qBound(int(SortClippedFirst), mode, int(SortByLufs));
    if (clamped == m_loudnessSort)
        return;

    m_loudnessSort = clamped;
    /* 只重排，不重算——手动微调过的增益必须原样保留 */
    sortLoudnessRows();
    emit loudnessReady();
}

void AppController::previewLoudness(double targetLufs)
{
    if (m_loudnessData.isEmpty())
        return;
    rebuildLoudnessRows(targetLufs);
    emit loudnessReady();
}

void AppController::auditionTrack(qint64 trackId, double gainDb)
{
    const TrackRecord t = m_db.track(trackId);
    if (t.id <= 0 || !m_audition)
        return;

    /* 再点同一首就是中止——按钮当下显示的就是这个意思 */
    if (m_auditionTrackId == t.id && m_audition->isPlaying()) {
        stopAudition();
        return;
    }

    /* 试听要独占耳朵：主播放器先停下来，否则两段声音叠在一起比不出高低。
       结束后不自动恢复，由用户自己决定接不接着放。 */
    if (m_player->isPlaying())
        m_player->pause();

    /* 用的是对话框里待确认的增益，不是库里已经存下的那个 */
    m_audition->setStaticGainDb(gainDb);
    /* 音量跟随主播放器，否则试听和实际播放差一截，比不出来 */
    m_audition->setVolume(m_player->volume());

    QString error;
    if (!m_audition->load(t.path, &error)) {
        emit notice(QStringLiteral("试听失败：%1").arg(error));
        return;
    }
    m_audition->play();

    m_auditionTrackId = t.id;
    emit auditionChanged();
}

void AppController::stopAudition()
{
    if (!m_audition)
        return;

    m_audition->stop();
    m_audition->unload();

    if (m_auditionTrackId != -1) {
        m_auditionTrackId = -1;
        emit auditionChanged();
    }
}

bool AppController::commitPlaylistLoudness(qint64 playlistId, double targetLufs,
                                           const QVariantList &rows)
{
    if (playlistId <= 0)
        return false;

    QHash<qint64, double> gains;
    for (const QVariant &v : rows) {
        const QVariantMap m = v.toMap();
        const qint64 id = m.value(QStringLiteral("trackId")).toLongLong();
        if (id > 0)
            gains.insert(id, m.value(QStringLiteral("gainDb")).toDouble());
    }

    PlaylistLoudness cfg;
    cfg.enabled = true;
    cfg.targetDb = targetLufs;

    if (!m_db.saveGains(playlistId, gains) || !m_db.saveLoudness(playlistId, cfg)) {
        emit notice(QStringLiteral("音量均衡写入失败"));
        return false;
    }

    /* 如果正从这个歌单播放，立刻按新增益走 */
    if (m_queuePlaylistId == playlistId) {
        m_playlistGains = gains;
        applyQueueGain();
    }

    emit notice(QStringLiteral("音量均衡已保存，共 %1 首").arg(gains.size()));
    return true;
}

bool AppController::playlistLoudnessEnabled(qint64 playlistId) const
{
    return m_db.loudnessOf(playlistId).enabled;
}

void AppController::setPlaylistLoudnessEnabled(qint64 playlistId, bool on)
{
    PlaylistLoudness cfg = m_db.loudnessOf(playlistId);
    cfg.enabled = on;
    m_db.saveLoudness(playlistId, cfg);

    if (m_queuePlaylistId == playlistId) {
        m_playlistGains = on ? m_db.gainsOf(playlistId) : QHash<qint64, double>();
        applyQueueGain();
    }
}

bool AppController::clearPlaylistLoudness(qint64 playlistId)
{
    if (playlistId <= 0)
        return false;

    if (!m_db.clearLoudness(playlistId)) {
        emit notice(QStringLiteral("清除音量均衡失败"));
        return false;
    }

    /* 正从这个歌单播的话，立刻回到原始音量 */
    if (m_queuePlaylistId == playlistId) {
        m_playlistGains.clear();
        applyQueueGain();
    }

    emit notice(QStringLiteral("已清除该歌单的音量均衡"));
    return true;
}

void AppController::applyQueueGain()
{
    const qint64 id = currentTrackId();
    const double gain = (m_queuePlaylistId > 0 && id > 0)
                            ? m_playlistGains.value(id, 0.0)
                            : 0.0;

    qInfo().noquote() << QStringLiteral("[gain] 曲目 %1，歌单 %2，增益 %3 dB（表内 %4 条）")
                             .arg(id).arg(m_queuePlaylistId)
                             .arg(gain, 0, 'f', 1).arg(m_playlistGains.size());

    m_player->setStaticGainDb(gain);
}

/* ---------------------------------------------------------------- 歌词 */

QVector<AppController::LyricLine> AppController::parseLrc(const QString &content)
{
    static const QRegularExpression stamp(QStringLiteral("\\[(\\d+):(\\d+)(?:[.:](\\d+))?\\]"));

    /* 时间戳相同的行归到一组：翻译歌词的原文与译文用的是同一个时间 */
    QMap<qint64, QStringList> byTime;
    const QStringList lines = content.split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        QRegularExpressionMatchIterator it = stamp.globalMatch(raw);
        QVector<qint64> times;
        while (it.hasNext()) {
            const QRegularExpressionMatch m = it.next();
            const qint64 minutes = m.captured(1).toLongLong();
            const qint64 seconds = m.captured(2).toLongLong();
            qint64 fraction = 0;
            if (!m.captured(3).isEmpty()) {
                QString ms = m.captured(3);
                while (ms.size() < 3)
                    ms.append(QLatin1Char('0'));
                fraction = ms.left(3).toLongLong();
            }
            times.append(minutes * 60000 + seconds * 1000 + fraction);
        }
        if (times.isEmpty())
            continue;

        const QString text = raw.mid(raw.lastIndexOf(QLatin1Char(']')) + 1).trimmed();
        if (text.isEmpty())
            continue;
        for (qint64 t : times)
            byTime[t].append(text);
    }

    /* QMap 的键天然有序，不必再排一次 */
    QVector<LyricLine> out;
    out.reserve(byTime.size());
    for (auto it = byTime.constBegin(); it != byTime.constEnd(); ++it) {
        LyricLine line;
        line.timeMs = it.key();
        line.texts = it.value();
        out.append(line);
    }
    return out;
}

QVector<AppController::LyricLine> AppController::parsePlain(const QString &content)
{
    QVector<LyricLine> out;
    const QStringList lines = content.split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        const QString text = raw.trimmed();
        if (text.isEmpty())
            continue;
        LyricLine line;
        line.timeMs = -1;          // 没有时间轴
        line.texts = { text };
        out.append(line);
    }
    return out;
}

QString AppController::lyricsFormatOf(const QString &content)
{
    return parseLrc(content).isEmpty() ? QStringLiteral("plain") : QStringLiteral("lrc");
}

void AppController::loadLyricsFor(qint64 trackId)
{
    m_lyrics.clear();
    m_lyricIndex = -1;
    m_currentLyric.clear();

    QString content;
    if (trackId > 0 && m_db.lyricsOf(trackId, nullptr, &content) && !content.isEmpty()) {
        /* 一律以内容为准：带时间戳的走 LRC 解析，否则当整篇文本 */
        m_lyrics = parseLrc(content);
        if (m_lyrics.isEmpty())
            m_lyrics = parsePlain(content);
    }

    emit lyricsChanged();
    emit currentLyricChanged();
}

bool AppController::trackHasLyrics(qint64 trackId) const
{
    return trackId > 0 && m_db.hasLyrics(trackId);
}

void AppController::refreshTracks(const QVariantList &trackIds)
{
    /* 库对象只能在主线程碰，这里先把要处理的记录取出来 */
    QVector<TrackRecord> pending;
    pending.reserve(trackIds.size());
    for (const QVariant &v : trackIds) {
        const TrackRecord t = m_db.track(v.toLongLong());
        if (t.id > 0)
            pending.append(t);
    }
    if (pending.isEmpty())
        return;

    emit notice(QStringLiteral("正在重新读取 %1 首曲目的元数据…").arg(pending.size()));

    /* 打开文件、解析标签都是慢活，不能占着界面线程 */
    QtConcurrent::run([this, pending] {
        QVector<RefreshOutcome> outcomes;
        outcomes.reserve(pending.size());

        for (const TrackRecord &t : pending) {
            RefreshOutcome o;
            o.id = t.id;
            o.path = t.path;

            if (!DecoderFactory::readMetadata(t.path, o.meta)) {
                outcomes.append(o);
                continue;
            }

            o.newHash = contentHashOf(t.path, o.meta.audioDataOffset);
            o.ok = !o.newHash.isEmpty();
            outcomes.append(o);
        }

        QMetaObject::invokeMethod(this, [this, outcomes] { applyRefresh(outcomes); },
                                  Qt::QueuedConnection);
    });
}

void AppController::applyRefresh(const QVector<RefreshOutcome> &outcomes)
{
    int updated = 0;
    QStringList duplicates;
    QHash<qint64, QString> rehashed;

    for (const RefreshOutcome &o : outcomes) {
        if (!o.ok)
            continue;

        /* 新身份与另一首现存曲目重合：这一首先不动，把两首一起交给用户 */
        const qint64 clash = m_db.trackIdByHash(o.newHash, o.meta.durationMs);
        if (clash > 0 && clash != o.id) {
            const TrackRecord other = m_db.track(clash);
            const QString otherName = other.title.isEmpty() ? other.path : other.title;
            const QString thisName = o.meta.title.isEmpty() ? o.path : o.meta.title;
            duplicates << QStringLiteral("《%1》与《%2》").arg(thisName, otherName);
            continue;
        }

        TrackRecord rec = m_db.track(o.id);
        if (rec.id <= 0)
            continue;

        const QString oldHash = rec.contentHash;

        rec.contentHash = o.newHash;
        rec.container = o.meta.container;
        rec.codec = o.meta.codec;
        /* 文件里没有标题就保留库里原有的，不拿空串覆盖用户改过的值 */
        if (!o.meta.title.isEmpty())
            rec.title = o.meta.title;
        rec.artist = o.meta.artist;
        rec.album = o.meta.album;
        rec.durationMs = o.meta.durationMs;
        rec.sampleRate = o.meta.sampleRate;
        rec.channels = o.meta.channels;
        rec.bitDepth = o.meta.bitDepth;
        rec.fileSize = QFileInfo(o.path).size();

        /* content_hash 上的 UNIQUE 约束会挡住撞车，写失败就当作冲突 */
        if (!m_db.refreshTrack(o.id, rec)) {
            duplicates << QStringLiteral("《%1》").arg(rec.title.isEmpty() ? rec.path : rec.title);
            continue;
        }

        /* 内容换了，之前的电平测量对这段新数据不再成立，整条作废重测 */
        if (oldHash != o.newHash)
            m_db.dropTrackLoudness(o.id);

        /* 封面跟着哈希搬家：新文件带了封面就用新的，否则把旧封面挪过去 */
        if (oldHash != o.newHash) {
            if (!o.meta.coverData.isEmpty())
                m_db.saveCover(o.newHash, o.meta.coverData, o.meta.coverExtension);
            else
                m_db.renameCover(oldHash, o.newHash);
            m_db.removeCover(oldHash);
        } else if (!o.meta.coverData.isEmpty()) {
            m_db.saveCover(o.newHash, o.meta.coverData, o.meta.coverExtension);
        }

        /* 文件里有歌词而库里没有时补进去；已有的不覆盖，那可能是用户导入的 */
        if (!o.meta.lyrics.isEmpty() && !m_db.hasLyrics(o.id))
            m_db.saveLyrics(o.id, lyricsFormatOf(o.meta.lyrics), o.meta.lyrics);

        rehashed.insert(o.id, o.newHash);
        ++updated;
    }

    if (!rehashed.isEmpty()) {
        /* 队列里存的是曲目快照，哈希变了封面还指着旧地址 */
        QVector<TrackRecord> q = m_queueModel.tracks();
        bool touched = false;
        for (TrackRecord &t : q) {
            const auto it = rehashed.constFind(t.id);
            if (it == rehashed.constEnd())
                continue;
            t.contentHash = it.value();
            touched = true;
        }
        if (touched) {
            m_queueModel.setTracks(q);
            for (TrackRecord &t : m_queueSource) {
                const auto it = rehashed.constFind(t.id);
                if (it != rehashed.constEnd())
                    t.contentHash = it.value();
            }
            emit queueChanged();
        }

        /* 正在播的那首如果换了身份，把封面地址重新告诉播放器 */
        const qint64 currentId = currentTrackId();
        if (currentId > 0 && rehashed.contains(currentId)) {
            const TrackRecord t = m_db.track(currentId);
            m_player->announceSource(
                t.path,
                t.title.isEmpty() ? QFileInfo(t.path).completeBaseName() : t.title,
                t.artist,
                t.contentHash.isEmpty() ? QString()
                                        : QStringLiteral("image://swizu-cover/") + t.contentHash,
                t.durationMs);
        }
    }

    reloadLibrary();
    reloadPlaylists();

    if (duplicates.isEmpty()) {
        emit notice(QStringLiteral("已重新读取 %1 首曲目的元数据").arg(updated));
    } else {
        emit notice(QStringLiteral("已更新 %1 首；%2 与库中已有曲目重复，未更新，请删掉其中一个：%3")
                        .arg(updated).arg(duplicates.size())
                        .arg(duplicates.join(QStringLiteral("、"))));
    }
}

void AppController::updateCurrentLyric()
{
    /* 纯文本歌词没有时间轴，不参与滚动定位 */
    if (m_lyrics.isEmpty() || m_lyrics.first().timeMs < 0)
        return;

    const qint64 pos = m_player->position();

    int lo = 0;
    int hi = int(m_lyrics.size()) - 1;
    int found = -1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        if (m_lyrics.at(mid).timeMs <= pos) {
            found = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }

    if (found == m_lyricIndex)
        return;

    m_lyricIndex = found;
    m_currentLyric = (found >= 0) ? m_lyrics.at(found).texts.join(QStringLiteral(" / "))
                                  : QString();
    emit currentLyricChanged();
}

QVariantList AppController::lyricLines() const
{
    QVariantList out;
    for (const LyricLine &line : m_lyrics) {
        QVariantMap m;
        m.insert(QStringLiteral("time"), line.timeMs);
        /* 一个时间点可能有原文和译文两条，交给界面逐条渲染 */
        m.insert(QStringLiteral("texts"), QVariant::fromValue(line.texts));
        out.append(m);
    }
    return out;
}

bool AppController::importLyrics(qint64 trackId, const QUrl &file)
{
    if (trackId <= 0 || !file.isLocalFile())
        return false;

    QFile f(file.toLocalFile());
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QString content = decodeLyricText(f.readAll());
    f.close();

    if (content.trimmed().isEmpty())
        return false;

    const bool ok = m_db.saveLyrics(trackId, lyricsFormatOf(content), content);
    if (!ok) {
        emit notice(QStringLiteral("歌词写入失败"));
        return false;
    }

    /* 只有正在放的那首才需要换显示，否则会把别人的歌词顶掉 */
    if (trackId == currentTrackId())
        loadLyricsFor(trackId);
    else
        emit lyricsChanged();
    emit notice(QStringLiteral("歌词已导入"));
    return true;
}

bool AppController::importEmbeddedLyrics(qint64 trackId)
{
    const TrackRecord t = m_db.track(trackId);
    if (t.id <= 0)
        return false;

    AudioMetadata meta;
    if (!DecoderFactory::readMetadata(t.path, meta) || meta.lyrics.isEmpty()) {
        emit notice(QStringLiteral("该文件不含内嵌歌词"));
        return false;
    }

    if (!m_db.saveLyrics(trackId, lyricsFormatOf(meta.lyrics), meta.lyrics)) {
        emit notice(QStringLiteral("歌词写入失败"));
        return false;
    }

    if (trackId == currentTrackId())
        loadLyricsFor(trackId);
    else
        emit lyricsChanged();
    emit notice(QStringLiteral("已从元数据导入歌词"));
    return true;
}

void AppController::clearLyrics(qint64 trackId)
{
    if (trackId <= 0)
        return;
    if (!m_db.removeLyrics(trackId))
        return;
    if (trackId == currentTrackId())
        loadLyricsFor(trackId);
    else
        emit lyricsChanged();
}

