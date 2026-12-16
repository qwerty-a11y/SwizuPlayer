#include "PlaylistService.h"
#include "LibraryService.h"
#include "PlaybackService.h"
#include "library/IndependentDatabase.h"
#include "plugin/DecoderFactory.h"
#include "plugin/FormatPluginRegistry.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMimeDatabase>

PlaylistService::PlaylistService(LibraryDatabase *db, QObject *parent)
    : QObject(parent)
    , m_db(db)
{
}

PlaylistService::~PlaylistService() = default;

void PlaylistService::setLibrary(LibraryService *library)
{
    m_library = library;
    if (!library)
        return;
    /* 音乐库里改了元数据、删了曲目或新建了曲目，已关联的独立歌单展示要跟着更新。 */
    connect(library, &LibraryService::changed, this, [this] {
        if (m_currentIsIndependent)
            refreshCurrentIndependent();
    });
}

QString PlaylistService::currentCover() const
{
    if (m_currentId <= 0)
        return {};
    const PlaylistRecord p = m_db->playlist(m_currentId);
    if (!p.coverHash.isEmpty())
        return QStringLiteral("image://swizu-cover/") + p.coverHash;
    if (p.independent) {
        IndependentDatabase *idb = const_cast<PlaylistService *>(this)->independentDatabase(m_currentId);
        if (idb) {
            const QVector<TrackRecord> avail = idb->availableTracks();
            if (!avail.isEmpty())
                return avail.first().coverUrl;
        }
    }
    return {};
}

IndependentDatabase *PlaylistService::ensureIndependent(qint64 playlistId)
{
    const auto it = m_independent.constFind(playlistId);
    if (it != m_independent.constEnd())
        return it.value();

    const PlaylistRecord p = m_db->playlist(playlistId);
    if (p.id <= 0 || !p.independent || p.folder.isEmpty() || !QDir(p.folder).exists())
        return nullptr;

    auto *idb = new IndependentDatabase(playlistId, p.folder, this);
    idb->setLibraryDatabase(m_db);
    QString error;
    if (!idb->open(&error)) {
        qWarning().noquote() << "[independent] 打不开歌单数据库:" << error;
        emit notice(QStringLiteral("独立歌单数据库打不开：%1").arg(error));
        delete idb;
        return nullptr;
    }
    m_independent.insert(playlistId, idb);
    return idb;
}

void PlaylistService::refreshCurrentIndependent()
{
    if (m_currentId <= 0 || !m_currentIsIndependent)
        return;
    IndependentDatabase *idb = independentDatabase(m_currentId);
    if (!idb)
        return;
    const QVector<TrackRecord> before = m_tracks.tracks();
    m_tracks.setTracks(idb->availableTracks());
    m_currentUnavailableCount = idb->unavailableCount();
    m_db->setIndependentTrackCount(m_currentId, m_tracks.count());
    if (before.size() != m_tracks.count())
        emit currentChanged();
    emit changed();
}

IndependentDatabase *PlaylistService::independentDatabase(qint64 playlistId)
{
    if (m_independent.contains(playlistId))
        return m_independent.value(playlistId);
    return ensureIndependent(playlistId);
}

PlaybackOrigin *PlaylistService::originForId(const QString &originId)
{
    if (originId == QLatin1String("library"))
        return static_cast<PlaybackOrigin *>(m_library);
    static const QString prefix = QStringLiteral("independent:");
    if (!originId.startsWith(prefix))
        return nullptr;
    bool ok = false;
    const qint64 id = originId.mid(prefix.size()).toLongLong(&ok);
    if (!ok || id <= 0)
        return nullptr;
    return static_cast<PlaybackOrigin *>(independentDatabase(id));
}

bool PlaylistService::isOwnDatabaseFile(const QString &fileName)
{
    const QString own = QString::fromLatin1(IndependentDatabase::kDatabaseFileName);
    return fileName == own || fileName.startsWith(own + QLatin1Char('-'));
}

