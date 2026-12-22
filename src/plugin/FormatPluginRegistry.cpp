#include "FormatPluginRegistry.h"
#include "SwizuFormatPlugin.h"

#include <QDir>
#include <QFile>
#include <QSettings>
#include <QFileInfo>
#include <QHash>
#include <QLibrary>
#include <QQueue>
#include <QDebug>

#include <algorithm>

#if defined(Q_OS_WIN)
#  include <windows.h>
#endif

namespace {

/* 设置相关的宿主回调实现在文件末尾，这里先声明 */
int32_t SWIZU_CALL hostGetInt(void *ctx, const char *key, int32_t fallback);
double SWIZU_CALL hostGetDouble(void *ctx, const char *key, double fallback);
int SWIZU_CALL hostGetBool(void *ctx, const char *key, int fallback);
int32_t SWIZU_CALL hostGetString(void *ctx, const char *key, char *buf, int32_t bufLen,
                                 const char *fallback);

/*! 没有清单时，靠这个前缀识别主库 */
const char *const kNamingPrefix = "swizu_format_";

/*! 路由时读取的文件头窗口：声明的签名最多只到这么深 */
constexpr int kHeaderWindow = 64;

/*! 加载期间把插件目录放进动态库搜索路径。

    Windows 的依赖查找不包含「被加载库自身所在目录」，不补偿就找不到同目录
    的私有依赖；Linux/macOS 一般由打包时的 $ORIGIN / @loader_path 处理，
    这里不做多余动作。插件作者不需要知道这些差异。 */
class ScopedLibraryPath
{
public:
    explicit ScopedLibraryPath(const QString &dirPath)
    {
#if defined(Q_OS_WIN)
        wchar_t previous[MAX_PATH] = {0};
        const DWORD len = GetDllDirectoryW(DWORD(MAX_PATH), previous);
        if (len > 0 && len < DWORD(MAX_PATH))
            m_previous = QString::fromWCharArray(previous);

        const QString native = QDir::toNativeSeparators(dirPath);
        SetDllDirectoryW(reinterpret_cast<LPCWSTR>(native.utf16()));
#else
        Q_UNUSED(dirPath)
#endif
    }

    ~ScopedLibraryPath()
    {
#if defined(Q_OS_WIN)
        SetDllDirectoryW(m_previous.isEmpty() ? nullptr
                                              : reinterpret_cast<LPCWSTR>(m_previous.utf16()));
#endif
    }

private:
#if defined(Q_OS_WIN)
    QString m_previous;
#endif
};

QString findLibraryFile(const QDir &dir, const QString &name)
{
    if (name.isEmpty())
        return {};

    if (QLibrary::isLibrary(name)) {
        const QString direct = dir.filePath(name);
        if (QFileInfo::exists(direct))
            return direct;
    }

#if defined(Q_OS_WIN)
    const QStringList suffixes = { QStringLiteral(".dll") };
#elif defined(Q_OS_MAC)
    const QStringList suffixes = { QStringLiteral(".dylib"), QStringLiteral(".so") };
#else
    const QStringList suffixes = { QStringLiteral(".so") };
#endif

    for (const QString &suffix : suffixes) {
        const QString candidate = dir.filePath(name + suffix);
        if (QFileInfo::exists(candidate))
            return candidate;
    }

    const QStringList versioned = dir.entryList({ name + QStringLiteral(".so*") }, QDir::Files);
    if (!versioned.isEmpty())
        return dir.filePath(versioned.first());

    return {};
}

bool coreComplete(const SwizuFormatPlugin *iface)
{
    return iface && iface->probe && iface->open && iface->readFrame && iface->close;
}

QByteArray readHeaderWindow(const QString &filePath)
{
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray head = f.read(kHeaderWindow);
    f.close();
    return head;
}

bool headerMatches(const QByteArray &window, const HeaderSignature &sig)
{
    if (sig.magic.isEmpty() || sig.offset < 0)
        return false;
    if (window.size() < sig.offset + sig.magic.size())
        return false;
    return window.mid(sig.offset, sig.magic.size()) == sig.magic;
}

} // namespace

FormatPluginRegistry &FormatPluginRegistry::instance()
{
    static FormatPluginRegistry registry;
    return registry;
}

