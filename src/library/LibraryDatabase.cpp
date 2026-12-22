#include "LibraryDatabase.h"
#include "CoverCache.h"

#include <QThread>
#include "audio/LoudnessAnalyzer.h"

#include <QSqlQuery>
#include <QSqlError>
#include <QVariantMap>
#include <QDateTime>
#include <QFileInfo>
#include <QDir>
#include <QJsonDocument>

QVariantMap TrackRecord::toVariantMap() const
{
    QVariantMap m;
    m.insert(QStringLiteral("id"), id);
    m.insert(QStringLiteral("path"), path);
    m.insert(QStringLiteral("coverPath"), coverUrl.isEmpty()
                                              ? CoverCache::libraryUrl(contentHash)
                                              : coverUrl);
    m.insert(QStringLiteral("title"), title.isEmpty() ? QFileInfo(path).fileName() : title);
    m.insert(QStringLiteral("artist"), artist);
    m.insert(QStringLiteral("album"), album);
    m.insert(QStringLiteral("durationMs"), durationMs);
    m.insert(QStringLiteral("duration"), QStringLiteral("%1:%2")
             .arg(durationMs / 60000)
             .arg((durationMs / 1000) % 60, 2, 10, QLatin1Char('0')));
    m.insert(QStringLiteral("codec"), codec);
    m.insert(QStringLiteral("container"), container);
    m.insert(QStringLiteral("sampleRate"), sampleRate);
    m.insert(QStringLiteral("channels"), channels);
    m.insert(QStringLiteral("bitDepth"), bitDepth);
    m.insert(QStringLiteral("libraryId"), libraryId);
    /* 格式相关的扩展数据整块带出去，界面不必了解每种格式的字段 */
    if (!extra.isEmpty())
        m.insert(QStringLiteral("extra"), extra.toVariantMap());
    return m;
}

LibraryDatabase::LibraryDatabase(QObject *parent)
    : QObject(parent)
{
}

LibraryDatabase::~LibraryDatabase()
{
    close();
}

void LibraryDatabase::setError(const QString &e)
{
    m_lastError = e;
}

bool LibraryDatabase::open(const QString &filePath, QString *error)
{
    close();
    m_connection = QStringLiteral("swizu_library");
    m_path = filePath;

    QFileInfo fi(filePath);
    if (!fi.absoluteDir().exists())
        fi.absoluteDir().mkpath(QStringLiteral("."));

    m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connection);
    m_db.setDatabaseName(filePath);
    if (!m_db.open()) {
        setError(m_db.lastError().text());
        if (error)
            *error = m_lastError;
        return false;
    }

    QSqlQuery pragma(db());
    pragma.exec(QStringLiteral("PRAGMA foreign_keys = ON"));
    pragma.exec(QStringLiteral("PRAGMA journal_mode = WAL"));

    if (!ensureSchema(error))
        return false;
    return true;
}

