#include "DuplicateStore.h"

#include <QDateTime>
#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

namespace {
qint64 nowSecs()
{
    return QDateTime::currentSecsSinceEpoch();
}
} // namespace

DuplicateStore::DuplicateStore(QString dbPath, QString connectionName)
    : m_path(std::move(dbPath))
    , m_connName(std::move(connectionName))
{
}

DuplicateStore::~DuplicateStore()
{
    close();
}

bool DuplicateStore::open(QString *error)
{
    if (m_db.isOpen())
        return true;
    if (!QSqlDatabase::contains(m_connName))
        m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connName);
    else
        m_db = QSqlDatabase::database(m_connName);
    m_db.setDatabaseName(m_path);
    if (!m_db.open()) {
        if (error)
            *error = m_db.lastError().text();
        return false;
    }
    QSqlQuery p(m_db);
    p.exec(QStringLiteral("PRAGMA busy_timeout = 8000"));
    p.exec(QStringLiteral("PRAGMA journal_mode = WAL"));
    if (!ensureSchema(error)) {
        close();
        return false;
    }
    return true;
}

void DuplicateStore::close()
{
    if (m_db.isOpen())
        m_db.close();
    m_db = QSqlDatabase();
    if (QSqlDatabase::contains(m_connName))
        QSqlDatabase::removeDatabase(m_connName);
}

bool DuplicateStore::ensureSchema(QString *error)
{
    const QStringList ddl = {
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS track_fingerprint ("
            " content_hash TEXT PRIMARY KEY,"
            " algo_version INTEGER NOT NULL,"
            " duration_ms INTEGER NOT NULL,"
            " frame_count INTEGER NOT NULL,"
            " fingerprint BLOB NOT NULL,"
            " file_size INTEGER NOT NULL DEFAULT 0,"
            " mtime_ms INTEGER NOT NULL DEFAULT 0,"
            " quality_valid INTEGER NOT NULL DEFAULT 0,"
            " quality TEXT NOT NULL DEFAULT '{}',"
            " updated_at INTEGER NOT NULL DEFAULT 0)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS duplicate_pair ("
            " a_hash TEXT NOT NULL, b_hash TEXT NOT NULL,"
            " algo_version INTEGER NOT NULL,"
            " whole_similarity REAL NOT NULL,"
            " worst_window REAL NOT NULL,"
            " coverage REAL NOT NULL,"
            " offset_frames INTEGER NOT NULL,"
            " duration_a_ms INTEGER NOT NULL,"
            " duration_b_ms INTEGER NOT NULL,"
            " updated_at INTEGER NOT NULL DEFAULT 0,"
            " PRIMARY KEY (a_hash, b_hash))"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_duplicate_pair_version ON duplicate_pair(algo_version)")
    };
    QSqlQuery q(m_db);
    for (const QString &sql : ddl) {
        if (!q.exec(sql)) {
            if (error)
                *error = q.lastError().text();
            qWarning() << "[duplicates] schema failed:" << q.lastError().text();
            return false;
        }
    }
    return true;
}

QVector<LibraryTrackInfo> DuplicateStore::libraryTracks() const
{
    QVector<LibraryTrackInfo> out;
    if (!m_db.isOpen())
        return out;
    QHash<QString, QStringList> pathMap;
    {
        QSqlQuery q(m_db);
        if (q.exec(QStringLiteral("SELECT content_hash, path FROM track_paths ORDER BY priority, rowid"))) {
            while (q.next()) {
                const QString hash = q.value(0).toString();
                const QString path = q.value(1).toString();
                if (!path.isEmpty())
                    pathMap[hash].append(path);
            }
        }
    }
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral(
            "SELECT id, content_hash, path, title, artist, album, duration_ms, file_size,"
            " codec, sample_rate, channels, bit_depth FROM tracks ORDER BY id"))) {
        return out;
    }
    while (q.next()) {
        LibraryTrackInfo t;
        t.id = q.value(0).toLongLong();
        t.contentHash = q.value(1).toString();
        t.path = q.value(2).toString();
        t.title = q.value(3).toString();
        t.artist = q.value(4).toString();
        t.album = q.value(5).toString();
        t.durationMs = q.value(6).toLongLong();
        t.fileSize = q.value(7).toLongLong();
        t.codec = q.value(8).toString();
        t.sampleRate = q.value(9).toInt();
        t.channels = q.value(10).toInt();
        t.bitDepth = q.value(11).toInt();
        t.paths = pathMap.value(t.contentHash);
        if (!t.path.isEmpty() && !t.paths.contains(t.path))
            t.paths.prepend(t.path);
        out.append(t);
    }
    return out;
}

