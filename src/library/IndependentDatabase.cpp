#include "IndependentDatabase.h"
#include "CoverCache.h"

#include "audio/LoudnessAnalyzer.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSqlError>
#include <QSqlQuery>
#include <QThread>
#include <QVariant>

namespace {

QMutex g_coverMutex;
QHash<qint64, QString> g_coverSources;

const char *const kColumns =
    "id, filename, available, removed, container, codec, title, artist, album,"
    " duration_ms, sample_rate, channels, bit_depth, file_size, added_at, extra,"
    " COALESCE((SELECT library_track_id FROM library_links WHERE track_id = tracks.id), 0)";

} // namespace

void IndependentDatabase::registerCoverSource(qint64 playlistId, const QString &databasePath)
{
    QMutexLocker locker(&g_coverMutex);
    g_coverSources.insert(playlistId, databasePath);
}

void IndependentDatabase::unregisterCoverSource(qint64 playlistId, const QString &databasePath)
{
    QMutexLocker locker(&g_coverMutex);
    const auto it = g_coverSources.constFind(playlistId);
    if (it != g_coverSources.constEnd() && it.value() == databasePath)
        g_coverSources.erase(it);
}

QString IndependentDatabase::coverSource(qint64 playlistId)
{
    QMutexLocker locker(&g_coverMutex);
    return g_coverSources.value(playlistId);
}

IndependentDatabase::IndependentDatabase(qint64 playlistId, const QString &folder, QObject *parent)
    : QObject(parent)
    , m_playlistId(playlistId)
    , m_folder(QDir(folder).absolutePath())
{
}

IndependentDatabase::~IndependentDatabase()
{
    close();
}

QString IndependentDatabase::databasePath() const
{
    return QDir(m_folder).filePath(QString::fromLatin1(kDatabaseFileName));
}

void IndependentDatabase::setError(const QString &e)
{
    m_lastError = e;
}

bool IndependentDatabase::open(QString *error)
{
    close();

    if (m_folder.isEmpty() || !QDir(m_folder).exists()) {
        setError(QStringLiteral("目录不存在：%1").arg(m_folder));
        if (error)
            *error = m_lastError;
        return false;
    }

    m_connection = QStringLiteral("swizu_indep_%1_%2")
                      .arg(m_playlistId)
                      .arg(quintptr(this), 0, 16);

    m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connection);
    m_db.setDatabaseName(databasePath());
    if (!m_db.open()) {
        setError(m_db.lastError().text());
        if (error)
            *error = m_lastError;
        return false;
    }

    QSqlQuery pragma(m_db);
    pragma.exec(QStringLiteral("PRAGMA foreign_keys = ON"));
    pragma.exec(QStringLiteral("PRAGMA journal_mode = WAL"));
    pragma.exec(QStringLiteral("PRAGMA busy_timeout = 5000"));

    if (!ensureSchema(error))
        return false;

    registerCoverSource(m_playlistId, databasePath());
    return true;
}

void IndependentDatabase::close()
{
    const QString dbPath = databasePath();
    unregisterCoverSource(m_playlistId, dbPath);

    {
        QMutexLocker lock(&m_threadDbLock);
        for (auto it = m_threadDb.begin(); it != m_threadDb.end(); ++it) {
            const QString name = it.value().connectionName();
            if (it.value().isOpen())
                it.value().close();
            it.value() = QSqlDatabase();
            if (!name.isEmpty())
                QSqlDatabase::removeDatabase(name);
        }
        m_threadDb.clear();
    }

    if (m_db.isOpen())
        m_db.close();
    m_db = QSqlDatabase();
    if (!m_connection.isEmpty()) {
        QSqlDatabase::removeDatabase(m_connection);
        m_connection.clear();
    }
}

bool IndependentDatabase::relocate(const QString &newFolder, QString *error)
{
    close();
    m_folder = QDir(newFolder).absolutePath();
    return open(error);
}