void LibraryDatabase::close()
{
    /* 其余线程的连接先撤，再收主线程那条 */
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

bool LibraryDatabase::backupTo(const QString &destPath, QString *error)
{
    if (destPath.isEmpty()) {
        if (error)
            *error = QStringLiteral("目标路径为空");
        return false;
    }
    QFileInfo destInfo(destPath);
    if (!destInfo.absoluteDir().exists())
        destInfo.absoluteDir().mkpath(QStringLiteral("."));
    /* VACUUM INTO 要求目标文件不存在；覆盖导出时先清掉旧快照。 */
    if (destInfo.exists())
        QFile::remove(destPath);

    QString escaped = QDir::toNativeSeparators(destInfo.absoluteFilePath());
    escaped.replace(QLatin1Char('\''), QStringLiteral("''"));
    QSqlQuery q(db());
    if (!q.exec(QStringLiteral("VACUUM INTO '%1'").arg(escaped))) {
        setError(q.lastError().text());
        if (error)
            *error = m_lastError;
        return false;
    }
    return true;
}

QSqlDatabase LibraryDatabase::db() const
{
    /* 主线程直接用 open() 建的那条 */
    if (QThread::currentThread() == thread())
        return m_db;

    const Qt::HANDLE key = QThread::currentThreadId();

    QMutexLocker lock(&m_threadDbLock);
    const auto it = m_threadDb.constFind(key);
    if (it != m_threadDb.constEnd() && it.value().isOpen())
        return it.value();

    /* 首次在这个线程上访问：开一条自己的连接，连到同一个文件。
       路径模板取自主线程那条，不必再传进来。 */
    const QString name = QStringLiteral("swizu_library_%1").arg(quintptr(key));
    QSqlDatabase conn = QSqlDatabase::contains(name)
                            ? QSqlDatabase::database(name)
                            : QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
    conn.setDatabaseName(m_path);
    if (!conn.open()) {
        qWarning() << "[db] 线程连接打不开:" << conn.lastError().text();
        return conn;
    }

    /* 与主线程一致的会话设置。busy_timeout 是写排队的兜底：
       锁之外的意外撞车不至于立刻失败。 */
    QSqlQuery pragma(conn);
    pragma.exec(QStringLiteral("PRAGMA foreign_keys = ON"));
    pragma.exec(QStringLiteral("PRAGMA journal_mode = WAL"));
    pragma.exec(QStringLiteral("PRAGMA busy_timeout = 5000"));

    m_threadDb.insert(key, conn);
    return conn;
}

LibraryDatabase::WriteLock::WriteLock(const LibraryDatabase *db)
    : m_owner(db)
{
    if (m_owner)
        m_owner->m_writeLock.lock();
}

LibraryDatabase::WriteLock::~WriteLock()
{
    if (m_owner)
        m_owner->m_writeLock.unlock();
}

bool LibraryDatabase::ensureSchema(QString *error)
{
    /* 电平表的结构跟着测量口径走。新库按这套结构建；老库靠下面的补列
       迁移对齐，两条路径的列名必须一致，所以提成常量只写一份。 */
    static const QString kTrackLoudnessDdl = QStringLiteral(
        "CREATE TABLE IF NOT EXISTS track_loudness ("
        " track_id INTEGER PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,"
        " peak_db REAL, sparsity_db REAL,"
        " lufs_bs1770 REAL, lufs_sparsity REAL,"
        " envelope BLOB, version INTEGER NOT NULL DEFAULT 0,"
        " updated_at INTEGER NOT NULL DEFAULT 0)");

    QSqlQuery q(db());
    const QStringList stmts = {
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS tracks ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " path TEXT NOT NULL UNIQUE,"
            " content_hash TEXT NOT NULL UNIQUE,"
            " container TEXT, codec TEXT,"
            " title TEXT, artist TEXT, album TEXT,"
            " duration_ms INTEGER DEFAULT 0,"
            " sample_rate INTEGER DEFAULT 0,"
            " channels INTEGER DEFAULT 0,"
            " bit_depth INTEGER DEFAULT 0,"
            " file_size INTEGER DEFAULT 0,"
            " added_at INTEGER DEFAULT 0,"
            " cover_path TEXT DEFAULT '',"
            " liked INTEGER DEFAULT 0,"
            " extra TEXT,"
            " peak_db REAL, lufs REAL, envelope BLOB, loudness_ver INTEGER DEFAULT 0)"),
        QStringLiteral(
            "CREATE INDEX IF NOT EXISTS idx_tracks_hash ON tracks(content_hash)"),
        /* 同一首音乐的多个存放路径，按 priority 从小到大尝试。

           键是内容哈希：内容才是这首音乐的身份。曲目 id 是库自己给的编号，
           删了再导入就变了；哈希不变，路径记录因此不随重导入失效。

           tracks.path 保留，作为「当前首选路径」的缓存：priority 最小那条
           的副本。这样绝大部分取路径的代码不必改成列表查询。

           path 唯一：同一个文件只属于一首音乐。 */
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS track_paths ("
            " content_hash TEXT NOT NULL,"
            " path TEXT NOT NULL,"
            " priority INTEGER NOT NULL DEFAULT 0,"
            " PRIMARY KEY (content_hash, path))"),
        QStringLiteral(
            "CREATE UNIQUE INDEX IF NOT EXISTS idx_track_paths_path"
            " ON track_paths(path)"),
        /* 每条物理路径自己的音频身份。通常等于所属条目的 content_hash；
           合并进来的不同编码保留自己的哈希与时长。条目身份仍是 tracks.content_hash。 */
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS track_path_identity ("
            " path TEXT PRIMARY KEY, content_hash TEXT NOT NULL, duration_ms INTEGER NOT NULL DEFAULT 0)"),
        QStringLiteral(
            "INSERT OR IGNORE INTO track_path_identity (path, content_hash, duration_ms)"
            " SELECT p.path, p.content_hash, COALESCE(t.duration_ms, 0) FROM track_paths p"
            " LEFT JOIN tracks t ON t.content_hash = p.content_hash"),
        QStringLiteral(
            /* cover_hash 是用户指定的封面图片，存在 cover_cache 里；
               cover_track_id 是「用某首曲目的封面」，两者都为空时
               退回用歌单首曲的封面。 */
            "CREATE TABLE IF NOT EXISTS playlists ("
            " id INTEGER PRIMARY KEY AUTOINCREMENT,"
            " name TEXT NOT NULL,"
            " cover_track_id INTEGER REFERENCES tracks(id) ON DELETE SET NULL,"
            " cover_hash TEXT DEFAULT '',"
            " is_system INTEGER DEFAULT 0,"
            " created_at INTEGER DEFAULT 0)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS cover_cache ("
            " content_hash TEXT PRIMARY KEY,"
            " thumb BLOB, full BLOB, mime TEXT,"
            " updated_at INTEGER DEFAULT 0)"),
        /* 独立歌单登记：存在即独立歌单。曲目不在本库里，
           本表只记它的源目录与最近一次同步后的可用条数（列表展示用）。 */
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS independent_playlists ("
            " playlist_id INTEGER PRIMARY KEY REFERENCES playlists(id) ON DELETE CASCADE,"
            " folder TEXT NOT NULL DEFAULT '',"
            " track_count INTEGER NOT NULL DEFAULT 0)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS playlist_items ("
            " playlist_id INTEGER NOT NULL REFERENCES playlists(id) ON DELETE CASCADE,"
            " track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,"
            " position INTEGER NOT NULL DEFAULT 0,"
            " PRIMARY KEY (playlist_id, track_id))"),
        /* 歌词：按曲目存原文与格式，解析交给上层 */
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS lyrics ("
            " track_id INTEGER PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,"
            " format TEXT DEFAULT 'lrc',"
            " content TEXT,"
            " updated_at INTEGER DEFAULT 0)"),
        /* 曲目电平：一首一条，两种口径各占一列。 */
        kTrackLoudnessDdl,
        /* 全局音量均衡配置，只有一行。增益只由曲目和这份配置决定，
           与音频从哪个歌单、还是从库起播无关。 */
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS loudness_config ("
            " id INTEGER PRIMARY KEY CHECK (id = 1),"
            " mode INTEGER NOT NULL DEFAULT 0,"
            " fixed_target_db REAL NOT NULL DEFAULT -16,"
            " global_upper_db REAL,"
            " global_delta_db REAL NOT NULL DEFAULT 0,"
            " computed_at INTEGER NOT NULL DEFAULT 0,"
            " updated_at INTEGER NOT NULL DEFAULT 0)"),
        /* 逐曲手动偏移：存的是与自动增益的差值，自动部分变了照样成立 */
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS track_gain_offset ("
            " track_id INTEGER PRIMARY KEY REFERENCES tracks(id) ON DELETE CASCADE,"
            " delta_db REAL NOT NULL DEFAULT 0,"
            " updated_at INTEGER NOT NULL DEFAULT 0)")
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

qint64 LibraryDatabase::trackIdByHash(const QString &contentHash, qint64 durationMs) const
{
    if (contentHash.isEmpty())
        return -1;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT id FROM tracks WHERE content_hash = ? AND duration_ms = ?"));
    q.addBindValue(contentHash);
    q.addBindValue(durationMs);
    if (q.exec() && q.next())
        return q.value(0).toLongLong();
    return -1;
}

bool LibraryDatabase::refreshTrack(qint64 id, const TrackRecord &rec)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    /* content_hash 上有 UNIQUE 约束：如果新哈希撞上了另一首，这条 UPDATE
       会直接失败，不会把库写坏。调用方据此判断冲突。 */
    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "UPDATE tracks SET content_hash=?, container=?, codec=?, title=?, artist=?, album=?,"
        " duration_ms=?, sample_rate=?, channels=?, bit_depth=?, file_size=?, extra=?"
        " WHERE id=?"));
    q.addBindValue(rec.contentHash);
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
    if (!ok)
        setError(q.lastError().text());
    return ok;
}

/* ---------------------------------------------------------------- 曲目电平 */

LoudnessRecord LibraryDatabase::trackLoudness(qint64 trackId) const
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

QHash<qint64, LoudnessRecord> LibraryDatabase::trackLoudnessOfPlaylist(qint64 playlistId) const
{
    QHash<qint64, LoudnessRecord> out;
    if (playlistId <= 0)
        return out;

    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "SELECT l.track_id, l.peak_db, l.sparsity_db, l.lufs_bs1770,"
        " l.lufs_sparsity, l.envelope, l.version"
        " FROM track_loudness l JOIN playlist_items p ON p.track_id = l.track_id"
        " WHERE p.playlist_id = ?"));
    q.addBindValue(playlistId);
    if (q.exec()) {
        while (q.next()) {
            LoudnessRecord rec;
            rec.peakDb = q.value(1).toDouble();
            rec.sparsityDb = q.value(2).toDouble();
            rec.lufsBs1770 = q.value(3).toDouble();
            rec.lufsSparsity = q.value(4).toDouble();
            rec.envelope = q.value(5).toByteArray();
            rec.version = q.value(6).toInt();
            rec.valid = true;
            out.insert(q.value(0).toLongLong(), rec);
        }
    }
    return out;
}

bool LibraryDatabase::saveTrackLoudness(qint64 trackId, const LoudnessRecord &rec)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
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
        " envelope=excluded.envelope,"
        " version=excluded.version, updated_at=excluded.updated_at"));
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

bool LibraryDatabase::dropTrackLoudness(qint64 trackId)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    if (trackId <= 0)
        return false;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("DELETE FROM track_loudness WHERE track_id = ?"));
    q.addBindValue(trackId);
    return q.exec();
}