QHash<QString, StoredFingerprintInfo> DuplicateStore::fingerprints() const
{
    QHash<QString, StoredFingerprintInfo> out;
    if (!m_db.isOpen())
        return out;
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral(
            "SELECT content_hash, algo_version, duration_ms, frame_count, file_size, mtime_ms,"
            " quality_valid, quality, updated_at FROM track_fingerprint"))) {
        return out;
    }
    while (q.next()) {
        StoredFingerprintInfo info;
        info.contentHash = q.value(0).toString();
        info.algoVersion = q.value(1).toInt();
        info.durationMs = q.value(2).toLongLong();
        info.frameCount = q.value(3).toInt();
        info.fileSize = q.value(4).toLongLong();
        info.mtimeMs = q.value(5).toLongLong();
        const QJsonObject quality = QJsonDocument::fromJson(q.value(7).toString().toUtf8()).object();
        info.quality.codec = quality.value(QStringLiteral("codec")).toString();
        info.quality.lossless = quality.value(QStringLiteral("lossless")).toBool();
        info.quality.sampleRate = quality.value(QStringLiteral("sampleRate")).toInt();
        info.quality.channels = quality.value(QStringLiteral("channels")).toInt();
        info.quality.bitDepth = quality.value(QStringLiteral("bitDepth")).toInt();
        info.quality.bitRate = qint64(quality.value(QStringLiteral("bitRate")).toDouble());
        info.quality.valid = q.value(6).toInt() != 0;
        info.updatedAt = q.value(8).toLongLong();
        out.insert(info.contentHash, info);
    }
    return out;
}

QByteArray DuplicateStore::fingerprintBlob(const QString &contentHash) const
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT fingerprint FROM track_fingerprint WHERE content_hash = ? AND algo_version = ?"));
    q.addBindValue(contentHash);
    q.addBindValue(FingerprintAnalyzer::kSchemaVersion);
    if (!q.exec() || !q.next())
        return {};
    return q.value(0).toByteArray();
}

bool DuplicateStore::saveFingerprint(const QString &contentHash, const FingerprintResult &result)
{
    if (!result.ok || contentHash.isEmpty())
        return false;
    QJsonObject quality;
    quality.insert(QStringLiteral("codec"), result.quality.codec);
    quality.insert(QStringLiteral("lossless"), result.quality.lossless);
    quality.insert(QStringLiteral("sampleRate"), result.quality.sampleRate);
    quality.insert(QStringLiteral("channels"), result.quality.channels);
    quality.insert(QStringLiteral("bitDepth"), result.quality.bitDepth);
    quality.insert(QStringLiteral("bitRate"), double(result.quality.bitRate));

    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "INSERT INTO track_fingerprint (content_hash, algo_version, duration_ms, frame_count,"
        " fingerprint, file_size, mtime_ms, quality_valid, quality, updated_at)"
        " VALUES (?,?,?,?,?,?,?,?,?,?)"
        " ON CONFLICT(content_hash) DO UPDATE SET"
        " algo_version=excluded.algo_version, duration_ms=excluded.duration_ms,"
        " frame_count=excluded.frame_count, fingerprint=excluded.fingerprint,"
        " file_size=excluded.file_size, mtime_ms=excluded.mtime_ms,"
        " quality_valid=excluded.quality_valid, quality=excluded.quality, updated_at=excluded.updated_at"));
    q.addBindValue(contentHash);
    q.addBindValue(FingerprintAnalyzer::kSchemaVersion);
    q.addBindValue(result.durationMs);
    q.addBindValue(result.frameCount);
    q.addBindValue(result.compressed);
    q.addBindValue(result.fileSize);
    q.addBindValue(result.mtimeMs);
    q.addBindValue(result.quality.valid ? 1 : 0);
    q.addBindValue(QString::fromUtf8(QJsonDocument(quality).toJson(QJsonDocument::Compact)));
    q.addBindValue(nowSecs());
    if (!q.exec()) {
        qWarning() << "[duplicates] saveFingerprint failed:" << q.lastError().text();
        return false;
    }
    return true;
}