QSqlDatabase IndependentDatabase::db() const
{
    if (QThread::currentThread() == thread())
        return m_db;

    const Qt::HANDLE key = QThread::currentThreadId();
    QMutexLocker lock(&m_threadDbLock);
    const auto it = m_threadDb.constFind(key);
    if (it != m_threadDb.constEnd() && it.value().isOpen())
        return it.value();

    const QString name = m_connection + QStringLiteral("_t_%1").arg(quintptr(key), 0, 16);
    QSqlDatabase conn = QSqlDatabase::contains(name)
                            ? QSqlDatabase::database(name)
                            : QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
    conn.setDatabaseName(databasePath());
    if (!conn.open()) {
        qWarning() << "[indepdb] 线程连接打不开:" << conn.lastError().text();
        return conn;
    }

    QSqlQuery pragma(conn);
    pragma.exec(QStringLiteral("PRAGMA foreign_keys = ON"));
    pragma.exec(QStringLiteral("PRAGMA journal_mode = WAL"));
    pragma.exec(QStringLiteral("PRAGMA busy_timeout = 5000"));

    m_threadDb.insert(key, conn);
    return conn;
}

IndependentDatabase::WriteLock::WriteLock(const IndependentDatabase *db)
    : m_owner(db)
{
    if (m_owner)
        m_owner->m_writeLock.lock();
}

IndependentDatabase::WriteLock::~WriteLock()
{
    if (m_owner)
        m_owner->m_writeLock.unlock();
}

bool IndependentDatabase::ensureSchema(QString *error)
{
    QSqlQuery q(db());
    const QStringList stmts = {
        /* 独立歌单的曲目表：没有 content_hash 列，也没有 path 列。
           身份就是 filename，路径在访问时由目录 + 文件名拼出。 */
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS tracks ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " filename TEXT NOT NULL UNIQUE,"
            " available INTEGER NOT NULL DEFAULT 1,"
            " removed INTEGER NOT NULL DEFAULT 0,"
            " container TEXT, codec TEXT,"
            " title TEXT, artist TEXT, album TEXT,"
            " duration_ms INTEGER DEFAULT 0,"
            " sample_rate INTEGER DEFAULT 0,"
            " channels INTEGER DEFAULT 0,"
            " bit_depth INTEGER DEFAULT 0,"
            " file_size INTEGER DEFAULT 0,"
            " added_at INTEGER DEFAULT 0,"
            " extra TEXT)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS cover_cache ("
            " filename TEXT PRIMARY KEY,"
            " full BLOB, mime TEXT, updated_at INTEGER DEFAULT 0)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS lyrics ("
            " track_id INTEGER PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,"
            " format TEXT DEFAULT 'lrc', content TEXT, updated_at INTEGER DEFAULT 0)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS track_loudness ("
            " track_id INTEGER PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,"
            " peak_db REAL, sparsity_db REAL,"
            " lufs_bs1770 REAL, lufs_sparsity REAL,"
            " envelope BLOB, version INTEGER NOT NULL DEFAULT 0,"
            " updated_at INTEGER NOT NULL DEFAULT 0)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS loudness_config ("
            " id INTEGER PRIMARY KEY CHECK (id = 1),"
            " mode INTEGER NOT NULL DEFAULT 0,"
            " fixed_target_db REAL NOT NULL DEFAULT -16,"
            " global_upper_db REAL,"
            " global_delta_db REAL NOT NULL DEFAULT 0,"
            " computed_at INTEGER NOT NULL DEFAULT 0,"
            " updated_at INTEGER NOT NULL DEFAULT 0)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS track_gain_offset ("
            " track_id INTEGER PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,"
            " delta_db REAL NOT NULL DEFAULT 0,"
            " updated_at INTEGER NOT NULL DEFAULT 0)"),
        /* 独立歌单的显示顺序。单独成表，不在 tracks 上加列：
           未写过顺序的库按文件名排列，拖过之后按这里的 position 排。 */
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS track_order ("
            " track_id INTEGER PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,"
            " position INTEGER NOT NULL)"),
        /* 曲目加入音乐库后的关联：独立歌单行 id → 音乐库曲目 id。
           曲目清理时随 tracks 行级联删除。 */
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS library_links ("
            " track_id INTEGER PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,"
            " library_track_id INTEGER NOT NULL)"),
        /* 独立歌单均衡是否跟随全局。独立成表，旧库没有这行时按未配置处理。 */
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS loudness_scope ("
            " id INTEGER PRIMARY KEY CHECK (id = 1),"
            " follow_global INTEGER NOT NULL DEFAULT 1)")
    };

    for (const QString &s : stmts) {
        if (!q.exec(s)) {
            setError(q.lastError().text());
            if (error)
                *error = m_lastError;
            return false;
        }
    }
    return true;
}


