#include "BackupService.h"
#include "LibraryService.h"
#include "PlaylistService.h"
#include "DuplicateService.h"
#include "library/DuplicateStore.h"
#include "audio/FingerprintAnalyzer.h"
#include "platform/AppPaths.h"
#include "platform/AppTrash.h"
#include "MetadataDiff.h"

#include "library/LibraryDatabase.h"

#include <QtCore/private/qzipreader_p.h>
#include <QtCore/private/qzipwriter_p.h>

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QFuture>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QMimeDatabase>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QThread>
#include <QtConcurrent/QtConcurrentRun>

#include <atomic>
#include <cmath>
#include <memory>

namespace {

constexpr const char *kManifestName = "manifest.json";
constexpr const char *kDatabaseName = "library.db";
constexpr int kBackupVersion = 1;
constexpr char kSettingsName[] = "settings.ini";

struct AddonEntry { QString kind; QString relative; QString archivePath; };

struct ImportedRow {
    TrackRecord rec;
    QByteArray cover;
    QString coverMime;
    QString lyricsFormat;
    QString lyrics;
    QString audioRel;
    bool hasLoudness = false;
    LoudnessRecord loudness;
    double gainOffset = 0.0;
};

struct ImportedPlaylist {
    qint64 id = -1;
    QString name;
    qint64 coverTrackId = -1;
    QString coverHash;
    bool isSystem = false;
    qint64 createdAt = 0;
    QVector<qint64> trackIds;
};

struct ImportedData {
    QVector<ImportedRow> rows;
    QVector<ImportedPlaylist> playlists;
    QHash<QString, QPair<QByteArray, QString>> covers;
    int skippedIndependentPlaylists = 0;
    bool backupFeatureEnabled = false;
    QHash<QString, FingerprintResult> backupFingerprints;
    bool hasSettings = false;
    QVector<AddonEntry> addons;
};

struct ExportResult {
    bool ok = false;
    QString message;
};

struct PreparedImport {
    bool ok = false;
    QString error;
    std::shared_ptr<QTemporaryDir> tempDir;
    std::shared_ptr<ImportedData> data;
    QHash<QString, QString> audio;
    QVariantList conflicts;
    QStringList conflictKeys;
    bool waitingFeatureDecision = false;
};

struct ApplyResult {
    bool ok = false;
    QString message;
};

std::atomic<int> g_importConnectionSeq{0};

bool addFileToZip(QZipWriter &writer, const QString &archiveName, const QString &filePath)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    writer.addFile(archiveName, &file);
    return writer.status() == QZipWriter::NoError;
}

QString extensionForPath(const QString &path)
{
    QString ext = QFileInfo(path).suffix().toLower();
    ext.remove(QRegularExpression(QStringLiteral("[^a-z0-9]")));
    return ext;
}

QString existingTrackFile(LibraryDatabase *db, const TrackRecord &t)
{
    QStringList paths = db->trackPaths(t.contentHash);
    if (!t.path.isEmpty() && !paths.contains(t.path))
        paths.prepend(t.path);
    for (const QString &p : paths) {
        if (!p.isEmpty() && QFileInfo(p).isFile())
            return p;
    }
    return {};
}

