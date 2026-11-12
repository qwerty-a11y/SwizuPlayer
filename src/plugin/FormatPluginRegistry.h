#pragma once

#include "PluginManifest.h"
#include "SwizuFormatPlugin.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

/*! 一条上下文操作，从插件的 SwizuActionInfo 转换而来 */
struct TrackAction {
    QString id;
    QString label;
    bool enabled = true;
    bool danger = false;
};

struct PluginContext;

/*! 一条设置项：声明 + 当前值 */
struct PluginSetting {
    QString key;
    QString label;
    int type = 0;              // SwizuSettingType
    QString value;             // 当前值（字符串形式）
    double minValue = 0;
    double maxValue = 0;
    double step = 0;
    QString options;           // ENUM: "值:显示名|值:显示名"
    QString filter;            // PATH 的文件过滤器
};

/*! 一个已登记的格式。内置格式与动态插件在这一层完全同构，
    区别只有 library 是否为空。 */
struct FormatEntry {
    const SwizuFormatPlugin *iface = nullptr;
    PluginManifest manifest;
    QString dirPath;              //!< 动态插件的主库所在目录，内置格式为空
    class QLibrary *library = nullptr;
};

/*! 格式注册表。

    路由依据是清单里声明的文件头，而不是扩展名，也不需要为了试探把每个
    动态库都加载一遍：启动时读清单就能把整张路由表建起来，顺带发现文件头
    冲突、缺失依赖与循环依赖，并且每条问题都能定位到具体插件 id。 */
class FormatPluginRegistry : public QObject
{
    Q_OBJECT
public:
    static FormatPluginRegistry &instance();

    /*! 登记内置格式。它与动态插件走同一套清单与路由，只是不经动态加载。 */
    void registerBuiltin(const SwizuFormatPlugin *iface, const PluginManifest &manifest);

    /*! 扫描插件根目录。只下一层：每个子目录是一个插件。 */
    void scan(const QString &directory);

    /*! 按文件头路由。先看声明了文件头的专用格式，再看没声明的，最后兜底。 */
    const SwizuFormatPlugin *findFor(const QString &filePath) const;

    /*! 按优先级列出可以尝试的格式，供解码失败时逐个回退。

        顺序：文件头命中 → 未声明文件头的专用格式 → 兜底格式 → 声明了
        anyHeader 的格式（文件标记不在开头、只能靠 probe 判断的那些）。 */
    QVector<const SwizuFormatPlugin *> candidatesFor(const QString &filePath) const;

    /*! 全部已登记格式 */
    QVector<const SwizuFormatPlugin *> all() const;

    /*! 上一次扫描发现的问题：文件头冲突、缺失依赖、循环依赖、损坏的清单。
        每条都指向具体的插件 id。 */
    QStringList problems() const { return m_problems; }

    QStringList supportedExtensions() const;

    /*! 取某个格式为某个文件声明的上下文操作。宿主只做转换，不理解其含义。 */
    static QVector<TrackAction> actionsOf(const SwizuFormatPlugin *iface,
                                          const QString &filePath,
                                          SwizuHost *host);

    /*! 有设置项的插件 id 列表 */
    QStringList settingOwners() const;
    /*! 插件显示名；找不到时回退成 id */
    QString displayNameOf(const QString &pluginId) const;
    /*! 某个插件的设置项声明与当前值 */
    QVector<PluginSetting> settingsOf(const QString &pluginId) const;
    /*! 写入一项设置并通知插件重建内部状态 */
    void setSetting(const QString &pluginId, const QString &key, const QVariant &value);

signals:
    void pluginsChanged();

private:
    FormatPluginRegistry() = default;

    bool loadPlugin(const QString &dirPath, const PluginManifest &manifest);
    QString resolveLibraryPath(const QString &dirPath, const QString &mainLibrary) const;
    /*! 检查新条目的文件头是否与已登记的撞车 */
    void reportHeaderConflicts(const PluginManifest &manifest);

    PluginContext *contextFor(const QString &pluginId);
    void dropDynamicEntries();

    QVector<FormatEntry> m_entries;
    QVector<PluginContext *> m_contexts;
    QStringList m_problems;
    bool m_builtinsSeeded = false;
};