QString IndependentDatabase::coverUrlFor(const QString &filename) const
{
    return CoverCache::independentUrl(m_playlistId, filename);
}

TrackRecord IndependentDatabase::readRow(const QSqlQuery &q) const
{
    TrackRecord t;
    t.id = q.value(0).toLongLong();
    const QString filename = q.value(1).toString();
    t.path = QDir(m_folder).filePath(filename);
    t.available = q.value(2).toInt() != 0;
    t.removed = q.value(3).toInt() != 0;
    t.container = q.value(4).toString();
    t.codec = q.value(5).toString();
    t.title = q.value(6).toString();
    t.artist = q.value(7).toString();
    t.album = q.value(8).toString();
    t.durationMs = q.value(9).toLongLong();
    t.sampleRate = q.value(10).toInt();
    t.channels = q.value(11).toInt();
    t.bitDepth = q.value(12).toInt();
    t.fileSize = q.value(13).toLongLong();
    t.addedAt = q.value(14).toLongLong();
    t.extra = QJsonDocument::fromJson(q.value(15).toString().toUtf8()).object();
    t.contentHash.clear();
    t.coverUrl = coverUrlFor(filename);
    const qint64 linked = q.value(16).toLongLong();
    t.libraryId = linked > 0 ? linked : -1;

    /* 已加入音乐库的条目：展示字段取音乐库里的元数据。
       文件本身仍从这个独立歌单的目录读取，音乐库只是元数据的来源。 */
    if (m_library && t.libraryId > 0) {
        const TrackRecord lib = m_library->track(t.libraryId);
        if (lib.id > 0) {
            t.title = lib.title;
            t.artist = lib.artist;
            t.album = lib.album;
            t.durationMs = lib.durationMs;
            t.container = lib.container;
            t.codec = lib.codec;
            t.sampleRate = lib.sampleRate;
            t.channels = lib.channels;
            t.bitDepth = lib.bitDepth;
            t.liked = lib.liked;
            t.coverUrl = lib.contentHash.isEmpty()
                             ? coverUrlFor(filename)
                             : CoverCache::libraryUrl(lib.contentHash);
        } else {
            t.libraryId = -1;   // 关联的音乐库曲目已被删除，退回独立缓存
        }
    }
    return t;
}

QVector<TrackRecord> IndependentDatabase::allRows(bool includeUnavailable) const
{
    QVector<TrackRecord> out;
    QSqlQuery q(db());
    const QString sql = includeUnavailable
                            ? QStringLiteral("SELECT %1 FROM tracks"
                                             " LEFT JOIN track_order o ON o.track_id = tracks.id"
                                             " ORDER BY (o.position IS NULL), o.position,"
                                             " filename COLLATE NOCASE, id")
                                  .arg(QString::fromLatin1(kColumns))
                            : QStringLiteral("SELECT %1 FROM tracks"
                                             " LEFT JOIN track_order o ON o.track_id = tracks.id"
                                             " WHERE available <> 0"
                                             " ORDER BY (o.position IS NULL), o.position,"
                                             " filename COLLATE NOCASE, id")
                                  .arg(QString::fromLatin1(kColumns));
    if (q.exec(sql)) {
        while (q.next())
            out.append(readRow(q));
    }
    return out;
}

TrackRecord IndependentDatabase::track(qint64 id) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT %1 FROM tracks WHERE id = ?").arg(QString::fromLatin1(kColumns)));
    q.addBindValue(id);
    if (q.exec() && q.next())
        return readRow(q);
    return {};
}

TrackRecord IndependentDatabase::trackByFilename(const QString &filename) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT %1 FROM tracks WHERE filename = ?")
                  .arg(QString::fromLatin1(kColumns)));
    q.addBindValue(filename);
    if (q.exec() && q.next())
        return readRow(q);
    return {};
}

int IndependentDatabase::availableCount() const
{
    QSqlQuery q(db());
    if (q.exec(QStringLiteral("SELECT COUNT(*) FROM tracks WHERE available <> 0")) && q.next())
        return q.value(0).toInt();
    return 0;
}

