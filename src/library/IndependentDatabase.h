#pragma once

#include "library/LibraryDatabase.h"
#include "library/LoudnessStore.h"
#include "playback/PlaybackOrigin.h"

#include <QMutex>
#include <QObject>
#include <QRecursiveMutex>
#include <QSqlDatabase>
#include <QString>

class QSqlQuery;

/*! 一张独立歌单的数据库。

    每个独立歌单在它的源目录下各有一个 SQLite 文件（固定文件名见 kDatabaseFileName），
    缓存该目录直接文件的元数据、封面、歌词与电平测量。
    表里没有内容哈希，也没有单独的路径列：音乐的键就是文件名本身，
    完整路径在访问时由目录与文件名拼出。

    文件消失时条目只置为不可用，不删行；文件回来时直接复用缓存；
    用户手动移除的条目另记 removed，不再被自动同步复活，直到清理数据库。
    音量均衡的配置、测量与逐曲偏移都在本文件内，与音乐库互不相干。 */
class IndependentDatabase : public QObject, public LoudnessStore, public PlaybackOrigin
{
    Q_OBJECT
public:
    static constexpr const char kDatabaseFileName[] = ".swizu-playlist.db";

    IndependentDatabase(qint64 playlistId, const QString &folder, QObject *parent = nullptr);
    ~IndependentDatabase() override;

    bool open(QString *error = nullptr);
    void close();
    /*! 歌单换了目录：关掉旧库连接，换到新目录下同一个固定文件名重新打开 */
    bool relocate(const QString &newFolder, QString *error = nullptr);

    qint64 playlistId() const { return m_playlistId; }
    QString folder() const { return m_folder; }
    QString databasePath() const;
    QString lastError() const { return m_lastError; }

    /*! 音乐库数据库：曲目加入音乐库后，读取时用它的元数据覆盖展示字段。
        只作为只读查询来源，不往音乐库写任何东西。 */
    void setLibraryDatabase(LibraryDatabase *library) { m_library = library; }

    /* ---- 曲目行 ---- */
    /*! 全部行；includeUnavailable=false 时只回可用条目（界面用） */
    QVector<TrackRecord> allRows(bool includeUnavailable) const;
    QVector<TrackRecord> availableTracks() const { return allRows(false); }
    TrackRecord track(qint64 id) const;
    TrackRecord trackByFilename(const QString &filename) const;
    int availableCount() const;
    int unavailableCount() const;

    bool insertTrack(const TrackRecord &rec, qint64 *newId = nullptr);
    bool setAvailable(qint64 id, bool available);
    bool setRemoved(qint64 id, bool removed);
    /*! 该独立歌单行登记的音乐库曲目 id；未登记或已清除时返回 0。 */
    qint64 libraryTrackId(qint64 trackId) const;
    /*! 登记或更新音乐库关联；libraryTrackId<=0 时清除关联。返回是否写入成功。 */
    bool setLibraryTrackId(qint64 trackId, qint64 libraryTrackId);
    /*! 整份写入独立歌单的显示顺序。orderedIds 是当前可用的行 id，按新顺序排列。 */
    bool saveTrackOrder(const QVector<qint64> &orderedIds);
    /*! 一键清理：删掉所有不可用行及其封面缓存，返回删掉的曲目行数 */
    int deleteUnavailable();
    /*! 同步时更新缓存元数据（例如文件还在但标签可被新插件读得更全）——目前用于重新读取 */
    bool updateMetadata(qint64 id, const TrackRecord &rec);

    /* ---- 缓存 ---- */
    bool saveCover(const QString &filename, const QByteArray &full, const QString &mime);
    QByteArray coverFull(const QString &filename) const;
    bool hasCover(const QString &filename) const;
    bool removeCover(const QString &filename);
    bool saveLyrics(qint64 trackId, const QString &format, const QString &content);
    bool lyricsOf(qint64 trackId, QString *format, QString *content) const;
    bool hasLyrics(qint64 trackId) const;

    /* ---- 均衡存储 ---- */
    LoudnessRecord trackLoudness(qint64 trackId) const override;
    bool saveTrackLoudness(qint64 trackId, const LoudnessRecord &rec) override;
    bool dropTrackLoudness(qint64 trackId) override;
    LoudnessSettings loudnessSettings() const override;
    bool saveLoudnessSettings(const LoudnessSettings &cfg) override;
    QHash<qint64, LoudnessRecord> allTrackLoudness() const override;
    double upperLoudnessBound(bool *ok = nullptr) const override;
    QHash<qint64, double> gainOffsets() const override;
    double gainOffset(qint64 trackId) const override;
    bool setGainOffset(qint64 trackId, double deltaDb) override;
    bool clearGainOffsets(const QVector<qint64> &trackIds = {}) override;
    QVector<qint64> tracksWithGainOffset() const override;

    /* ---- 作为播放器来源 ---- */
    QString originId() const override;
    int loudnessContext() const override { return int(m_playlistId); }
    void reportPathAttempt(const PlaybackTrack &track, const QString &okPath,
                           const QStringList &failed) override;
    QVector<PlaybackTrack> tracksForKeys(const QStringList &keys) override;
    QVector<PlaybackTrack> tracksForLocalIds(const QVector<qint64> &ids) override;
    LoudnessStore *loudnessStore() override { return this; }
    bool supportsPathRepair() const override { return false; }
    bool repairTrackPath(const PlaybackTrack &track, const QString &newPath,
                         PlaybackTrack *updated, QString *message) override;

    /* ---- 封面提供器在别的线程上按歌单号找数据库文件 ----
       只登记路径，取图线程自己开只读连接；不共享 QSqlDatabase 对象。 */
    static void registerCoverSource(qint64 playlistId, const QString &databasePath);
    static void unregisterCoverSource(qint64 playlistId, const QString &databasePath);
    static QString coverSource(qint64 playlistId);

    /*! 传给界面的完整封面地址：按歌单号 + 文件名的 URL 安全编码 */
    QString coverUrlFor(const QString &filename) const;
    PlaybackTrack toPlaybackTrack(const TrackRecord &t);

signals:
    void changed();

private:
    bool ensureSchema(QString *error);
    void setError(const QString &e);
    QSqlDatabase db() const;

    class WriteLock
    {
    public:
        explicit WriteLock(const IndependentDatabase *db);
        ~WriteLock();
        WriteLock(const WriteLock &) = delete;
        WriteLock &operator=(const WriteLock &) = delete;
    private:
        const IndependentDatabase *m_owner;
    };

    TrackRecord readRow(const QSqlQuery &q) const;
    QStringList coverFilenames(const QVector<qint64> &ids) const;

    qint64 m_playlistId = -1;
    QString m_folder;
    LibraryDatabase *m_library = nullptr;
    QString m_connection;
    QString m_lastError;

    QSqlDatabase m_db;
    mutable QHash<Qt::HANDLE, QSqlDatabase> m_threadDb;
    mutable QMutex m_threadDbLock;
    mutable QRecursiveMutex m_writeLock;
};
