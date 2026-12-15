#pragma once

#include "library/LibraryDatabase.h"

#include <QObject>
#include <QVariantList>
#include <QVector>

class LibraryService;
class PlaybackService;

/*! 音乐库文件体检与修复。

    与独立歌单无关：这里只针对音乐库曲目的多路径。检查每个条目的全部候选路径，
    把「至少一个副本可用」与「一个副本都找不到」两组结果交给设置页的两个选项卡。
    UI 线程只做调度；实际的存在性检查、目录扫描与哈希计算在后台线程完成。 */
class LibraryHealthService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList validEntries READ validEntries NOTIFY reportChanged)
    Q_PROPERTY(QVariantList invalidEntries READ invalidEntries NOTIFY reportChanged)
    Q_PROPERTY(bool checking READ checking NOTIFY checkingChanged)
    Q_PROPERTY(bool working READ working NOTIFY workingChanged)
    Q_PROPERTY(bool hasReport READ hasReport NOTIFY reportChanged)
    Q_PROPERTY(QString lastSummary READ lastSummary NOTIFY reportChanged)
public:
    explicit LibraryHealthService(LibraryDatabase *db, LibraryService *library,
                                  PlaybackService *playback, QObject *parent = nullptr);

    QVariantList validEntries() const { return m_valid; }
    QVariantList invalidEntries() const { return m_invalid; }
    bool checking() const { return m_checking; }
    bool working() const { return m_working; }
    bool hasReport() const { return m_hasReport; }
    QString lastSummary() const { return m_summary; }

    /*! 一键检查：逐个曲目、逐条路径核对文件是否存在。异步执行 */
    Q_INVOKABLE void check();
    /*! 选择若干文件或文件夹自动扫描：按内容哈希匹配音乐库曲目，补上可用路径 */
    Q_INVOKABLE void scanAndRepair(const QVariantList &urls);
    /*! 单独选中的条目用一个新文件更新（哈希不同走条目更新/合并） */
    Q_INVOKABLE bool updateEntry(qint64 trackId, const QUrl &file);
    /*! 移除某个有效条目名下已失效的路径；返回移除条数 */
    Q_INVOKABLE int removeInvalidPathsForTrack(qint64 trackId);
    Q_INVOKABLE int removeAllInvalidPaths();
    /*! 移除所有不可用曲目：从音乐库删掉一个可用副本都没有的条目。返回删除条数 */
    Q_INVOKABLE int removeAllInvalidTracks();

signals:
    void reportChanged();
    void checkingChanged();
    void workingChanged();
    void notice(const QString &text);

private:
    struct PendingPathCheck {
        qint64 trackId = -1;
        QString title;
        QString artist;
        QString album;
        QString coverUrl;
        qint64 durationMs = 0;
        bool independent = false;
        QStringList paths;
    };
    struct RepairedTrack {
        qint64 id = -1;
        bool wasValid = false;
    };

    static bool pathUsable(const QString &path);
    void applyScanMatches(const QVariantList &matches);
    void finishCheck(const QVariantList &packed);

    LibraryDatabase *m_db = nullptr;
    LibraryService *m_library = nullptr;
    PlaybackService *m_playback = nullptr;

    QVariantList m_valid;
    QVariantList m_invalid;
    bool m_hasReport = false;
    bool m_checking = false;
    bool m_working = false;
    QString m_summary;
};
