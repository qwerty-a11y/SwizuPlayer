#include "LibraryService.h"
#include "AppControllerInternal.h"
#include "LyricsService.h"
#include "PlaybackService.h"
#include "DuplicateService.h"
#include "platform/FileRevealer.h"
#include "plugin/FormatPluginRegistry.h"

#include "core/EngineConfig.h"
#include "plugin/DecoderFactory.h"

#include <QDebug>
#include <QDirIterator>
#include <QFileInfo>
#include <QImage>
#include <QFuture>
#include <QHash>
#include <QPair>
#include <QUrl>
#include <QVariantMap>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>

LibraryService::LibraryService(LibraryDatabase *db, QObject *parent)
    : QObject(parent)
    , m_revealer(FileRevealer::create())
    , m_db(db)
{
}

LibraryService::~LibraryService() = default;

QString LibraryService::keyOf(const TrackRecord &t, Group g)
{
    switch (g) {
    case GroupArtist: return t.artist.trimmed();
    case GroupAlbum:  return t.album.trimmed();
    case GroupFolder: return QFileInfo(t.path).path();
    case GroupNone:   break;
    }
    return {};
}

QString LibraryService::labelOf(const QString &key, Group g)
{
    if (!key.isEmpty()) {
        /* 文件夹只显示最后一段名字，完整路径留在键里做唯一标识 */
        if (g == GroupFolder) {
            const QString name = QFileInfo(key).fileName();
            return name.isEmpty() ? key : name;
        }
        return key;
    }

    switch (g) {
    case GroupArtist: return QStringLiteral("未知艺术家");
    case GroupAlbum:  return QStringLiteral("未知专辑");
    case GroupFolder: return QStringLiteral("未知位置");
    case GroupNone:   break;
    }
    return {};
}

QString LibraryService::groupTitle() const
{
    if (m_group == GroupNone || !m_groupOpened)
        return {};

    switch (m_group) {
    case GroupArtist: return QStringLiteral("艺术家 · %1").arg(labelOf(m_groupKey, m_group));
    case GroupAlbum:  return QStringLiteral("专辑 · %1").arg(labelOf(m_groupKey, m_group));
    case GroupFolder: return QStringLiteral("文件夹 · %1").arg(labelOf(m_groupKey, m_group));
    case GroupNone:   break;
    }
    return {};
}

void LibraryService::rebuildGroups(const QVector<TrackRecord> &tracks)
{
    m_groups.clear();

    if (m_group == GroupNone) {
        emit changed();
        emit groupChanged();
        return;
    }

    /* 用 QHash 累加计数，再按显示名排序：同名的归到一起，
       计数天然就是组内的曲目数 */
    QHash<QString, int> counts;
    for (const TrackRecord &t : tracks)
        ++counts[keyOf(t, m_group)];

    QVector<QPair<QString, int>> items;
    items.reserve(counts.size());
    for (auto it = counts.constBegin(); it != counts.constEnd(); ++it)
        items.append({it.key(), it.value()});

    std::sort(items.begin(), items.end(), [this](const QPair<QString, int> &a,
                                                 const QPair<QString, int> &b) {
        /* 未知项永远排在最后，不管按什么排序 */
        const bool aEmpty = a.first.isEmpty();
        const bool bEmpty = b.first.isEmpty();
        if (aEmpty != bEmpty)
            return bEmpty;
        return labelOf(a.first, m_group).localeAwareCompare(labelOf(b.first, m_group)) < 0;
    });

    m_groups.reserve(items.size());
    for (const QPair<QString, int> &p : items) {
        QVariantMap m;
        m.insert(QStringLiteral("key"), p.first);
        m.insert(QStringLiteral("label"), labelOf(p.first, m_group));
        m.insert(QStringLiteral("count"), p.second);
        m_groups.append(m);
    }

    if (!m_groups.isEmpty()) {
        QStringList sample;
        for (int i = 0; i < qMin(3, int(m_groups.size())); ++i) {
            const QVariantMap m = m_groups.at(i).toMap();
            sample << QStringLiteral("%1(%2)").arg(m.value(QStringLiteral("label")).toString())
                                            .arg(m.value(QStringLiteral("count")).toInt());
        }
        qInfo().noquote() << QStringLiteral("[group] %1 组，前几项：%2")
                                 .arg(m_groups.size()).arg(sample.join(QStringLiteral("、")));
    }
}

