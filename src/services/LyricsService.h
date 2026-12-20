#pragma once

#include "library/LibraryDatabase.h"

#include <QObject>
#include <QVariantList>
#include <QVector>

class IndependentDatabase;

/*! 歌词：解析、载入、导入、定位当前行。

    只认「曲目 id + 播放位置」两样输入，不认识队列也不认识播放器。
    换曲由调用方调 load()，走过由调用方调 updatePosition()。 */
class LyricsService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString currentLyric READ currentLyric NOTIFY currentLyricChanged)
    Q_PROPERTY(bool available READ available NOTIFY currentLyricChanged)
    Q_PROPERTY(int currentIndex READ currentIndex NOTIFY currentLyricChanged)
public:
    /*! 一个时间点的歌词。

        同一时刻可以有多条——翻译歌词就是这么排的：原文和译文的行首
        时间戳完全一致。按时间点归组之后，它们共享同一行高亮。 */
    struct Line {
        qint64 timeMs = 0;
        QStringList texts;
    };

    explicit LyricsService(LibraryDatabase *db, QObject *parent = nullptr);

    QString currentLyric() const { return m_current; }
    bool available() const { return !m_lines.isEmpty(); }
    int currentIndex() const { return m_index; }

    /*! 换曲：把该曲目的歌词读进来。无法解析或没有歌词时清空 */
    void load(qint64 trackId);
    /*! 换曲（独立歌单）：从该歌单自己的数据库读歌词；目录里有同名 .lrc 时
        优先采用外部文件，内容有变化就刷新缓存。不借音乐库的歌词。 */
    void loadForIndependent(IndependentDatabase *db, qint64 trackId, const QString &audioPath);

    /*! 按播放位置重新定位当前行。纯文本歌词没有时间轴，直接忽略 */
    void updatePosition(qint64 positionMs);

    Q_INVOKABLE QVariantList lines() const;
    Q_INVOKABLE bool has(qint64 trackId) const;
    /*! 按内容判定歌词格式标识（lrc / plain），供在线歌词与导入落库共用 */
    static QString formatOf(const QString &content);

    /*! 从 LRC 或整篇纯文本导入，编码自动识别 */
    Q_INVOKABLE bool importFromFile(qint64 trackId, const QUrl &file);
    /*! 从音频文件内嵌标签里取（ID3v2 USLT / Vorbis LYRICS / APE Lyrics） */
    Q_INVOKABLE bool importEmbedded(qint64 trackId, const QString &path);
    Q_INVOKABLE void clear(qint64 trackId);

signals:
    /*! 当前行或可用性发生变化 */
    void currentLyricChanged();
    /*! 歌词内容被替换（换曲、导入、清除） */
    void lyricsChanged();
    /*! 需要让用户看到的一句话结果 */
    void notice(const QString &text);

private:
    /*! 清掉上一首的状态，按内容解析成 LRC 或纯文本；不发信号 */
    void setLyricContent(const QString &content);
    static QVector<Line> parseLrc(const QString &content);
    /*! 无时间轴的整篇歌词，时间一律取 -1 */
    static QVector<Line> parsePlain(const QString &content);

    LibraryDatabase *m_db = nullptr;
    QVector<Line> m_lines;
    int m_index = -1;
    QString m_current;
};