ExportResult doExport(LibraryDatabase *db, const QString &targetDir, bool featureDedup)
{
    ExportResult result;
    QTemporaryDir temp;
    if (!temp.isValid()) {
        result.message = QStringLiteral("无法创建导出临时目录");
        return result;
    }

    const QString snapshot = temp.filePath(QString::fromLatin1(kDatabaseName));
    QString error;
    if (!db->backupTo(snapshot, &error)) {
        result.message = QStringLiteral("生成数据库快照失败：%1").arg(error);
        return result;
    }
    if (!featureDedup) {
        /* 特征信息是否进入备份只由软件当前是否开启特征去重决定，不另设开关。
           关闭时从快照里清掉派生指纹，避免备份携带未启用的特征数据。 */
        const QString cleanConn = QStringLiteral("swizu_backup_clean_%1").arg(++g_importConnectionSeq);
        {
            QSqlDatabase c = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), cleanConn);
            c.setDatabaseName(snapshot);
            if (c.open()) {
                QSqlQuery q(c);
                q.exec(QStringLiteral("DELETE FROM path_fingerprint"));
                q.exec(QStringLiteral("DELETE FROM path_fingerprint_failure"));
                q.exec(QStringLiteral("DELETE FROM acoustic_pair"));
                q.exec(QStringLiteral("DELETE FROM track_fingerprint"));
                q.exec(QStringLiteral("DELETE FROM duplicate_pair"));
                q.exec(QStringLiteral("VACUUM"));
                c.close();
            }
        }
        QSqlDatabase::removeDatabase(cleanConn);
    }

    const QVector<TrackRecord> tracks = db->allTracks();
    struct AudioEntry { QString hash; QString archivePath; QString sourcePath; };
    QVector<AudioEntry> entries;
    QSet<QString> seenHashes;
    int missingAudio = 0;

    QJsonArray audioArray;
    for (const TrackRecord &t : tracks) {
        if (t.contentHash.isEmpty() || seenHashes.contains(t.contentHash))
            continue;
        const QString source = existingTrackFile(db, t);
        if (source.isEmpty()) {
            ++missingAudio;
            continue;
        }
        seenHashes.insert(t.contentHash);
        const QString ext = extensionForPath(source);
        const QString archivePath = QStringLiteral("audio/") + t.contentHash
                                    + (ext.isEmpty() ? QString() : QStringLiteral(".") + ext);
        AudioEntry entry;
        entry.hash = t.contentHash;
        entry.archivePath = archivePath;
        entry.sourcePath = source;
        entries.append(entry);

        QJsonObject obj;
        obj.insert(QStringLiteral("hash"), t.contentHash);
        obj.insert(QStringLiteral("path"), archivePath);
        obj.insert(QStringLiteral("name"), QFileInfo(source).fileName());
        obj.insert(QStringLiteral("size"), QFileInfo(source).size());
        audioArray.append(obj);
    }

    QJsonObject manifest;
    QJsonArray addonArray;
    QVector<QPair<QString, QString>> stagedAddons;
    int addonFiles = 0;
    QHash<QString, int> addonCounts;
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList pluginRoots = AppPaths::pluginSearchDirs();
    const QString pluginDataRoot = QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath(QStringLiteral("plugin-data"));
    QSet<QString> seenAddons;
    auto collectAddonDir = [&](const QString &root, const QString &kind, const QString &archiveBase,
                               bool excludeBuiltIn) {
        QDir base(root);
        if (!base.exists()) return;
        const QStringList dirs = base.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QString &sub : dirs) {
            if (excludeBuiltIn && (sub.compare(QStringLiteral("ffmpeg"), Qt::CaseInsensitive) == 0
                                   || sub.compare(QStringLiteral("midi"), Qt::CaseInsensitive) == 0))
                continue;
            QDirIterator it(base.filePath(sub), QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString file = it.next();
                const QString rel = QDir(root).relativeFilePath(file);
                const QString archivePath = archiveBase + QLatin1Char('/') + rel;
                if (seenAddons.contains(archivePath)) {
                    qWarning().noquote() << "[backup] 跳过重复的插件备份项:" << archivePath;
                    continue;
                }
                seenAddons.insert(archivePath);
                stagedAddons.append(qMakePair(archivePath, file));
                QJsonObject ao;
                ao.insert(QStringLiteral("kind"), kind);
                ao.insert(QStringLiteral("relative"), rel);
                ao.insert(QStringLiteral("path"), archivePath);
                addonArray.append(ao);
                ++addonFiles;
                ++addonCounts[kind];
            }
        }
    };
    QString settingsForManifest;
    {
        const QString iniPath = temp.filePath(QString::fromLatin1(kSettingsName));
        QSettings dst(iniPath, QSettings::IniFormat);
        QSettings src;
        for (const QString &key : src.allKeys())
            dst.setValue(key, src.value(key));
        dst.sync();
        if (QFileInfo::exists(iniPath)) {
            stagedAddons.prepend(qMakePair(QString::fromLatin1(kSettingsName), iniPath));
            settingsForManifest = QString::fromLatin1(kSettingsName);
        }
    }
    for (const QString &pluginRoot : pluginRoots)
        collectAddonDir(pluginRoot, QStringLiteral("formatplugin"), QStringLiteral("addons/formatplugins"), true);
    collectAddonDir(pluginDataRoot, QStringLiteral("plugindata"), QStringLiteral("addons/plugin-data"), false);
    manifest.insert(QStringLiteral("settings"), settingsForManifest);
    manifest.insert(QStringLiteral("addons"), addonArray);
    manifest.insert(QStringLiteral("format"), QStringLiteral("swizu-backup"));
    manifest.insert(QStringLiteral("version"), kBackupVersion);
    manifest.insert(QStringLiteral("createdAt"), double(QDateTime::currentSecsSinceEpoch()));
    manifest.insert(QStringLiteral("database"), QString::fromLatin1(kDatabaseName));
    manifest.insert(QStringLiteral("audio"), audioArray);
    manifest.insert(QStringLiteral("featureDedup"), featureDedup);
    const QByteArray manifestData = QJsonDocument(manifest).toJson(QJsonDocument::Indented);

    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    QString archiveFile = QDir(targetDir).filePath(QStringLiteral("SwizuBackup-%1.zip").arg(stamp));
    int suffix = 2;
    while (QFileInfo::exists(archiveFile)) {
        archiveFile = QDir(targetDir).filePath(QStringLiteral("SwizuBackup-%1-%2.zip").arg(stamp).arg(suffix++));
    }

    {
        QZipWriter writer(archiveFile);
        writer.setCompressionPolicy(QZipWriter::NeverCompress);
        if (writer.status() != QZipWriter::NoError
            || !addFileToZip(writer, QString::fromLatin1(kDatabaseName), snapshot)) {
            result.message = QStringLiteral("无法创建备份归档");
            return result;
        }
        for (const AudioEntry &entry : entries) {
            if (!addFileToZip(writer, entry.archivePath, entry.sourcePath)) {
                writer.close();
                QFile::remove(archiveFile);
                result.message = QStringLiteral("写入归档失败：%1").arg(QFileInfo(entry.sourcePath).fileName());
                return result;
            }
        }
        for (const auto &addon : stagedAddons) {
            if (!addFileToZip(writer, addon.first, addon.second)) {
                writer.close(); QFile::remove(archiveFile);
                result.message = QStringLiteral("写入插件或设置归档失败");
                return result;
            }
        }
        writer.addFile(QString::fromLatin1(kManifestName), manifestData);
        writer.close();
        if (writer.status() != QZipWriter::NoError) {
            QFile::remove(archiveFile);
            result.message = QStringLiteral("关闭备份归档失败");
            return result;
        }
    }

    if (!QFileInfo::exists(archiveFile) || QFileInfo(archiveFile).size() <= 0) {
        QFile::remove(archiveFile);
        result.message = QStringLiteral("备份归档没有生成有效文件");
        return result;
    }

    result.ok = true;
    result.message = QStringLiteral("已导出所有数据到 %1（%2 首曲目）")
                         .arg(QDir::toNativeSeparators(archiveFile)).arg(entries.size());
    if (missingAudio > 0)
        result.message += QStringLiteral("，%1 首曲目源文件不可用未包含音频").arg(missingAudio);
    return result;
}