bool PlaylistService::syncIndependent(qint64 playlistId, IndependentDatabase *idb)
{
    const QString folder = idb->folder();
    const QDir dir(folder);
    if (!dir.exists())
        return false;

    /* 直接文件，不递归。先登记已缓存的行，再逐个文件核对。 */
    const QFileInfoList entries = dir.entryInfoList(QDir::Files | QDir::Readable, QDir::Name);
    const QVector<TrackRecord> rowsAll = idb->allRows(true);
    QHash<QString, TrackRecord> rows;
    rows.reserve(rowsAll.size());
    for (const TrackRecord &row : rowsAll)
        rows.insert(QFileInfo(row.path).fileName(), row);

    QSet<QString> present;
    int added = 0;
    int restored = 0;
    int markedGone = 0;

    for (const QFileInfo &fi : entries) {
        const QString name = fi.fileName();
        if (isOwnDatabaseFile(name))
            continue;

        const auto it = rows.constFind(name);
        if (it != rows.constEnd()) {
            present.insert(name);
            if (!it->available) {
                if (it->removed)
                    continue;   // 用户手动移除的条目：文件还在也不自动复活
                if (idb->setAvailable(it->id, true))
                    ++restored;
            }
            continue;   // 已有缓存：不再探测，直接复用元数据
        }

        /* 只有新文件才需要读标签、取封面入库。是不是音频由格式插件认领决定。 */
        AudioMetadata meta;
        if (!DecoderFactory::readMetadata(fi.absoluteFilePath(), meta))
            continue;
        present.insert(name);

        TrackRecord rec;
        rec.path = fi.absoluteFilePath();
        rec.container = meta.container;
        rec.codec = meta.codec;
        rec.title = meta.title.isEmpty() ? fi.completeBaseName() : meta.title;
        rec.artist = meta.artist;
        rec.album = meta.album;
        rec.durationMs = meta.durationMs;
        rec.sampleRate = meta.sampleRate;
        rec.channels = meta.channels;
        rec.bitDepth = meta.bitDepth;
        rec.fileSize = fi.size();
        rec.addedAt = QDateTime::currentSecsSinceEpoch();
        qint64 newId = -1;
        if (!idb->insertTrack(rec, &newId))
            continue;
        ++added;
        if (!meta.coverData.isEmpty())
            idb->saveCover(name, meta.coverData, meta.coverExtension);
        const QString lyric = LibraryService::externalLyricFor(fi.absoluteFilePath());
        const QString chosen = lyric.isEmpty() ? meta.lyrics : lyric;
        if (!chosen.isEmpty())
            idb->saveLyrics(newId, QStringLiteral("lrc"), chosen);
    }

    /* 目录里已经没有的文件：只置为不可用，不删行，缓存留给以后复用 */
    for (const TrackRecord &row : rowsAll) {
        const QString name = QFileInfo(row.path).fileName();
        if (present.contains(name))
            continue;
        if (row.available) {
            if (idb->setAvailable(row.id, false))
                ++markedGone;
        }
    }

    m_db->setIndependentTrackCount(playlistId, idb->availableCount());
    if (added || restored || markedGone) {
        qInfo().noquote() << QStringLiteral("[independent] 独立歌单 %1 同步：新增 %2，恢复 %3，标记不可用 %4")
                                 .arg(playlistId).arg(added).arg(restored).arg(markedGone);
    }
    return true;
}

void PlaylistService::enrichPlaylists(QVector<PlaylistRecord> &list)
{
    for (PlaylistRecord &p : list) {
        if (!p.independent)
            continue;
        IndependentDatabase *idb = m_independent.value(p.id, nullptr);
        if (!idb && QDir(p.folder).exists())
            idb = ensureIndependent(p.id);
        if (!idb)
            continue;
        const QVector<TrackRecord> avail = idb->availableTracks();
        p.trackCount = avail.size();
        if (p.coverHash.isEmpty() && !avail.isEmpty())
            p.coverUrl = avail.first().coverUrl;
    }
}

