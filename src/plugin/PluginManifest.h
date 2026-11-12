#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

/*! 一条文件头签名：某格式在文件的某个位置以这串字节开头。

    文件头是格式的真实身份，扩展名只是提示。清单里声明它，宿主启动时
    就能知道「有哪些格式、各自认哪些文件头、有没有撞车」，不必加载任何
    动态库就能把路由表建起来。 */
struct HeaderSignature {
    /*! 格式 id，例如 "smf"。一个文件头对应一个格式 id。 */
    QString format;
    /*! 原始字节 */
    QByteArray magic;
    /*! 在文件中的偏移 */
    int offset = 0;
};

/*! 插件的清单文件 plugin.json 的解析结果。

    一个文件夹就是一个插件：清单声明主库与元数据，同目录下的其余文件
    由宿主当作该插件的私有依赖处理，插件作者不需要关心各平台的查找规则。 */
struct PluginManifest {
    QString id;
    QString name;
    QString version;
    /*! 主库文件名，可带也可不带平台后缀；宿主按平台补齐 */
    QString mainLibrary;
    /*! 声明支持的扩展名，仅作提示与筛选，真正的判定仍由 probe 做 */
    QStringList extensions;
    /*! 认识的文件头。路由据此判定，不依赖扩展名。 */
    QVector<HeaderSignature> headers;
    /*! 该格式的文件标记不在开头，或根本没有固定魔数。

        置位后，本插件会在所有文件头匹配都落空、或匹配上的插件解码失败时
        被依次尝试。此时 probe 就是它唯一的合法性检查手段，必须严格判断，
        不能对任意文件都返回成功。 */
    bool anyHeader = false;
    /*! 依赖的其它插件 id。宿主据此排出加载顺序，并在此处发现缺失与环路。 */
    QStringList depends;
    bool enabled = true;

    /*! 从目录读取清单。目录里没有 plugin.json 返回 false。 */
    static bool load(const QString &dirPath, PluginManifest *out, QString *error = nullptr);
};