bool parseManifest(const QByteArray &bytes, QHash<QString, QString> &audio, bool *featureEnabled,
                   QVector<AddonEntry> *addons, bool *hasSettings, QString *error)
{
    QJsonParseError pe{};
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error)
            *error = QStringLiteral("manifest.json 格式错误");
        return false;
    }
    const QJsonObject obj = doc.object();
    if (obj.value(QStringLiteral("format")).toString() != QStringLiteral("swizu-backup")) {
        if (error)
            *error = QStringLiteral("不是 Swizu 备份归档");
        return false;
    }
    if (obj.value(QStringLiteral("version")).toInt() != kBackupVersion) {
        if (error)
            *error = QStringLiteral("备份版本不受支持");
        return false;
    }
    if (featureEnabled)
        *featureEnabled = obj.value(QStringLiteral("featureDedup")).toBool();
    if (hasSettings)
        *hasSettings = obj.value(QStringLiteral("settings")).toString() == QString::fromLatin1(kSettingsName);
    if (addons) {
        for (const QJsonValue &v : obj.value(QStringLiteral("addons")).toArray()) {
            const QJsonObject o = v.toObject();
            AddonEntry e;
            e.kind = o.value(QStringLiteral("kind")).toString();
            e.relative = o.value(QStringLiteral("relative")).toString();
            e.archivePath = o.value(QStringLiteral("path")).toString();
            if ((e.kind == QStringLiteral("formatplugin") || e.kind == QStringLiteral("plugindata"))
                && !e.relative.isEmpty() && !e.archivePath.isEmpty()
                && !QDir::isAbsolutePath(e.relative)
                && !e.relative.split(QLatin1Char('/')).contains(QStringLiteral("..")))
                addons->append(e);
        }
    }
    for (const QJsonValue &v : obj.value(QStringLiteral("audio")).toArray()) {
        const QJsonObject a = v.toObject();
        const QString hash = a.value(QStringLiteral("hash")).toString();
        const QString path = a.value(QStringLiteral("path")).toString();
        if (hash.isEmpty() || path.isEmpty())
            continue;
        if (QDir::isAbsolutePath(path) || path.split(QLatin1Char('/')).contains(QStringLiteral(".."))) {
            if (error)
                *error = QStringLiteral("备份清单包含非法路径");
            return false;
        }
        audio.insert(hash, path);
    }
    return true;
}

bool extractArchive(const QString &archiveFile, const QString &destDir,
                    QHash<QString, QString> &audio, bool *featureEnabled,
                    QVector<AddonEntry> *addons, bool *hasSettings, QString *error)
{
    const QFileInfo archiveInfo(archiveFile);
    if (!archiveInfo.isFile()) { if (error) *error = QStringLiteral("备份文件不存在"); return false; }
    QZipReader reader(archiveFile);
    if (!reader.isReadable()) { if (error) *error = QStringLiteral("无法读取备份归档"); return false; }
    for (const QZipReader::FileInfo &info : reader.fileInfoList()) {
        const QString p = info.filePath;
        if (QDir::isAbsolutePath(p) || p.split(QLatin1Char('/')).contains(QStringLiteral(".."))) {
            if (error) *error = QStringLiteral("备份归档包含非法条目");
            return false;
        }
    }
    /* 只取清单和数据库；音频条目不在这里解压，只有确定需要入库的才按需读取。 */
    const QByteArray bytes = reader.fileData(QString::fromLatin1(kManifestName));
    if (bytes.isEmpty()) { if (error) *error = QStringLiteral("备份缺少 manifest.json"); return false; }
    if (!parseManifest(bytes, audio, featureEnabled, addons, hasSettings, error)) return false;
    const QByteArray dbBytes = reader.fileData(QString::fromLatin1(kDatabaseName));
    if (dbBytes.isEmpty()) { if (error) *error = QStringLiteral("备份缺少数据库文件"); return false; }
    QSaveFile dbFile(QDir(destDir).filePath(QString::fromLatin1(kDatabaseName)));
    if (!dbFile.open(QIODevice::WriteOnly) || dbFile.write(dbBytes) != dbBytes.size() || !dbFile.commit()) {
        if (error) *error = QStringLiteral("无法解出备份数据库");
        return false;
    }
    reader.close();
    return true;
}

bool readImportedDatabase(const QString &dbPath, ImportedData &out, QString *error)
{
    const QString connName = QStringLiteral("swizu_import_%1").arg(++g_importConnectionSeq);
    bool ok = true;
    {
        QSqlDatabase imp = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connName);
        imp.setDatabaseName(dbPath);
        if (!imp.open()) {
            if (error)
                *error = imp.lastError().text();
            ok = false;
        }

        QHash<QString, QPair<QByteArray, QString>> covers;
        QHash<qint64, QPair<QString, QString>> lyrics;
        QHash<qint64, LoudnessRecord> loudness;
        QHash<qint64, double> offsets;
        QHash<qint64, ImportedPlaylist> playlists;

        if (ok) {
            QSqlQuery q(imp);
            if (!q.exec(QStringLiteral(
                    "SELECT id, path, content_hash, container, codec, title, artist, album,"
                    " duration_ms, sample_rate, channels, bit_depth, file_size, added_at,"
                    " cover_path, liked, extra FROM tracks ORDER BY id"))) {
                if (error)
                    *error = q.lastError().text();
                ok = false;
            } else {
                while (q.next()) {
                    ImportedRow row;
                    TrackRecord &t = row.rec;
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
                    out.rows.append(row);
                }
            }
        }

        if (ok) {
            QSqlQuery cq(imp);
            if (cq.exec(QStringLiteral("SELECT content_hash, full, mime FROM cover_cache"))) {
                while (cq.next())
                    covers.insert(cq.value(0).toString(),
                                  qMakePair(cq.value(1).toByteArray(), cq.value(2).toString()));
            }
            QSqlQuery lq(imp);
            if (lq.exec(QStringLiteral("SELECT track_id, format, content FROM lyrics"))) {
                while (lq.next())
                    lyrics.insert(lq.value(0).toLongLong(),
                                  qMakePair(lq.value(1).toString(), lq.value(2).toString()));
            }
            QSqlQuery lr(imp);
            if (lr.exec(QStringLiteral(
                    "SELECT track_id, peak_db, sparsity_db, lufs_bs1770, lufs_sparsity, envelope, version"
                    " FROM track_loudness"))) {
                while (lr.next()) {
                    LoudnessRecord rec;
                    rec.peakDb = lr.value(1).toDouble();
                    rec.sparsityDb = lr.value(2).toDouble();
                    rec.lufsBs1770 = lr.value(3).toDouble();
                    rec.lufsSparsity = lr.value(4).toDouble();
                    rec.envelope = lr.value(5).toByteArray();
                    rec.version = lr.value(6).toInt();
                    rec.valid = true;
                    loudness.insert(lr.value(0).toLongLong(), rec);
                }
            }
            QSqlQuery gq(imp);
            if (gq.exec(QStringLiteral("SELECT track_id, delta_db FROM track_gain_offset"))) {
                while (gq.next())
                    offsets.insert(gq.value(0).toLongLong(), gq.value(1).toDouble());
            }
            QSqlQuery pq(imp);
            if (pq.exec(QStringLiteral(
                    "SELECT p.id, p.name, p.cover_track_id, p.cover_hash, p.is_system, p.created_at"
                    " FROM playlists p WHERE NOT EXISTS"
                    " (SELECT 1 FROM independent_playlists ip WHERE ip.playlist_id = p.id)"
                    " ORDER BY p.id"))) {
                while (pq.next()) {
                    ImportedPlaylist ip;
                    ip.id = pq.value(0).toLongLong();
                    ip.name = pq.value(1).toString();
                    ip.coverTrackId = pq.value(2).toLongLong();
                    ip.coverHash = pq.value(3).toString();
                    ip.isSystem = pq.value(4).toInt() != 0;
                    ip.createdAt = pq.value(5).toLongLong();
                    playlists.insert(ip.id, ip);
                }
            }
            QSqlQuery iq(imp);
            if (iq.exec(QStringLiteral(
                    "SELECT playlist_id, track_id FROM playlist_items ORDER BY playlist_id, position"))) {
                while (iq.next()) {
                    const qint64 pid = iq.value(0).toLongLong();
                    if (playlists.contains(pid))
                        playlists[pid].trackIds.append(iq.value(1).toLongLong());
                }
            }
            QSqlQuery sq(imp);
            if (sq.exec(QStringLiteral("SELECT COUNT(*) FROM independent_playlists")) && sq.next())
                out.skippedIndependentPlaylists = sq.value(0).toInt();
        }

        if (ok) {
            out.covers = covers;
            for (ImportedRow &row : out.rows) {
                row.cover = covers.value(row.rec.contentHash).first;
                row.coverMime = covers.value(row.rec.contentHash).second;
                const auto lyr = lyrics.constFind(row.rec.id);
                if (lyr != lyrics.constEnd()) {
                    row.lyricsFormat = lyr->first;
                    row.lyrics = lyr->second;
                }
                row.hasLoudness = loudness.contains(row.rec.id);
                if (row.hasLoudness)
                    row.loudness = loudness.value(row.rec.id);
                row.gainOffset = offsets.value(row.rec.id, 0.0);
            }
            for (const auto &ip : playlists)
                out.playlists.append(ip);
        }
        imp.close();
    }
    QSqlDatabase::removeDatabase(connName);
    return ok;
}