void PlaylistService::reload()
{
    if (m_likedId <= 0)
        m_likedId = m_db->ensureLikedPlaylist();

    QVector<PlaylistRecord> list = m_db->playlists();
    enrichPlaylists(list);
    m_model.setPlaylists(list);

    if (m_currentId > 0) {
        if (m_currentIsIndependent) {
            IndependentDatabase *idb = independentDatabase(m_currentId);
            if (idb) {
                m_tracks.setTracks(idb->availableTracks());
                m_currentUnavailableCount = idb->unavailableCount();
            } else {
                m_tracks.setTracks({});
                m_currentUnavailableCount = 0;
            }
        } else {
            m_tracks.setTracks(m_db->playlistTracks(m_currentId));
            m_currentUnavailableCount = 0;
        }
    }

    emit changed();
    emit currentChanged();
}


qint64 PlaylistService::create(const QString &name, const QUrl &coverPath)
{
    const QString finalName = name.trimmed().isEmpty() ? QStringLiteral("新建歌单")
                                                       : name.trimmed();
    QString coverHash;
    QByteArray coverData;
    QString coverMime;
    if (coverPath.isLocalFile()) {
        QFile file(coverPath.toLocalFile());
        if (file.open(QIODevice::ReadOnly)) {
            coverData = file.readAll();
            if (!coverData.isEmpty()) {
                coverHash = QString::fromLatin1(
                    QCryptographicHash::hash(coverData, QCryptographicHash::Sha256).toHex());
                coverMime = QMimeDatabase().mimeTypeForData(coverData).name();
            }
        }
    }
    QString error;
    const qint64 id = m_db->createPlaylist(finalName, coverHash, coverData, coverMime, &error);
    if (id <= 0 && !error.isEmpty())
        emit notice(QStringLiteral("新建歌单失败：%1").arg(error));
    reload();
    return id;
}

qint64 PlaylistService::createIndependent(const QString &name, const QUrl &folder,
                                           const QUrl &coverPath)
{
    if (!folder.isLocalFile()) {
        emit notice(QStringLiteral("请选择一个有效的文件夹"));
        return -1;
    }
    const QString dirPath = QDir(folder.toLocalFile()).absolutePath();
    if (!QDir(dirPath).exists()) {
        emit notice(QStringLiteral("目录不存在：%1").arg(dirPath));
        return -1;
    }

    const QString finalName = name.trimmed().isEmpty()
                                  ? QFileInfo(dirPath).fileName()
                                  : name.trimmed();
    QString coverHash;
    QByteArray coverData;
    QString coverMime;
    if (coverPath.isLocalFile()) {
        QFile file(coverPath.toLocalFile());
        if (file.open(QIODevice::ReadOnly)) {
            coverData = file.readAll();
            if (!coverData.isEmpty()) {
                coverHash = QString::fromLatin1(
                    QCryptographicHash::hash(coverData, QCryptographicHash::Sha256).toHex());
                coverMime = QMimeDatabase().mimeTypeForData(coverData).name();
            }
        }
    }

    QString error;
    const qint64 id = m_db->createPlaylist(finalName, coverHash, coverData, coverMime, &error);
    if (id <= 0) {
        emit notice(QStringLiteral("新建独立歌单失败：%1").arg(error));
        return -1;
    }
    if (!m_db->markPlaylistIndependent(id, dirPath)) {
        m_db->removePlaylist(id);
        emit notice(QStringLiteral("登记独立歌单失败"));
        return -1;
    }

    auto *idb = new IndependentDatabase(id, dirPath, this);
    idb->setLibraryDatabase(m_db);
    if (!idb->open(&error)) {
        m_db->removePlaylist(id);
        delete idb;
        emit notice(QStringLiteral("独立歌单数据库打不开：%1").arg(error));
        return -1;
    }
    m_independent.insert(id, idb);
    syncIndependent(id, idb);
    reload();
    return id;
}