int IndependentDatabase::unavailableCount() const
{
    QSqlQuery q(db());
    if (q.exec(QStringLiteral("SELECT COUNT(*) FROM tracks WHERE available = 0")) && q.next())
        return q.value(0).toInt();
    return 0;
}

bool IndependentDatabase::insertTrack(const TrackRecord &rec, qint64 *newId)
{
    WriteLock writeLock(this);
    const QString filename = QFileInfo(rec.path).fileName();
    if (filename.isEmpty())
        return false;

    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "INSERT INTO tracks (filename, available, removed, container, codec, title, artist, album,"
        " duration_ms, sample_rate, channels, bit_depth, file_size, added_at, extra)"
        " VALUES (?, 1, 0, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    q.addBindValue(filename);
    q.addBindValue(rec.container);
    q.addBindValue(rec.codec);
    q.addBindValue(rec.title);
    q.addBindValue(rec.artist);
    q.addBindValue(rec.album);
    q.addBindValue(rec.durationMs);
    q.addBindValue(rec.sampleRate);
    q.addBindValue(rec.channels);
    q.addBindValue(rec.bitDepth);
    q.addBindValue(rec.fileSize);
    q.addBindValue(rec.addedAt > 0 ? rec.addedAt : QDateTime::currentSecsSinceEpoch());
    q.addBindValue(QString::fromUtf8(rec.extra.isEmpty()
                                        ? QByteArray()
                                        : QJsonDocument(rec.extra).toJson(QJsonDocument::Compact)));
    if (!q.exec()) {
        setError(q.lastError().text());
        return false;
    }
    if (newId)
        *newId = q.lastInsertId().toLongLong();
    emit changed();
    return true;
}

bool IndependentDatabase::updateMetadata(qint64 id, const TrackRecord &rec)
{
    WriteLock writeLock(this);
    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "UPDATE tracks SET container=?, codec=?, title=?, artist=?, album=?,"
        " duration_ms=?, sample_rate=?, channels=?, bit_depth=?, file_size=?, extra=? WHERE id=?"));
    q.addBindValue(rec.container);
    q.addBindValue(rec.codec);
    q.addBindValue(rec.title);
    q.addBindValue(rec.artist);
    q.addBindValue(rec.album);
    q.addBindValue(rec.durationMs);
    q.addBindValue(rec.sampleRate);
    q.addBindValue(rec.channels);
    q.addBindValue(rec.bitDepth);
    q.addBindValue(rec.fileSize);
    q.addBindValue(QString::fromUtf8(rec.extra.isEmpty()
                                        ? QByteArray()
                                        : QJsonDocument(rec.extra).toJson(QJsonDocument::Compact)));
    q.addBindValue(id);
    const bool ok = q.exec();
    if (ok)
        emit changed();
    return ok;
}

qint64 IndependentDatabase::libraryTrackId(qint64 trackId) const
{
    if (trackId <= 0)
        return 0;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT library_track_id FROM library_links WHERE track_id = ?"));
    q.addBindValue(trackId);
    if (q.exec() && q.next())
        return q.value(0).toLongLong();
    return 0;
}

bool IndependentDatabase::setLibraryTrackId(qint64 trackId, qint64 linkedId)
{
    WriteLock writeLock(this);
    if (trackId <= 0)
        return false;
    QSqlQuery q(db());
    if (linkedId <= 0) {
        q.prepare(QStringLiteral("DELETE FROM library_links WHERE track_id = ?"));
        q.addBindValue(trackId);
    } else {
        q.prepare(QStringLiteral(
            "INSERT INTO library_links (track_id, library_track_id) VALUES (?, ?)"
            " ON CONFLICT(track_id) DO UPDATE SET library_track_id = excluded.library_track_id"));
        q.addBindValue(trackId);
        q.addBindValue(linkedId);
    }
    const bool ok = q.exec();
    if (ok)
        emit changed();
    return ok;
}