void LibraryService::reload()
{
    const QVector<TrackRecord> all = m_db->allTracks();

    /* 先按搜索条件过滤，再在这个结果里分组：分组计数与列表永远对得上 */
    QVector<TrackRecord> visible;
    const QString needle = m_searchFilter.trimmed().toLower();
    if (needle.isEmpty()) {
        visible = all;
    } else {
        visible.reserve(all.size());
        for (const TrackRecord &t : all) {
            if (t.title.toLower().contains(needle)
                || t.artist.toLower().contains(needle)
                || t.album.toLower().contains(needle)
                || t.path.toLower().contains(needle)) {
                visible.append(t);
            }
        }
    }

    rebuildGroups(visible);

    /* 已经点进某个分组时，列表只留这一组 */
    if (m_group != GroupNone && m_groupOpened) {
        QVector<TrackRecord> inGroup;
        inGroup.reserve(visible.size());
        for (const TrackRecord &t : visible) {
            if (keyOf(t, m_group) == m_groupKey)
                inGroup.append(t);
        }
        visible = inGroup;
    }

    m_model.setTracks(visible);
    emit changed();
    emit groupChanged();
}

void LibraryService::setGroup(Group g)
{
    if (m_group == g)
        return;
    m_group = g;
    m_groupOpened = false;
    m_groupKey.clear();
    reload();
}

void LibraryService::openGroup(const QString &key)
{
    m_groupOpened = true;
    m_groupKey = key;
    reload();
}

void LibraryService::closeGroup()
{
    if (!m_groupOpened)
        return;
    m_groupOpened = false;
    m_groupKey.clear();
    reload();
}

void LibraryService::setSearchFilter(const QString &text)
{
    if (m_searchFilter == text)
        return;
    m_searchFilter = text;
    reload();
}

qint64 LibraryService::importOneFile(const QString &path, bool *wasDuplicate, bool *recognized,
                                      bool matchAnyHash)
{
    if (wasDuplicate)
        *wasDuplicate = false;
    if (recognized)
        *recognized = false;

    /* 谁来认领这个文件由格式决定，主程序不问格式也不判断格式。
        读不出来的字段就是空的，这里逐项按空值处理。 */
    AudioMetadata meta;
    if (!DecoderFactory::readMetadata(path, meta)) {
        /* 文件夹里混着文档、图片、压缩包都是常态，认不出就静默略过，
           不当作错误上报 */
        qDebug() << "[import] 没有格式能处理" << path;
        return -1;
    }
    if (recognized)
        *recognized = true;

    const QString hash = AppControllerDetail::contentHashOf(path, meta.audioDataOffset);
    if (hash.isEmpty())
        return -1;
    const QString absPath = QFileInfo(path).absoluteFilePath();

    /* 开启声学查重时，每首导入音乐都先取指纹并按路径保存，再逐个和库内已有指纹严格比对。 */
    DuplicateService::ImportMatch acousticMatch;
    const bool acousticOn = m_duplicates && m_duplicates->enabled();
    if (acousticOn)
        acousticMatch = m_duplicates->matchImportedAudio(absPath, hash);

    /* 按内容哈希去重：同一首曲子换名换路径不会重复入库。
       哈希与时长都对上才算同一首，单看哈希会把等长片段的重新编码误判成重复 */
    /* 普通导入按「哈希 + 时长」判重；独立歌单转常规时按需求只认哈希，
       同哈希就直接以音乐库中那条记录的元数据为准。 */
    qint64 existing = matchAnyHash ? m_db->trackByHash(hash).id
                                   : m_db->trackIdByHash(hash, meta.durationMs);
    if (existing <= 0)
        existing = m_db->trackIdByPathIdentity(hash, meta.durationMs);
    if (existing > 0) {
        if (wasDuplicate)
            *wasDuplicate = true;

        /* 同一首出现在另一个位置：不是「跳过」，而是多了一条备用路径。
           以后某个位置失效，还有别处可读。按内容哈希记，与曲目 id 无关。 */
        const TrackRecord owner = m_db->track(existing);
        m_db->addTrackPathAs(owner.contentHash.isEmpty() ? hash : owner.contentHash,
                             absPath, hash, meta.durationMs);

        /* 库里还没有歌词时，这一份旁边的 .lrc 也许正是缺的那份。
           常见情形：先导了音乐，之后才把歌词文件放进去。已有的不覆盖。 */
        if (!m_db->hasLyrics(existing)) {
            const QString lyric = externalLyricFor(path);
            if (!lyric.isEmpty())
                m_db->saveLyrics(existing, QStringLiteral("lrc"), lyric);
        }

        return existing;
    }

    /* 字节不同但被严格判为同一音乐：并入已有条目的路径列表，不新建重复曲目。
       同一曲目条目的多条路径只是同一音乐的不同存储位置。 */
    if (acousticOn && acousticMatch.trackId > 0) {
        const TrackRecord target = m_db->track(acousticMatch.trackId);
        if (target.id > 0) {
            if (wasDuplicate)
                *wasDuplicate = true;
            m_db->addTrackPathAs(target.contentHash, absPath, hash, meta.durationMs);
            if (!m_db->hasLyrics(target.id)) {
                const QString lyric = externalLyricFor(path);
                if (!lyric.isEmpty())
                    m_db->saveLyrics(target.id, QStringLiteral("lrc"), lyric);
            }
            return target.id;
        }
    }

    /* 封面写入缓存表：原图 + 缩略图，重复导入不会重复存 */
    if (!meta.coverData.isEmpty() && !m_db->hasCover(hash))
        m_db->saveCover(hash, meta.coverData, meta.coverExtension);

    TrackRecord rec;
    rec.path = absPath;
    rec.contentHash = hash;
    rec.container = meta.container;
    rec.codec = meta.codec;
    /* 没有标题的文件用文件名顶上，这是唯一一处替用户补值的地方 */
    rec.title = meta.title.isEmpty() ? QFileInfo(path).completeBaseName() : meta.title;
    rec.artist = meta.artist;
    rec.album = meta.album;
    rec.durationMs = meta.durationMs;
    rec.sampleRate = meta.sampleRate;
    rec.channels = meta.channels;
    rec.bitDepth = meta.bitDepth;
    rec.fileSize = QFileInfo(path).size();

    const qint64 id = m_db->insertTrack(rec);
    if (id > 0)
        m_db->addTrackPathAs(hash, rec.path, hash, rec.durationMs);

    /* 歌词入库：同目录的同名 .lrc 优先于文件内嵌的那份。
       独立文件通常是用户自己校对过或下载的，比标签里的更可信。
       入库之后歌词只从数据库读，不再回看文件。 */
    if (id > 0) {
        const QString lyric = externalLyricFor(path);
        const QString chosen = lyric.isEmpty() ? meta.lyrics : lyric;
        if (!chosen.isEmpty())
            m_db->saveLyrics(id, QStringLiteral("lrc"), chosen);
    }

    return id;
}