QVariantMap conflictMap(const TrackRecord &current, const ImportedRow &row, const QVariantList &diffRows,
                        const QString &subtitle)
{
    QVariantMap conflict;
    conflict.insert(QStringLiteral("key"), row.rec.contentHash);
    conflict.insert(QStringLiteral("title"), current.title.isEmpty() ? row.rec.title : current.title);
    conflict.insert(QStringLiteral("subtitle"), subtitle);
    conflict.insert(QStringLiteral("rows"), diffRows);
    return conflict;
}

PreparedImport prepareImport(LibraryDatabase *db, const QString &archiveFile)
{
    PreparedImport result;
    result.tempDir = std::make_shared<QTemporaryDir>();
    if (!result.tempDir->isValid()) {
        result.error = QStringLiteral("无法创建导入临时目录");
        return result;
    }
    bool backupFeature = false;
    QVector<AddonEntry> manifestAddons;
    bool manifestHasSettings = false;
    if (!extractArchive(archiveFile, result.tempDir->path(), result.audio, &backupFeature,
                        &manifestAddons, &manifestHasSettings, &result.error))
        return result;

    result.data = std::make_shared<ImportedData>();
    if (!readImportedDatabase(result.tempDir->filePath(QString::fromLatin1(kDatabaseName)),
                              *result.data, &result.error))
        return result;
    result.data->backupFeatureEnabled = backupFeature;
    result.data->addons = manifestAddons;
    result.data->hasSettings = manifestHasSettings;
    /* 备份开启特征查重时，快照里按路径保存的指纹可以作为导入时的复用数据。 */
    if (backupFeature) {
        const QString connName = QStringLiteral("swizu_import_fp_%1").arg(++g_importConnectionSeq);
        {
            QSqlDatabase imp = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connName);
            imp.setDatabaseName(result.tempDir->filePath(QString::fromLatin1(kDatabaseName)));
            if (imp.open()) {
                QSqlQuery fq(imp);
                if (fq.exec(QStringLiteral("SELECT content_hash, algo_version, duration_ms, frame_count, fingerprint,"
                                           " file_size, mtime_ms, quality_valid, quality FROM path_fingerprint"))) {
                    while (fq.next()) {
                        if (fq.value(1).toInt() != FingerprintAnalyzer::kSchemaVersion)
                            continue;
                        FingerprintResult fr;
                        fr.ok = true;
                        fr.durationMs = fq.value(2).toLongLong();
                        fr.frameCount = fq.value(3).toInt();
                        fr.compressed = fq.value(4).toByteArray();
                        fr.fileSize = fq.value(5).toLongLong();
                        fr.mtimeMs = fq.value(6).toLongLong();
                        const QJsonObject qo = QJsonDocument::fromJson(fq.value(8).toString().toUtf8()).object();
                        fr.quality.codec = qo.value(QStringLiteral("codec")).toString();
                        fr.quality.lossless = qo.value(QStringLiteral("lossless")).toBool();
                        fr.quality.sampleRate = qo.value(QStringLiteral("sampleRate")).toInt();
                        fr.quality.channels = qo.value(QStringLiteral("channels")).toInt();
                        fr.quality.bitDepth = qo.value(QStringLiteral("bitDepth")).toInt();
                        fr.quality.bitRate = qint64(qo.value(QStringLiteral("bitRate")).toDouble());
                        fr.quality.valid = fq.value(7).toInt() != 0;
                        if (!fr.compressed.isEmpty() && fr.frameCount >= FingerprintComparator::kMinFrames)
                            result.data->backupFingerprints.insert(fq.value(0).toString(), fr);
                    }
                }
                imp.close();
            }
        }
        QSqlDatabase::removeDatabase(connName);
    }

    for (ImportedRow &row : result.data->rows) {
        row.audioRel = result.audio.value(row.rec.contentHash);
        /* 音频条目按需解压，准备阶段不检查/不展开音频本体。 */
    }

    for (const ImportedRow &row : result.data->rows) {
        const TrackRecord current = db->trackByHash(row.rec.contentHash);
        if (current.id <= 0)
            continue;
        const QByteArray currentCover = db->coverFull(row.rec.contentHash);
        QString currentLyricsFormat;
        QString currentLyrics;
        db->lyricsOf(current.id, &currentLyricsFormat, &currentLyrics);
        bool different = false;
        const QVariantList diff = MetadataDiff::diffRows(
            current, currentCover, QString(), currentLyricsFormat, currentLyrics,
            row.rec, row.cover, row.coverMime, row.lyricsFormat, row.lyrics, &different);
        if (!different)
            continue;
        result.conflicts.append(conflictMap(current, row, diff,
                                            QStringLiteral("整体数据导入 · 与当前音乐库曲目元数据不同")));
        result.conflictKeys.append(row.rec.contentHash);
    }
    result.ok = true;
    return result;
}

