#include "DuplicateStore.h"

#include <QDateTime>
#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

namespace { qint64 nowSecs() { return QDateTime::currentSecsSinceEpoch(); } }

DuplicateStore::DuplicateStore(QString dbPath, QString connectionName)
    : m_path(std::move(dbPath)), m_connName(std::move(connectionName)) {}
DuplicateStore::~DuplicateStore() { close(); }

bool DuplicateStore::open(QString *error)
{
    if (m_db.isOpen()) return true;
    if (!QSqlDatabase::contains(m_connName)) m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connName);
    else m_db = QSqlDatabase::database(m_connName);
    m_db.setDatabaseName(m_path);
    if (!m_db.open()) { if (error) *error = m_db.lastError().text(); return false; }
    QSqlQuery p(m_db);
    p.exec(QStringLiteral("PRAGMA busy_timeout = 8000"));
    p.exec(QStringLiteral("PRAGMA journal_mode = WAL"));
    p.exec(QStringLiteral("PRAGMA foreign_keys = ON"));
    if (!ensureSchema(error)) { close(); return false; }
    return true;
}
void DuplicateStore::close()
{
    if (m_db.isOpen()) m_db.close();
    m_db = QSqlDatabase();
    if (QSqlDatabase::contains(m_connName)) QSqlDatabase::removeDatabase(m_connName);
}
bool DuplicateStore::ensureSchema(QString *error)
{
    /* v1 指纹按条目哈希保存，无法表示合并后同一条目内不同编码的路径。派生数据可重算。 */
    const QStringList ddl = {
        QStringLiteral("CREATE TABLE IF NOT EXISTS path_fingerprint ("
            " path TEXT PRIMARY KEY, content_hash TEXT NOT NULL, algo_version INTEGER NOT NULL,"
            " duration_ms INTEGER NOT NULL, frame_count INTEGER NOT NULL, fingerprint BLOB NOT NULL,"
            " file_size INTEGER NOT NULL DEFAULT 0, mtime_ms INTEGER NOT NULL DEFAULT 0,"
            " quality_valid INTEGER NOT NULL DEFAULT 0, quality TEXT NOT NULL DEFAULT '{}',"
            " updated_at INTEGER NOT NULL DEFAULT 0)"),
        QStringLiteral("CREATE TABLE IF NOT EXISTS acoustic_pair ("
            " a_path TEXT NOT NULL, b_path TEXT NOT NULL, algo_version INTEGER NOT NULL,"
            " whole_similarity REAL NOT NULL, worst_window REAL NOT NULL, coverage REAL NOT NULL,"
            " offset_frames INTEGER NOT NULL, duration_a_ms INTEGER NOT NULL, duration_b_ms INTEGER NOT NULL,"
            " updated_at INTEGER NOT NULL DEFAULT 0, PRIMARY KEY (a_path, b_path))"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_acoustic_pair_version ON acoustic_pair(algo_version)")
        ,QStringLiteral("CREATE TABLE IF NOT EXISTS path_fingerprint_failure ("
            " path TEXT PRIMARY KEY, content_hash TEXT NOT NULL, algo_version INTEGER NOT NULL,"
            " file_size INTEGER NOT NULL DEFAULT 0, mtime_ms INTEGER NOT NULL DEFAULT 0,"
            " cancelled INTEGER NOT NULL DEFAULT 0, timed_out INTEGER NOT NULL DEFAULT 0,"
            " reason TEXT NOT NULL DEFAULT '', updated_at INTEGER NOT NULL DEFAULT 0)")
    };
    QSqlQuery q(m_db);
    for (const QString &sql : ddl) {
        if (!q.exec(sql)) {
            if (error) *error = q.lastError().text();
            qWarning() << "[duplicates] schema failed:" << q.lastError().text();
            return false;
        }
    }
    return true;
}
QVector<LibraryTrackInfo> DuplicateStore::libraryTracks() const
{
    QVector<LibraryTrackInfo> out;
    if (!m_db.isOpen()) return out;
    QHash<QString, QStringList> pathMap;
    { QSqlQuery q(m_db);
      if (q.exec(QStringLiteral("SELECT content_hash, path FROM track_paths ORDER BY priority, rowid")))
          while (q.next()) { const QString p=q.value(1).toString(); if(!p.isEmpty()) pathMap[q.value(0).toString()].append(p); } }
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("SELECT id, content_hash, path, title, artist, album, duration_ms, file_size,"
                               " codec, sample_rate, channels, bit_depth FROM tracks ORDER BY id"))) return out;
    while (q.next()) {
        LibraryTrackInfo t;
        t.id=q.value(0).toLongLong(); t.contentHash=q.value(1).toString(); t.path=q.value(2).toString();
        t.title=q.value(3).toString(); t.artist=q.value(4).toString(); t.album=q.value(5).toString();
        t.durationMs=q.value(6).toLongLong(); t.fileSize=q.value(7).toLongLong(); t.codec=q.value(8).toString();
        t.sampleRate=q.value(9).toInt(); t.channels=q.value(10).toInt(); t.bitDepth=q.value(11).toInt();
        t.paths=pathMap.value(t.contentHash);
        if (!t.path.isEmpty() && !t.paths.contains(t.path)) t.paths.prepend(t.path);
        out.append(t);
    }
    return out;
}
QHash<QString, StoredFingerprintInfo> DuplicateStore::fingerprints() const
{
    QHash<QString, StoredFingerprintInfo> out;
    if (!m_db.isOpen()) return out;
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("SELECT path, content_hash, algo_version, duration_ms, frame_count, file_size,"
                               " mtime_ms, quality_valid, quality, updated_at FROM path_fingerprint"))) return out;
    while (q.next()) {
        StoredFingerprintInfo info;
        info.path=q.value(0).toString(); info.contentHash=q.value(1).toString();
        info.algoVersion=q.value(2).toInt(); info.durationMs=q.value(3).toLongLong(); info.frameCount=q.value(4).toInt();
        info.fileSize=q.value(5).toLongLong(); info.mtimeMs=q.value(6).toLongLong();
        const QJsonObject quality=QJsonDocument::fromJson(q.value(8).toString().toUtf8()).object();
        info.quality.codec=quality.value(QStringLiteral("codec")).toString();
        info.quality.lossless=quality.value(QStringLiteral("lossless")).toBool();
        info.quality.sampleRate=quality.value(QStringLiteral("sampleRate")).toInt();
        info.quality.channels=quality.value(QStringLiteral("channels")).toInt();
        info.quality.bitDepth=quality.value(QStringLiteral("bitDepth")).toInt();
        info.quality.bitRate=qint64(quality.value(QStringLiteral("bitRate")).toDouble());
        info.quality.valid=q.value(7).toInt()!=0; info.updatedAt=q.value(9).toLongLong();
        out.insert(info.path, info);
    }
    return out;
}
QHash<QString, QString> DuplicateStore::pathIdentities() const
{
    QHash<QString, QString> out;
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("SELECT path, content_hash FROM track_path_identity"))) return out;
    while (q.next()) out.insert(q.value(0).toString(), q.value(1).toString());
    return out;
}
QByteArray DuplicateStore::fingerprintBlob(const QString &path) const
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT fingerprint FROM path_fingerprint WHERE path = ? AND algo_version = ?"));
    q.addBindValue(path); q.addBindValue(FingerprintAnalyzer::kSchemaVersion);
    if (!q.exec() || !q.next()) return {};
    return q.value(0).toByteArray();
}
bool DuplicateStore::saveFingerprint(const QString &path, const QString &contentHash, const FingerprintResult &result)
{
    if (!result.ok || path.isEmpty() || contentHash.isEmpty()) return false;
    QJsonObject quality;
    quality.insert(QStringLiteral("codec"), result.quality.codec);
    quality.insert(QStringLiteral("lossless"), result.quality.lossless);
    quality.insert(QStringLiteral("sampleRate"), result.quality.sampleRate);
    quality.insert(QStringLiteral("channels"), result.quality.channels);
    quality.insert(QStringLiteral("bitDepth"), result.quality.bitDepth);
    quality.insert(QStringLiteral("bitRate"), double(result.quality.bitRate));
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("INSERT INTO path_fingerprint (path, content_hash, algo_version, duration_ms,"
        " frame_count, fingerprint, file_size, mtime_ms, quality_valid, quality, updated_at)"
        " VALUES (?,?,?,?,?,?,?,?,?,?,?) ON CONFLICT(path) DO UPDATE SET content_hash=excluded.content_hash,"
        " algo_version=excluded.algo_version, duration_ms=excluded.duration_ms, frame_count=excluded.frame_count,"
        " fingerprint=excluded.fingerprint, file_size=excluded.file_size, mtime_ms=excluded.mtime_ms,"
        " quality_valid=excluded.quality_valid, quality=excluded.quality, updated_at=excluded.updated_at"));
    q.addBindValue(path); q.addBindValue(contentHash); q.addBindValue(FingerprintAnalyzer::kSchemaVersion);
    q.addBindValue(result.durationMs); q.addBindValue(result.frameCount); q.addBindValue(result.compressed);
    q.addBindValue(result.fileSize); q.addBindValue(result.mtimeMs); q.addBindValue(result.quality.valid ? 1 : 0);
    q.addBindValue(QString::fromUtf8(QJsonDocument(quality).toJson(QJsonDocument::Compact)));
    q.addBindValue(nowSecs());
    if (!q.exec()) { qWarning() << "[duplicates] saveFingerprint failed:" << q.lastError().text(); return false; }
    QSqlQuery del(m_db); del.prepare(QStringLiteral("DELETE FROM path_fingerprint_failure WHERE path = ?"));
    del.addBindValue(path); del.exec();
    return true;
}

