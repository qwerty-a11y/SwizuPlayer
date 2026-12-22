#pragma once

#include "audio/FingerprintAnalyzer.h"

#include <QByteArray>
#include <QHash>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <QVector>

struct LibraryTrackInfo {
    qint64 id = -1;
    QString contentHash;
    QString path;
    QStringList paths;
    QString title;
    QString artist;
    QString album;
    qint64 durationMs = 0;
    qint64 fileSize = 0;
    QString codec;
    int sampleRate = 0;
    int channels = 0;
    int bitDepth = 0;
};

struct StoredFingerprintInfo {
    QString path;
    QString contentHash;   //!< 该物理文件自己的内容哈希
    int algoVersion = 0;
    qint64 durationMs = 0;
    int frameCount = 0;
    AudioQualitySnapshot quality;
    qint64 fileSize = 0;
    qint64 mtimeMs = 0;
    qint64 updatedAt = 0;
};

struct StoredPair {
    QString aPath;
    QString bPath;
    double wholeSimilarity = 0.0;
    double worstWindowSimilarity = 0.0;
    double coverage = 0.0;
    int offsetFrames = 0;
    qint64 durationAMs = 0;
    qint64 durationBMs = 0;
};

struct StoredFingerprintFailure {
    QString path;
    QString contentHash;
    int algoVersion = 0;
    qint64 fileSize = 0;
    qint64 mtimeMs = 0;
    bool cancelled = false;
    bool timedOut = false;
    QString reason;
};

/*! 查重派生数据的独立 SQLite 连接。

    LibraryDatabase 使用自己的主连接；这里用第二条连接访问同一数据库文件，
    可以按线程各自持有。只新增自己的表，不改 tracks/track_paths 的结构与语义。
    指纹以 content_hash 为身份：曲目内容被替换后旧指纹自动成为孤儿记录。 */
class DuplicateStore
{
public:
    DuplicateStore(QString dbPath, QString connectionName);
    ~DuplicateStore();

    bool open(QString *error = nullptr);
    void close();
    bool isOpen() const { return m_db.isOpen(); }

    QVector<LibraryTrackInfo> libraryTracks() const;
    QHash<QString, StoredFingerprintInfo> fingerprints() const;
    QByteArray fingerprintBlob(const QString &path) const;
    bool saveFingerprint(const QString &path, const QString &contentHash,
                         const FingerprintResult &result);
    bool saveFingerprintFailure(const QString &path, const QString &contentHash,
                                const FingerprintResult &result);
    QHash<QString, StoredFingerprintFailure> fingerprintFailures() const;
    QHash<QString, QString> pathIdentities() const;

    bool replacePairs(int schemaVersion, const QVector<StoredPair> &pairs);
    QVector<StoredPair> pairs(int schemaVersion) const;

    void removeOrphanFingerprints();
    void removePairsForMissingTracks();
    void clearDerived();
    void clearFingerprintFailures();

    /*! 把被导入的重复曲目整条并入已有曲目：路径、歌单引用与收藏一起转移，
        删除源曲目行。指纹按路径保存，不受影响。 */
    bool mergeTrackIntoTrack(qint64 sourceId, qint64 targetId);

private:
    bool ensureSchema(QString *error);

    QString m_path;
    QString m_connName;
    QSqlDatabase m_db;
};
