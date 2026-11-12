#include "PluginManifest.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace {

/*! 十六进制串转字节，允许以空格或冒号分隔 */
QByteArray parseHex(const QString &text)
{
    QString clean = text;
    clean.remove(QLatin1Char(' '));
    clean.remove(QLatin1Char(':'));
    clean.remove(QLatin1Char('-'));
    if (clean.isEmpty() || clean.size() % 2 != 0)
        return {};
    return QByteArray::fromHex(clean.toLatin1());
}

QVector<HeaderSignature> headerList(const QJsonObject &o, const char *key)
{
    QVector<HeaderSignature> out;
    const QJsonValue v = o.value(QLatin1String(key));
    if (!v.isArray())
        return out;

    for (const QJsonValue &item : v.toArray()) {
        if (!item.isObject())
            continue;
        const QJsonObject h = item.toObject();

        HeaderSignature sig;
        sig.format = h.value(QStringLiteral("format")).toString().trimmed();
        sig.magic = parseHex(h.value(QStringLiteral("magic")).toString());
        sig.offset = h.value(QStringLiteral("offset")).toInt(0);
        if (sig.format.isEmpty() || sig.magic.isEmpty() || sig.offset < 0)
            continue;
        out.append(sig);
    }
    return out;
}

QStringList stringList(const QJsonObject &o, const char *key)
{
    QStringList out;
    const QJsonValue v = o.value(QLatin1String(key));
    if (!v.isArray())
        return out;
    for (const QJsonValue &item : v.toArray()) {
        const QString s = item.toString().trimmed();
        if (!s.isEmpty())
            out << s;
    }
    return out;
}

} // namespace

bool PluginManifest::load(const QString &dirPath, PluginManifest *out, QString *error)
{
    if (!out)
        return false;

    const QString file = QDir(dirPath).filePath(QStringLiteral("plugin.json"));
    QFile f(file);
    if (!f.exists())
        return false;
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("无法读取插件清单");
        return false;
    }

    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &parseError);
    f.close();

    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error)
            *error = QStringLiteral("插件清单格式错误: %1").arg(parseError.errorString());
        return false;
    }

    const QJsonObject o = doc.object();

    PluginManifest m;
    m.id = o.value(QStringLiteral("id")).toString().trimmed();
    m.name = o.value(QStringLiteral("name")).toString().trimmed();
    m.version = o.value(QStringLiteral("version")).toString().trimmed();
    m.mainLibrary = o.value(QStringLiteral("mainLibrary")).toString().trimmed();
    m.extensions = stringList(o, "extensions");
    m.headers = headerList(o, "headers");
    m.depends = stringList(o, "depends");
    m.anyHeader = o.value(QStringLiteral("anyHeader")).toBool(false);
    m.enabled = o.value(QStringLiteral("enabled")).toBool(true);

    if (m.id.isEmpty()) {
        if (error)
            *error = QStringLiteral("插件清单缺少 id");
        return false;
    }
    if (m.mainLibrary.isEmpty()) {
        if (error)
            *error = QStringLiteral("插件清单缺少 mainLibrary");
        return false;
    }

    *out = m;
    return true;
}
