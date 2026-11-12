#pragma once

#include "SwizuFormatPlugin.h"

#include <QObject>
#include <QVariant>
#include <QVariantList>

class LibraryDatabase;

/*! 插件宿主：设置页、上下文动作、借给插件的解码能力。

    主程序不解释插件的语义，只负责把插件声明的东西转成界面能吃的形状，
    并把操作转回去执行。 */
class PluginService : public QObject
{
    Q_OBJECT
public:
    explicit PluginService(LibraryDatabase *db, QObject *parent = nullptr);
    ~PluginService() override;

    /*! 填好交给格式插件使用的能力表。ctx 指向自己 */
    SwizuHost *host() { return &m_host; }

    Q_INVOKABLE QStringList settingOwners() const;
    Q_INVOKABLE QString displayName(const QString &pluginId) const;
    Q_INVOKABLE QVariantList settings(const QString &pluginId) const;
    Q_INVOKABLE void setSetting(const QString &pluginId, const QString &key,
                                const QVariant &value);
    Q_INVOKABLE void setSettingFromUrl(const QString &pluginId, const QString &key,
                                       const QUrl &url);

    /*! 该曲目当前格式声明了哪些上下文操作。宿主只负责显示，不理解其含义。 */
    Q_INVOKABLE QVariantList trackActions(qint64 trackId);
    /*! 执行该曲目上的某个上下文操作 */
    Q_INVOKABLE bool runTrackAction(qint64 trackId, const QString &actionId);

signals:
    /*! 某个插件的设置被改动，界面可据此刷新 */
    void settingsChanged(const QString &pluginId);
    /*! 某个格式插件改变了自身状态，界面可据此刷新 */
    void formatStateChanged();

private:
    class Detail;

    LibraryDatabase *m_db = nullptr;
    SwizuHost m_host{};
    Detail *m_detail = nullptr;
};