void FormatPluginRegistry::reportHeaderConflicts(const PluginManifest &manifest)
{
    for (const HeaderSignature &sig : manifest.headers) {
        for (const FormatEntry &existing : m_entries) {
            for (const HeaderSignature &other : existing.manifest.headers) {
                if (other.offset != sig.offset || other.magic != sig.magic)
                    continue;
                if (existing.manifest.id == manifest.id)
                    continue;
                m_problems << QStringLiteral("文件头冲突: %1(%2) 与 %3(%4) 都声明了 %5@%6")
                                  .arg(manifest.id, sig.format,
                                       existing.manifest.id, other.format,
                                       QString::fromLatin1(sig.magic.toHex()))
                                  .arg(sig.offset);
            }
        }
    }
}

QString FormatPluginRegistry::resolveLibraryPath(const QString &dirPath,
                                                 const QString &mainLibrary) const
{
    return findLibraryFile(QDir(dirPath), mainLibrary);
}

bool FormatPluginRegistry::loadPlugin(const QString &dirPath, const PluginManifest &manifest)
{
    const QString libraryPath = resolveLibraryPath(dirPath, manifest.mainLibrary);
    if (libraryPath.isEmpty()) {
        m_problems << QStringLiteral("插件 %1: 找不到主库 %2").arg(manifest.id, manifest.mainLibrary);
        return false;
    }

    ScopedLibraryPath scope(dirPath);

    auto *library = new QLibrary(libraryPath);
    if (!library->load()) {
        m_problems << QStringLiteral("插件 %1: 加载失败 %2")
                          .arg(manifest.id, library->errorString());
        delete library;
        return false;
    }

    using EntryFn = SwizuFormatPlugin *(SWIZU_CALL *)();
    auto entry_fn = reinterpret_cast<EntryFn>(library->resolve("swizu_plugin_entry"));
    if (!entry_fn) {
        m_problems << QStringLiteral("插件 %1: 缺少入口 swizu_plugin_entry").arg(manifest.id);
        library->unload();
        delete library;
        return false;
    }

    const SwizuFormatPlugin *iface = entry_fn();
    if (!iface) {
        m_problems << QStringLiteral("插件 %1: 入口返回空").arg(manifest.id);
        library->unload();
        delete library;
        return false;
    }

    if (iface->apiVersion != SWIZU_PLUGIN_API_VERSION) {
        m_problems << QStringLiteral("插件 %1: 接口版本 %2 与宿主 %3 不匹配")
                          .arg(manifest.id)
                          .arg(iface->apiVersion)
                          .arg(SWIZU_PLUGIN_API_VERSION);
        library->unload();
        delete library;
        return false;
    }

    if (!coreComplete(iface)) {
        m_problems << QStringLiteral("插件 %1: 接口不完整").arg(manifest.id);
        library->unload();
        delete library;
        return false;
    }

    FormatEntry entry;
    entry.iface = iface;
    entry.manifest = manifest;
    entry.dirPath = dirPath;
    entry.library = library;

    if (iface->init) {
        SwizuHost host = hostFor(manifest.id);
        if (iface->init(&host) != 1) {
            m_problems << QStringLiteral("插件 %1: init 拒绝加载").arg(manifest.id);
            library->unload();
            delete library;
            return false;
        }
    }

    reportHeaderConflicts(manifest);
    m_entries.append(entry);

    qInfo() << "[plugin] 已加载:" << manifest.id
            << (iface->name ? QString::fromUtf8(iface->name) : QString())
            << QDir(dirPath).dirName();
    return true;
}