QString installImportedAudio(const QString &archiveFile, const QString &audioRel,
                             const QString &hash, const QString &managedDir)
{
    if (audioRel.isEmpty() || hash.isEmpty())
        return {};
    const QString cleanRel = QDir::cleanPath(audioRel);
    if (cleanRel.startsWith(QStringLiteral("..")) || QDir::isAbsolutePath(cleanRel))
        return {};
    if (!QDir().mkpath(managedDir))
        return {};
    const QString ext = extensionForPath(cleanRel);
    const QString dest = QDir(managedDir).filePath(hash + (ext.isEmpty() ? QString() : QStringLiteral(".") + ext));
    QZipReader reader(archiveFile);
    if (!reader.isReadable())
        return {};
    /* 只有确实需要入库的音频才读取对应条目；哈希匹配的已有曲目完全不解压。 */
    const QByteArray bytes = reader.fileData(cleanRel);
    reader.close();
    if (bytes.isEmpty())
        return {};
    if (QFileInfo::exists(dest) && QFileInfo(dest).size() == bytes.size())
        return dest;
    const QString part = dest + QStringLiteral(".part");
    QSaveFile out(part);
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit()) {
        QFile::remove(part);
        return {};
    }
    QFile::remove(dest);
    if (!QFile::rename(part, dest)) { QFile::remove(part); return {}; }
    return dest;
}

