#pragma once

#include <QObject>
#include <QString>
#include <QUrl>
#include <QVariantList>

#include <memory>

class LibraryDatabase;
class LibraryService;
class PlaylistService;
class DuplicateService;

/*! 音乐库整体备份：把数据库快照和音乐库全部音频打包为仅存储（不压缩）的 ZIP，
    导入时解包并与当前数据库合并。同一内容哈希的曲目若元数据不同，通过
    importConflictsRequested 交给界面逐项决定后再应用。 */
class BackupService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool waitingFeatureDecision READ waitingFeatureDecision NOTIFY featureDecisionChanged)
public:
    explicit BackupService(LibraryDatabase *db, LibraryService *library,
                           PlaylistService *playlists, QObject *parent = nullptr);
    ~BackupService() override;

    bool busy() const;
    QString status() const;
    bool waitingFeatureDecision() const;
    void setDuplicates(DuplicateService *duplicates);

    /*! 导出到指定目录（自动生成时间戳命名的 zip 文件） */
    Q_INVOKABLE bool exportAllData(const QUrl &targetFolder);
    /*! 选择备份 zip 导入；若存在元数据冲突，会发出 importConflictsRequested */
    Q_INVOKABLE bool importAllData(const QUrl &archiveFile);
    /*! choices[i] 为 true 表示第 i 个冲突采用导入元数据，false 表示保留当前 */
    Q_INVOKABLE void resolveImportConflicts(const QVariantList &choices);
    Q_INVOKABLE void cancelImportConflicts();
    /*! 备份开启了特征查重而当前设备未开启时的询问：是否为本软件开启。 */
    Q_INVOKABLE void resolveImportFeatureDecision(bool enable);

signals:
    void busyChanged();
    void statusChanged();
    void notice(const QString &text);
    /*! 合并完成后通知组合根刷新各服务 */
    void dataReloaded();
    /*! 导入遇到元数据冲突：conflicts 里每项含 key/title/subtitle/rows */
    void importConflictsRequested(const QVariantList &conflicts);
    void featureDecisionChanged();
    void importFeatureDecisionRequested();

private:
    class Private;
    std::unique_ptr<Private> d;
    friend class Private;
};