void PlaylistService::open(qint64 playlistId)
{
    const PlaylistRecord p = m_db->playlist(playlistId);
    if (p.id <= 0)
        return;

    m_currentId = playlistId;
    m_currentName = p.name;
    m_currentIsSystem = p.isSystem;
    m_currentIsIndependent = p.independent;
    m_currentFolder = p.folder;

    if (p.independent) {
        IndependentDatabase *idb = nullptr;
        if (!p.folder.isEmpty() && QDir(p.folder).exists())
            idb = independentDatabase(playlistId);
        if (!idb) {
            m_tracks.setTracks({});
            m_currentUnavailableCount = 0;
            emit currentChanged();
            emit directoryMissing(playlistId, p.name, p.folder);
            return;
        }
        syncIndependent(playlistId, idb);
        m_tracks.setTracks(idb->availableTracks());
        m_currentUnavailableCount = idb->unavailableCount();
        emit currentChanged();
        emit changed();
        emit independentPlaylistOpened(playlistId, p.name, m_tracks.count());
        return;
    }

    m_tracks.setTracks(m_db->playlistTracks(playlistId));
    m_currentUnavailableCount = 0;
    emit currentChanged();
}

bool PlaylistService::relocate(qint64 playlistId, const QUrl &folder)
{
    if (!folder.isLocalFile())
        return false;
    const PlaylistRecord p = m_db->playlist(playlistId);
    if (p.id <= 0 || !p.independent)
        return false;
    const QString newFolder = QDir(folder.toLocalFile()).absolutePath();
    if (!QDir(newFolder).exists()) {
        emit notice(QStringLiteral("目录不存在：%1").arg(newFolder));
        return false;
    }

    IndependentDatabase *idb = m_independent.value(playlistId, nullptr);
    QString error;
    if (idb) {
        if (!idb->relocate(newFolder, &error)) {
            emit notice(QStringLiteral("切换目录失败：%1").arg(error));
            return false;
        }
    } else {
        idb = new IndependentDatabase(playlistId, newFolder, this);
        idb->setLibraryDatabase(m_db);
        if (!idb->open(&error)) {
            delete idb;
            emit notice(QStringLiteral("切换目录失败：%1").arg(error));
            return false;
        }
        m_independent.insert(playlistId, idb);
    }

    if (!m_db->updateIndependentFolder(playlistId, newFolder))
        return false;
    m_currentFolder = newFolder;
    syncIndependent(playlistId, idb);
    m_currentName = p.name;
    m_currentIsSystem = p.isSystem;
    m_currentIsIndependent = true;
    m_currentId = playlistId;
    reload();
    emit independentPlaylistOpened(playlistId, m_currentName, m_tracks.count());
    return true;
}

void PlaylistService::update(qint64 playlistId, const QString &name,
                             const QUrl &coverPath, bool resetCover)
{
    LibraryDatabase::CoverAction action = LibraryDatabase::CoverAction::Keep;
    QString coverHash;
    QByteArray coverData;
    QString coverMime;
    if (coverPath.isLocalFile()) {
        QFile file(coverPath.toLocalFile());
        if (file.open(QIODevice::ReadOnly)) {
            coverData = file.readAll();
            if (!coverData.isEmpty()) {
                coverHash = QString::fromLatin1(
                    QCryptographicHash::hash(coverData, QCryptographicHash::Sha256).toHex());
                coverMime = QMimeDatabase().mimeTypeForData(coverData).name();
                action = LibraryDatabase::CoverAction::Set;
            }
        }
    } else if (resetCover) {
        action = LibraryDatabase::CoverAction::Default;
    }

    if (!m_db->updatePlaylist(playlistId, name, action, coverHash, coverData, coverMime))
        return;
    if (m_currentId == playlistId)
        m_currentName = name;
    reload();
}