ApplyResult applyImported(LibraryDatabase *db, const ImportedData &data, const QString &archiveFile,
                          const QHash<QString, QString> &audioMap,
                          const QHash<QString, bool> &useImported, bool useFeatureDedup)
{
    ApplyResult result;
    const QVector<TrackRecord> existingTracks = db->allTracks();
    QHash<QString, TrackRecord> currentByHash;
    for (const TrackRecord &t : existingTracks) {
        if (!t.contentHash.isEmpty())
            currentByHash.insert(t.contentHash, t);
    }
    const QString managedDir = QDir(QFileInfo(db->filePath()).absolutePath()).filePath(QStringLiteral("imported-media"));

    /* 启用特征去重时复用备份内的指纹；缺失的才为压缩包音频补算。 */
    std::unique_ptr<DuplicateStore> fpStore;
    QHash<QString, QString> fpOwner; // path -> target track content_hash
    QHash<qint64, QString> trackKeyById;
    QHash<QString, qint64> idByKey;
    if (useFeatureDedup) {
        fpStore = std::make_unique<DuplicateStore>(
            db->filePath(), QStringLiteral("swizu_backup_fp_%1").arg(++g_importConnectionSeq));
        QString fe;
        if (!fpStore->open(&fe)) fpStore.reset();
    }
    if (fpStore) {
        for (const TrackRecord &t : existingTracks) {
            trackKeyById.insert(t.id, t.contentHash);
            idByKey.insert(t.contentHash, t.id);
        }
        for (const TrackRecord &t : existingTracks) {
            const QStringList tps = db->trackPaths(t.contentHash);
            for (const QString &p : tps) {
                fpOwner.insert(p, t.contentHash);
                if (!fpStore->fingerprints().contains(p) && QFileInfo::exists(p)) {
                    std::atomic_bool cancel{false};
                    const FingerprintResult fr = FingerprintAnalyzer::analyze(p, 180000, cancel);
                    if (fr.ok) fpStore->saveFingerprint(p, db->pathContentHash(p).isEmpty() ? t.contentHash : db->pathContentHash(p), fr);
                    else if (!fr.cancelled) fpStore->saveFingerprintFailure(p, t.contentHash, fr);
                }
            }
        }
    }

    QHash<qint64, qint64> importedIdToCurrent;
    QSet<qint64> likedIds;
    int added = 0, reused = 0, applied = 0, missingAudio = 0, failed = 0;

    for (const ImportedRow &row : data.rows) {
        const QString hash = row.rec.contentHash;
        if (hash.isEmpty())
            continue;
        const auto it = currentByHash.constFind(hash);
        if (it == currentByHash.constEnd()) {
            const QString audio = installImportedAudio(archiveFile, audioMap.value(hash), hash, managedDir);
            if (audio.isEmpty()) {
                ++missingAudio;
                continue;
            }
            FingerprintResult incomingFp;
            bool hasIncomingFp = false;
            if (fpStore) {
                const auto bit = data.backupFingerprints.constFind(hash);
                if (bit != data.backupFingerprints.cend()) {
                    incomingFp = bit.value();
                    incomingFp.ok = true;
                    incomingFp.fileSize = QFileInfo(audio).size();
                    incomingFp.mtimeMs = QFileInfo(audio).lastModified().toMSecsSinceEpoch();
                    hasIncomingFp = true;
                } else {
                    std::atomic_bool cancel{false};
                    incomingFp = FingerprintAnalyzer::analyze(audio, 180000, cancel);
                    hasIncomingFp = incomingFp.ok;
                    if (!incomingFp.ok && !incomingFp.cancelled)
                        fpStore->saveFingerprintFailure(audio, hash, incomingFp);
                }
                if (hasIncomingFp) {
                    QVector<quint32> rawIn;
                    if (FingerprintComparator::decode(incomingFp.compressed, &rawIn)) {
                        const auto liveFps = fpStore->fingerprints();
                        qint64 bestTarget = -1;
                        double best = -1.0;
                        for (auto fit = liveFps.constBegin(); fit != liveFps.constEnd(); ++fit) {
                            if (fit->algoVersion != FingerprintAnalyzer::kSchemaVersion)
                                continue;
                            const QString targetKey = fpOwner.value(fit.key());
                            if (targetKey.isEmpty())
                                continue;
                            QVector<quint32> rawOther;
                            if (!FingerprintComparator::decode(fpStore->fingerprintBlob(fit.key()), &rawOther))
                                continue;
                            const FingerprintMatchMetrics mm = FingerprintComparator::compare(
                                rawIn, rawOther, incomingFp.durationMs, fit->durationMs);
                            if (!mm.passed)
                                continue;
                            const qint64 tid = idByKey.value(targetKey, -1);
                            if (tid > 0 && mm.wholeSimilarity > best) {
                                best = mm.wholeSimilarity;
                                bestTarget = tid;
                            }
                        }
                        if (bestTarget > 0) {
                            const TrackRecord target = db->track(bestTarget);
                            if (target.id > 0) {
                                db->addTrackPathAs(target.contentHash, audio, hash,
                                                   incomingFp.durationMs > 0 ? incomingFp.durationMs : row.rec.durationMs);
                                fpStore->saveFingerprint(audio, hash, incomingFp);
                                fpOwner.insert(audio, target.contentHash);
                                if (row.rec.liked) db->setLiked(target.id, true);
                                if (!db->hasLyrics(target.id) && !row.lyrics.isEmpty())
                                    db->saveLyrics(target.id, row.lyricsFormat.isEmpty() ? QStringLiteral("lrc") : row.lyricsFormat, row.lyrics);
                                importedIdToCurrent.insert(row.rec.id, target.id);
                                ++reused;
                                continue;
                            }
                        }
                    }
                }
            }
            TrackRecord rec = row.rec;
            rec.id = -1;
            rec.path = audio;
            rec.fileSize = QFileInfo(audio).size();
            rec.contentHash = hash;
            QString error;
            const qint64 newId = db->insertTrack(rec, &error);
            if (newId <= 0) {
                ++failed;
                continue;
            }
            db->addTrackPathAs(hash, audio, hash, row.rec.durationMs);
            idByKey.insert(hash, newId);
            if (fpStore) {
                fpOwner.insert(audio, hash);
                if (hasIncomingFp)
                    fpStore->saveFingerprint(audio, hash, incomingFp);
            }
            if (row.rec.liked) {
                db->setLiked(newId, true);
                likedIds.insert(newId);
            }
            if (!row.cover.isEmpty())
                db->saveCover(hash, row.cover, row.coverMime);
            if (!row.lyrics.isEmpty())
                db->saveLyrics(newId, row.lyricsFormat.isEmpty() ? QStringLiteral("lrc") : row.lyricsFormat,
                               row.lyrics);
            if (row.hasLoudness)
                db->saveTrackLoudness(newId, row.loudness);
            if (std::abs(row.gainOffset) >= 0.001)
                db->setGainOffset(newId, row.gainOffset);
            importedIdToCurrent.insert(row.rec.id, newId);
            ++added;
            continue;
        }

        const TrackRecord current = it.value();
        importedIdToCurrent.insert(row.rec.id, current.id);
        ++reused;

        if (useImported.value(hash, false)) {
            TrackRecord updated = current;
            updated.title = row.rec.title;
            updated.artist = row.rec.artist;
            updated.album = row.rec.album;
            updated.container = row.rec.container;
            updated.codec = row.rec.codec;
            updated.durationMs = row.rec.durationMs;
            updated.sampleRate = row.rec.sampleRate;
            updated.channels = row.rec.channels;
            updated.bitDepth = row.rec.bitDepth;
            updated.extra = row.rec.extra;
            updated.coverPath = row.rec.coverPath;
            if (db->applyImportedMetadata(current.id, updated, row.cover, row.coverMime,
                                          row.lyricsFormat, row.lyrics))
                ++applied;
            else
                ++failed;
        }
        if (row.rec.liked && !current.liked) {
            db->setLiked(current.id, true);
            likedIds.insert(current.id);
        }

        /* 哈希已命中：直接使用音乐库现有内容，绝不解压备份包里的音频。 */

        if (row.hasLoudness && !db->trackLoudness(current.id).valid)
            db->saveTrackLoudness(current.id, row.loudness);
        if (std::abs(row.gainOffset) >= 0.001 && std::abs(db->gainOffset(current.id)) < 0.001)
            db->setGainOffset(current.id, row.gainOffset);
    }

    const qint64 likedPlaylistId = db->ensureLikedPlaylist();
    for (qint64 id : likedIds) {
        if (likedPlaylistId > 0)
            db->addTrackToPlaylist(likedPlaylistId, id);
    }

    QHash<QString, qint64> regularByName;
    for (const PlaylistRecord &p : db->playlists()) {
        if (!p.isSystem && !p.independent)
            regularByName.insert(p.name, p.id);
    }
    int playlistsAdded = 0, playlistsMerged = 0;
    for (const ImportedPlaylist &ip : data.playlists) {
        qint64 targetId = -1;
        bool created = false;
        if (ip.isSystem) {
            targetId = likedPlaylistId;
        } else {
            const auto found = regularByName.constFind(ip.name);
            if (found != regularByName.constEnd()) {
                targetId = found.value();
            } else {
                const QByteArray full = data.covers.value(ip.coverHash).first;
                const QString mime = data.covers.value(ip.coverHash).second;
                targetId = db->createPlaylist(ip.name, ip.coverHash, full, mime);
                if (targetId > 0) {
                    regularByName.insert(ip.name, targetId);
                    created = true;
                    ++playlistsAdded;
                }
            }
        }
        if (targetId <= 0)
            continue;
        bool addedItem = false;
        for (qint64 importedTrackId : ip.trackIds) {
            const auto mapped = importedIdToCurrent.constFind(importedTrackId);
            if (mapped == importedIdToCurrent.constEnd())
                continue;
            if (ip.isSystem) {
                db->setLiked(mapped.value(), true);
                db->addTrackToPlaylist(targetId, mapped.value());
            } else {
                db->addTrackToPlaylist(targetId, mapped.value());
            }
            addedItem = true;
        }
        if (!created && addedItem && !ip.isSystem)
            ++playlistsMerged;
    }

    int settingsRestored = 0, addonsRestored = 0, addonsFailed = 0;
    /* 恢复软件设置到当前用户的 QSettings；下次启动（或相应界面重新读取）时生效。 */
    if (data.hasSettings) {
        const QByteArray iniBytes = QZipReader(archiveFile).fileData(QString::fromLatin1(kSettingsName));
        if (!iniBytes.isEmpty()) {
            const QString iniPath = QDir(QFileInfo(db->filePath()).absolutePath()).filePath(QStringLiteral(".swizu-settings-import.ini"));
            QSaveFile sf(iniPath);
            if (sf.open(QIODevice::WriteOnly) && sf.write(iniBytes) == iniBytes.size() && sf.commit()) {
                QSettings imp(iniPath, QSettings::IniFormat);
                QSettings dst;
                for (const QString &key : imp.allKeys()) {
                    dst.setValue(key, imp.value(key));
                    ++settingsRestored;
                }
                dst.sync();
            }
            QFile::remove(iniPath);
        }
    }
    /* 恢复第三方格式插件和插件数据；内置 ffmpeg/midi 不进入备份，也拒绝从备份写回。 */
    if (!data.addons.isEmpty()) {
        QZipReader reader(archiveFile);
        const QString pluginBase = AppPaths::pluginWriteDir();
        const QString dataBase = QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath(QStringLiteral("plugin-data"));
        for (const AddonEntry &e : data.addons) {
            if (e.kind == QStringLiteral("formatplugin")) {
                const QString first = e.relative.section(QLatin1Char('/'), 0, 0);
                if (first.compare(QStringLiteral("ffmpeg"), Qt::CaseInsensitive) == 0
                    || first.compare(QStringLiteral("midi"), Qt::CaseInsensitive) == 0) { ++addonsFailed; continue; }
            }
            const QString dest = (e.kind == QStringLiteral("formatplugin") ? pluginBase : dataBase)
                                 + QLatin1Char('/') + e.relative;
            const QByteArray bytes = reader.fileData(e.archivePath);
            if (bytes.isEmpty()) {
                qWarning().noquote() << "[backup] 备份中的插件文件为空:" << e.archivePath;
                ++addonsFailed;
                continue;
            }
            if (!QDir().mkpath(QFileInfo(dest).absolutePath())) {
                qWarning().noquote() << "[backup] 无法创建插件目录:" << QFileInfo(dest).absolutePath();
                ++addonsFailed;
                continue;
            }
            QSaveFile out(dest);
            if (out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size() && out.commit()) {
                ++addonsRestored;
            } else {
                qWarning().noquote() << "[backup] 写入插件文件失败:" << dest << out.errorString();
                ++addonsFailed;
            }
        }
        reader.close();
    }

    result.ok = true;
    result.message = QStringLiteral("导入完成：新增 %1 首，合并已有 %2 首").arg(added).arg(reused);
    if (applied > 0)
        result.message += QStringLiteral("，按导入更新 %1 首元数据").arg(applied);
    if (playlistsAdded > 0)
        result.message += QStringLiteral("，新增 %1 个歌单").arg(playlistsAdded);
    if (playlistsMerged > 0)
        result.message += QStringLiteral("，合并 %1 个同名歌单").arg(playlistsMerged);
    if (missingAudio > 0)
        result.message += QStringLiteral("，%1 首缺少可用音频").arg(missingAudio);
    if (failed > 0)
        result.message += QStringLiteral("，%1 项写入失败").arg(failed);
    if (data.skippedIndependentPlaylists > 0)
        result.message += QStringLiteral("，跳过 %1 张独立歌单（其目录不属于音乐库备份）")
                              .arg(data.skippedIndependentPlaylists);
    if (settingsRestored > 0)
        result.message += QStringLiteral("，恢复 %1 项软件设置（重启后完整生效）").arg(settingsRestored);
    if (addonsRestored > 0 || addonsFailed > 0)
        result.message += QStringLiteral("，恢复第三方插件文件 %1 个").arg(addonsRestored);
    if (addonsFailed > 0)
        result.message += QStringLiteral("，%1 个插件文件写入失败（可能没有写入安装目录的权限）").arg(addonsFailed);
    return result;
}

} // namespace

