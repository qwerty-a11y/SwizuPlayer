#include "PlaylistService.h"
#include "AppControllerInternal.h"
#include "LibraryService.h"
#include "library/CoverCache.h"
#include "LyricsService.h"
#include "MetadataDiff.h"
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
#include <QSet>

namespace {

struct ConversionFile {
    TrackRecord rec;
    QByteArray cover;
    QString coverMime;
    QString lyrics;
};

/*! 读取独立歌单某一行对应的源文件，得到与普通导入一致的元数据包。 */
bool probeConversionFile(const QString &path, ConversionFile &out)
{
    if (path.isEmpty() || !QFileInfo(path).isFile())
        return false;
    AudioMetadata meta;
    if (!DecoderFactory::readMetadata(path, meta))
        return false;
    const QString hash = AppControllerDetail::contentHashOf(path, meta.audioDataOffset);
    if (hash.isEmpty())
        return false;

    TrackRecord r;
    r.path = QFileInfo(path).absoluteFilePath();
    r.contentHash = hash;
    r.container = meta.container;
    r.codec = meta.codec;
    r.title = meta.title.isEmpty() ? QFileInfo(path).completeBaseName() : meta.title;
    r.artist = meta.artist;
    r.album = meta.album;
    r.durationMs = meta.durationMs;
    r.sampleRate = meta.sampleRate;
    r.channels = meta.channels;
    r.bitDepth = meta.bitDepth;
    r.fileSize = QFileInfo(path).size();
    out.rec = r;
    out.cover = meta.coverData;
    out.coverMime = meta.coverExtension;
    const QString external = LibraryService::externalLyricFor(path);
    out.lyrics = external.isEmpty() ? meta.lyrics : external;
    return true;
}

} // namespace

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
    /* 音乐库里改了元数据、删了曲目或新建了曲目，当前打开的普通歌单与已关联的独立歌单
       都要跟着刷新，否则从在线检索或编辑窗口写入后列表仍显示旧资料。 */
    connect(library, &LibraryService::changed, this, [this] {
        if (m_currentId <= 0)
            return;
        if (m_currentIsIndependent) {
            refreshCurrentIndependent();
            return;
        }
        m_tracks.setTracks(m_db->playlistTracks(m_currentId));
        emit changed();
    });
}