QString LibraryService::externalLyricFor(const QString &audioPath)
{
    if (audioPath.isEmpty())
        return {};

    const QFileInfo info(audioPath);
    const QString base = info.absolutePath() + QLatin1Char('/') + info.completeBaseName();

    /* 大小写都认：从 Windows 拷过来的歌词常见全大写后缀 */
    for (const char *suffix : { ".lrc", ".LRC" }) {
        const QString candidate = base + QLatin1String(suffix);
        QFile file(candidate);
        if (!file.exists() || !file.open(QIODevice::ReadOnly))
            continue;

        const QString text = AppControllerDetail::decodeLyricText(file.readAll());
        if (!text.trimmed().isEmpty())
            return text;
    }

    return {};
}

int LibraryService::importFiles(const QList<QUrl> &urls)
{
    int added = 0;
    int duplicates = 0;
    int failed = 0;

    for (const QUrl &url : urls) {
        if (!url.isLocalFile())
            continue;
        const QString path = url.toLocalFile();
        if (!QFileInfo(path).isFile())
            continue;

        bool dup = false;
        bool recognized = false;
        const qint64 id = importOneFile(path, &dup, &recognized);
        if (!recognized)
            continue;              // 不是音频，跳过不算失败
        if (id > 0) {
            if (dup)
                ++duplicates;
            else
                ++added;
        } else {
            ++failed;
        }
    }

    m_importSummary = QStringLiteral("新增 %1 首，合并重复 %2 首，失败 %3 个")
                          .arg(added).arg(duplicates).arg(failed);
    reload();
    return added;
}

int LibraryService::importFolder(const QUrl &folder)
{
    if (!folder.isLocalFile())
        return 0;

    /* 不按扩展名筛：目录里的文件全部交给探测器，是不是音频由文件头说了算。
       因此改过名的、没有后缀的、后缀写错的音频文件一样能进库。 */
    QList<QUrl> urls;
    const QDirIterator::IteratorFlags flags = EngineConfig::instance().import.recursiveScan
                                              ? QDirIterator::Subdirectories
                                              : QDirIterator::NoIteratorFlags;
    QDirIterator it(folder.toLocalFile(), QDir::Files, flags);
    while (it.hasNext())
        urls << QUrl::fromLocalFile(it.next());

    return importFiles(urls);
}

