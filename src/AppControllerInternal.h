#pragma once

/* AppController 各分文件共用的内部工具。

   既不属于公开接口，也不该每处各写一份，集中在这里。
   宿主能力（借给插件的解码句柄）的实现在 AppControllerPlugin.cpp。 */

#include "library/LibraryDatabase.h"
#include "core/EngineConfig.h"
#include "SwizuFormatPlugin.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QFile>
#include <QString>
#include <QStringDecoder>
#include <QVector>

#include <cstring>

namespace AppControllerDetail {

/*! 曲目封面的图源地址。没有内容哈希就返回空，占位图由界面自行决定 */
inline QString coverUrlOf(const TrackRecord &t)
{
    return t.contentHash.isEmpty()
               ? QString()
               : QStringLiteral("image://swizu-cover/") + t.contentHash;
}

/*! 波形包络在库里的存储形式：96 个 float 的原始字节 */
inline QVector<float> unpackEnvelope(const QByteArray &raw)
{
    QVector<float> out;
    const int n = raw.size() / int(sizeof(float));
    if (n <= 0)
        return out;
    out.resize(n);
    std::memcpy(out.data(), raw.constData(), size_t(n) * sizeof(float));
    return out;
}

inline QByteArray packEnvelope(const QVector<float> &env)
{
    if (env.isEmpty())
        return {};
    return QByteArray(reinterpret_cast<const char *>(env.constData()),
                      int(env.size() * sizeof(float)));
}

/*! 歌词文件的编码不写在文件里。先按 UTF-8 解，不成就按 GB18030
    （GBK/GB2312 的超集，国内 LRC 大多是它）。 */
inline QString decodeLyricText(const QByteArray &data)
{
    if (data.startsWith("\xEF\xBB\xBF"))
        return QString::fromUtf8(data.mid(3));

    QStringDecoder utf8(QStringConverter::Utf8, QStringConverter::Flag::Stateless);
    const QString text = utf8.decode(data);
    if (!utf8.hasError())
        return text;

    QStringDecoder legacy("GB18030", QStringConverter::Flag::Stateless);
    if (legacy.isValid()) {
        const QString fallback = legacy.decode(data);
        if (!legacy.hasError())
            return fallback;
    }
    return text;
}

/*! 内容哈希：从格式给出的音频数据起点取一段。

    起点是格式知识——标签区有多长只有认得这种文件的人说得清，所以由插件给；
    哈希算法不是格式知识，算在主机这边，格式插件不必各写一遍。 */
inline QString contentHashOf(const QString &path, qint64 offset)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};

    const qint64 start = qMax<qint64>(0, offset);
    if (start > 0 && !f.seek(start))
        return {};

    const qint64 remaining = f.size() - start;
    const qint64 window = qMin<qint64>(EngineConfig::instance().import.hashWindowBytes,
                                       qMax<qint64>(0, remaining));
    if (window <= 0)
        return {};

    return QString::fromLatin1(
        QCryptographicHash::hash(f.read(window), QCryptographicHash::Sha256).toHex());
}

/* ---- 宿主能力：交给格式插件的一组回调 ----
   定义在 AppControllerPlugin.cpp，构造函数里填进 SwizuHost。 */

void SWIZU_CALL hostDataDir(void *ctx, char *buf, int32_t bufLen);
void SWIZU_CALL hostNotifyChanged(void *ctx);
void SWIZU_CALL hostLog(void *ctx, int32_t level, const char *message);
void *SWIZU_CALL hostOpenForeign(void *ctx, const char *pathUtf8, uint32_t flags,
                                 char *errBuf, int32_t errBufLen);
int SWIZU_CALL hostReadForeignFrame(void *ctx, void *handle, SwizuFrame *out);
int SWIZU_CALL hostSeekForeign(void *ctx, void *handle, int64_t positionMs);
void SWIZU_CALL hostCloseForeign(void *ctx, void *handle);

} // namespace AppControllerDetail