bool LibraryDatabase::renameCover(const QString &oldHash, const QString &newHash)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    if (oldHash.isEmpty() || newHash.isEmpty() || oldHash == newHash)
        return false;
    /* 新哈希下已经有封面就不动，避免主键冲突 */
    if (hasCover(newHash))
        return false;

    QSqlQuery q(db());
    q.prepare(QStringLiteral("UPDATE cover_cache SET content_hash = ? WHERE content_hash = ?"));
    q.addBindValue(newHash);
    q.addBindValue(oldHash);
    return q.exec();
}

qint64 LibraryDatabase::insertTrack(const TrackRecord &rec, QString *error)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "INSERT INTO tracks (path, content_hash, container, codec, title, artist, album,"
        " duration_ms, sample_rate, channels, bit_depth, file_size, added_at, cover_path, extra)"
        " VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)"));
    q.addBindValue(rec.path);
    q.addBindValue(rec.contentHash);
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
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    q.addBindValue(rec.coverPath);
    q.addBindValue(QString::fromUtf8(rec.extra.isEmpty()
                                        ? QByteArray()
                                        : QJsonDocument(rec.extra).toJson(QJsonDocument::Compact)));
    if (!q.exec()) {
        setError(q.lastError().text());
        qWarning() << "[db] 插入曲目失败:" << rec.path << m_lastError;
        if (error)
            *error = m_lastError;
        return -1;
    }
    emit libraryChanged();
    return q.lastInsertId().toLongLong();
}

bool LibraryDatabase::updateTrackMetadata(qint64 id, const TrackRecord &rec)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "UPDATE tracks SET title=?, artist=?, album=?, duration_ms=?,"
        " sample_rate=?, channels=?, bit_depth=?, extra=? WHERE id=?"));
    q.addBindValue(rec.title);
    q.addBindValue(rec.artist);
    q.addBindValue(rec.album);
    q.addBindValue(rec.durationMs);
    q.addBindValue(rec.sampleRate);
    q.addBindValue(rec.channels);
    q.addBindValue(rec.bitDepth);
    q.addBindValue(QString::fromUtf8(rec.extra.isEmpty()
                                        ? QByteArray()
                                        : QJsonDocument(rec.extra).toJson(QJsonDocument::Compact)));
    q.addBindValue(id);
    const bool ok = q.exec();
    if (ok)
        emit libraryChanged();
    return ok;
}

bool LibraryDatabase::applyImportedMetadata(qint64 id, const TrackRecord &rec,
                                            const QByteArray &cover, const QString &coverMime,
                                            const QString &lyricsFormat, const QString &lyrics)
{
    WriteLock writeLock(this);
    QSqlDatabase conn = db();
    const TrackRecord existing = track(id);
    if (existing.id <= 0 || existing.contentHash.isEmpty() || !conn.transaction())
        return false;

    QSqlQuery q(conn);
    q.prepare(QStringLiteral(
        "UPDATE tracks SET container=?, codec=?, title=?, artist=?, album=?,"
        " duration_ms=?, sample_rate=?, channels=?, bit_depth=?, extra=?, cover_path=? WHERE id=?"));
    q.addBindValue(rec.container);
    q.addBindValue(rec.codec);
    q.addBindValue(rec.title);
    q.addBindValue(rec.artist);
    q.addBindValue(rec.album);
    q.addBindValue(rec.durationMs);
    q.addBindValue(rec.sampleRate);
    q.addBindValue(rec.channels);
    q.addBindValue(rec.bitDepth);
    q.addBindValue(QString::fromUtf8(rec.extra.isEmpty()
                                        ? QByteArray()
                                        : QJsonDocument(rec.extra).toJson(QJsonDocument::Compact)));
    q.addBindValue(rec.coverPath);
    q.addBindValue(id);
    if (!q.exec()) {
        setError(q.lastError().text());
        conn.rollback();
        return false;
    }

    QSqlQuery coverQ(conn);
    if (cover.isEmpty()) {
        coverQ.prepare(QStringLiteral("DELETE FROM cover_cache WHERE content_hash = ?"));
        coverQ.addBindValue(existing.contentHash);
    } else {
        coverQ.prepare(QStringLiteral(
            "INSERT INTO cover_cache (content_hash, thumb, full, mime, updated_at) VALUES (?,?,?,?,?)"
            " ON CONFLICT(content_hash) DO UPDATE SET thumb=excluded.thumb, full=excluded.full,"
            " mime=excluded.mime, updated_at=excluded.updated_at"));
        coverQ.addBindValue(existing.contentHash);
        coverQ.addBindValue(QByteArray());
        coverQ.addBindValue(cover);
        coverQ.addBindValue(coverMime);
        coverQ.addBindValue(QDateTime::currentSecsSinceEpoch());
    }
    if (!coverQ.exec()) {
        setError(coverQ.lastError().text());
        conn.rollback();
        return false;
    }

    QSqlQuery lyricsQ(conn);
    if (lyrics.isEmpty()) {
        lyricsQ.prepare(QStringLiteral("DELETE FROM lyrics WHERE track_id = ?"));
        lyricsQ.addBindValue(id);
    } else {
        lyricsQ.prepare(QStringLiteral(
            "INSERT INTO lyrics (track_id, format, content, updated_at) VALUES (?,?,?,?)"
            " ON CONFLICT(track_id) DO UPDATE SET format=excluded.format,"
            " content=excluded.content, updated_at=excluded.updated_at"));
        lyricsQ.addBindValue(id);
        lyricsQ.addBindValue(lyricsFormat.isEmpty() ? QStringLiteral("lrc") : lyricsFormat);
        lyricsQ.addBindValue(lyrics);
        lyricsQ.addBindValue(QDateTime::currentSecsSinceEpoch());
    }
    if (!lyricsQ.exec()) {
        setError(lyricsQ.lastError().text());
        conn.rollback();
        return false;
    }

    if (!conn.commit()) {
        conn.rollback();
        return false;
    }
    CoverCache::bumpLibrary(existing.contentHash);
    emit libraryChanged();
    return true;
}

static TrackRecord readTrackRow(const QSqlQuery &q)
{
    TrackRecord t;
    t.id = q.value(0).toLongLong();
    t.path = q.value(1).toString();
    t.contentHash = q.value(2).toString();
    t.container = q.value(3).toString();
    t.codec = q.value(4).toString();
    t.title = q.value(5).toString();
    t.artist = q.value(6).toString();
    t.album = q.value(7).toString();
    t.durationMs = q.value(8).toLongLong();
    t.sampleRate = q.value(9).toInt();
    t.channels = q.value(10).toInt();
    t.bitDepth = q.value(11).toInt();
    t.fileSize = q.value(12).toLongLong();
    t.addedAt = q.value(13).toLongLong();
    t.coverPath = q.value(14).toString();
    t.liked = q.value(15).toInt() != 0;
    t.extra = QJsonDocument::fromJson(q.value(16).toString().toUtf8()).object();
    return t;
}

static const char *kTrackColumns =
    "id, path, content_hash, container, codec, title, artist, album,"
    " duration_ms, sample_rate, channels, bit_depth, file_size, added_at, cover_path, liked, extra";

TrackRecord LibraryDatabase::trackByPath(const QString &path) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT %1 FROM tracks WHERE path = ?").arg(QString::fromLatin1(kTrackColumns)));
    q.addBindValue(path);
    if (q.exec() && q.next())
        return readTrackRow(q);
    return {};
}