bool DuplicateStore::saveFingerprintFailure(const QString &path, const QString &contentHash,
                                            const FingerprintResult &result)
{
    if (path.isEmpty() || result.ok || result.cancelled)
        return false;
    QSqlQuery del(m_db);
    del.prepare(QStringLiteral("DELETE FROM path_fingerprint WHERE path = ?"));
    del.addBindValue(path); del.exec();
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("INSERT INTO path_fingerprint_failure (path, content_hash, algo_version,"
        " file_size, mtime_ms, cancelled, timed_out, reason, updated_at) VALUES (?,?,?,?,?,?,?,?,?)"
        " ON CONFLICT(path) DO UPDATE SET content_hash=excluded.content_hash, algo_version=excluded.algo_version,"
        " file_size=excluded.file_size, mtime_ms=excluded.mtime_ms, cancelled=excluded.cancelled,"
        " timed_out=excluded.timed_out, reason=excluded.reason, updated_at=excluded.updated_at"));
    q.addBindValue(path); q.addBindValue(contentHash); q.addBindValue(FingerprintAnalyzer::kSchemaVersion);
    q.addBindValue(result.fileSize); q.addBindValue(result.mtimeMs); q.addBindValue(0);
    q.addBindValue(result.timedOut ? 1 : 0); q.addBindValue(result.error); q.addBindValue(nowSecs());
    if (!q.exec()) { qWarning() << "[duplicates] saveFingerprintFailure failed:" << q.lastError().text(); return false; }
    return true;
}