bool IndependentDatabase::saveTrackOrder(const QVector<qint64> &orderedIds)
{
    WriteLock writeLock(this);
    if (orderedIds.isEmpty())
        return false;
    QSqlDatabase conn = db();
    if (!conn.transaction())
        return false;
    QSqlQuery clear(conn);
    if (!clear.exec(QStringLiteral("DELETE FROM track_order"))) {
        conn.rollback();
        return false;
    }
    QSqlQuery q(conn);
    q.prepare(QStringLiteral("INSERT INTO track_order (track_id, position) VALUES (?, ?)"));
    for (int i = 0; i < orderedIds.size(); ++i) {
        q.addBindValue(orderedIds.at(i));
        q.addBindValue(i);
        if (!q.exec()) {
            setError(q.lastError().text());
            conn.rollback();
            return false;
        }
    }
    return conn.commit();
}

bool IndependentDatabase::setAvailable(qint64 id, bool available)
{
    WriteLock writeLock(this);
    QSqlQuery q(db());
    q.prepare(QStringLiteral("UPDATE tracks SET available = ? WHERE id = ?"));
    q.addBindValue(available ? 1 : 0);
    q.addBindValue(id);
    const bool ok = q.exec() && q.numRowsAffected() > 0;
    if (ok)
        emit changed();
    return ok;
}

bool IndependentDatabase::setRemoved(qint64 id, bool removed)
{
    WriteLock writeLock(this);
    QSqlQuery q(db());
    if (removed) {
        q.prepare(QStringLiteral("UPDATE tracks SET removed = 1, available = 0 WHERE id = ?"));
    } else {
        q.prepare(QStringLiteral("UPDATE tracks SET removed = 0 WHERE id = ?"));
    }
    q.addBindValue(id);
    const bool ok = q.exec() && q.numRowsAffected() > 0;
    if (ok)
        emit changed();
    return ok;
}

int IndependentDatabase::deleteUnavailable()
{
    WriteLock writeLock(this);
    QSqlDatabase conn = db();
    if (!conn.transaction())
        return 0;

    QSqlQuery q(conn);
    q.exec(QStringLiteral("DELETE FROM track_order WHERE track_id IN"
                          " (SELECT id FROM tracks WHERE available = 0)"));
    q.exec(QStringLiteral("DELETE FROM library_links WHERE track_id IN"
                          " (SELECT id FROM tracks WHERE available = 0)"));
    q.exec(QStringLiteral("DELETE FROM cover_cache WHERE filename IN"
                          " (SELECT filename FROM tracks WHERE available = 0)"));
    q.prepare(QStringLiteral("DELETE FROM tracks WHERE available = 0"));
    if (!q.exec()) {
        setError(q.lastError().text());
        conn.rollback();
        return 0;
    }
    const int removed = q.numRowsAffected();
    if (!conn.commit()) {
        conn.rollback();
        return 0;
    }
    if (removed > 0)
        emit changed();
    return removed;
}

bool IndependentDatabase::saveCover(const QString &filename, const QByteArray &full, const QString &mime)
{
    WriteLock writeLock(this);
    if (filename.isEmpty() || full.isEmpty())
        return false;
    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "INSERT INTO cover_cache (filename, full, mime, updated_at) VALUES (?, ?, ?, ?)"
        " ON CONFLICT(filename) DO UPDATE SET full=excluded.full, mime=excluded.mime,"
        " updated_at=excluded.updated_at"));
    q.addBindValue(filename);
    q.addBindValue(full);
    q.addBindValue(mime);
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    const bool ok = q.exec();
    if (ok)
        CoverCache::bumpIndependent(m_playlistId, filename);
    return ok;
}

QByteArray IndependentDatabase::coverFull(const QString &filename) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT full FROM cover_cache WHERE filename = ?"));
    q.addBindValue(filename);
    if (q.exec() && q.next())
        return q.value(0).toByteArray();
    return {};
}

bool IndependentDatabase::hasCover(const QString &filename) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT 1 FROM cover_cache WHERE filename = ? LIMIT 1"));
    q.addBindValue(filename);
    return q.exec() && q.next();
}

bool IndependentDatabase::removeCover(const QString &filename)
{
    WriteLock writeLock(this);
    QSqlQuery q(db());
    q.prepare(QStringLiteral("DELETE FROM cover_cache WHERE filename = ?"));
    q.addBindValue(filename);
    const bool ok = q.exec();
    if (ok)
        CoverCache::bumpIndependent(m_playlistId, filename);
    return ok;
}