TrackRecord LibraryDatabase::trackByHash(const QString &contentHash) const
{
    if (contentHash.isEmpty())
        return {};

    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT %1 FROM tracks WHERE content_hash = ?")
                  .arg(QString::fromLatin1(kTrackColumns)));
    q.addBindValue(contentHash);
    if (q.exec() && q.next())
        return readTrackRow(q);
    return {};
}

QVector<TrackRecord> LibraryDatabase::allTracks() const
{
    QVector<TrackRecord> out;
    QSqlQuery q(db());
    if (q.exec(QStringLiteral("SELECT %1 FROM tracks ORDER BY artist, album, title")
                   .arg(QString::fromLatin1(kTrackColumns)))) {
        while (q.next())
            out.append(readTrackRow(q));
    }
    return out;
}

TrackRecord LibraryDatabase::track(qint64 id) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT %1 FROM tracks WHERE id = ?").arg(QString::fromLatin1(kTrackColumns)));
    q.addBindValue(id);
    if (q.exec() && q.next())
        return readTrackRow(q);
    return {};
}

qint64 LibraryDatabase::createPlaylist(const QString &name, const QString &coverHash,
                                       const QByteArray &coverData, const QString &coverMime,
                                       QString *error)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    /* 先落封面再建记录：反过来的话，歌单会有一小段时间指向还取不到的图。
       存失败不当致命错误——封面是装饰，名字才是用户真正要的东西。 */
    if (!coverHash.isEmpty() && !coverData.isEmpty())
        saveCover(coverHash, coverData, coverMime);

    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "INSERT INTO playlists (name, cover_hash, created_at) VALUES (?, ?, ?)"));
    q.addBindValue(name);
    q.addBindValue(coverHash);
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    if (!q.exec()) {
        setError(q.lastError().text());
        if (error)
            *error = m_lastError;
        return -1;
    }
    emit playlistsChanged();
    return q.lastInsertId().toLongLong();
}

qint64 LibraryDatabase::ensureLikedPlaylist()
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    QSqlQuery find(db());
    if (find.exec(QStringLiteral("SELECT id FROM playlists WHERE is_system = 1 LIMIT 1")) && find.next())
        return find.value(0).toLongLong();

    QSqlQuery create(db());
    create.prepare(QStringLiteral("INSERT INTO playlists (name, is_system, created_at) VALUES (?, 1, ?)"));
    create.addBindValue(QStringLiteral("我喜欢的音乐"));
    create.addBindValue(QDateTime::currentSecsSinceEpoch());
    if (create.exec())
        return create.lastInsertId().toLongLong();
    return -1;
}

bool LibraryDatabase::updatePlaylist(qint64 id, const QString &name, CoverAction coverAction,
                                     const QString &coverHash, const QByteArray &coverData,
                                     const QString &coverMime)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    if (name.trimmed().isEmpty())
        return false;

    QSqlQuery check(db());
    check.prepare(QStringLiteral("SELECT is_system FROM playlists WHERE id = ?"));
    check.addBindValue(id);
    if (check.exec() && check.next() && check.value(0).toInt() != 0)
        return false;   // 系统歌单不可改名

    /* 新封面先落盘。若后面 UPDATE 失败，多出来的那张图只是没被引用，
       不影响任何已有数据——比反过来让歌单指向取不到的图要好。 */
    if (coverAction == CoverAction::Set && !coverHash.isEmpty() && !coverData.isEmpty())
        saveCover(coverHash, coverData, coverMime);

    QSqlQuery q(db());
    switch (coverAction) {
    case CoverAction::Set:
        q.prepare(QStringLiteral("UPDATE playlists SET name = ?, cover_hash = ? WHERE id = ?"));
        q.addBindValue(name.trimmed());
        q.addBindValue(coverHash);
        q.addBindValue(id);
        break;
    case CoverAction::Default:
        q.prepare(QStringLiteral("UPDATE playlists SET name = ?, cover_hash = '' WHERE id = ?"));
        q.addBindValue(name.trimmed());
        q.addBindValue(id);
        break;
    case CoverAction::Keep:
        q.prepare(QStringLiteral("UPDATE playlists SET name = ? WHERE id = ?"));
        q.addBindValue(name.trimmed());
        q.addBindValue(id);
        break;
    }
    const bool ok = q.exec();
    if (ok)
        emit playlistsChanged();
    return ok;
}

bool LibraryDatabase::removePlaylist(qint64 id)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    /* 系统歌单受保护 */
    QSqlQuery check(db());
    check.prepare(QStringLiteral("SELECT is_system FROM playlists WHERE id = ?"));
    check.addBindValue(id);
    if (check.exec() && check.next() && check.value(0).toInt() != 0)
        return false;

    QSqlQuery q(db());
    q.prepare(QStringLiteral("DELETE FROM playlists WHERE id = ?"));
    q.addBindValue(id);
    const bool ok = q.exec();
    if (ok)
        emit playlistsChanged();
    return ok;
}

QVector<PlaylistRecord> LibraryDatabase::playlists() const
{
    QVector<PlaylistRecord> out;
    QSqlQuery q(db());
    if (q.exec(QStringLiteral(
            /* 封面三级回退：用户指定的图片 → 指定的曲目 → 歌单首曲 */
            "SELECT p.id, p.name,"
            " COALESCE(p.cover_track_id, (SELECT pi.track_id FROM playlist_items pi"
            "   WHERE pi.playlist_id = p.id ORDER BY pi.position LIMIT 1), -1),"
            " CASE WHEN ip.playlist_id IS NOT NULL THEN ip.track_count"
            "   ELSE (SELECT COUNT(*) FROM playlist_items pi WHERE pi.playlist_id = p.id) END,"
            " CASE WHEN p.cover_hash IS NOT NULL AND p.cover_hash <> '' THEN p.cover_hash"
            " ELSE COALESCE((SELECT t.content_hash FROM tracks t WHERE t.id = p.cover_track_id),"
            "   (SELECT t2.content_hash FROM playlist_items pi2 JOIN tracks t2 ON t2.id = pi2.track_id"
            "     WHERE pi2.playlist_id = p.id ORDER BY pi2.position LIMIT 1), '') END,"
            " p.is_system, p.created_at,"
            " CASE WHEN ip.playlist_id IS NOT NULL THEN 1 ELSE 0 END,"
            " COALESCE(ip.folder, '')"
            " FROM playlists p LEFT JOIN independent_playlists ip ON ip.playlist_id = p.id"
            " ORDER BY p.is_system DESC, p.id"))) {
        while (q.next()) {
            PlaylistRecord p;
            p.id = q.value(0).toLongLong();
            p.name = q.value(1).toString();
            p.coverTrackId = q.value(2).toLongLong();
            p.trackCount = q.value(3).toInt();
            p.coverHash = q.value(4).toString();
            p.isSystem = q.value(5).toInt() != 0;
            p.createdAt = q.value(6).toLongLong();
            p.independent = q.value(7).toInt() != 0;
            p.folder = q.value(8).toString();
            out.append(p);
        }
    }
    return out;
}

PlaylistRecord LibraryDatabase::playlist(qint64 id) const
{
    const auto list = playlists();
    for (const auto &p : list) {
        if (p.id == id)
            return p;
    }
    return {};
}