bool DuplicateStore::replacePairs(int schemaVersion, const QVector<StoredPair> &pairs)
{
    if (!m_db.transaction()) {
        qWarning() << "[duplicates] transaction failed:" << m_db.lastError().text();
        return false;
    }
    QSqlQuery del(m_db);
    del.prepare(QStringLiteral("DELETE FROM duplicate_pair WHERE algo_version = ?"));
    del.addBindValue(schemaVersion);
    if (!del.exec()) {
        m_db.rollback();
        return false;
    }
    QSqlQuery ins(m_db);
    ins.prepare(QStringLiteral(
        "INSERT OR REPLACE INTO duplicate_pair (a_hash, b_hash, algo_version, whole_similarity,"
        " worst_window, coverage, offset_frames, duration_a_ms, duration_b_ms, updated_at)"
        " VALUES (?,?,?,?,?,?,?,?,?,?)"));
    for (const StoredPair &p : pairs) {
        ins.addBindValue(p.aHash);
        ins.addBindValue(p.bHash);
        ins.addBindValue(schemaVersion);
        ins.addBindValue(p.wholeSimilarity);
        ins.addBindValue(p.worstWindowSimilarity);
        ins.addBindValue(p.coverage);
        ins.addBindValue(p.offsetFrames);
        ins.addBindValue(p.durationAMs);
        ins.addBindValue(p.durationBMs);
        ins.addBindValue(nowSecs());
        if (!ins.exec()) {
            qWarning() << "[duplicates] insert pair failed:" << ins.lastError().text();
            m_db.rollback();
            return false;
        }
    }
    if (!m_db.commit()) {
        qWarning() << "[duplicates] commit failed:" << m_db.lastError().text();
        m_db.rollback();
        return false;
    }
    return true;
}

QVector<StoredPair> DuplicateStore::pairs(int schemaVersion) const
{
    QVector<StoredPair> out;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "SELECT a_hash, b_hash, whole_similarity, worst_window, coverage, offset_frames,"
        " duration_a_ms, duration_b_ms FROM duplicate_pair WHERE algo_version = ?"));
    q.addBindValue(schemaVersion);
    if (!q.exec())
        return out;
    while (q.next()) {
        StoredPair p;
        p.aHash = q.value(0).toString();
        p.bHash = q.value(1).toString();
        p.wholeSimilarity = q.value(2).toDouble();
        p.worstWindowSimilarity = q.value(3).toDouble();
        p.coverage = q.value(4).toDouble();
        p.offsetFrames = q.value(5).toInt();
        p.durationAMs = q.value(6).toLongLong();
        p.durationBMs = q.value(7).toLongLong();
        out.append(p);
    }
    return out;
}

void DuplicateStore::removeOrphanFingerprints()
{
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("DELETE FROM track_fingerprint WHERE NOT EXISTS"
                               " (SELECT 1 FROM tracks t WHERE t.content_hash = track_fingerprint.content_hash)")))
        qWarning() << "[duplicates] remove orphan fingerprints:" << q.lastError().text();
}

void DuplicateStore::removePairsForMissingTracks()
{
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("DELETE FROM duplicate_pair WHERE NOT EXISTS"
                               " (SELECT 1 FROM tracks t WHERE t.content_hash = duplicate_pair.a_hash)"
                               " OR NOT EXISTS (SELECT 1 FROM tracks t WHERE t.content_hash = duplicate_pair.b_hash)")))
        qWarning() << "[duplicates] remove orphan pairs:" << q.lastError().text();
}

void DuplicateStore::clearDerived()
{
    QSqlQuery q(m_db);
    q.exec(QStringLiteral("DELETE FROM duplicate_pair"));
    q.exec(QStringLiteral("DELETE FROM track_fingerprint"));
}