class BackupService::Private
{
public:
    LibraryDatabase *db = nullptr;
    LibraryService *library = nullptr;
    PlaylistService *playlists = nullptr;
    DuplicateService *duplicates = nullptr;
    bool busy = false;
    QString status;
    QFuture<void> task;
    QString archiveFile;
    std::shared_ptr<QTemporaryDir> tempDir;
    std::shared_ptr<ImportedData> pendingData;
    QHash<QString, QString> pendingAudio;
    QStringList pendingKeys;
    QVariantList pendingConflicts;
    bool pendingFeatureDecision = false;
    bool pendingUseFeature = false;

    void setBusy(BackupService *q, bool value)
    {
        if (busy == value) return;
        busy = value;
        emit q->busyChanged();
    }
    void setStatus(BackupService *q, const QString &text)
    {
        if (status == text) return;
        status = text;
        emit q->statusChanged();
    }
    void clearPending()
    {
        pendingData.reset(); pendingAudio.clear(); pendingKeys.clear(); pendingConflicts.clear();
        tempDir.reset(); pendingFeatureDecision = false; pendingUseFeature = false;
    }
    void finishApply(BackupService *q, const ApplyResult &res)
    {
        clearPending(); archiveFile.clear(); setBusy(q, false); setStatus(q, QString());
        if (res.ok) {
            if (library) library->reload();
            if (playlists) playlists->reload();
            emit q->dataReloaded();
        }
        emit q->notice(res.message);
    }
    void startApply(BackupService *q, std::shared_ptr<ImportedData> data,
                    std::shared_ptr<QTemporaryDir> temp, const QHash<QString, QString> &audio,
                    const QHash<QString, bool> &decisions)
    {
        setBusy(q, true); setStatus(q, QStringLiteral("正在合并导入数据…"));
        LibraryDatabase *dbPtr = db; const QString archive = archiveFile; const bool useFeature = pendingUseFeature;
        task = QtConcurrent::run([q, this, dbPtr, data, temp, audio, decisions, archive, useFeature]() {
            const ApplyResult res = applyImported(dbPtr, *data, archive, audio, decisions, useFeature);
            QMetaObject::invokeMethod(q, [q, this, res]() { finishApply(q, res); }, Qt::QueuedConnection);
        });
    }
    void continueAfterFeature(BackupService *q)
    {
        pendingUseFeature = duplicates && duplicates->enabled();
        if (!pendingConflicts.isEmpty()) {
            setBusy(q, false);
            setStatus(q, QStringLiteral("发现 %1 个元数据冲突，等待选择").arg(pendingConflicts.size()));
            emit q->importConflictsRequested(pendingConflicts);
            return;
        }
        startApply(q, pendingData, tempDir, pendingAudio, {});
    }
    void handlePrepared(BackupService *q, PreparedImport res)
    {
        if (!res.ok) {
            clearPending(); setBusy(q, false); setStatus(q, QString());
            emit q->notice(QStringLiteral("导入失败：%1").arg(res.error));
            return;
        }
        tempDir = res.tempDir; pendingData = res.data; pendingAudio = res.audio;
        pendingKeys = res.conflictKeys; pendingConflicts = res.conflicts;
        const bool deviceOn = duplicates && duplicates->enabled();
        if (res.data->backupFeatureEnabled && !deviceOn) {
            pendingFeatureDecision = true; setBusy(q, false);
            setStatus(q, QStringLiteral("备份已开启特征去重，等待确认是否在当前软件开启"));
            emit q->featureDecisionChanged(); emit q->importFeatureDecisionRequested();
            return;
        }
        pendingFeatureDecision = false; emit q->featureDecisionChanged();
        continueAfterFeature(q);
    }
};

