#include "LibraryDatabase.h"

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
            " peak_db REAL, lufs REAL, envelope BLOB, loudness_ver INTEGER DEFAULT 0)"),
        QStringLiteral(
            "CREATE INDEX IF NOT EXISTS idx_tracks_hash ON tracks(content_hash)"),
        /* 同一首音乐的多个存放路径，按 priority 从小到大尝试。

           tracks.path 保留，作为「当前首选路径」的缓存：priority 最小那条
           的副本。这样绝大部分取路径的代码不必改成列表查询。

           path 唯一：同一个文件只属于一首曲目。 */
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS track_paths ("
            " track_id INTEGER NOT NULL REFERENCES tracks(id) ON DELETE CASCADE,"
            " path TEXT NOT NULL,"
            " priority INTEGER NOT NULL DEFAULT 0,"
            " PRIMARY KEY (track_id, path))"),
        QStringLiteral(
            "CREATE UNIQUE INDEX IF NOT EXISTS idx_track_paths_path ON track_paths(path)"),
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

    /* 旧库迁移：建表之后再补 cover_path 列（针对本列引入之前创建的数据库） */
    {
        bool hasCover = false;
        QSqlQuery info(db());
        if (info.exec(QStringLiteral("PRAGMA table_info(tracks)"))) {
            while (info.next()) {
                if (info.value(1).toString() == QLatin1String("cover_path"))
                    hasCover = true;
            }
        }
        if (!hasCover) {
            QSqlQuery alter(db());
            alter.exec(QStringLiteral("ALTER TABLE tracks ADD COLUMN cover_path TEXT DEFAULT ''"));
        }

        bool hasLiked = false;
        QSqlQuery info2(db());
        if (info2.exec(QStringLiteral("PRAGMA table_info(tracks)"))) {
            while (info2.next()) {
                if (info2.value(1).toString() == QLatin1String("liked"))
                    hasLiked = true;
            }
        }
        if (!hasLiked) {
            QSqlQuery alter2(db());
            alter2.exec(QStringLiteral("ALTER TABLE tracks ADD COLUMN liked INTEGER DEFAULT 0"));
        }

        bool hasSystem = false;
        bool hasCoverHash = false;
        QSqlQuery info3(db());
        if (info3.exec(QStringLiteral("PRAGMA table_info(playlists)"))) {
            while (info3.next()) {
                const QString column = info3.value(1).toString();
                if (column == QLatin1String("is_system"))
                    hasSystem = true;
                else if (column == QLatin1String("cover_hash"))
                    hasCoverHash = true;
            }
        }
        if (!hasSystem) {
            QSqlQuery alter3(db());
            alter3.exec(QStringLiteral("ALTER TABLE playlists ADD COLUMN is_system INTEGER DEFAULT 0"));
        }
        if (!hasCoverHash) {
            QSqlQuery alterCover(db());
            alterCover.exec(QStringLiteral(
                "ALTER TABLE playlists ADD COLUMN cover_hash TEXT DEFAULT ''"));
        }

        /* 早先的库没有路径表：把每首曲目的 tracks.path 补成它的第一条路径。
           INSERT OR IGNORE 让这一步可以反复跑。 */
        QSqlQuery seedPaths(db());
        seedPaths.exec(QStringLiteral(
            "INSERT OR IGNORE INTO track_paths (track_id, path, priority)"
            " SELECT id, path, 0 FROM tracks WHERE path IS NOT NULL AND path <> ''"));

        bool hasExtra = false;
        QSqlQuery info4(db());
        if (info4.exec(QStringLiteral("PRAGMA table_info(tracks)"))) {
            while (info4.next()) {
                if (info4.value(1).toString() == QLatin1String("extra"))
                    hasExtra = true;
            }
        }
        if (!hasExtra) {
            QSqlQuery alter4(db());
            alter4.exec(QStringLiteral("ALTER TABLE tracks ADD COLUMN extra TEXT DEFAULT ''"));
        }

        /* 电平测量结果。NULL 表示"还没测过"，与"测得 0 dBFS"是两回事 */
        auto ensureTrackColumn = [this](const char *name, const char *definition) {
            QSqlQuery info(db());
            if (!info.exec(QStringLiteral("PRAGMA table_info(tracks)")))
                return;
            while (info.next()) {
                if (info.value(1).toString() == QLatin1String(name))
                    return;
            }
            QSqlQuery alter(db());
            alter.exec(QStringLiteral("ALTER TABLE tracks ADD COLUMN %1 %2")
                           .arg(QLatin1String(name), QLatin1String(definition)));
        };
        ensureTrackColumn("peak_db", "REAL");
        ensureTrackColumn("lufs", "REAL");
        ensureTrackColumn("envelope", "BLOB");
        ensureTrackColumn("loudness_ver", "INTEGER DEFAULT 0");

        /* 电平表的结构要跟测量口径严格对上：新口径的列补上，旧口径的列删掉。
           留着不用的列，看库的人会以为还有几条数据在生效。 */
        auto hasLoudnessColumn = [this](const QString &name) {
            QSqlQuery info(db());
            if (!info.exec(QStringLiteral("PRAGMA table_info(track_loudness)")))
                return false;
            while (info.next()) {
                if (info.value(1).toString() == name)
                    return true;
            }
            return false;
        };

        auto addLoudnessColumn = [this, &hasLoudnessColumn](const QString &name,
                                                            const QString &definition) {
            if (hasLoudnessColumn(name))
                return;
            QSqlQuery alter(db());
            alter.exec(QStringLiteral("ALTER TABLE track_loudness ADD COLUMN %1 %2")
                           .arg(name, definition));
        };

        addLoudnessColumn(QStringLiteral("sparsity_db"), QStringLiteral("REAL"));
        addLoudnessColumn(QStringLiteral("lufs_sparsity"), QStringLiteral("REAL"));

        /* 上一版口径的三列：峰均比与高分位。删不掉也不影响运行
           （SQLite 3.35 之前不支持删列），但能删就该删干净。 */
        for (const char *legacy : {"crest_db", "lufs_crest", "lufs_p95"}) {
            const QString name = QLatin1String(legacy);
            if (!hasLoudnessColumn(name))
                continue;
            QSqlQuery drop(db());
            drop.exec(QStringLiteral("ALTER TABLE track_loudness DROP COLUMN %1").arg(name));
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

TrackRecord LibraryDatabase::trackByAnyPath(const QString &path) const
{
    if (path.isEmpty())
        return {};

    /* 先按首选路径找：绝大多数情况一条就能命中 */
    TrackRecord found = trackByPath(path);
    if (found.id > 0)
        return found;

    /* 没中就在路径表里找。一首曲目的任一位置都算它自己。 */
    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "SELECT %1 FROM tracks WHERE id ="
        " (SELECT track_id FROM track_paths WHERE path = ? LIMIT 1)")
                  .arg(QString::fromLatin1(kTrackColumns)));
    q.addBindValue(path);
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
            " (SELECT COUNT(*) FROM playlist_items pi WHERE pi.playlist_id = p.id),"
            " CASE WHEN p.cover_hash IS NOT NULL AND p.cover_hash <> '' THEN p.cover_hash"
            " ELSE COALESCE((SELECT t.content_hash FROM tracks t WHERE t.id = p.cover_track_id),"
            "   (SELECT t2.content_hash FROM playlist_items pi2 JOIN tracks t2 ON t2.id = pi2.track_id"
            "     WHERE pi2.playlist_id = p.id ORDER BY pi2.position LIMIT 1), '') END,"
            " p.is_system, p.created_at"
            " FROM playlists p ORDER BY p.is_system DESC, p.id"))) {
        while (q.next()) {
            PlaylistRecord p;
            p.id = q.value(0).toLongLong();
            p.name = q.value(1).toString();
            p.coverTrackId = q.value(2).toLongLong();
            p.trackCount = q.value(3).toInt();
            p.coverHash = q.value(4).toString();
            p.isSystem = q.value(5).toInt() != 0;
            p.createdAt = q.value(6).toLongLong();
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
    return q.exec();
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
    return q.exec();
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

bool LibraryDatabase::addTrackPath(qint64 trackId, const QString &path)
{
    if (trackId <= 0 || path.isEmpty())
        return false;

    /* 这条路径已经被任何曲目占着就不动：一个文件只属于一首曲目 */
    QSqlQuery exists(db());
    exists.prepare(QStringLiteral("SELECT 1 FROM track_paths WHERE path = ?"));
    exists.addBindValue(path);
    if (exists.exec() && exists.next())
        return false;

    QSqlQuery maxQ(db());
    maxQ.prepare(QStringLiteral(
        "SELECT COALESCE(MAX(priority), -1) + 1 FROM track_paths WHERE track_id = ?"));
    maxQ.addBindValue(trackId);
    const int priority = (maxQ.exec() && maxQ.next()) ? maxQ.value(0).toInt() : 0;

    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "INSERT OR IGNORE INTO track_paths (track_id, path, priority) VALUES (?,?,?)"));
    q.addBindValue(trackId);
    q.addBindValue(path);
    q.addBindValue(priority);
    if (!q.exec())
        return false;

    /* 原先一首曲目只有一条路径（迁移补进来的 priority 0）。新加的排在它后面，
       首选不变，所以 tracks.path 也不必动。 */
    emit libraryChanged();
    return true;
}