QString PlaylistService::currentCover() const
{
    if (m_currentId <= 0)
        return {};
    const PlaylistRecord p = m_db->playlist(m_currentId);
    if (!p.coverHash.isEmpty())
        return CoverCache::libraryUrl(p.coverHash);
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
        /* 删除歌单只删播放器主库里的登记：目录里的音频文件与独立数据库
           （包括其中的缓存、歌词、均衡数据）都是用户的文件，一律保留。 */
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

bool PlaylistService::applyOnlineMetadata(qint64 playlistId, qint64 trackId,
                                         const QString &title, const QString &artist,
                                         const QString &album, const QByteArray &coverData,
                                         const QString &coverMime, const QString &lyrics,
                                         QString *error)
{
    IndependentDatabase *idb = independentDatabase(playlistId);
    if (!idb) {
        if (error)
            *error = QStringLiteral("独立歌单不可用");
        return false;
    }
    const TrackRecord row = idb->track(trackId);
    if (row.id <= 0) {
        if (error)
            *error = QStringLiteral("曲目不存在");
        return false;
    }

    bool changed = false;
    if (row.libraryId > 0 && m_library) {
        if (!m_library->applyOnlineMetadata(row.libraryId, title, artist, album,
                                            coverData, coverMime, lyrics, error))
            return false;
        /* 已关联音乐库的曲目显示音乐库元数据与封面，但独立歌单的歌词读取自己的缓存；
           两边都写入，避免切换来源播放时歌词丢失。 */
        const QString filename = QFileInfo(row.path).fileName();
        if (!coverData.isEmpty())
            idb->saveCover(filename, coverData,
                           coverMime.isEmpty() ? QStringLiteral("image/jpeg") : coverMime);
        const QString cleanLyrics = lyrics.trimmed();
        if (!cleanLyrics.isEmpty())
            idb->saveLyrics(trackId, LyricsService::formatOf(cleanLyrics), cleanLyrics);
        changed = true;
    } else {
        TrackRecord updated = row;
        if (!title.isEmpty()) {
            updated.title = title;
            changed = true;
        }
        if (!artist.isEmpty()) {
            updated.artist = artist;
            changed = true;
        }
        if (!album.isEmpty()) {
            updated.album = album;
            changed = true;
        }
        if (changed && !idb->updateMetadata(trackId, updated)) {
            if (error)
                *error = idb->lastError();
            return false;
        }
        if (!coverData.isEmpty()
            && idb->saveCover(QFileInfo(row.path).fileName(), coverData,
                              coverMime.isEmpty() ? QStringLiteral("image/jpeg") : coverMime))
            changed = true;
        const QString cleanLyrics = lyrics.trimmed();
        if (!cleanLyrics.isEmpty()
            && idb->saveLyrics(trackId, LyricsService::formatOf(cleanLyrics), cleanLyrics))
            changed = true;
    }

    if (!changed)
        return false;

    if (m_currentIsIndependent && m_currentId == playlistId)
        refreshCurrentIndependent();
    if (m_playback)
        m_playback->refreshOriginTracks(static_cast<PlaybackOrigin *>(idb), {trackId});
    return true;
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

namespace {

QString exportSanitizedPart(const QString &raw)
{
    static const QString invalid = QStringLiteral("<>:\"/\\|?*");
    QString out;
    out.reserve(raw.size());
    for (const QChar ch : raw) {
        if (ch.unicode() < 0x20 || ch.unicode() == 0x7f || invalid.contains(ch))
            out.append(QLatin1Char('_'));
        else
            out.append(ch);
    }
    out = out.trimmed();
    while (!out.isEmpty() && (out.endsWith(QLatin1Char('.')) || out.endsWith(QLatin1Char(' '))))
        out.chop(1);
    return out;
}

bool isReservedDeviceName(const QString &stem)
{
    const QString head = stem.section(QLatin1Char('.'), 0, 0).trimmed().toUpper();
    static const QSet<QString> reserved = {
        QStringLiteral("CON"), QStringLiteral("PRN"), QStringLiteral("AUX"), QStringLiteral("NUL"),
        QStringLiteral("COM1"), QStringLiteral("COM2"), QStringLiteral("COM3"), QStringLiteral("COM4"),
        QStringLiteral("COM5"), QStringLiteral("COM6"), QStringLiteral("COM7"), QStringLiteral("COM8"),
        QStringLiteral("COM9"), QStringLiteral("LPT1"), QStringLiteral("LPT2"), QStringLiteral("LPT3"),
        QStringLiteral("LPT4"), QStringLiteral("LPT5"), QStringLiteral("LPT6"), QStringLiteral("LPT7"),
        QStringLiteral("LPT8"), QStringLiteral("LPT9")
    };
    return reserved.contains(head);
}

QString exportExtensionFor(const TrackRecord &t, const QString &sourcePath)
{
    QString ext = QFileInfo(sourcePath).suffix();
    if (ext.isEmpty() && !t.path.isEmpty())
        ext = QFileInfo(t.path).suffix();
    if (ext.isEmpty()) {
        QString container = t.container.section(QLatin1Char(','), 0, 0).trimmed().toLower();
        QString cleaned;
        for (const QChar ch : container) {
            if (ch.isLetterOrNumber())
                cleaned.append(ch);
        }
        if (cleaned == QLatin1String("smf") || cleaned == QLatin1String("midi"))
            cleaned = QStringLiteral("mid");
        ext = cleaned;
    }
    return ext;
}

QString uniqueExportFileName(const TrackRecord &track, const QString &sourcePath,
                             const QSet<QString> &used)
{
    const QString title = exportSanitizedPart(track.title);
    QString base;
    QString tail;
    if (title.isEmpty()) {
        /* 标题缺失时一律沿用原始文件名，即使作者字段有值也不拿作者拼新名字 */
        const QFileInfo original(sourcePath);
        base = original.completeBaseName();
        if (base.isEmpty())
            base = original.fileName();
        tail = original.suffix().isEmpty() ? QString() : QStringLiteral(".") + original.suffix();
    } else {
        base = title;
        const QString artist = exportSanitizedPart(track.artist);
        if (!artist.isEmpty())
            base += QStringLiteral(" - ") + artist;
        const QString ext = exportExtensionFor(track, sourcePath);
        tail = ext.isEmpty() ? QString() : QStringLiteral(".") + ext;
    }

    if (base.size() > 180)
        base = base.left(180).trimmed();
    while (!base.isEmpty() && (base.endsWith(QLatin1Char('.')) || base.endsWith(QLatin1Char(' '))))
        base.chop(1);
    if (base.isEmpty())
        base = QStringLiteral("track");
    if (isReservedDeviceName(base))
        base.prepend(QLatin1Char('_'));

    QString candidate = base + tail;
    int number = 2;
    while (used.contains(candidate.toLower()))
        candidate = base + QStringLiteral(" (%1)").arg(number++) + tail;
    return candidate;
}

QString firstExistingLibraryFile(LibraryDatabase *db, const TrackRecord &t)
{
    if (!db)
        return {};
    const QStringList paths = db->trackPaths(t.contentHash);
    for (const QString &path : paths) {
        if (QFileInfo(path).isFile())
            return QFileInfo(path).absoluteFilePath();
    }
    if (!t.path.isEmpty() && QFileInfo(t.path).isFile())
        return QFileInfo(t.path).absoluteFilePath();
    return {};
}

} // namespace

bool PlaylistService::importIndependentAsRegular(qint64 playlistId)
{
    if (!m_library)
        return false;
    const PlaylistRecord p = m_db->playlist(playlistId);
    if (p.id <= 0 || !p.independent) {
        emit notice(QStringLiteral("这张歌单不是独立歌单，不需要导入"));
        return false;
    }

    IndependentDatabase *idb = independentDatabase(playlistId);
    if (!idb) {
        emit notice(QStringLiteral("独立歌单目录或数据库打不开，无法导入"));
        return false;
    }

    /* 以磁盘上的当前内容为准：目录里新增或消失的文件先同步进独立库。 */
    syncIndependent(playlistId, idb);
    const QVector<TrackRecord> rows = idb->availableTracks();
    const int unavailable = idb->unavailableCount();
    if (rows.isEmpty() && unavailable > 0) {
        emit notice(QStringLiteral("《%1》没有可导入的曲目").arg(p.name));
        return false;
    }

    /* 先只比对、不改库：同一内容哈希的曲目如果两边元数据不同，先让用户决定。 */
    QVariantList conflicts;
    QStringList conflictKeys;
    QSet<QString> seen;
    for (const TrackRecord &row : rows) {
        if (!row.available)
            continue;
        ConversionFile file;
        if (!probeConversionFile(row.path, file))
            continue;
        const QString hash = file.rec.contentHash;
        if (seen.contains(hash))
            continue;
        const TrackRecord existing = m_db->trackByHash(hash);
        if (existing.id <= 0)
            continue;

        const QByteArray currentCover = m_db->coverFull(hash);
        QString currentLyricsFormat;
        QString currentLyrics;
        m_db->lyricsOf(existing.id, &currentLyricsFormat, &currentLyrics);
        bool different = false;
        const QVariantList diff = MetadataDiff::diffRows(
            existing, currentCover, QString(), currentLyricsFormat, currentLyrics,
            file.rec, file.cover, file.coverMime, QStringLiteral("lrc"), file.lyrics, &different);
        if (!different)
            continue;

        seen.insert(hash);
        QVariantMap conflict;
        conflict.insert(QStringLiteral("key"), hash);
        conflict.insert(QStringLiteral("title"),
                        existing.title.isEmpty() ? file.rec.title : existing.title);
        conflict.insert(QStringLiteral("subtitle"), QStringLiteral("独立歌单导入 · 与音乐库已有曲目的元数据不同"));
        conflict.insert(QStringLiteral("rows"), diff);
        conflicts.append(conflict);
        conflictKeys.append(hash);
    }

    if (!conflicts.isEmpty()) {
        m_pendingImportPlaylist = playlistId;
        m_pendingImportKeys = conflictKeys;
        emit metadataConflictsRequested(conflicts);
        emit notice(QStringLiteral("《%1》导入时发现 %2 个元数据冲突，请选择保留当前还是使用导入数据")
                        .arg(p.name).arg(conflicts.size()));
        return false;
    }

    return finishIndependentImport(playlistId, {});
}

void PlaylistService::resolveImportConflicts(const QVariantList &choices)
{
    if (m_pendingImportPlaylist <= 0)
        return;
    const qint64 playlistId = m_pendingImportPlaylist;
    const QStringList keys = m_pendingImportKeys;
    m_pendingImportPlaylist = -1;
    m_pendingImportKeys.clear();

    QHash<QString, bool> useImportedMetadata;
    for (int i = 0; i < keys.size(); ++i)
        useImportedMetadata.insert(keys.at(i), choices.value(i).toBool());
    finishIndependentImport(playlistId, useImportedMetadata);
}

void PlaylistService::cancelImportConflicts()
{
    if (m_pendingImportPlaylist <= 0)
        return;
    m_pendingImportPlaylist = -1;
    m_pendingImportKeys.clear();
    emit notice(QStringLiteral("已取消独立歌单导入"));
}

bool PlaylistService::finishIndependentImport(qint64 playlistId,
                                             const QHash<QString, bool> &useImportedMetadata)
{
    if (!m_library)
        return false;
    const PlaylistRecord p = m_db->playlist(playlistId);
    if (p.id <= 0 || !p.independent) {
        emit notice(QStringLiteral("这张歌单不是独立歌单，不需要导入"));
        return false;
    }

    IndependentDatabase *idb = independentDatabase(playlistId);
    if (!idb) {
        emit notice(QStringLiteral("独立歌单目录或数据库打不开，无法导入"));
        return false;
    }

    syncIndependent(playlistId, idb);
    const QVector<TrackRecord> rows = idb->availableTracks();
    const int unavailable = idb->unavailableCount();
    if (rows.isEmpty() && unavailable > 0) {
        emit notice(QStringLiteral("《%1》没有可导入的曲目").arg(p.name));
        return false;
    }

    QVector<qint64> libraryIds;
    libraryIds.reserve(rows.size());
    QSet<qint64> seenLibraryIds;
    int added = 0;
    int reused = 0;
    int duplicated = 0;
    int failed = 0;

    for (const TrackRecord &row : rows) {
        if (!row.available)
            continue;

        ConversionFile file;
        const bool probed = probeConversionFile(row.path, file);
        bool matchedExisting = false;
        const qint64 libraryId = m_library->importFileForPlaylistConversion(row.path, &matchedExisting);
        if (libraryId <= 0) {
            ++failed;
            continue;
        }

        if (matchedExisting) {
            ++reused;
            /* 只有命中同一内容哈希且用户选择了“使用导入元数据”才覆盖；
               否则保留音乐库当前元数据，只补充路径。 */
            if (probed && useImportedMetadata.value(file.rec.contentHash, false)) {
                const TrackRecord current = m_db->track(libraryId);
                if (current.id > 0) {
                    TrackRecord updated = current;
                    updated.container = file.rec.container;
                    updated.codec = file.rec.codec;
                    updated.title = file.rec.title;
                    updated.artist = file.rec.artist;
                    updated.album = file.rec.album;
                    updated.durationMs = file.rec.durationMs;
                    updated.sampleRate = file.rec.sampleRate;
                    updated.channels = file.rec.channels;
                    updated.bitDepth = file.rec.bitDepth;
                    updated.extra = file.rec.extra;
                    if (!m_db->applyImportedMetadata(libraryId, updated, file.cover, file.coverMime,
                                                     QStringLiteral("lrc"), file.lyrics)) {
                        qWarning() << "[playlist] 应用导入元数据失败:" << libraryId;
                    }
                }
            }
        } else {
            ++added;
        }

        /* 独立数据库文件保留；顺手把新的音乐库关联写回，之后重新作为独立歌单
           打开时仍能显示音乐库里的元数据。 */
        idb->setLibraryTrackId(row.id, libraryId);

        if (seenLibraryIds.contains(libraryId)) {
            ++duplicated;
            continue;
        }
        seenLibraryIds.insert(libraryId);
        libraryIds.append(libraryId);
    }

    if (!rows.isEmpty() && libraryIds.isEmpty()) {
        emit notice(QStringLiteral("导入失败：《%1》的曲目都无法读取或识别").arg(p.name));
        return false;
    }

    QString error;
    if (!m_db->convertPlaylistToRegular(playlistId, libraryIds, &error)) {
        emit notice(QStringLiteral("转换为常规歌单失败：%1")
                        .arg(error.isEmpty() ? QStringLiteral("写入音乐库数据库出错") : error));
        return false;
    }

    /* 歌单已经不再是独立歌单：拆掉内存里的独立来源对象，避免队列悬空。 */
    IndependentDatabase *old = m_independent.take(playlistId);
    if (old && m_playback)
        m_playback->clearQueueForOrigin(static_cast<PlaybackOrigin *>(old));
    delete old;

    if (m_currentId == playlistId) {
        m_currentIsIndependent = false;
        m_currentFolder.clear();
        m_currentUnavailableCount = 0;
    }
    m_library->reload();
    reload();

    QString message = QStringLiteral("《%1》已转为常规歌单：新增 %2 首，复用音乐库 %3 首")
                          .arg(p.name).arg(added).arg(reused);
    if (duplicated > 0)
        message += QStringLiteral("，合并重复 %1 条").arg(duplicated);
    if (failed > 0)
        message += QStringLiteral("，%1 首无法读取").arg(failed);
    if (unavailable > 0)
        message += QStringLiteral("，%1 首不可用未导入").arg(unavailable);
    emit notice(message);
    return true;
}

bool PlaylistService::exportAsIndependent(qint64 playlistId, const QUrl &folder)
{
    if (!folder.isLocalFile()) {
        emit notice(QStringLiteral("请选择有效的导出目录"));
        return false;
    }
    const PlaylistRecord p = m_db->playlist(playlistId);
    if (p.id <= 0 || p.independent) {
        emit notice(QStringLiteral("只有常规歌单可以导出为独立歌单"));
        return false;
    }
    const QString dirPath = QDir(folder.toLocalFile()).absolutePath();
    if (!QDir().mkpath(dirPath)) {
        emit notice(QStringLiteral("导出目录不存在或无法创建"));
        return false;
    }

    const QVector<TrackRecord> tracks = m_db->playlistTracks(playlistId);
    if (tracks.isEmpty()) {
        emit notice(QStringLiteral("《%1》还没有曲目，无法导出").arg(p.name));
        return false;
    }

    const QDir dir(dirPath);
    const QString databaseName = QString::fromLatin1(IndependentDatabase::kDatabaseFileName);
    const QString databaseLower = databaseName.toLower();
    QSet<QString> usedNames;
    const QStringList existing = dir.entryList(QDir::AllEntries | QDir::Hidden | QDir::System
                                               | QDir::NoDotAndDotDot);
    for (const QString &name : existing) {
        const QString lower = name.toLower();
        if (lower == databaseLower || lower.startsWith(databaseLower + QLatin1Char('-'))) {
            emit notice(QStringLiteral("目标目录里已有独立歌单数据库，请换一个空目录或新目录"));
            return false;
        }
        usedNames.insert(lower);
    }

    struct ExportItem {
        TrackRecord track;
        QString sourcePath;
        QString destPath;
        QString filename;
    };
    QVector<ExportItem> plan;
    int missing = 0;
    for (const TrackRecord &t : tracks) {
        const QString sourcePath = firstExistingLibraryFile(m_db, t);
        if (sourcePath.isEmpty()) {
            ++missing;
            continue;
        }
        const QString filename = uniqueExportFileName(t, sourcePath, usedNames);
        usedNames.insert(filename.toLower());
        ExportItem item;
        item.track = t;
        item.sourcePath = sourcePath;
        item.destPath = dir.filePath(filename);
        item.filename = filename;
        plan.append(item);
    }
    if (plan.isEmpty()) {
        emit notice(QStringLiteral("导出失败：《%1》的曲目源文件都不可用").arg(p.name));
        return false;
    }

    QStringList copied;
    auto rollbackFiles = [&copied, &dir, databaseName]() {
        for (const QString &path : copied)
            QFile::remove(path);
        const QString dbPath = dir.filePath(databaseName);
        for (const QString &suffix : {QString(), QStringLiteral("-wal"), QStringLiteral("-shm"), QStringLiteral("-journal")})
            QFile::remove(dbPath + suffix);
    };

    for (const ExportItem &item : plan) {
        if (!QFile::copy(item.sourcePath, item.destPath)) {
            rollbackFiles();
            emit notice(QStringLiteral("导出失败：无法复制《%1》")
                            .arg(item.track.title.isEmpty() ? item.filename : item.track.title));
            return false;
        }
        copied.append(item.destPath);
    }

    bool ok = true;
    QString error;
    {
        IndependentDatabase output(0, dirPath);
        if (!output.open(&error)) {
            ok = false;
        } else {
            QVector<qint64> exportedIds;
            exportedIds.reserve(plan.size());
            for (const ExportItem &item : plan) {
                TrackRecord rec = item.track;
                rec.id = -1;
                rec.path = item.destPath;
                rec.contentHash.clear();
                rec.coverUrl.clear();
                rec.libraryId = -1;
                rec.available = true;
                rec.removed = false;
                rec.fileSize = QFileInfo(item.destPath).size();
                if (rec.addedAt <= 0)
                    rec.addedAt = QDateTime::currentSecsSinceEpoch();

                qint64 newId = -1;
                if (!output.insertTrack(rec, &newId) || newId <= 0) {
                    ok = false;
                    break;
                }
                exportedIds.append(newId);

                const QByteArray cover = m_db->coverFull(item.track.contentHash);
                if (!cover.isEmpty()) {
                    const QString mime = QMimeDatabase().mimeTypeForData(cover).name();
                    if (!output.saveCover(item.filename, cover, mime)) {
                        ok = false;
                        break;
                    }
                }

                QString format;
                QString content;
                if (m_db->lyricsOf(item.track.id, &format, &content) && !content.isEmpty()) {
                    if (!output.saveLyrics(newId, format.isEmpty() ? QStringLiteral("lrc") : format, content)) {
                        ok = false;
                        break;
                    }
                }

                const LoudnessRecord loud = m_db->trackLoudness(item.track.id);
                if (loud.valid && !output.saveTrackLoudness(newId, loud)) {
                    ok = false;
                    break;
                }
                const double offset = m_db->gainOffset(item.track.id);
                if (qAbs(offset) >= 0.001 && !output.setGainOffset(newId, offset)) {
                    ok = false;
                    break;
                }
            }
            if (ok && !output.saveTrackOrder(exportedIds)) {
                ok = false;
            }
            if (ok) {
                /* 导出的是一张自包含的独立歌单：把当前音乐库的均衡配置作为快照带走，
                   不依赖接收方音乐库是否开启均衡。 */
                LoudnessSettings snapshot = m_db->loudnessSettings();
                snapshot.followGlobal = false;
                if (!output.saveLoudnessSettings(snapshot))
                    ok = false;
            }
            if (!ok && error.isEmpty())
                error = output.lastError();
            output.close();
        }
    }

    if (!ok) {
        rollbackFiles();
        emit notice(QStringLiteral("导出失败：%1")
                        .arg(error.isEmpty() ? QStringLiteral("写入独立歌单数据库出错") : error));
        return false;
    }

    const QString nativePath = QDir::toNativeSeparators(dirPath);
    QString message = QStringLiteral("已导出《%1》到 %2（%3 首曲目）")
                          .arg(p.name, nativePath).arg(plan.size());
    if (missing > 0)
        message += QStringLiteral("，%1 首曲目源文件不可用未导出").arg(missing);
    emit notice(message);
    return true;
}