bool LibraryDatabase::reorderPlaylistItems(qint64 playlistId, const QVector<qint64> &orderedIds)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    if (playlistId <= 0 || orderedIds.isEmpty())
        return false;

    db().transaction();
    QSqlQuery upd(db());
    upd.prepare(QStringLiteral(
        "UPDATE playlist_items SET position = ? WHERE playlist_id = ? AND track_id = ?"));
    for (int i = 0; i < orderedIds.size(); ++i) {
        upd.addBindValue(i);
        upd.addBindValue(playlistId);
        upd.addBindValue(orderedIds.at(i));
        if (!upd.exec()) {
            setError(upd.lastError().text());
            db().rollback();
            return false;
        }
    }
    return db().commit();
}

bool LibraryDatabase::addTrackToPlaylist(qint64 playlistId, qint64 trackId)
{
    QSqlQuery pos(db());
    pos.prepare(QStringLiteral(
        "SELECT COALESCE(MAX(position), -1) + 1 FROM playlist_items WHERE playlist_id = ?"));
    pos.addBindValue(playlistId);
    int position = 0;
    if (pos.exec() && pos.next())
        position = pos.value(0).toInt();

    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "INSERT OR IGNORE INTO playlist_items (playlist_id, track_id, position) VALUES (?,?,?)"));
    q.addBindValue(playlistId);
    q.addBindValue(trackId);
    q.addBindValue(position);
    const bool ok = q.exec();
    if (ok)
        emit playlistsChanged();
    return ok;
}

bool LibraryDatabase::isTrackInPlaylist(qint64 playlistId, qint64 trackId) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT 1 FROM playlist_items WHERE playlist_id = ? AND track_id = ? LIMIT 1"));
    q.addBindValue(playlistId);
    q.addBindValue(trackId);
    return q.exec() && q.next();
}

bool LibraryDatabase::removeTrackFromPlaylist(qint64 playlistId, qint64 trackId)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    QSqlQuery q(db());
    q.prepare(QStringLiteral("DELETE FROM playlist_items WHERE playlist_id = ? AND track_id = ?"));
    q.addBindValue(playlistId);
    q.addBindValue(trackId);
    const bool ok = q.exec();
    if (ok)
        emit playlistsChanged();
    return ok;
}

QVector<TrackRecord> LibraryDatabase::playlistTracks(qint64 playlistId) const
{
    QVector<TrackRecord> out;
    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "SELECT t.id, t.path, t.content_hash, t.container, t.codec, t.title, t.artist, t.album,"
        " t.duration_ms, t.sample_rate, t.channels, t.bit_depth, t.file_size, t.added_at, t.cover_path, t.liked,"
        " t.extra"
        " FROM playlist_items pi JOIN tracks t ON t.id = pi.track_id"
        " WHERE pi.playlist_id = ? ORDER BY pi.position"));
    q.addBindValue(playlistId);
    if (q.exec()) {
        while (q.next())
            out.append(readTrackRow(q));
    }
    return out;
}

bool LibraryDatabase::saveCover(const QString &contentHash, const QByteArray &full, const QString &mime)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    if (contentHash.isEmpty() || full.isEmpty())
        return false;

    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "INSERT INTO cover_cache (content_hash, thumb, full, mime, updated_at)"
        " VALUES (?,?,?,?,?)"
        " ON CONFLICT(content_hash) DO UPDATE SET"
        "  thumb = excluded.thumb, full = excluded.full,"
        "  mime = excluded.mime, updated_at = excluded.updated_at"));
    q.addBindValue(contentHash);
    q.addBindValue(QByteArray());
    q.addBindValue(full);
    q.addBindValue(mime);
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    const bool ok = q.exec();
    if (ok)
        CoverCache::bumpLibrary(contentHash);
    return ok;
}

QByteArray LibraryDatabase::coverFull(const QString &contentHash) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT full FROM cover_cache WHERE content_hash = ?"));
    q.addBindValue(contentHash);
    if (q.exec() && q.next())
        return q.value(0).toByteArray();
    return {};
}

bool LibraryDatabase::hasCover(const QString &contentHash) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT 1 FROM cover_cache WHERE content_hash = ? LIMIT 1"));
    q.addBindValue(contentHash);
    return q.exec() && q.next();
}

bool LibraryDatabase::removeTrack(qint64 id)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    QSqlQuery q(db());
    q.prepare(QStringLiteral("DELETE FROM tracks WHERE id = ?"));
    q.addBindValue(id);
    const bool ok = q.exec();
    if (ok)
        emit libraryChanged();
    return ok;
}

/* ---------------------------------------------------------------- 音量均衡 */

LoudnessSettings LibraryDatabase::loudnessSettings() const
{
    LoudnessSettings out;

    QSqlQuery q(db());
    if (q.exec(QStringLiteral("SELECT mode, fixed_target_db, global_upper_db,"
                              " global_delta_db, computed_at FROM loudness_config WHERE id = 1"))
        && q.next()) {
        out.mode = LoudnessMode(q.value(0).toInt());
        out.fixedTargetDb = q.value(1).toDouble();
        out.hasUpper = !q.value(2).isNull();
        out.globalUpperDb = q.value(2).toDouble();
        out.globalDeltaDb = q.value(3).toDouble();
        out.computedAt = q.value(4).toLongLong();
    }
    return out;
}

bool LibraryDatabase::saveLoudnessSettings(const LoudnessSettings &cfg)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "INSERT INTO loudness_config (id, mode, fixed_target_db, global_upper_db,"
        " global_delta_db, computed_at, updated_at) VALUES (1,?,?,?,?,?,?)"
        " ON CONFLICT(id) DO UPDATE SET mode=excluded.mode,"
        " fixed_target_db=excluded.fixed_target_db,"
        " global_upper_db=excluded.global_upper_db,"
        " global_delta_db=excluded.global_delta_db,"
        " computed_at=excluded.computed_at,"
        " updated_at=excluded.updated_at"));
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
    return ok;
}

QHash<qint64, LoudnessRecord> LibraryDatabase::allTrackLoudness() const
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

double LibraryDatabase::upperLoudnessBound(bool *ok) const
{
    /* 上限定义：把每首都拉到同一响度时，最尖那首刚好不碰 -1 dBFS 的那个目标。
       等价于 min over 曲目( -1.0 - (peak - lufs) )。 */
    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "SELECT MIN(-1.0 - (peak_db - lufs_sparsity)) FROM track_loudness"
        " WHERE version = ? AND peak_db IS NOT NULL AND lufs_sparsity IS NOT NULL"));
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

QHash<qint64, double> LibraryDatabase::gainOffsets() const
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

double LibraryDatabase::gainOffset(qint64 trackId) const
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

bool LibraryDatabase::setGainOffset(qint64 trackId, double deltaDb)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    if (trackId <= 0)
        return false;

    /* 归零就删行：库里只留真正调过的，筛选与统计才不会掺水 */
    if (qAbs(deltaDb) < 0.001) {
        QSqlQuery del(db());
        del.prepare(QStringLiteral("DELETE FROM track_gain_offset WHERE track_id = ?"));
        del.addBindValue(trackId);
        return del.exec();
    }

    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "INSERT INTO track_gain_offset (track_id, delta_db, updated_at) VALUES (?,?,?)"
        " ON CONFLICT(track_id) DO UPDATE SET delta_db=excluded.delta_db,"
        " updated_at=excluded.updated_at"));
    q.addBindValue(trackId);
    q.addBindValue(deltaDb);
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    const bool ok = q.exec();
    if (!ok)
        setError(q.lastError().text());
    return ok;
}