QVariantList LibraryService::importFolderTracks(const QUrl &folder)
{
    QVariantList out;
    if (!folder.isLocalFile())
        return out;

    /* 与 importFolder 同一条扫描口径：不按扩展名筛，交给探测器认 */
    QList<QUrl> urls;
    const QDirIterator::IteratorFlags flags = EngineConfig::instance().import.recursiveScan
                                              ? QDirIterator::Subdirectories
                                              : QDirIterator::NoIteratorFlags;
    QDirIterator it(folder.toLocalFile(), QDir::Files, flags);
    while (it.hasNext())
        urls << QUrl::fromLocalFile(it.next());

    int added = 0;
    int duplicates = 0;
    int failed = 0;

    for (const QUrl &url : urls) {
        if (!url.isLocalFile())
            continue;
        const QString path = url.toLocalFile();
        if (!QFileInfo(path).isFile())
            continue;

        bool dup = false;
        bool recognized = false;
        const qint64 id = importOneFile(path, &dup, &recognized);
        if (!recognized)
            continue;              // 不是音频，跳过不算失败
        if (id <= 0) {
            ++failed;
            continue;
        }

        if (dup)
            ++duplicates;
        else
            ++added;

        /* 重复的也要收进来：它已经在这首歌的歌单里，路径顺带补上了 */
        const QVariant v(id);
        if (!out.contains(v))
            out.append(v);
    }

    m_importSummary = QStringLiteral("新增 %1 首，已存在 %2 首，失败 %3 个")
                          .arg(added).arg(duplicates).arg(failed);
    reload();
    return out;
}

QVariantMap LibraryService::trackMeta(qint64 trackId) const
{
    const TrackRecord t = m_db->track(trackId);
    QVariantMap m;
    m.insert(QStringLiteral("id"), t.id);
    m.insert(QStringLiteral("path"), t.path);
    m.insert(QStringLiteral("title"), t.title);
    m.insert(QStringLiteral("artist"), t.artist);
    m.insert(QStringLiteral("album"), t.album);
    /* 容器名由格式自己给出，已经是可以直接显示的形式，主程序不再二次翻译 */
    m.insert(QStringLiteral("container"), t.container);
    m.insert(QStringLiteral("codec"), t.codec);
    m.insert(QStringLiteral("sampleRate"), t.sampleRate);
    m.insert(QStringLiteral("bitDepth"), t.bitDepth);
    m.insert(QStringLiteral("durationMs"), t.durationMs);
    m.insert(QStringLiteral("coverPath"), AppControllerDetail::coverUrlOf(t));
    m.insert(QStringLiteral("hasCover"), !t.contentHash.isEmpty() && m_db->hasCover(t.contentHash));
    m.insert(QStringLiteral("hasLyrics"), m_db->hasLyrics(trackId));
    return m;
}

TrackRecord LibraryService::trackRecord(qint64 trackId) const
{
    return m_db->track(trackId);
}

qint64 LibraryService::importFileToLibrary(const QString &path, bool *added)
{
    if (added)
        *added = false;
    if (path.isEmpty() || !QFileInfo(path).isFile())
        return -1;

    bool duplicate = false;
    bool recognized = false;
    const qint64 id = importOneFile(path, &duplicate, &recognized);
    if (id <= 0)
        return -1;
    if (added)
        *added = !duplicate;
    reload();
    return id;
}

qint64 LibraryService::importFileForPlaylistConversion(const QString &path, bool *matchedExisting)
{
    if (matchedExisting)
        *matchedExisting = false;
    if (path.isEmpty() || !QFileInfo(path).isFile())
        return -1;

    bool duplicate = false;
    bool recognized = false;
    const qint64 id = importOneFile(path, &duplicate, &recognized, true);
    if (id <= 0)
        return -1;
    if (matchedExisting)
        *matchedExisting = duplicate;
    return id;
}

bool LibraryService::updateTrackMeta(qint64 trackId, const QString &title,
                                     const QString &artist, const QString &album)
{
    TrackRecord t = m_db->track(trackId);
    if (t.id <= 0)
        return false;

    t.title = title;
    t.artist = artist;
    t.album = album;

    const bool ok = m_db->updateTrackMetadata(trackId, t);
    if (ok)
        reload();
    return ok;
}

bool LibraryService::updateTrackCover(qint64 trackId, const QUrl &imageUrl)
{
    const TrackRecord t = m_db->track(trackId);
    if (t.id <= 0 || t.contentHash.isEmpty() || !imageUrl.isLocalFile())
        return false;

    QFile file(imageUrl.toLocalFile());
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray raw = file.readAll();
    file.close();

    QImage cover;
    if (!cover.loadFromData(raw))
        return false;

    const bool ok = m_db->saveCover(t.contentHash, raw, QStringLiteral("jpg"));
    if (ok)
        reload();
    return ok;
}