void PlaylistService::remove(qint64 playlistId)
{
    const PlaylistRecord p = m_db->playlist(playlistId);
    if (p.id <= 0)
        return;

    if (p.independent) {
        IndependentDatabase *idb = m_independent.take(playlistId);
        if (idb && m_playback)
            m_playback->clearQueueForOrigin(static_cast<PlaybackOrigin *>(idb));
        delete idb;
        const QString own = QStringLiteral("/") + QString::fromLatin1(IndependentDatabase::kDatabaseFileName);
        for (const char *suffix : {"", "-wal", "-shm", "-journal"}) {
            const QString file = p.folder + own + QLatin1String(suffix);
            if (QFileInfo::exists(file))
                QFile::remove(file);
        }
    }

    if (!m_db->removePlaylist(playlistId))
        return;

    if (m_currentId == playlistId) {
        m_currentId = -1;
        m_currentName.clear();
        m_currentIsSystem = false;
        m_currentIsIndependent = false;
        m_currentFolder.clear();
        m_currentUnavailableCount = 0;
        m_tracks.setTracks({});
    }
    reload();
}


qint64 PlaylistService::createFromFolder(const QString &name, const QUrl &folder)
{
    if (!m_library || !folder.isLocalFile())
        return -1;
    const QVariantList trackIds = m_library->importFolderTracks(folder);
    if (trackIds.isEmpty())
        return -1;
    const QString finalName = name.trimmed().isEmpty()
                                  ? QFileInfo(folder.toLocalFile()).fileName()
                                  : name.trimmed();
    const qint64 id = create(finalName, {});
    if (id <= 0)
        return -1;
    addTracks(id, trackIds);
    return id;
}

void PlaylistService::removeTrack(qint64 playlistId, qint64 trackId)
{
    const PlaylistRecord p = m_db->playlist(playlistId);
    if (p.id <= 0)
        return;

    if (p.independent) {
        /* 独立歌单不能手动增删音乐：曲目只跟着源目录的自动同步变化。 */
        Q_UNUSED(trackId);
        return;
    }

    if (!m_db->removeTrackFromPlaylist(playlistId, trackId))
        return;
    if (playlistId == m_likedId)
        m_db->setLiked(trackId, false);
    if (m_currentId == playlistId)
        m_tracks.setTracks(m_db->playlistTracks(playlistId));
    if (m_library)
        m_library->reload();
    reload();
}

int PlaylistService::addTracks(qint64 playlistId, const QVariantList &trackIds)
{
    const PlaylistRecord target = m_db->playlist(playlistId);
    if (target.id <= 0 || target.independent)
        return 0;   // 独立歌单不接受音乐库条目

    int added = 0;
    for (const QVariant &v : trackIds) {
        const qint64 id = v.toLongLong();
        if (id <= 0)
            continue;
        if (m_db->addTrackToPlaylist(playlistId, id))
            ++added;
    }
    if (added > 0)
        reload();
    return added;
}

void PlaylistService::moveTrack(int from, int to)
{
    if (m_currentId <= 0 || from == to)
        return;

    const QVector<TrackRecord> before = m_tracks.tracks();
    if (from < 0 || to < 0 || from >= before.size() || to >= before.size())
        return;

    QVector<TrackRecord> after = before;
    after.move(from, to);
    QVector<qint64> ids;
    ids.reserve(after.size());
    for (const TrackRecord &t : after)
        ids.append(t.id);

    if (m_currentIsIndependent) {
        IndependentDatabase *idb = independentDatabase(m_currentId);
        if (!idb || !idb->saveTrackOrder(ids))
            return;
        m_tracks.moveTrack(from, to);
        return;
    }

    if (!m_db->reorderPlaylistItems(m_currentId, ids))
        return;
    m_tracks.moveTrack(from, to);
}

void PlaylistService::enqueueNext(qint64 localId)
{
    if (!m_playback)
        return;
    if (m_currentIsIndependent) {
        IndependentDatabase *idb = independentDatabase(m_currentId);
        if (idb)
            m_playback->enqueueNextFrom(static_cast<PlaybackOrigin *>(idb), localId);
        return;
    }
    if (m_library)
        m_playback->enqueueNextFrom(static_cast<PlaybackOrigin *>(m_library), localId);
}