bool LibraryDatabase::clearGainOffsets(const QVector<qint64> &trackIds)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    /* 空参数视为全部清空 */
    if (trackIds.isEmpty()) {
        QSqlQuery all(db());
        if (!all.exec(QStringLiteral("DELETE FROM track_gain_offset"))) {
            setError(all.lastError().text());
            return false;
        }
        return true;
    }

    db().transaction();
    QSqlQuery q(db());
    q.prepare(QStringLiteral("DELETE FROM track_gain_offset WHERE track_id = ?"));
    for (qint64 id : trackIds) {
        q.addBindValue(id);
        if (!q.exec()) {
            setError(q.lastError().text());
            db().rollback();
            return false;
        }
    }
    return db().commit();
}

QVector<qint64> LibraryDatabase::tracksWithGainOffset() const
{
    QVector<qint64> out;
    QSqlQuery q(db());
    if (q.exec(QStringLiteral("SELECT track_id FROM track_gain_offset"))) {
        while (q.next())
            out.append(q.value(0).toLongLong());
    }
    return out;
}

bool LibraryDatabase::removeCover(const QString &contentHash)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    if (contentHash.isEmpty())
        return false;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("DELETE FROM cover_cache WHERE content_hash = ?"));
    q.addBindValue(contentHash);
    const bool ok = q.exec();
    if (ok)
        CoverCache::bumpLibrary(contentHash);
    return ok;
}

bool LibraryDatabase::setLiked(qint64 id, bool liked)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    QSqlQuery q(db());
    q.prepare(QStringLiteral("UPDATE tracks SET liked = ? WHERE id = ?"));
    q.addBindValue(liked ? 1 : 0);
    q.addBindValue(id);
    const bool ok = q.exec();
    if (ok)
        emit libraryChanged();
    return ok;
}

/* ---------------------------------------------------------------- 多路径 */

bool LibraryDatabase::addTrackPath(const QString &contentHash, const QString &path)
{
    return addTrackPathAs(contentHash, path, contentHash, 0);
}

QString LibraryDatabase::pathContentHash(const QString &path) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT content_hash FROM track_path_identity WHERE path = ?"));
    q.addBindValue(path);
    if (q.exec() && q.next())
        return q.value(0).toString();
    return {};
}

qint64 LibraryDatabase::trackIdByPathIdentity(const QString &pathHash, qint64 durationMs) const
{
    if (pathHash.isEmpty())
        return -1;
    QSqlQuery q(db());
    if (durationMs > 0) {
        q.prepare(QStringLiteral(
            "SELECT t.id FROM track_path_identity i"
            " JOIN track_paths p ON p.path = i.path"
            " JOIN tracks t ON t.content_hash = p.content_hash"
            " WHERE i.content_hash = ? AND (i.duration_ms = ? OR i.duration_ms = 0) LIMIT 1"));
        q.addBindValue(pathHash);
        q.addBindValue(durationMs);
    } else {
        q.prepare(QStringLiteral(
            "SELECT t.id FROM track_path_identity i"
            " JOIN track_paths p ON p.path = i.path"
            " JOIN tracks t ON t.content_hash = p.content_hash"
            " WHERE i.content_hash = ? LIMIT 1"));
        q.addBindValue(pathHash);
    }
    if (q.exec() && q.next())
        return q.value(0).toLongLong();
    return -1;
}

bool LibraryDatabase::addTrackPathAs(const QString &contentHash, const QString &path,
                                     const QString &pathHash, qint64 durationMs)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    if (contentHash.isEmpty() || path.isEmpty())
        return false;

    /* 同一条路径可能已经被别的身份占着。内容哈希相同就说明是同一首，
       不同则说明库里存了互相矛盾的记录，两种都不该再插一遍。 */
    QSqlQuery exists(db());
    exists.prepare(QStringLiteral("SELECT content_hash FROM track_paths WHERE path = ? LIMIT 1"));
    exists.addBindValue(path);
    if (exists.exec() && exists.next())
        return false;

    /* 旧记录的 tracks.path 可能还没进路径表。先把当前首选补登记，
       否则一旦加入第二条路径，原来的位置就从候选里消失了。 */
    QString primary;
    {
        QSqlQuery p(db());
        p.prepare(QStringLiteral("SELECT path FROM tracks WHERE content_hash = ? AND path <> '' LIMIT 1"));
        p.addBindValue(contentHash);
        if (p.exec() && p.next())
            primary = p.value(0).toString();
    }
    if (!primary.isEmpty() && primary != path) {
        QSqlQuery has(db());
        has.prepare(QStringLiteral("SELECT 1 FROM track_paths WHERE content_hash = ? AND path = ? LIMIT 1"));
        has.addBindValue(contentHash);
        has.addBindValue(primary);
        if (has.exec() && !has.next()) {
            QSqlQuery insPrimary(db());
            insPrimary.prepare(QStringLiteral(
                "INSERT OR IGNORE INTO track_paths (content_hash, path, priority) VALUES (?, ?, -1)"));
            insPrimary.addBindValue(contentHash);
            insPrimary.addBindValue(primary);
            insPrimary.exec();
            QSqlQuery idPrimary(db());
            idPrimary.prepare(QStringLiteral(
                "INSERT OR IGNORE INTO track_path_identity (path, content_hash, duration_ms) VALUES (?, ?, ?)"));
            idPrimary.addBindValue(primary);
            idPrimary.addBindValue(contentHash);
            idPrimary.addBindValue(0);
            idPrimary.exec();
        }
    }

    QSqlQuery maxQ(db());
    maxQ.prepare(QStringLiteral(
        "SELECT COALESCE(MAX(priority), -1) + 1 FROM track_paths WHERE content_hash = ?"));
    maxQ.addBindValue(contentHash);
    const int priority = (maxQ.exec() && maxQ.next()) ? maxQ.value(0).toInt() : 0;

    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "INSERT OR IGNORE INTO track_paths (content_hash, path, priority) VALUES (?,?,?)"));
    q.addBindValue(contentHash);
    q.addBindValue(path);
    q.addBindValue(priority);
    if (!q.exec())
        return false;

    QSqlQuery ident(db());
    ident.prepare(QStringLiteral(
        "INSERT INTO track_path_identity (path, content_hash, duration_ms) VALUES (?, ?, ?)"
        " ON CONFLICT(path) DO UPDATE SET content_hash=excluded.content_hash, duration_ms=excluded.duration_ms"));
    ident.addBindValue(path);
    ident.addBindValue(pathHash.isEmpty() ? contentHash : pathHash);
    ident.addBindValue(durationMs);
    if (!ident.exec())
        return false;

    emit libraryChanged();
    return true;
}