bool LibraryService::applyOnlineMetadata(qint64 trackId, const QString &title,
                                        const QString &artist, const QString &album,
                                        const QByteArray &coverData, const QString &coverMime,
                                        const QString &lyrics, QString *error)
{
    TrackRecord t = m_db->track(trackId);
    if (t.id <= 0 || t.contentHash.isEmpty()) {
        if (error)
            *error = QStringLiteral("曲目不存在");
        return false;
    }

    bool changed = false;
    if (!title.isEmpty()) {
        t.title = title;
        changed = true;
    }
    if (!artist.isEmpty()) {
        t.artist = artist;
        changed = true;
    }
    if (!album.isEmpty()) {
        t.album = album;
        changed = true;
    }

    if (changed && !m_db->updateTrackMetadata(trackId, t)) {
        if (error)
            *error = m_db->lastError();
        return false;
    }

    if (!coverData.isEmpty()) {
        QImage cover;
        if (!cover.loadFromData(coverData)) {
            if (error)
                *error = QStringLiteral("封面图片无法识别");
            return false;
        }
        if (m_db->saveCover(t.contentHash, coverData,
                            coverMime.isEmpty() ? QStringLiteral("image/jpeg") : coverMime))
            changed = true;
    }

    const QString cleanLyrics = lyrics.trimmed();
    if (!cleanLyrics.isEmpty()) {
        const QString format = LyricsService::formatOf(cleanLyrics);
        if (m_db->saveLyrics(trackId, format, cleanLyrics))
            changed = true;
    }

    if (changed) {
        reload();
        if (m_playback)
            m_playback->refreshOriginTracks(static_cast<PlaybackOrigin *>(this), {trackId});
    }
    return changed;
}

QVariantMap LibraryService::trackProperties(qint64 trackId) const
{
    QVariantMap m;
    const TrackRecord t = m_db->track(trackId);
    if (t.id <= 0)
        return m;

    /* ---- 宿主负责的四项 ----
       封面、标题、大小、路径。这四样宿主必然知道，插件不必重复报。 */
    m.insert(QStringLiteral("coverPath"), AppControllerDetail::coverUrlOf(t));
    m.insert(QStringLiteral("title"),
             t.title.isEmpty() ? QFileInfo(t.path).completeBaseName() : t.title);
    m.insert(QStringLiteral("fileSize"), t.fileSize);

    /* 全部存放位置。不在这里判定有效性——窗口每次打开都重新查一遍，
       文件可能在这期间被移动或删除，由界面按需标出哪条还在。 */
    QStringList paths = m_db->trackPaths(t.contentHash);
    if (paths.isEmpty() && !t.path.isEmpty())
        paths << t.path;

    QVariantList pathList;
    pathList.reserve(paths.size());
    for (const QString &p : paths) {
        QVariantMap entry;
        entry.insert(QStringLiteral("path"), p);
        entry.insert(QStringLiteral("exists"), QFileInfo::exists(p));
        pathList.append(entry);
    }
    m.insert(QStringLiteral("paths"), pathList);

    /* ---- 其余交给插件 ----
       哪些项值得显示由格式自己决定：有损格式没有位深，合成格式没有码率。
       宿主只把返回的列表原样铺开，不增删也不重排。 */
    QVariantList rows;
    const SwizuFormatPlugin *iface = FormatPluginRegistry::instance().findFor(t.path);
    if (iface && iface->properties) {
        SwizuProperties props{};
        if (iface->properties(t.path.toUtf8().constData(), &props) == 1) {
            for (int32_t i = 0; i < props.count; ++i) {
                const SwizuProperty &p = props.items[i];
                if (!p.label || !p.value)
                    continue;
                QVariantMap row;
                row.insert(QStringLiteral("label"), QString::fromUtf8(p.label));
                row.insert(QStringLiteral("value"), QString::fromUtf8(p.value));
                rows.append(row);
            }
        }
    }
    m.insert(QStringLiteral("rows"), rows);

    return m;
}

bool LibraryService::revealPath(const QString &path)
{
    if (path.isEmpty() || !QFileInfo::exists(path))
        return false;

    /* 具体怎么定位由平台实现决定，这里只表达「要定位这个文件」 */
    return m_revealer->reveal(path);
}

void LibraryService::removeTrack(qint64 trackId)
{
    const TrackRecord t = m_db->track(trackId);
    if (t.id <= 0)
        return;

    m_db->removeTrack(trackId);
    m_db->removeTrackPaths(t.contentHash);
    m_db->removeCover(t.contentHash);

    if (m_playback)
        m_playback->dropTracks(this, {trackId});

    reload();
}

int LibraryService::removeTracks(const QVariantList &trackIds)
{
    int removed = 0;
    QSet<qint64> deleted;

    for (const QVariant &v : trackIds) {
        const qint64 id = v.toLongLong();
        const TrackRecord t = m_db->track(id);
        if (t.id <= 0)
            continue;

        m_db->removeTrack(id);
        m_db->removeTrackPaths(t.contentHash);
        m_db->removeCover(t.contentHash);
        deleted.insert(id);
        ++removed;
    }

    if (removed > 0) {
        if (m_playback)
            m_playback->dropTracks(this, deleted);
        reload();
    }
    return removed;
}