void FormatPluginRegistry::scanDirectories(const QStringList &directories)
{
    /* 整表重建：现在没有内置格式这回事，所有条目都来自磁盘上的插件目录。
       重扫之前先把旧的动态库卸掉，目录里删掉的插件不该继续留在路由表里。 */
    dropDynamicEntries();
    m_problems.clear();

    if (directories.isEmpty()) {
        m_problems << QStringLiteral("没有找到可用的格式插件目录");
        qWarning().noquote() << "[plugin]" << m_problems.last();
        emit pluginsChanged();
        return;
    }

    struct Candidate {
        QString dirPath;
        PluginManifest manifest;
        bool usable = false;
    };

    QVector<Candidate> candidates;
    for (const QString &directory : directories) {
        QDir root(directory);
        if (!root.exists()) {
            m_problems << QStringLiteral("插件目录不存在: %1").arg(directory);
            continue;
        }
        qInfo().noquote() << "[plugin] 扫描插件目录:" << directory;
        for (const QFileInfo &entry : root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            Candidate c;
            c.dirPath = entry.absoluteFilePath();

            QString err;
            if (PluginManifest::load(c.dirPath, &c.manifest, &err)) {
                c.usable = c.manifest.enabled;
                if (!c.manifest.enabled)
                    qInfo() << "[plugin] 已在清单中禁用:" << c.manifest.id;
            } else if (!err.isEmpty()) {
                m_problems << QStringLiteral("插件目录 %1: %2").arg(entry.fileName(), err);
                continue;
            } else {
                c.manifest.id = entry.fileName();
                c.manifest.name = entry.fileName();

                const QDir dir(c.dirPath);
                for (const QString &name : dir.entryList(QDir::Files)) {
                    if (name.startsWith(QLatin1String(kNamingPrefix)) && QLibrary::isLibrary(name)) {
                        c.manifest.mainLibrary = name;
                        break;
                    }
                }
                if (c.manifest.mainLibrary.isEmpty()) {
                    m_problems << QStringLiteral("插件目录 %1: 没有清单，也没有找到 %2* 主库")
                                      .arg(entry.fileName(), QString::fromLatin1(kNamingPrefix));
                    continue;
                }
                c.usable = true;
            }
            candidates.append(c);
        }
    }

    /* 依赖排序：缺失与环路都在这里暴露 */
    QHash<QString, int> indexById;
    for (int i = 0; i < candidates.size(); ++i) {
        const QString &id = candidates.at(i).manifest.id;
        if (indexById.contains(id)) {
            m_problems << QStringLiteral("插件 id 重复: %1").arg(id);
            candidates[i].usable = false;
            continue;
        }
        indexById.insert(id, i);
    }

    QVector<int> indegree(candidates.size(), 0);
    QVector<QVector<int>> dependents(candidates.size());

    for (int i = 0; i < candidates.size(); ++i) {
        for (const QString &dep : candidates.at(i).manifest.depends) {
            const auto it = indexById.constFind(dep);
            if (it == indexById.constEnd()) {
                m_problems << QStringLiteral("插件 %1 依赖 %2，但找不到 %2")
                                  .arg(candidates.at(i).manifest.id, dep);
                candidates[i].usable = false;
                continue;
            }
            dependents[it.value()].append(i);
            indegree[i] += 1;
        }
    }

    QQueue<int> ready;
    for (int i = 0; i < indegree.size(); ++i) {
        if (indegree.at(i) == 0)
            ready.enqueue(i);
    }

    QVector<int> order;
    while (!ready.isEmpty()) {
        const int i = ready.dequeue();
        order.append(i);
        for (int j : dependents.at(i)) {
            if (--indegree[j] == 0)
                ready.enqueue(j);
        }
    }

    QStringList stuck;
    for (int i = 0; i < indegree.size(); ++i) {
        if (indegree.at(i) > 0)
            stuck << candidates.at(i).manifest.id;
    }
    if (!stuck.isEmpty())
        m_problems << QStringLiteral("检测到循环依赖，涉及插件: %1").arg(stuck.join(QStringLiteral("、")));

    for (int i : order) {
        const Candidate &c = candidates.at(i);
        if (!c.usable)
            continue;
        loadPlugin(c.dirPath, c.manifest);
    }

    for (const QString &p : m_problems)
        qWarning().noquote() << "[plugin]" << p;

    emit pluginsChanged();
}

void FormatPluginRegistry::scan(const QString &directory)
{
    scanDirectories(QStringList{ directory });
}