QStringList LibraryDatabase::trackPaths(qint64 trackId) const
{
    QStringList out;
    QSqlQuery q(db());
    q.prepare(QStringLiteral(
        "SELECT path FROM track_paths WHERE track_id = ? ORDER BY priority, rowid"));
    q.addBindValue(trackId);
    if (q.exec()) {
        while (q.next())
            out << q.value(0).toString();
    }
    return out;
}

bool LibraryDatabase::reorderTrackPaths(qint64 trackId, const QString &okPath,
                                       const QStringList &failed)
{
    /* 写操作串行化：多线程各持一条连接，同时写会撞 SQLITE_BUSY */
    WriteLock writeLock(this);

    if (trackId <= 0)
        return false;

    QStringList paths = trackPaths(trackId);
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
        "UPDATE track_paths SET priority = ? WHERE track_id = ? AND path = ?"));
    for (int i = 0; i < ordered.size(); ++i) {
        upd.addBindValue(i);
        upd.addBindValue(trackId);
        upd.addBindValue(ordered.at(i));
        upd.exec();
    }

    /* tracks.path 始终等于首选路径，让所有读路径的地方看到同一个答案。
       一个都没打开成功时 okPath 为空，首选不动——没有更好的选择。 */
    if (!okPath.isEmpty()) {
        QSqlQuery sync(db());
        sync.prepare(QStringLiteral("UPDATE tracks SET path = ? WHERE id = ?"));
        sync.addBindValue(okPath);
        sync.addBindValue(trackId);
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