bool LibraryService::splitTrackPath(qint64 trackId, const QString &path)
{
    const TrackRecord old = m_db->track(trackId);
    if (old.id <= 0) {
        emit notice(QStringLiteral("拆分失败：曲目已不存在"));
        return false;
    }
    const QString absPath = QFileInfo(path).absoluteFilePath();
    const QStringList paths = m_db->trackPaths(old.contentHash);
    if (!paths.contains(absPath) || paths.size() < 2) {
        emit notice(QStringLiteral("拆分失败：该路径不属于此条目，或拆分后原条目将没有路径"));
        return false;
    }
    const QFileInfo fi(absPath);
    AudioMetadata meta;
    if (!fi.isFile() || !DecoderFactory::readMetadata(absPath, meta)) {
        emit notice(QStringLiteral("拆分失败：文件不可用或无法读取元数据"));
        return false;
    }
    const QString hash = AppControllerDetail::contentHashOf(absPath, meta.audioDataOffset);
    if (hash.isEmpty() || hash == old.contentHash) {
        emit notice(QStringLiteral("拆分失败：该路径与条目主文件内容相同，或无法计算自己的内容身份"));
        return false;
    }
    const TrackRecord clash = m_db->trackByHash(hash);
    const qint64 otherId = m_db->trackIdByPathIdentity(hash, meta.durationMs);
    if (clash.id > 0 || (otherId > 0 && otherId != old.id)) {
        emit notice(QStringLiteral("拆分失败：相同的音频内容已经属于另一个曲目条目"));
        return false;
    }

    TrackRecord rec;
    rec.path = absPath;
    rec.contentHash = hash;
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

    if (!m_db->removeTrackPath(old.contentHash, absPath)) {
        emit notice(QStringLiteral("拆分失败：无法从原条目摘除路径"));
        return false;
    }
    const qint64 newId = m_db->insertTrack(rec);
    if (newId <= 0 || !m_db->addTrackPathAs(hash, absPath, hash, rec.durationMs)) {
        if (newId > 0)
            m_db->removeTrack(newId);
        m_db->addTrackPathAs(old.contentHash, absPath, hash, meta.durationMs);
        emit notice(QStringLiteral("拆分失败：写入数据库失败，路径已恢复到原条目"));
        reload();
        return false;
    }
    reload();
    emit notice(QStringLiteral("已将该路径拆为独立曲目，请试听核对"));
    return true;
}

void LibraryService::refreshTracks(const QVariantList &trackIds)
{
    /* 库对象只能在主线程碰，这里先把要处理的记录取出来 */
    QVector<TrackRecord> pending;
    pending.reserve(trackIds.size());
    for (const QVariant &v : trackIds) {
        const TrackRecord t = m_db->track(v.toLongLong());
        if (t.id > 0)
            pending.append(t);
    }
    if (pending.isEmpty())
        return;

    emit notice(QStringLiteral("正在重新读取 %1 首曲目的元数据…").arg(pending.size()));

    /* 打开文件、解析标签都是慢活，不能占着界面线程 */
    QtConcurrent::run([this, pending] {
        QVector<RefreshOutcome> outcomes;
        outcomes.reserve(pending.size());

        for (const TrackRecord &t : pending) {
            RefreshOutcome o;
            o.id = t.id;
            o.path = t.path;

            if (!DecoderFactory::readMetadata(t.path, o.meta)) {
                outcomes.append(o);
                continue;
            }

            o.newHash = AppControllerDetail::contentHashOf(t.path, o.meta.audioDataOffset);
            o.ok = !o.newHash.isEmpty();
            outcomes.append(o);
        }

        QMetaObject::invokeMethod(this, [this, outcomes] { applyRefresh(outcomes); },
                                  Qt::QueuedConnection);
    });
}