BackupService::BackupService(LibraryDatabase *db, LibraryService *library,
                             PlaylistService *playlists, QObject *parent)
    : QObject(parent)
    , d(new Private)
{
    d->db = db;
    d->library = library;
    d->playlists = playlists;
}

BackupService::~BackupService()
{
    if (d && d->task.isRunning())
        d->task.waitForFinished();
}

void BackupService::setDuplicates(DuplicateService *duplicates) { d->duplicates = duplicates; }
bool BackupService::waitingFeatureDecision() const { return d->pendingFeatureDecision; }

bool BackupService::busy() const { return d->busy; }
QString BackupService::status() const { return d->status; }

bool BackupService::exportAllData(const QUrl &targetFolder)
{
    if (d->busy) {
        emit notice(QStringLiteral("当前有数据操作正在进行，请稍候"));
        return false;
    }
    if (!targetFolder.isLocalFile()) {
        emit notice(QStringLiteral("请选择有效的导出目录"));
        return false;
    }
    const QString targetDir = QDir(targetFolder.toLocalFile()).absolutePath();
    if (!QDir().mkpath(targetDir)) {
        emit notice(QStringLiteral("导出目录不存在或无法创建"));
        return false;
    }

    d->setBusy(this, true);
    d->setStatus(this, QStringLiteral("正在导出所有数据…"));
    LibraryDatabase *db = d->db;
    const bool featureDedup = d->duplicates && d->duplicates->enabled();
    d->task = QtConcurrent::run([this, db, targetDir, featureDedup]() {
        const ExportResult res = doExport(db, targetDir, featureDedup);
        QMetaObject::invokeMethod(this, [this, res]() {
            d->setBusy(this, false);
            d->setStatus(this, QString());
            emit notice(res.message);
        }, Qt::QueuedConnection);
    });
    return true;
}

bool BackupService::importAllData(const QUrl &archiveFile)
{
    if (d->busy) {
        emit notice(QStringLiteral("当前有数据操作正在进行，请稍候"));
        return false;
    }
    if (!archiveFile.isLocalFile() || !QFileInfo(archiveFile.toLocalFile()).isFile()) {
        emit notice(QStringLiteral("请选择有效的备份文件"));
        return false;
    }
    if (d->pendingData) {
        d->clearPending();
    }

    d->setBusy(this, true);
    d->setStatus(this, QStringLiteral("正在读取备份数据…"));
    const QString archive = archiveFile.toLocalFile();
    d->archiveFile = archive;
    LibraryDatabase *db = d->db;
    d->task = QtConcurrent::run([this, db, archive]() {
        PreparedImport res = prepareImport(db, archive);
        QMetaObject::invokeMethod(this, [this, res = std::move(res)]() mutable {
            d->handlePrepared(this, std::move(res));
        }, Qt::QueuedConnection);
    });
    return true;
}

void BackupService::resolveImportConflicts(const QVariantList &choices)
{
    if (!d->pendingData || d->busy)
        return;
    QHash<QString, bool> decisions;
    for (int i = 0; i < d->pendingKeys.size(); ++i)
        decisions.insert(d->pendingKeys.at(i), choices.value(i).toBool());
    const auto data = d->pendingData;
    const auto temp = d->tempDir;
    const QHash<QString, QString> audio = d->pendingAudio;
    d->pendingKeys.clear();
    d->pendingData.reset();
    d->pendingAudio.clear();
    d->tempDir.reset();
    d->startApply(this, data, temp, audio, decisions);
}

void BackupService::cancelImportConflicts()
{
    if (!d->pendingData || d->busy)
        return;
    d->clearPending();
    d->archiveFile.clear();
    d->setStatus(this, QString());
    emit notice(QStringLiteral("已取消导入"));
}

void BackupService::resolveImportFeatureDecision(bool enable)
{
    if (!d->pendingFeatureDecision || !d->pendingData || d->busy)
        return;
    d->pendingFeatureDecision = false;
    if (enable && d->duplicates)
        d->duplicates->setEnabled(true);
    emit featureDecisionChanged();
    d->continueAfterFeature(this);
}
