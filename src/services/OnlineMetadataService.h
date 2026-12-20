#pragma once

#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

#include <functional>

class QNetworkReply;
class LibraryService;
class PlaylistService;

/*! 内置的在线音乐信息检索。

    参考 Music Tag Web 的多源检索思路，在客户端直接向 QQ 音乐、网易云音乐与酷狗音乐
    的公开搜索服务查询曲目资料，并把用户选中的标题、艺人、专辑、封面与歌词写回
    播放器自己的资料库或独立歌单缓存；不改写原音频文件。 */
class OnlineMetadataService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool searching READ searching NOTIFY searchingChanged)
    Q_PROPERTY(bool applying READ applying NOTIFY applyingChanged)
    Q_PROPERTY(QVariantList results READ results NOTIFY resultsChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool batchRunning READ batchRunning NOTIFY batchChanged)
    Q_PROPERTY(QString batchStatus READ batchStatus NOTIFY batchChanged)
    Q_PROPERTY(QVariantList batchRows READ batchRows NOTIFY batchChanged)
    Q_PROPERTY(int batchDone READ batchDone NOTIFY batchChanged)
    Q_PROPERTY(int batchTotal READ batchTotal NOTIFY batchChanged)
    Q_PROPERTY(bool batchPaused READ batchPaused NOTIFY batchChanged)
public:
    explicit OnlineMetadataService(LibraryService *library, PlaylistService *playlists,
                                   QObject *parent = nullptr);

    bool searching() const { return m_pending > 0; }
    bool applying() const { return m_applying; }
    QVariantList results() const { return m_results; }
    QString status() const { return m_status; }
    bool batchRunning() const { return m_batchActive; }
    QString batchStatus() const { return m_batchStatus; }
    QVariantList batchRows() const { return m_batchRows; }
    int batchDone() const { return m_batchDoneCount; }
    int batchTotal() const { return int(m_batchItems.size()); }
    bool batchPaused() const { return m_batchPaused; }

    /*! source 可为 all / qq / netease / kugou；hintTitle 等用于对结果排序。 */
    Q_INVOKABLE void search(const QString &keyword, const QString &source,
                            const QString &hintTitle, const QString &hintArtist,
                            const QString &hintAlbum);
    Q_INVOKABLE void reset();

    /*! 应用一条检索结果到音乐库曲目或独立歌单曲目。fields 中五项默认均启用。 */
    Q_INVOKABLE void applyToTrack(qint64 trackId, bool independent, qint64 playlistId,
                                  const QVariantMap &choice, const QVariantMap &fields);

    /*! 当前曲目的既有资料与缺失状态，供单曲对话框预览与默认勾选。 */
    Q_INVOKABLE QVariantMap trackInfo(bool independent, qint64 playlistId, qint64 trackId);

    /*! 全歌单获取元数据。mode: missing（只补缺失）/ selected（覆盖指定项）/ all（全部覆盖）。
        preferredSource 为 all 时沿用默认排序，否则该平台的可信结果优先、没有时回退其他平台。 */
    Q_INVOKABLE void startPlaylistMetadata(bool independent, qint64 playlistId,
                                           const QString &mode, const QVariantMap &fields,
                                           const QString &preferredSource);
    Q_INVOKABLE void cancelPlaylistMetadata();
    Q_INVOKABLE void resetBatch();
    /*! 从批量结果打开单曲检索前暂停自动流程；关闭单曲检索后恢复。 */
    Q_INVOKABLE bool pausePlaylistMetadata();
    Q_INVOKABLE void resumePlaylistMetadata();

signals:
    void searchingChanged();
    void applyingChanged();
    void resultsChanged();
    void statusChanged();
    void notice(const QString &text);
    void applied(bool independent, qint64 playlistId, qint64 trackId);
    void applyFinished(bool success, bool independent, qint64 playlistId, qint64 trackId);
    void batchChanged();