void LibraryService::applyRefresh(const QVector<RefreshOutcome> &outcomes)
{
    int updated = 0;
    QStringList duplicates;
    QHash<qint64, QString> rehashed;

    for (const RefreshOutcome &o : outcomes) {
        if (!o.ok)
            continue;

        /* 新身份与另一首现存曲目重合：这一首先不动，把两首一起交给用户 */
        const qint64 clash = m_db->trackIdByHash(o.newHash, o.meta.durationMs);
        if (clash > 0 && clash != o.id) {
            const TrackRecord other = m_db->track(clash);
            const QString otherName = other.title.isEmpty() ? other.path : other.title;
            const QString thisName = o.meta.title.isEmpty() ? o.path : o.meta.title;
            duplicates << QStringLiteral("《%1》与《%2》").arg(thisName, otherName);
            continue;
        }

        TrackRecord rec = m_db->track(o.id);
        if (rec.id <= 0)
            continue;

        const QString oldHash = rec.contentHash;

        rec.contentHash = o.newHash;
        rec.container = o.meta.container;
        rec.codec = o.meta.codec;
        /* 文件里没有标题就保留库里原有的，不拿空串覆盖用户改过的值 */
        if (!o.meta.title.isEmpty())
            rec.title = o.meta.title;
        rec.artist = o.meta.artist;
        rec.album = o.meta.album;
        rec.durationMs = o.meta.durationMs;
        rec.sampleRate = o.meta.sampleRate;
        rec.channels = o.meta.channels;
        rec.bitDepth = o.meta.bitDepth;
        rec.fileSize = QFileInfo(o.path).size();

        /* content_hash 上的 UNIQUE 约束会挡住撞车，写失败就当作冲突 */
        if (!m_db->refreshTrack(o.id, rec)) {
            duplicates << QStringLiteral("《%1》").arg(rec.title.isEmpty() ? rec.path : rec.title);
            continue;
        }

        /* 内容换了，之前的电平测量对这段新数据不再成立，整条作废重测 */
        if (oldHash != o.newHash)
            m_db->dropTrackLoudness(o.id);

        /* 封面跟着哈希搬家：新文件带了封面就用新的，否则把旧封面挪过去 */
        if (oldHash != o.newHash) {
            if (!o.meta.coverData.isEmpty())
                m_db->saveCover(o.newHash, o.meta.coverData, o.meta.coverExtension);
            else
                m_db->renameCover(oldHash, o.newHash);
            m_db->removeCover(oldHash);
        } else if (!o.meta.coverData.isEmpty()) {
            m_db->saveCover(o.newHash, o.meta.coverData, o.meta.coverExtension);
        }

        /* 歌词缺了才补，已有的不覆盖——那可能是用户自己导入的。
           补的时候同样优先用同目录的同名 .lrc。 */
        if (!m_db->hasLyrics(o.id)) {
            const QString lyric = externalLyricFor(o.path);
            const QString chosen = lyric.isEmpty() ? o.meta.lyrics : lyric;
            if (!chosen.isEmpty())
                m_db->saveLyrics(o.id, QStringLiteral("lrc"), chosen);
        }

        rehashed.insert(o.id, o.newHash);
        ++updated;
    }

    if (!rehashed.isEmpty() && m_playback)
        m_playback->refreshOriginTracks(this, QVector<qint64>(rehashed.keyBegin(), rehashed.keyEnd()));

    reload();

    if (duplicates.isEmpty()) {
        emit notice(QStringLiteral("已重新读取 %1 首曲目的元数据").arg(updated));
    } else {
        emit notice(QStringLiteral("已更新 %1 首；%2 与库中已有曲目重复，未更新，请删掉其中一个：%3")
                        .arg(updated).arg(duplicates.size())
                        .arg(duplicates.join(QStringLiteral("、"))));
    }
}

bool LibraryService::playTrack(int row)
{
    if (!m_playback)
        return false;
    return m_playback->start(playbackTracks(m_model.tracks()), row,
                             PlaybackService::StartAt::FromRow);
}


/* ---------------------------------------------------------------- 播放来源 */

PlaybackTrack LibraryService::playbackTrackFor(const TrackRecord &t)
{
    PlaybackTrack p;
    p.key = t.contentHash;
    p.localId = t.id;
    p.title = t.title.isEmpty() ? QFileInfo(t.path).completeBaseName() : t.title;
    p.artist = t.artist;
    p.album = t.album;
    p.container = t.container;
    p.coverUrl = AppControllerDetail::coverUrlOf(t);
    p.durationMs = t.durationMs;
    p.paths = m_db->trackPaths(t.contentHash);
    if (p.paths.isEmpty() && !t.path.isEmpty())
        p.paths << t.path;
    p.origin = this;
    return p;
}

QVector<PlaybackTrack> LibraryService::playbackTracks(const QVector<TrackRecord> &tracks)
{
    QVector<PlaybackTrack> out;
    out.reserve(tracks.size());
    for (const TrackRecord &t : tracks)
        out.append(playbackTrackFor(t));
    return out;
}

void LibraryService::reportPathAttempt(const PlaybackTrack &track, const QString &okPath,
                                       const QStringList &failed)
{
    /* 可以在后台线程调用：数据库自己负责线程连接与写串行化 */
    m_db->reorderTrackPaths(track.key, okPath, failed);
}

QVector<PlaybackTrack> LibraryService::tracksForKeys(const QStringList &keys)
{
    QVector<PlaybackTrack> out;
    out.reserve(keys.size());
    for (const QString &key : keys) {
        const TrackRecord t = m_db->trackByHash(key);
        if (t.id > 0)
            out.append(playbackTrackFor(t));
    }
    return out;
}