namespace {

QVariantList pluginPropertyRows(const QString &path)
{
    QVariantList rows;
    const SwizuFormatPlugin *iface = FormatPluginRegistry::instance().findFor(path);
    if (!iface || !iface->properties)
        return rows;
    SwizuProperties props{};
    if (iface->properties(path.toUtf8().constData(), &props) != 1)
        return rows;
    for (int32_t i = 0; i < props.count; ++i) {
        const SwizuProperty &p = props.items[i];
        if (!p.label || !p.value)
            continue;
        QVariantMap row;
        row.insert(QStringLiteral("label"), QString::fromUtf8(p.label));
        row.insert(QStringLiteral("value"), QString::fromUtf8(p.value));
        rows.append(row);
    }
    return rows;
}

} // namespace

QVariantMap PlaylistService::trackProperties(qint64 localId)
{
    if (!m_currentIsIndependent) {
        return m_library ? m_library->trackProperties(localId) : QVariantMap();
    }
    IndependentDatabase *idb = independentDatabase(m_currentId);
    if (!idb)
        return {};
    const TrackRecord t = idb->track(localId);
    if (t.id <= 0)
        return {};

    const QFileInfo fi(t.path);
    const bool exists = fi.exists();
    const qint64 localSize = exists ? fi.size() : t.fileSize;

    /* 已在音乐库里的曲目：元数据与属性清单取音乐库那份；
       文件位置与大小仍按这张独立歌单自己目录下的文件给出。 */
    if (t.libraryId > 0 && m_library) {
        const TrackRecord lib = m_library->trackRecord(t.libraryId);
        if (lib.id > 0) {
            QVariantMap m = m_library->trackProperties(lib.id);
            m.insert(QStringLiteral("fileSize"), localSize);
            QVariantMap entry;
            entry.insert(QStringLiteral("path"), t.path);
            entry.insert(QStringLiteral("exists"), exists);
            m.insert(QStringLiteral("paths"), QVariantList{entry});
            m.insert(QStringLiteral("libraryTrackId"), lib.id);
            m.insert(QStringLiteral("metadataSource"), QStringLiteral("library"));
            if (m.value(QStringLiteral("rows")).toList().isEmpty() && exists)
                m.insert(QStringLiteral("rows"), pluginPropertyRows(t.path));
            return m;
        }
    }

    QVariantMap m;
    m.insert(QStringLiteral("coverPath"), t.coverUrl);
    m.insert(QStringLiteral("title"),
             t.title.isEmpty() ? fi.completeBaseName() : t.title);
    m.insert(QStringLiteral("fileSize"), localSize);
    QVariantMap entry;
    entry.insert(QStringLiteral("path"), t.path);
    entry.insert(QStringLiteral("exists"), exists);
    m.insert(QStringLiteral("paths"), QVariantList{entry});
    m.insert(QStringLiteral("rows"), exists ? pluginPropertyRows(t.path) : QVariantList());
    m.insert(QStringLiteral("libraryTrackId"), -1);
    m.insert(QStringLiteral("metadataSource"), QStringLiteral("independent"));
    return m;
}