QStringList LibraryDatabase::trackPaths(const QString &contentHash) const
{
    QStringList out;
    if (contentHash.isEmpty())
        return out;

    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "SELECT path FROM track_paths WHERE content_hash = ? ORDER BY priority, rowid"));
    q.addBindValue(contentHash);
    if (q.exec()) {
        while (q.next())
            out << q.value(0).toString();
    }

    /* 表里没有就退回 tracks.path。这条记录迟早会被补上（导入时约定要写），
       但在那之前不能让这首播不了。 */
    if (out.isEmpty()) {
        QSqlQuery legacy(db());
        legacy.prepare(QStringLiteral(
            "SELECT path FROM tracks WHERE content_hash = ? AND path <> '' LIMIT 1"));
        legacy.addBindValue(contentHash);
        if (legacy.exec() && legacy.next()) {
            const QString fallback = legacy.value(0).toString();
            if (!fallback.isEmpty())
                out << fallback;
        }
    }

    return out;
}

bool LibraryDatabase::reorderTrackPaths(const QString &contentHash, const QString &okPath,
                                        const QStringList &failed)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    if (contentHash.isEmpty())
        return false;

    QStringList paths = trackPaths(contentHash);
    if (paths.isEmpty())
        return false;

    /* 三段重排，一次写库：
         1. 这次打开成功的那个，提到最前
         2. 其余的按原相对顺序跟着
         3. 这次确认打不开的，整段挪到末尾
       分两次写会留下「首选已换、失效的还没挪走」的中间态。 */
    QStringList head;
    QStringList alive;
    QStringList dead;

    for (const QString &p : paths) {
        if (p == okPath)
            head << p;
        else if (failed.contains(p))
            dead << p;
        else
            alive << p;
    }

    const QStringList ordered = head + alive + dead;
    if (ordered == paths)
        return true;   // 已经是这个顺序，不必写库

    db().transaction();
    QSqlQuery upd(db());
    upd.prepare(QStringLiteral(
        "UPDATE track_paths SET priority = ? WHERE content_hash = ? AND path = ?"));
    for (int i = 0; i < ordered.size(); ++i) {
        upd.addBindValue(i);
        upd.addBindValue(contentHash);
        upd.addBindValue(ordered.at(i));
        upd.exec();
    }

    /* tracks.path 始终等于首选路径，让所有读路径的地方看到同一个答案。
       一个都没打开成功时 okPath 为空，首选不动——没有更好的选择。 */
    if (!okPath.isEmpty()) {
        QSqlQuery sync(db());
        sync.prepare(QStringLiteral("UPDATE tracks SET path = ? WHERE content_hash = ?"));
        sync.addBindValue(okPath);
        sync.addBindValue(contentHash);
        sync.exec();
    }

    return db().commit();
}

/* ---------------------------------------------------------------- 歌词 */

bool LibraryDatabase::saveLyrics(qint64 trackId, const QString &format, const QString &content)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    if (trackId <= 0 || content.isEmpty())
        return false;

    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "INSERT INTO lyrics (track_id, format, content, updated_at) VALUES (?,?,?,?)"
        " ON CONFLICT(track_id) DO UPDATE SET"
        " format=excluded.format, content=excluded.content, updated_at=excluded.updated_at"));
    q.addBindValue(trackId);
    q.addBindValue(format);
    q.addBindValue(content);
    q.addBindValue(QDateTime::currentSecsSinceEpoch());

    if (!q.exec()) {
        setError(q.lastError().text());
        return false;
    }
    return true;
}

bool LibraryDatabase::lyricsOf(qint64 trackId, QString *format, QString *content) const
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

bool LibraryDatabase::hasLyrics(qint64 trackId) const
{
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT 1 FROM lyrics WHERE track_id = ?"));
    q.addBindValue(trackId);
    return q.exec() && q.next();
}

bool LibraryDatabase::removeLyrics(qint64 trackId)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    QSqlQuery q(db());
    q.prepare(QStringLiteral("DELETE FROM lyrics WHERE track_id = ?"));
    q.addBindValue(trackId);
    return q.exec();
}

/* ---------------------------------------------------------------- 独立歌单登记 */

bool LibraryDatabase::markPlaylistIndependent(qint64 playlistId, const QString &folder)
{
    WriteLock writeLock(this);
    if (playlistId <= 0)
        return false;

    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "INSERT INTO independent_playlists (playlist_id, folder, track_count) VALUES (?, ?, 0)"
        " ON CONFLICT(playlist_id) DO UPDATE SET folder = excluded.folder"));
    q.addBindValue(playlistId);
    q.addBindValue(folder);
    const bool ok = q.exec();
    if (ok)
        emit playlistsChanged();
    return ok;
}

bool LibraryDatabase::updateIndependentFolder(qint64 playlistId, const QString &folder)
{
    WriteLock writeLock(this);
    QSqlQuery q(db());
    q.prepare(QStringLiteral("UPDATE independent_playlists SET folder = ? WHERE playlist_id = ?"));
    q.addBindValue(folder);
    q.addBindValue(playlistId);
    const bool ok = q.exec() && q.numRowsAffected() > 0;
    if (ok)
        emit playlistsChanged();
    return ok;
}

bool LibraryDatabase::setIndependentTrackCount(qint64 playlistId, int count)
{
    WriteLock writeLock(this);
    QSqlQuery q(db());
    q.prepare(QStringLiteral("UPDATE independent_playlists SET track_count = ? WHERE playlist_id = ?"));
    q.addBindValue(qMax(0, count));
    q.addBindValue(playlistId);
    return q.exec();
}

bool LibraryDatabase::convertPlaylistToRegular(qint64 playlistId, const QVector<qint64> &trackIds,
                                               QString *error)
{
    WriteLock writeLock(this);
    auto fail = [this, error](const QString &message) {
        setError(message);
        if (error)
            *error = message;
        return false;
    };

    QSqlQuery check(db());
    check.prepare(QStringLiteral(
        "SELECT p.is_system, CASE WHEN ip.playlist_id IS NULL THEN 0 ELSE 1 END"
        " FROM playlists p LEFT JOIN independent_playlists ip ON ip.playlist_id = p.id"
        " WHERE p.id = ?"));
    check.addBindValue(playlistId);
    if (!check.exec() || !check.next())
        return fail(QStringLiteral("歌单不存在"));
    if (check.value(0).toInt() != 0 || check.value(1).toInt() == 0)
        return fail(QStringLiteral("这不是一张可转换的独立歌单"));

    QSqlDatabase conn = db();
    if (!conn.transaction())
        return fail(conn.lastError().text());

    QSqlQuery clear(conn);
    clear.prepare(QStringLiteral("DELETE FROM playlist_items WHERE playlist_id = ?"));
    clear.addBindValue(playlistId);
    if (!clear.exec()) {
        const QString message = clear.lastError().text();
        conn.rollback();
        return fail(message);
    }

    QSqlQuery insert(conn);
    insert.prepare(QStringLiteral(
        "INSERT INTO playlist_items (playlist_id, track_id, position) VALUES (?, ?, ?)"));
    for (int i = 0; i < trackIds.size(); ++i) {
        insert.bindValue(0, playlistId);
        insert.bindValue(1, trackIds.at(i));
        insert.bindValue(2, i);
        if (!insert.exec()) {
            const QString message = insert.lastError().text();
            conn.rollback();
            return fail(message);
        }
    }

    QSqlQuery detach(conn);
    detach.prepare(QStringLiteral("DELETE FROM independent_playlists WHERE playlist_id = ?"));
    detach.addBindValue(playlistId);
    if (!detach.exec() || detach.numRowsAffected() <= 0) {
        const QString message = detach.lastError().text().isEmpty()
                                    ? QStringLiteral("移除独立歌单登记失败")
                                    : detach.lastError().text();
        conn.rollback();
        return fail(message);
    }

    if (!conn.commit()) {
        const QString message = conn.lastError().text();
        conn.rollback();
        return fail(message);
    }
    emit playlistsChanged();
    return true;
}