private:
    struct Candidate {
        QString source;
        QString sourceName;
        QString id;
        QString title;
        QString artist;
        QString album;
        QString coverUrl;
        int durationSec = 0;
        int score = 0;
        int sourceRank = 0;
        int sourceOrder = 0;
    };

    struct BatchItem {
        qint64 trackId = -1;
        QString title;
        QString artist;
        QString album;
        QString coverUrl;
        bool hasTitle = false;
        bool hasArtist = false;
        bool hasAlbum = false;
        bool hasCover = false;
        bool hasLyrics = false;
        QString status;
        QString detail;
        QVariantMap fields;
        bool handled = false;
    };

    using ReplyHandler = std::function<void(QNetworkReply *, bool)>;

    QNetworkRequest makeRequest(const QUrl &url, const QByteArray &referer) const;
    void trackedGet(int generation, const QUrl &url, const QByteArray &referer,
                    ReplyHandler handler);
    void trackedPost(int generation, const QUrl &url, const QByteArray &referer,
                     const QByteArray &body, ReplyHandler handler);
    void beginPending();
    void endPending(int generation);
    void finalizeSearch(int generation);
    void setStatus(const QString &text);
    Candidate *findCandidate(const QString &source, const QString &id);
    int scoreCandidate(const Candidate &candidate) const;

    void startQqSearch(int generation, const QString &keyword);
    void startNetEaseSearch(int generation, const QString &keyword);
    void startKugouSearch(int generation, const QString &keyword);

    void requestApplyCover(const QString &url, const QString &source);
    void requestApplyLyrics(const QString &source, const QString &id,
                            const QString &title, const QString &artist);
    void continueLyricsAfterPrimary();
    void requestNetEaseTranslationFallback();
    void finishLyricsFallbackSearch(QNetworkReply *reply);
    void finishLyricsFallbackLyric(QNetworkReply *reply);
    void commitLyricsAndFinish();
    void finishApplyPart();
    void finishApply();

    QVariantMap batchFieldsFor(const BatchItem &item) const;
    void advanceBatch();
    void processBatchSearchResult();
    void onBatchApplyFinished(bool success);
    void finishBatch(bool cancelled);
    void emitBatchChanged();
    void noteManualBatchApply(qint64 trackId, const QStringList &parts);

    QNetworkAccessManager m_nam;
    LibraryService *m_library = nullptr;
    PlaylistService *m_playlists = nullptr;

    QVariantList m_results;
    QVector<Candidate> m_candidates;
    QVector<QPointer<QNetworkReply>> m_searchReplies;
    QString m_status;
    QString m_keyword;
    QString m_hintTitle;
    QString m_hintArtist;
    QString m_hintAlbum;
    int m_generation = 0;
    int m_pending = 0;
    int m_failures = 0;

    bool m_applying = false;
    qint64 m_applyTrackId = -1;
    bool m_applyIndependent = false;
    qint64 m_applyPlaylistId = -1;
    bool m_wantTitle = false;
    bool m_wantArtist = false;
    bool m_wantAlbum = false;
    bool m_wantCover = false;
    bool m_wantLyrics = false;
    QString m_applyTitle;
    QString m_applyArtist;
    QString m_applyAlbum;
    QByteArray m_applyCover;
    QString m_applyCoverMime;
    QString m_applyLyrics;
    QString m_applyResultTitle;
    QString m_applyResultArtist;
    QString m_applyLyricSource;
    QString m_applyLyricOriginal;
    QString m_applyLyricTranslation;
    QStringList m_applyNotes;
    int m_applyPending = 0;
    QVector<QPointer<QNetworkReply>> m_applyReplies;

    bool m_batchActive = false;
    bool m_batchCancelRequested = false;
    bool m_batchAwaitSearch = false;
    bool m_batchAwaitApply = false;
    bool m_batchIndependent = false;
    qint64 m_batchPlaylistId = -1;
    QString m_batchMode;
    QString m_batchPreferredSource = QStringLiteral("all");
    QVariantMap m_batchInputFields;
    QVector<BatchItem> m_batchItems;
    QVariantList m_batchRows;
    QString m_batchStatus;
    int m_batchIndex = -1;
    int m_batchDoneCount = 0;
    bool m_batchPaused = false;
    bool m_batchPauseRequested = false;
    /*! 当前单曲检索来自批量结果列表；成功应用后同步更新那一行的状态。 */
    bool m_batchAwaitManual = false;
};