qint64 PlaylistService::addTrackToLibrary(qint64 localId)
{
    if (!m_currentIsIndependent || !m_library)
        return -1;
    IndependentDatabase *idb = independentDatabase(m_currentId);
    if (!idb)
        return -1;
    const TrackRecord row = idb->track(localId);
    if (row.id <= 0 || !row.available) {
        emit notice(QStringLiteral("文件不可用，无法加入音乐库"));
        return -1;
    }
    if (row.libraryId > 0) {
        emit notice(QStringLiteral("这首音乐已在音乐库中"));
        return row.libraryId;
    }

    bool added = false;
    const qint64 libId = m_library->importFileToLibrary(row.path, &added);
    if (libId <= 0) {
        emit notice(QStringLiteral("加入音乐库失败：无法识别或读取这个文件"));
        return -1;
    }
    if (!idb->setLibraryTrackId(localId, libId)) {
        emit notice(QStringLiteral("加入音乐库失败：写入独立歌单数据库时出错"));
        return -1;
    }

    /* 独立歌单里记录的仍是自己的行 id，只多了音乐库曲目 id；
       文件名与播放位置都不变。刷新列表与队列里的展示元数据。 */
    refreshCurrentIndependent();
    if (m_playback) {
        const TrackRecord enriched = idb->track(localId);
        if (enriched.id > 0) {
            const QString filename = QFileInfo(enriched.path).fileName();
            m_playback->replaceOriginTrack(static_cast<PlaybackOrigin *>(idb), filename,
                                           idb->toPlaybackTrack(enriched));
        }
    }
    emit notice(added ? QStringLiteral("《%1》已加入音乐库").arg(row.title)
                      : QStringLiteral("《%1》已在音乐库中，已建立关联").arg(row.title));
    return libId;
}

bool PlaylistService::playAll()
{
    if (!m_playback)
        return false;

    QVector<PlaybackTrack> tracks;
    if (m_currentIsIndependent) {
        IndependentDatabase *idb = independentDatabase(m_currentId);
        if (!idb)
            return false;
        const QVector<TrackRecord> rows = idb->availableTracks();
        tracks.reserve(rows.size());
        for (const TrackRecord &t : rows)
            tracks.append(idb->toPlaybackTrack(t));
        return m_playback->start(tracks, 0, PlaybackService::StartAt::Anywhere);
    }
    if (!m_library)
        return false;
    tracks = m_library->playbackTracks(m_tracks.tracks());
    return m_playback->start(tracks, 0, PlaybackService::StartAt::Anywhere);
}

bool PlaylistService::playTrack(int row)
{
    if (!m_playback)
        return false;

    QVector<PlaybackTrack> tracks;
    if (m_currentIsIndependent) {
        IndependentDatabase *idb = independentDatabase(m_currentId);
        if (!idb)
            return false;
        const QVector<TrackRecord> rows = idb->availableTracks();
        tracks.reserve(rows.size());
        for (const TrackRecord &t : rows)
            tracks.append(idb->toPlaybackTrack(t));
        if (row < 0 || row >= tracks.size())
            return false;
        return m_playback->start(tracks, row, PlaybackService::StartAt::FromRow);
    }
    if (!m_library)
        return false;
    tracks = m_library->playbackTracks(m_tracks.tracks());
    return m_playback->start(tracks, row, PlaybackService::StartAt::FromRow);
}

void PlaylistService::toggleLike(qint64 trackId)
{
    if (m_db->track(trackId).id <= 0)
        return;   // 只有音乐库曲目才有收藏
    if (m_likedId <= 0)
        m_likedId = m_db->ensureLikedPlaylist();
    if (m_likedId <= 0)
        return;

    if (m_db->isTrackInPlaylist(m_likedId, trackId)) {
        m_db->removeTrackFromPlaylist(m_likedId, trackId);
        m_db->setLiked(trackId, false);
    } else {
        m_db->addTrackToPlaylist(m_likedId, trackId);
        m_db->setLiked(trackId, true);
    }
    if (m_library)
        m_library->reload();
    reload();
}

bool PlaylistService::isLiked(qint64 trackId) const
{
    if (m_likedId <= 0)
        return false;
    return m_db->isTrackInPlaylist(m_likedId, trackId);
}

int PlaylistService::cleanCurrentUnavailable()
{
    if (m_currentId <= 0 || !m_currentIsIndependent)
        return 0;
    IndependentDatabase *idb = independentDatabase(m_currentId);
    if (!idb)
        return 0;
    const int removed = idb->deleteUnavailable();
    m_db->setIndependentTrackCount(m_currentId, idb->availableCount());
    reload();
    if (removed > 0)
        emit notice(QStringLiteral("已从数据库清理 %1 条不可用记录").arg(removed));
    return removed;
}