/* ---------------------------------------------------------------- 路径清理 */

bool LibraryDatabase::removeTrackPath(const QString &contentHash, const QString &path)
{
    WriteLock writeLock(this);
    if (contentHash.isEmpty() || path.isEmpty())
        return false;

    QSqlQuery del(db());
    del.prepare(QStringLiteral("DELETE FROM track_paths WHERE content_hash = ? AND path = ?"));
    del.addBindValue(contentHash);
    del.addBindValue(path);
    if (!del.exec())
        return false;
    {
        QSqlQuery identDel(db());
        identDel.prepare(QStringLiteral("DELETE FROM track_path_identity WHERE path = ? AND NOT EXISTS"
                                        " (SELECT 1 FROM track_paths tp WHERE tp.path = track_path_identity.path)"));
        identDel.addBindValue(path);
        identDel.exec();
    }

    /* 首选被删掉时同步到剩余的第一条，取路径的人看到的仍是可用位置 */
    QStringList remaining;
    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "SELECT path FROM track_paths WHERE content_hash = ? ORDER BY priority, rowid"));
    q.addBindValue(contentHash);
    if (q.exec()) {
        while (q.next())
            remaining << q.value(0).toString();
    }
    if (!remaining.isEmpty()) {
        QSqlQuery sync(db());
        sync.prepare(QStringLiteral("UPDATE tracks SET path = ? WHERE content_hash = ?"));
        sync.addBindValue(remaining.first());
        sync.addBindValue(contentHash);
        sync.exec();
    }
    emit libraryChanged();
    return true;
}

bool LibraryDatabase::removeTrackPaths(const QString &contentHash)
{
    WriteLock writeLock(this);
    if (contentHash.isEmpty())
        return false;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("DELETE FROM track_paths WHERE content_hash = ?"));
    q.addBindValue(contentHash);
    const bool ok = q.exec();
    if (ok) {
        QSqlQuery identDel(db());
        identDel.exec(QStringLiteral("DELETE FROM track_path_identity WHERE NOT EXISTS"
                                     " (SELECT 1 FROM track_paths tp WHERE tp.path = track_path_identity.path)"));
        emit libraryChanged();
    }
    return ok;
}

bool LibraryDatabase::replaceTrackContent(qint64 id, const TrackRecord &rec, const QString &oldHash)
{
    WriteLock writeLock(this);
    if (id <= 0 || rec.contentHash.isEmpty())
        return false;

    QSqlDatabase conn = db();
    if (!conn.transaction())
        return false;

    QSqlQuery q(conn);
    q.prepare(QStringLiteral(
        "UPDATE tracks SET path=?, content_hash=?, container=?, codec=?, title=?, artist=?, album=?,"
        " duration_ms=?, sample_rate=?, channels=?, bit_depth=?, file_size=?, cover_path=?, extra=?"
        " WHERE id=?"));
    q.addBindValue(rec.path);
    q.addBindValue(rec.contentHash);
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
    q.addBindValue(rec.coverPath);
    q.addBindValue(QString::fromUtf8(rec.extra.isEmpty()
                                        ? QByteArray()
                                        : QJsonDocument(rec.extra).toJson(QJsonDocument::Compact)));
    q.addBindValue(id);
    if (!q.exec()) {
        setError(q.lastError().text());
        conn.rollback();
        return false;
    }

    QSqlQuery del(conn);
    del.prepare(QStringLiteral("DELETE FROM track_paths WHERE content_hash = ? OR content_hash = ?"));
    del.addBindValue(oldHash);
    del.addBindValue(rec.contentHash);
    if (!del.exec()) {
        conn.rollback();
        return false;
    }

    QSqlQuery ins(conn);
    ins.prepare(QStringLiteral(
        "INSERT INTO track_paths (content_hash, path, priority) VALUES (?, ?, 0)"));
    ins.addBindValue(rec.contentHash);
    ins.addBindValue(rec.path);
    if (!ins.exec()) {
        setError(ins.lastError().text());
        conn.rollback();
        return false;
    }

    {
        QSqlQuery identDel(conn);
        identDel.exec(QStringLiteral("DELETE FROM track_path_identity WHERE NOT EXISTS"
                                     " (SELECT 1 FROM track_paths tp WHERE tp.path = track_path_identity.path)"));
        QSqlQuery ident(conn);
        ident.prepare(QStringLiteral(
            "INSERT INTO track_path_identity (path, content_hash, duration_ms) VALUES (?, ?, ?)"
            " ON CONFLICT(path) DO UPDATE SET content_hash=excluded.content_hash, duration_ms=excluded.duration_ms"));
        ident.addBindValue(rec.path);
        ident.addBindValue(rec.contentHash);
        ident.addBindValue(rec.durationMs);
        if (!ident.exec()) {
            conn.rollback();
            return false;
        }
    }

    if (!conn.commit()) {
        conn.rollback();
        return false;
    }
    emit libraryChanged();
    return true;
}

bool LibraryDatabase::mergeTrackReferences(qint64 fromId, qint64 toId)
{
    WriteLock writeLock(this);
    if (fromId <= 0 || toId <= 0 || fromId == toId)
        return false;

    QSqlDatabase conn = db();
    if (!conn.transaction())
        return false;

    QSqlQuery q(conn);
    /* 收藏标记跟着合过去：被并入的那首若原来点过喜欢，合并后仍应是喜欢 */
    q.prepare(QStringLiteral(
        "UPDATE tracks SET liked = CASE WHEN liked <> 0 OR"
        " (SELECT liked FROM tracks WHERE id = ?) <> 0 THEN 1 ELSE 0 END WHERE id = ?"));
    q.addBindValue(fromId);
    q.addBindValue(toId);
    if (!q.exec()) {
        conn.rollback();
        return false;
    }

    /* 歌单里两个都有的情况主键会撞：先忽略冲突地改，剩余的再删 */
    q.prepare(QStringLiteral("UPDATE OR IGNORE playlist_items SET track_id = ? WHERE track_id = ?"));
    q.addBindValue(toId);
    q.addBindValue(fromId);
    if (!q.exec()) {
        conn.rollback();
        return false;
    }

    q.prepare(QStringLiteral("DELETE FROM playlist_items WHERE track_id = ?"));
    q.addBindValue(fromId);
    if (!q.exec()) {
        conn.rollback();
        return false;
    }

    q.prepare(QStringLiteral("UPDATE playlists SET cover_track_id = ? WHERE cover_track_id = ?"));
    q.addBindValue(toId);
    q.addBindValue(fromId);
    if (!q.exec()) {
        conn.rollback();
        return false;
    }

    q.prepare(QStringLiteral("DELETE FROM tracks WHERE id = ?"));
    q.addBindValue(fromId);
    if (!q.exec()) {
        conn.rollback();
        return false;
    }

    if (!conn.commit()) {
        conn.rollback();
        return false;
    }
    emit libraryChanged();
    emit playlistsChanged();
    return true;
}