const SwizuFormatPlugin *FormatPluginRegistry::findFor(const QString &filePath) const
{
    if (filePath.isEmpty() || !QFileInfo::exists(filePath))
        return nullptr;

    const QByteArray window = readHeaderWindow(filePath);
    if (window.isEmpty())
        return nullptr;

    const QByteArray native = filePath.toUtf8();

    auto probeAccepts = [&native](const SwizuFormatPlugin *p) {
        return p->probe && p->probe(native.constData(), nullptr) == 1;
    };

    /* 第一轮：声明了文件头、且文件头对得上的专用格式 */
    for (const FormatEntry &e : m_entries) {
        if (!e.iface || e.iface->isFallback || e.manifest.headers.isEmpty())
            continue;
        for (const HeaderSignature &sig : e.manifest.headers) {
            if (headerMatches(window, sig) && probeAccepts(e.iface))
                return e.iface;
        }
    }

    /* 第二轮：没声明文件头的专用格式，只能靠 probe */
    for (const FormatEntry &e : m_entries) {
        if (!e.iface || e.iface->isFallback || !e.manifest.headers.isEmpty()
            || e.manifest.anyHeader)
            continue;
        if (probeAccepts(e.iface))
            return e.iface;
    }

    /* 第三轮：兜底 */
    for (const FormatEntry &e : m_entries) {
        if (e.iface && e.iface->isFallback && probeAccepts(e.iface))
            return e.iface;
    }

    /* 第四轮：文件标记不在开头、靠 anyHeader 声明并必须严格 probe 的格式 */
    for (const FormatEntry &e : m_entries) {
        if (e.iface && !e.iface->isFallback && e.manifest.anyHeader
            && probeAccepts(e.iface))
            return e.iface;
    }

    return nullptr;
}

QVector<const SwizuFormatPlugin *> FormatPluginRegistry::candidatesFor(const QString &filePath) const
{
    QVector<const SwizuFormatPlugin *> out;
    if (filePath.isEmpty() || !QFileInfo::exists(filePath))
        return out;

    const QByteArray window = readHeaderWindow(filePath);

    auto appendUnique = [&out](const SwizuFormatPlugin *p) {
        if (p && !out.contains(p))
            out.append(p);
    };

    /* 1) 文件头命中 */
    for (const FormatEntry &e : m_entries) {
        if (!e.iface || e.iface->isFallback || e.manifest.headers.isEmpty())
            continue;
        for (const HeaderSignature &sig : e.manifest.headers) {
            if (headerMatches(window, sig)) {
                appendUnique(e.iface);
                break;
            }
        }
    }

    /* 2) 没声明文件头的专用格式 */
    for (const FormatEntry &e : m_entries) {
        if (!e.iface || e.iface->isFallback || !e.manifest.headers.isEmpty())
            continue;
        if (!e.manifest.anyHeader)
            appendUnique(e.iface);
    }

    /* 3) 兜底 */
    for (const FormatEntry &e : m_entries) {
        if (e.iface && e.iface->isFallback)
            appendUnique(e.iface);
    }

    /* 4) 文件标记不在开头的格式：只能靠 probe 逐个试 */
    for (const FormatEntry &e : m_entries) {
        if (e.iface && !e.iface->isFallback && e.manifest.anyHeader)
            appendUnique(e.iface);
    }

    return out;
}

QVector<const SwizuFormatPlugin *> FormatPluginRegistry::all() const
{
    QVector<const SwizuFormatPlugin *> out;
    out.reserve(m_entries.size());
    for (const FormatEntry &e : m_entries) {
        if (e.iface)
            out.append(e.iface);
    }
    return out;
}

QStringList FormatPluginRegistry::supportedExtensions() const
{
    QStringList out;
    for (const FormatEntry &e : m_entries) {
        if (!e.iface)
            continue;

        /* 清单是首选来源；没有清单（或清单没写）时才退回接口表里的声明。 */
        QStringList declared = e.manifest.extensions;
        if (declared.isEmpty() && e.iface->extensions) {
            const QString raw = QString::fromUtf8(e.iface->extensions);
            declared = raw.split(QLatin1Char(';'), Qt::SkipEmptyParts);
        }
        for (const QString &ext : declared) {
            const QString v = ext.trimmed().toLower();
            if (!v.isEmpty() && !out.contains(v))
                out << v;
        }
    }
    return out;
}

QString FormatPluginRegistry::pluginIdOf(const SwizuFormatPlugin *iface) const
{
    if (!iface)
        return {};
    for (const FormatEntry &e : m_entries) {
        if (e.iface == iface)
            return e.manifest.id;
    }
    return {};
}