QHash<QString, StoredFingerprintFailure> DuplicateStore::fingerprintFailures() const
{
    QHash<QString, StoredFingerprintFailure> out;
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("SELECT path, content_hash, algo_version, file_size, mtime_ms,"
                               " cancelled, timed_out, reason FROM path_fingerprint_failure"))) return out;
    while (q.next()) {
        StoredFingerprintFailure f;
        f.path=q.value(0).toString(); f.contentHash=q.value(1).toString(); f.algoVersion=q.value(2).toInt();
        f.fileSize=q.value(3).toLongLong(); f.mtimeMs=q.value(4).toLongLong();
        f.cancelled=q.value(5).toInt()!=0; f.timedOut=q.value(6).toInt()!=0; f.reason=q.value(7).toString();
        out.insert(f.path, f);
    }
    return out;
}
bool DuplicateStore::replacePairs(int schemaVersion, const QVector<StoredPair> &pairs)
{
    if (!m_db.transaction()) return false;
    QSqlQuery del(m_db); del.prepare(QStringLiteral("DELETE FROM acoustic_pair WHERE algo_version = ?"));
    del.addBindValue(schemaVersion);
    if (!del.exec()) { m_db.rollback(); return false; }
    QSqlQuery ins(m_db);
    ins.prepare(QStringLiteral("INSERT OR REPLACE INTO acoustic_pair (a_path, b_path, algo_version, whole_similarity,"
        " worst_window, coverage, offset_frames, duration_a_ms, duration_b_ms, updated_at) VALUES (?,?,?,?,?,?,?,?,?,?)"));
    for (const StoredPair &p : pairs) {
        ins.addBindValue(p.aPath); ins.addBindValue(p.bPath); ins.addBindValue(schemaVersion);
        ins.addBindValue(p.wholeSimilarity); ins.addBindValue(p.worstWindowSimilarity); ins.addBindValue(p.coverage);
        ins.addBindValue(p.offsetFrames); ins.addBindValue(p.durationAMs); ins.addBindValue(p.durationBMs); ins.addBindValue(nowSecs());
        if (!ins.exec()) { qWarning() << "[duplicates] insert pair failed:" << ins.lastError().text(); m_db.rollback(); return false; }
    }
    if (!m_db.commit()) { qWarning() << "[duplicates] commit failed:" << m_db.lastError().text(); m_db.rollback(); return false; }
    return true;
}
QVector<StoredPair> DuplicateStore::pairs(int schemaVersion) const
{
    QVector<StoredPair> out;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT a_path, b_path, whole_similarity, worst_window, coverage, offset_frames,"
                             " duration_a_ms, duration_b_ms FROM acoustic_pair WHERE algo_version = ?"));
    q.addBindValue(schemaVersion);
    if (!q.exec()) return out;
    while (q.next()) {
        StoredPair p; p.aPath=q.value(0).toString(); p.bPath=q.value(1).toString();
        p.wholeSimilarity=q.value(2).toDouble(); p.worstWindowSimilarity=q.value(3).toDouble();
        p.coverage=q.value(4).toDouble(); p.offsetFrames=q.value(5).toInt();
        p.durationAMs=q.value(6).toLongLong(); p.durationBMs=q.value(7).toLongLong(); out.append(p);
    }
    return out;
}
void DuplicateStore::removeOrphanFingerprints()
{
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("DELETE FROM path_fingerprint WHERE NOT EXISTS"
        " (SELECT 1 FROM track_paths tp WHERE tp.path = path_fingerprint.path)")))
        qWarning() << "[duplicates] remove orphan fingerprints:" << q.lastError().text();
    q.exec(QStringLiteral("DELETE FROM path_fingerprint_failure WHERE NOT EXISTS"
                          " (SELECT 1 FROM track_paths tp WHERE tp.path = path_fingerprint_failure.path)"));
}
void DuplicateStore::removePairsForMissingTracks()
{
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("DELETE FROM acoustic_pair WHERE NOT EXISTS"
        " (SELECT 1 FROM track_paths tp WHERE tp.path = acoustic_pair.a_path)"
        " OR NOT EXISTS (SELECT 1 FROM track_paths tp WHERE tp.path = acoustic_pair.b_path)")))
        qWarning() << "[duplicates] remove orphan pairs:" << q.lastError().text();
}
void DuplicateStore::clearDerived()
{
    QSqlQuery q(m_db); q.exec(QStringLiteral("DELETE FROM acoustic_pair")); q.exec(QStringLiteral("DELETE FROM path_fingerprint"));
    q.exec(QStringLiteral("DELETE FROM path_fingerprint_failure"));
}