bool IndependentDatabase::saveLyrics(qint64 trackId, const QString &format, const QString &content)
{
    WriteLock writeLock(this);
    if (trackId <= 0 || content.isEmpty())
        return false;
    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "INSERT INTO lyrics (track_id, format, content, updated_at) VALUES (?, ?, ?, ?)"
        " ON CONFLICT(track_id) DO UPDATE SET format=excluded.format, content=excluded.content,"
        " updated_at=excluded.updated_at"));
    q.addBindValue(trackId);
    q.addBindValue(format);
    q.addBindValue(content);
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    return q.exec();
}

bool IndependentDatabase::lyricsOf(qint64 trackId, QString *format, QString *content) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT format, content FROM lyrics WHERE track_id = ?"));
    q.addBindValue(trackId);
    if (!q.exec() || !q.next())
        return false;

    if (format)
        *format = q.value(0).toString();
    if (content)
        *content = q.value(1).toString();
    return true;
}

bool IndependentDatabase::hasLyrics(qint64 trackId) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT 1 FROM lyrics WHERE track_id = ?"));
    q.addBindValue(trackId);
    return q.exec() && q.next();
}


/* ---------------------------------------------------------------- 均衡存储 */

LoudnessRecord IndependentDatabase::trackLoudness(qint64 trackId) const
{
    LoudnessRecord out;
    if (trackId <= 0)
        return out;
    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "SELECT peak_db, sparsity_db, lufs_bs1770, lufs_sparsity, envelope, version"
        " FROM track_loudness WHERE track_id = ?"));
    q.addBindValue(trackId);
    if (q.exec() && q.next()) {
        out.peakDb = q.value(0).toDouble();
        out.sparsityDb = q.value(1).toDouble();
        out.lufsBs1770 = q.value(2).toDouble();
        out.lufsSparsity = q.value(3).toDouble();
        out.envelope = q.value(4).toByteArray();
        out.version = q.value(5).toInt();
        out.valid = true;
    }
    return out;
}

bool IndependentDatabase::saveTrackLoudness(qint64 trackId, const LoudnessRecord &rec)
{
    WriteLock writeLock(this);
    if (trackId <= 0 || !rec.valid)
        return false;
    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "INSERT INTO track_loudness (track_id, peak_db, sparsity_db, lufs_bs1770,"
        " lufs_sparsity, envelope, version, updated_at)"
        " VALUES (?,?,?,?,?,?,?,?)"
        " ON CONFLICT(track_id) DO UPDATE SET"
        " peak_db=excluded.peak_db, sparsity_db=excluded.sparsity_db,"
        " lufs_bs1770=excluded.lufs_bs1770, lufs_sparsity=excluded.lufs_sparsity,"
        " envelope=excluded.envelope, version=excluded.version, updated_at=excluded.updated_at"));
    q.addBindValue(trackId);
    q.addBindValue(rec.peakDb);
    q.addBindValue(rec.sparsityDb);
    q.addBindValue(rec.lufsBs1770);
    q.addBindValue(rec.lufsSparsity);
    q.addBindValue(rec.envelope);
    q.addBindValue(rec.version);
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    const bool ok = q.exec();
    if (!ok)
        setError(q.lastError().text());
    return ok;
}

bool IndependentDatabase::dropTrackLoudness(qint64 trackId)
{
    WriteLock writeLock(this);
    if (trackId <= 0)
        return false;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("DELETE FROM track_loudness WHERE track_id = ?"));
    q.addBindValue(trackId);
    return q.exec();
}

LoudnessSettings IndependentDatabase::loudnessSettings() const
{
    LoudnessSettings out;
    QSqlQuery q(db());
    const bool hasConfig = q.exec(QStringLiteral(
                                      "SELECT mode, fixed_target_db, global_upper_db,"
                                      " global_delta_db, computed_at FROM loudness_config WHERE id = 1"))
                           && q.next();
    if (hasConfig) {
        out.mode = LoudnessMode(q.value(0).toInt());
        out.fixedTargetDb = q.value(1).toDouble();
        out.hasUpper = !q.value(2).isNull();
        out.globalUpperDb = q.value(2).toDouble();
        out.globalDeltaDb = q.value(3).toDouble();
        out.computedAt = q.value(4).toLongLong();
    }
    /* 新歌单还没有配置时默认跟随全局；旧库已经存过独立配置但没有范围记录时
       保持原来的独立设置，只有用户主动打开跟随才改。 */
    out.followGlobal = !hasConfig;
    QSqlQuery scope(db());
    if (scope.exec(QStringLiteral("SELECT follow_global FROM loudness_scope WHERE id = 1"))
        && scope.next()) {
        out.followGlobal = scope.value(0).toInt() != 0;
    }
    return out;
}