QVector<TrackAction> FormatPluginRegistry::actionsOf(const SwizuFormatPlugin *iface,
                                                     const QString &filePath) const
{
    QVector<TrackAction> out;
    if (!iface || !iface->actionCount || !iface->actionInfo || filePath.isEmpty())
        return out;

    const QString pluginId = pluginIdOf(iface);
    if (pluginId.isEmpty())
        return out;
    SwizuHost host = hostFor(pluginId);

    const QByteArray native = filePath.toUtf8();
    const int32_t count = iface->actionCount(native.constData());
    for (int32_t i = 0; i < count; ++i) {
        SwizuActionInfo info{};
        iface->actionInfo(i, native.constData(), &host, &info);
        if (!info.id || !info.label)
            continue;

        TrackAction action;
        action.id = QString::fromUtf8(info.id);
        action.label = QString::fromUtf8(info.label);
        action.enabled = info.enabled != 0;
        action.danger = info.danger != 0;
        out.append(action);
    }
    return out;
}

/* ---------------------------------------------------------------- 插件设置 */

namespace {

QString settingPath(const QString &pluginId, const char *key)
{
    return QStringLiteral("plugin/%1/%2").arg(pluginId, QString::fromUtf8(key));
}

int32_t SWIZU_CALL hostGetInt(void *ctx, const char *key, int32_t fallback)
{
    auto *c = reinterpret_cast<PluginContext *>(ctx);
    if (!c || !key)
        return fallback;
    QSettings s;
    return s.value(settingPath(c->pluginId, key), fallback).toInt();
}

double SWIZU_CALL hostGetDouble(void *ctx, const char *key, double fallback)
{
    auto *c = reinterpret_cast<PluginContext *>(ctx);
    if (!c || !key)
        return fallback;
    QSettings s;
    return s.value(settingPath(c->pluginId, key), fallback).toDouble();
}

int SWIZU_CALL hostGetBool(void *ctx, const char *key, int fallback)
{
    auto *c = reinterpret_cast<PluginContext *>(ctx);
    if (!c || !key)
        return fallback;
    QSettings s;
    return s.value(settingPath(c->pluginId, key), fallback != 0).toBool() ? 1 : 0;
}

int32_t SWIZU_CALL hostGetString(void *ctx, const char *key, char *buf, int32_t bufLen,
                                 const char *fallback)
{
    if (!buf || bufLen <= 0)
        return 0;

    auto *c = reinterpret_cast<PluginContext *>(ctx);
    QString value = fallback ? QString::fromUtf8(fallback) : QString();
    if (c && key) {
        QSettings s;
        value = s.value(settingPath(c->pluginId, key), value).toString();
    }

    const QByteArray utf8 = value.toUtf8();
    const int n = qMin(int(bufLen) - 1, int(utf8.size()));
    std::memcpy(buf, utf8.constData(), size_t(n));
    buf[n] = '\0';
    return int32_t(n);
}

} // namespace

void FormatPluginRegistry::setHostTemplate(const SwizuHost *host, void *notifyTarget,
                                           void (*notifyFn)(void *))
{
    if (!host)
        return;

    /* 只记原型。ctx 与配置回调属于具体插件，发放时再填。 */
    m_hostTemplate = *host;
    m_hostTemplate.ctx = nullptr;
    m_hostTemplate.notifyChanged = nullptr;
    m_hostTemplate.getInt = nullptr;
    m_hostTemplate.getDouble = nullptr;
    m_hostTemplate.getBool = nullptr;
    m_hostTemplate.getString = nullptr;
    m_hasHostTemplate = true;

    m_notifyTarget = notifyTarget;
    m_notifyFn = notifyFn;
    for (const auto &c : m_contexts) {
        if (c) {
            c->notifyTarget = m_notifyTarget;
            c->notifyFn = m_notifyFn;
        }
    }
}

SwizuHost FormatPluginRegistry::hostFor(const QString &pluginId) const
{
    SwizuHost host{};

    PluginContext *ctx = const_cast<FormatPluginRegistry *>(this)->contextFor(pluginId);

    if (m_hasHostTemplate)
        host = m_hostTemplate;

    /* ctx 恒为该插件自己的上下文：配置回调、动作回调都靠它认人。 */
    host.ctx = ctx;
    if (m_notifyTarget && m_notifyFn)
        host.notifyChanged = notifyForPlugin;

    host.getInt = hostGetInt;
    host.getDouble = hostGetDouble;
    host.getBool = hostGetBool;
    host.getString = hostGetString;
    return host;
}

