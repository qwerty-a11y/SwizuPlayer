#pragma once

#include "PluginManifest.h"
#include "SwizuFormatPlugin.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>
#include <vector>

/*! 一条上下文操作，从插件的 SwizuActionInfo 转换而来 */
struct TrackAction {
    QString id;
    QString label;
    bool enabled = true;
    bool danger = false;
};

/*! 插件的配置上下文。插件只看得到不透明指针，宿主靠它知道
    「是哪个插件在问」——宿主提供给插件的那张能力表里的 ctx 就是它。

    定义放在头文件里，是因为注册表按值持有一组 unique_ptr：
    所有权写在类型里，销毁时机由容器决定，不需要谁记得手动 delete。 */
struct PluginContext {
    QString pluginId;
    /*! 插件请求刷新界面时转发到谁。注册表自己不是 QObject 的界面服务，
        也不该知道界面长什么样，所以这里只存一个不透明的接收者，
        由宿主在登记时填进来，注册表原样转交。 */
    void *notifyTarget = nullptr;
    void (*notifyFn)(void *) = nullptr;
};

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

    /*! 扫描插件根目录。只下一层：每个子目录是一个插件。 */
    void scan(const QString &directory);
    /*! 按给定顺序扫描多个插件根目录；靠前的目录优先，重复 id 会在问题列表里报告。 */
    void scanDirectories(const QStringList &directories);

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

    /*! 取某个格式为某个文件声明的上下文操作。宿主只做转换，不理解其含义。
        能力表由注册表按插件 id 统一组装，调用方不需要也不应该自己拼 host。 */
    QVector<TrackAction> actionsOf(const SwizuFormatPlugin *iface,
                                   const QString &filePath) const;

    /*! 该接口属于哪个插件 id；找不到返回空串。 */
    QString pluginIdOf(const SwizuFormatPlugin *iface) const;

    /*! 按插件 id 取唯一的完整能力表。init、设置回调、上下文操作、属性查询
        等所有入口都从这里取，保证插件在任何回调里看到同一张表、同一个 ctx。 */
    SwizuHost hostFor(const QString &pluginId) const;

    /*! 有设置项的插件 id 列表 */
    QStringList settingOwners() const;
    /*! 插件显示名；找不到时回退成 id */
    QString displayNameOf(const QString &pluginId) const;
    /*! 某个插件的设置项声明与当前值 */
    QVector<PluginSetting> settingsOf(const QString &pluginId) const;
    /*! 写入一项设置并通知插件重建内部状态 */
    void setSetting(const QString &pluginId, const QString &key, const QVariant &value);

    /*! 宿主能力表的原型。注册表在调用插件的 init 时，用它的副本补上
        登记表里没有的项（数据目录、借解码能力等），只替换 ctx 与配置回调。

        插件无论在 init / runAction / settingChanged 哪个回调里拿到 host，
        看到的都必须是同一张完整能力表——能力不该因为从哪个入口进来而变。

        notifyTarget / notifyFn 是插件请求刷新界面时的去处。ctx 恒为
        插件自己的上下文，不会因为换成宿主的服务指针而变——那样插件
        拿同一个 ctx 去问配置就会读到别的东西。 */
    void setHostTemplate(const SwizuHost *host, void *notifyTarget,
                         void (*notifyFn)(void *));

signals:
    void pluginsChanged();

private:
    FormatPluginRegistry() = default;

    bool loadPlugin(const QString &dirPath, const PluginManifest &manifest);
    QString resolveLibraryPath(const QString &dirPath, const QString &mainLibrary) const;
    /*! 检查新条目的文件头是否与已登记的撞车 */
    void reportHeaderConflicts(const PluginManifest &manifest);

    PluginContext *contextFor(const QString &pluginId);
    /*! 插件请求刷新界面时的转发：从 ctx 取出宿主登记的接收者再调用 */
    static void SWIZU_CALL notifyForPlugin(void *ctx);
    void dropDynamicEntries();

    QVector<FormatEntry> m_entries;
    /*! 每个插件一份配置上下文，所有权在这里。
        用 std::vector 而不是 QVector：后者要求元素可拷贝，unique_ptr 不行。 */
    std::vector<std::unique_ptr<PluginContext>> m_contexts;
    QStringList m_problems;

    /*! 宿主提供的能力原型（数据目录、借解码能力等），不含 ctx 与配置回调 */
    SwizuHost m_hostTemplate{};
    bool m_hasHostTemplate = false;

    /*! 插件请求刷新界面时转交给谁 */
    void *m_notifyTarget = nullptr;
    void (*m_notifyFn)(void *) = nullptr;
};