bool IndependentDatabase::saveLoudnessSettings(const LoudnessSettings &cfg)
{
    WriteLock writeLock(this);
    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "INSERT INTO loudness_config (id, mode, fixed_target_db, global_upper_db,"
        " global_delta_db, computed_at, updated_at) VALUES (1,?,?,?,?,?,?)"
        " ON CONFLICT(id) DO UPDATE SET mode=excluded.mode,"
        " fixed_target_db=excluded.fixed_target_db,"
        " global_upper_db=excluded.global_upper_db,"
        " global_delta_db=excluded.global_delta_db,"
        " computed_at=excluded.computed_at, updated_at=excluded.updated_at"));
    q.addBindValue(int(cfg.mode));
    q.addBindValue(cfg.fixedTargetDb);
    if (cfg.hasUpper)
        q.addBindValue(cfg.globalUpperDb);
    else
        q.addBindValue(QVariant(QMetaType(QMetaType::Double)));
    q.addBindValue(cfg.globalDeltaDb);
    q.addBindValue(cfg.computedAt);
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    const bool ok = q.exec();
    if (!ok)
        setError(q.lastError().text());
    if (ok) {
        QSqlQuery scope(db());
        scope.prepare(QStringLiteral(
            "INSERT INTO loudness_scope (id, follow_global) VALUES (1, ?)"
            " ON CONFLICT(id) DO UPDATE SET follow_global = excluded.follow_global"));
        scope.addBindValue(cfg.followGlobal ? 1 : 0);
        if (!scope.exec())
            setError(scope.lastError().text());
    }
    return ok;
}

QHash<qint64, LoudnessRecord> IndependentDatabase::allTrackLoudness() const
{
    QHash<qint64, LoudnessRecord> out;
    QSqlQuery q(db());
    if (!q.exec(QStringLiteral(
            "SELECT track_id, peak_db, sparsity_db, lufs_bs1770, lufs_sparsity,"
            " envelope, version FROM track_loudness")))
        return out;
    while (q.next()) {
        LoudnessRecord rec;
        rec.peakDb = q.value(1).toDouble();
        rec.sparsityDb = q.value(2).toDouble();
        rec.lufsBs1770 = q.value(3).toDouble();
        rec.lufsSparsity = q.value(4).toDouble();
        rec.envelope = q.value(5).toByteArray();
        rec.version = q.value(6).toInt();
        rec.valid = rec.version == LoudnessAnalyzer::kVersion;
        out.insert(q.value(0).toLongLong(), rec);
    }
    return out;
}

double IndependentDatabase::upperLoudnessBound(bool *ok) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "SELECT MIN(-1.0 - (l.peak_db - l.lufs_sparsity)) FROM track_loudness l"
        " JOIN tracks t ON t.id = l.track_id"
        " WHERE t.available <> 0 AND l.version = ?"
        " AND l.peak_db IS NOT NULL AND l.lufs_sparsity IS NOT NULL"));
    q.addBindValue(LoudnessAnalyzer::kVersion);
    if (!q.exec() || !q.next() || q.value(0).isNull()) {
        if (ok)
            *ok = false;
        return 0.0;
    }
    if (ok)
        *ok = true;
    return q.value(0).toDouble();
}

QHash<qint64, double> IndependentDatabase::gainOffsets() const
{
    QHash<qint64, double> out;
    QSqlQuery q(db());
    if (q.exec(QStringLiteral("SELECT track_id, delta_db FROM track_gain_offset"))) {
        while (q.next()) {
            const double d = q.value(1).toDouble();
            if (qAbs(d) > 0.001)
                out.insert(q.value(0).toLongLong(), d);
        }
    }
    return out;
}

double IndependentDatabase::gainOffset(qint64 trackId) const
{
    if (trackId <= 0)
        return 0.0;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT delta_db FROM track_gain_offset WHERE track_id = ?"));
    q.addBindValue(trackId);
    if (q.exec() && q.next())
        return q.value(0).toDouble();
    return 0.0;
}