void SWIZU_CALL FormatPluginRegistry::notifyForPlugin(void *ctx)
{
    auto *c = static_cast<PluginContext *>(ctx);
    if (c && c->notifyTarget && c->notifyFn)
        c->notifyFn(c->notifyTarget);
}

void FormatPluginRegistry::dropDynamicEntries()
{
    /* 先摘表，再卸库。顺序反过来，卸载期间若有回调进来会碰到已经失效的条目。

       卸载有代价：插件里的静态对象随 dlclose 一起消失。所以只在重扫时做，
       且必须确认宿主已不再持有任何插件的解码器实例——本函数只在启动阶段
       被调用，此时还没有人 open 过。 */
    for (FormatEntry &e : m_entries) {
        if (!e.library)
            continue;
        e.iface = nullptr;
        e.library->unload();
        delete e.library;
        e.library = nullptr;
    }
    m_entries.clear();

    /* 上下文随条目一起作废，重扫后按新表重建 */
    m_contexts.clear();
}

PluginContext *FormatPluginRegistry::contextFor(const QString &pluginId)
{
    for (const auto &c : m_contexts) {
        if (c && c->pluginId == pluginId)
            return reinterpret_cast<PluginContext *>(c.get());
    }

    auto created = std::make_unique<PluginContext>();
    created->pluginId = pluginId;
    created->notifyTarget = m_notifyTarget;
    created->notifyFn = m_notifyFn;
    PluginContext *raw = reinterpret_cast<PluginContext *>(created.get());
    m_contexts.push_back(std::move(created));
    return raw;
}

QStringList FormatPluginRegistry::settingOwners() const
{
    QStringList out;
    for (const FormatEntry &e : m_entries) {
        if (e.iface && e.iface->settingCount && e.iface->settingSpec
            && e.iface->settingCount() > 0)
            out << e.manifest.id;
    }
    return out;
}

QString FormatPluginRegistry::displayNameOf(const QString &pluginId) const
{
    for (const FormatEntry &e : m_entries) {
        if (e.manifest.id == pluginId)
            return e.manifest.name.isEmpty() ? pluginId : e.manifest.name;
    }
    return pluginId;
}

QVector<PluginSetting> FormatPluginRegistry::settingsOf(const QString &pluginId) const
{
    QVector<PluginSetting> out;

    const FormatEntry *entry = nullptr;
    for (const FormatEntry &e : m_entries) {
        if (e.manifest.id == pluginId) {
            entry = &e;
            break;
        }
    }
    if (!entry || !entry->iface || !entry->iface->settingCount || !entry->iface->settingSpec)
        return out;

    const int32_t count = entry->iface->settingCount();
    for (int32_t i = 0; i < count; ++i) {
        SwizuSettingSpec spec{};
        entry->iface->settingSpec(i, &spec);
        if (!spec.key || !spec.label)
            continue;

        PluginSetting item;
        item.key = QString::fromUtf8(spec.key);
        item.label = QString::fromUtf8(spec.label);
        item.type = spec.type;
        item.minValue = spec.minValue;
        item.maxValue = spec.maxValue;
        item.step = spec.step;
        item.options = spec.options ? QString::fromUtf8(spec.options) : QString();
        item.filter = spec.filter ? QString::fromUtf8(spec.filter) : QString();

        QSettings s;
        const QString fallback = spec.defaultValue ? QString::fromUtf8(spec.defaultValue) : QString();
        const QVariant raw = s.value(settingPath(pluginId, spec.key), fallback);
        /* 布尔统一成 "1"/"0"，界面不必猜 QSettings 存的是 bool 还是字符串 */
        item.value = (spec.type == SWIZU_SETTING_BOOL)
                         ? (raw.toBool() ? QStringLiteral("1") : QStringLiteral("0"))
                         : raw.toString();
        out.append(item);
    }
    return out;
}

void FormatPluginRegistry::setSetting(const QString &pluginId, const QString &key,
                                      const QVariant &value)
{
    QSettings s;
    s.setValue(settingPath(pluginId, key.toUtf8().constData()), value);

    for (const FormatEntry &e : m_entries) {
        if (e.manifest.id != pluginId || !e.iface)
            continue;
        if (e.iface->onSettingChanged) {
            SwizuHost host = hostFor(pluginId);
            e.iface->onSettingChanged(key.toUtf8().constData(), &host);
        }
        break;
    }

    emit pluginsChanged();
}