QVector<PlaybackTrack> LibraryService::tracksForLocalIds(const QVector<qint64> &ids)
{
    QVector<PlaybackTrack> out;
    out.reserve(ids.size());
    for (qint64 id : ids) {
        const TrackRecord t = m_db->track(id);
        if (t.id > 0)
            out.append(playbackTrackFor(t));
    }
    return out;
}

LoudnessStore *LibraryService::loudnessStore()
{
    return m_db;
}

bool LibraryService::repairTrackPath(const PlaybackTrack &track, const QString &newPath,
                                     PlaybackTrack *updated, QString *message)
{
    qint64 resultId = -1;
    if (!repairTrackWithFile(track.localId, newPath, &resultId, message))
        return false;
    const TrackRecord t = m_db->track(resultId);
    if (t.id <= 0)
        return false;
    if (updated)
        *updated = playbackTrackFor(t);
    return true;
}

bool LibraryService::repairTrackWithFile(qint64 trackId, const QString &newPath,
                                         qint64 *resultId, QString *message)
{
    const auto fail = [message](const QString &why) {
        if (message)
            *message = why;
        return false;
    };

    if (trackId <= 0 || newPath.isEmpty())
        return fail(QStringLiteral("没有可用的曲目或文件"));
    const TrackRecord old = m_db->track(trackId);
    if (old.id <= 0)
        return fail(QStringLiteral("曲目已不在音乐库中"));

    const QFileInfo fi(newPath);
    if (!fi.isFile())
        return fail(QStringLiteral("文件不存在：%1").arg(newPath));

    AudioMetadata meta;
    if (!DecoderFactory::readMetadata(newPath, meta))
        return fail(QStringLiteral("无法识别为可播放的音频文件"));
    const QString newHash = AppControllerDetail::contentHashOf(newPath, meta.audioDataOffset);
    if (newHash.isEmpty())
        return fail(QStringLiteral("无法计算文件的内容哈希"));
    const QString absPath = fi.absoluteFilePath();

    /* 1) 内容没变：只是又找到一个可用副本。加路径并置顶，条目本身不动。 */
    if (newHash == old.contentHash) {
        m_db->addTrackPath(newHash, absPath);
        m_db->reorderTrackPaths(newHash, absPath, {});
        if (resultId)
            *resultId = old.id;
        if (m_playback)
            m_playback->refreshOriginTracks(this, {old.id});
        reload();
        return true;
    }

    /* 2) 内容变了，而且新内容已经是库里的另一首：哈希冲突。
          把旧条目的所有引用并到那一首，再删旧行与它名下的旧路径/封面。 */
    const TrackRecord clash = m_db->trackByHash(newHash);
    if (clash.id > 0 && clash.id != old.id) {
        m_db->addTrackPath(newHash, absPath);
        m_db->reorderTrackPaths(newHash, absPath, {});
        if (!m_db->mergeTrackReferences(old.id, clash.id))
            return fail(QStringLiteral("合并曲目引用失败：%1").arg(m_db->lastError()));
        m_db->removeTrackPaths(old.contentHash);
        m_db->removeCover(old.contentHash);

        const TrackRecord target = m_db->track(clash.id);
        if (resultId)
            *resultId = clash.id;
        if (m_playback) {
            if (target.id > 0)
                m_playback->replaceOriginTrack(this, old.contentHash, playbackTrackFor(target));
            m_playback->refreshOriginTracks(this, {clash.id});
        }
        reload();
        if (message)
            *message = QStringLiteral("选择的文件与库中已有曲目内容相同，已合并引用");
        return true;
    }

    /* 3) 内容变了且不与其他曲目冲突：原地更新条目。id 不变，
          歌单里对它的引用自然继续指向更新后的这一首。 */
    TrackRecord rec = old;
    rec.path = absPath;
    rec.contentHash = newHash;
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
    rec.extra = QJsonObject();

    if (!m_db->replaceTrackContent(old.id, rec, old.contentHash))
        return fail(QStringLiteral("更新曲目失败：%1").arg(m_db->lastError()));

    /* 内容已经换成另一段音频：旧内容的测量、手动偏移、歌词、封面都不再成立 */
    m_db->dropTrackLoudness(old.id);
    m_db->setGainOffset(old.id, 0.0);
    m_db->removeLyrics(old.id);
    m_db->removeCover(old.contentHash);
    if (!meta.coverData.isEmpty())
        m_db->saveCover(newHash, meta.coverData, meta.coverExtension);

    const QString lyric = externalLyricFor(absPath);
    const QString chosen = lyric.isEmpty() ? meta.lyrics : lyric;
    if (!chosen.isEmpty())
        m_db->saveLyrics(old.id, QStringLiteral("lrc"), chosen);

    if (resultId)
        *resultId = old.id;
    if (m_playback)
        m_playback->refreshOriginTracks(this, {old.id});
    reload();
    return true;
}