bool IndependentDatabase::setGainOffset(qint64 trackId, double deltaDb)
{
    WriteLock writeLock(this);
    if (trackId <= 0)
        return false;
    if (qAbs(deltaDb) < 0.001) {
        QSqlQuery del(db());
        del.prepare(QStringLiteral("DELETE FROM track_gain_offset WHERE track_id = ?"));
        del.addBindValue(trackId);
        return del.exec();
    }
    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "INSERT INTO track_gain_offset (track_id, delta_db, updated_at) VALUES (?,?,?)"
        " ON CONFLICT(track_id) DO UPDATE SET delta_db=excluded.delta_db, updated_at=excluded.updated_at"));
    q.addBindValue(trackId);
    q.addBindValue(deltaDb);
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    const bool ok = q.exec();
    if (!ok)
        setError(q.lastError().text());
    return ok;
}

bool IndependentDatabase::clearGainOffsets(const QVector<qint64> &trackIds)
{
    WriteLock writeLock(this);
    if (trackIds.isEmpty()) {
        QSqlQuery all(db());
        if (!all.exec(QStringLiteral("DELETE FROM track_gain_offset"))) {
            setError(all.lastError().text());
            return false;
        }
        return true;
    }
    QSqlDatabase conn = db();
    if (!conn.transaction())
        return false;
    QSqlQuery q(conn);
    q.prepare(QStringLiteral("DELETE FROM track_gain_offset WHERE track_id = ?"));
    for (qint64 id : trackIds) {
        q.addBindValue(id);
        if (!q.exec()) {
            setError(q.lastError().text());
            conn.rollback();
            return false;
        }
    }
    return conn.commit();
}

QVector<qint64> IndependentDatabase::tracksWithGainOffset() const
{
    QVector<qint64> out;
    QSqlQuery q(db());
    if (q.exec(QStringLiteral("SELECT track_id FROM track_gain_offset"))) {
        while (q.next())
            out.append(q.value(0).toLongLong());
    }
    return out;
}

/* ---------------------------------------------------------------- 播放来源 */

QString IndependentDatabase::originId() const
{
    return QStringLiteral("independent:%1").arg(m_playlistId);
}

void IndependentDatabase::reportPathAttempt(const PlaybackTrack &, const QString &, const QStringList &)
{
    /* 独立歌单没有路径列也没有多路径：目录 + 文件名的唯一位置就是全部。
       这里什么都不必写回。 */
}

PlaybackTrack IndependentDatabase::toPlaybackTrack(const TrackRecord &t)
{
    PlaybackTrack out;
    out.key = QFileInfo(t.path).fileName();
    out.localId = t.id;
    out.title = t.title.isEmpty() ? QFileInfo(t.path).completeBaseName() : t.title;
    out.artist = t.artist;
    out.album = t.album;
    out.container = t.container;
    out.coverUrl = t.coverUrl.isEmpty() ? coverUrlFor(out.key) : t.coverUrl;
    out.durationMs = t.durationMs;
    out.origin = this;
    if (!t.path.isEmpty())
        out.paths << t.path;
    return out;
}

QVector<PlaybackTrack> IndependentDatabase::tracksForKeys(const QStringList &keys)
{
    QVector<PlaybackTrack> out;
    out.reserve(keys.size());
    for (const QString &filename : keys) {
        const TrackRecord t = trackByFilename(filename);
        if (t.id > 0 && t.available)
            out.append(toPlaybackTrack(t));
    }
    return out;
}

QVector<PlaybackTrack> IndependentDatabase::tracksForLocalIds(const QVector<qint64> &ids)
{
    QVector<PlaybackTrack> out;
    out.reserve(ids.size());
    for (qint64 id : ids) {
        const TrackRecord t = track(id);
        if (t.id > 0 && t.available)
            out.append(toPlaybackTrack(t));
    }
    return out;
}

bool IndependentDatabase::repairTrackPath(const PlaybackTrack &, const QString &,
                                          PlaybackTrack *, QString *message)
{
    if (message)
        *message = QStringLiteral("独立歌单按文件名访问文件，不支持为单曲改换文件位置");
    return false;
}