void DuplicateStore::clearFingerprintFailures()
{
    QSqlQuery q(m_db);
    q.exec(QStringLiteral("DELETE FROM path_fingerprint_failure"));
}

bool DuplicateStore::mergeTrackIntoTrack(qint64 sourceId, qint64 targetId)
{
    if (sourceId <= 0 || targetId <= 0 || sourceId == targetId)
        return false;
    QSqlQuery lookup(m_db);
    lookup.prepare(QStringLiteral("SELECT id, content_hash FROM tracks WHERE id IN (?, ?)"));
    lookup.addBindValue(sourceId);
    lookup.addBindValue(targetId);
    QString sourceKey, targetKey;
    if (!lookup.exec())
        return false;
    while (lookup.next()) {
        if (lookup.value(0).toLongLong() == sourceId)
            sourceKey = lookup.value(1).toString();
        else
            targetKey = lookup.value(1).toString();
    }
    if (sourceKey.isEmpty() || targetKey.isEmpty())
        return false;
    if (!m_db.transaction())
        return false;
    auto fail = [this] { m_db.rollback(); return false; };
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE tracks SET liked = CASE WHEN liked <> 0 OR"
                             " (SELECT liked FROM tracks WHERE id = ?) <> 0 THEN 1 ELSE 0 END WHERE id = ?"));
    q.addBindValue(sourceId); q.addBindValue(targetId);
    if (!q.exec()) return fail();
    q.prepare(QStringLiteral("UPDATE OR IGNORE playlist_items SET track_id = ? WHERE track_id = ?"));
    q.addBindValue(targetId); q.addBindValue(sourceId);
    if (!q.exec()) return fail();
    q.prepare(QStringLiteral("DELETE FROM playlist_items WHERE track_id = ?"));
    q.addBindValue(sourceId);
    if (!q.exec()) return fail();
    q.prepare(QStringLiteral("UPDATE playlists SET cover_track_id = ? WHERE cover_track_id = ?"));
    q.addBindValue(targetId); q.addBindValue(sourceId);
    if (!q.exec()) return fail();
    /* 同一条目的多条路径只表示同一音乐的不同存储位置。路径唯一，不会撞键。 */
    q.prepare(QStringLiteral("UPDATE track_paths SET content_hash = ? WHERE content_hash = ?"));
    q.addBindValue(targetKey); q.addBindValue(sourceKey);
    if (!q.exec()) return fail();
    q.prepare(QStringLiteral("DELETE FROM tracks WHERE id = ?"));
    q.addBindValue(sourceId);
    if (!q.exec()) return fail();
    if (!m_db.commit()) return fail();
    return true;
}
