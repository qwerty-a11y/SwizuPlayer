#pragma once

#include <QString>
#include <QVariantList>
#include <QVariantMap>

/*! 应用数据目录下的可恢复回收站。

    与平台无关：每个条目一个目录，payload 是文件本体，manifest.json 记录归属。
    移入采用“复制到临时文件 → 校验大小与完整 SHA-256 → 落盘改名 → 移除原路径”，
    中途失败绝不删除原文件。这里没有自动过期、自动清空或容量回收策略。 */
class AppTrash
{
public:
    explicit AppTrash(QString rootPath = defaultRoot());

    static QString defaultRoot();

    QString rootPath() const { return m_root; }
    bool ensureRoot(QString *error = nullptr) const;

    /*! 把单个文件移入应用回收站。成功后 entryId 非空，原路径已移除；
        任何一步失败原文件保持不变。 */
    bool moveIn(const QString &sourcePath, const QString &groupId,
                QString *entryId, QString *error = nullptr);

    /*! 列出有效条目（manifest 可读且 payload 存在）。 */
    QVariantList entries() const;

    /*! 明确将条目还原到 targetPath（为空则回原路径）。不覆盖现有文件。 */
    bool restore(const QString &entryId, const QString &targetPath = {},
                 QString *error = nullptr);

    qint64 totalBytes() const;

    static QByteArray sha256OfFile(const QString &path, bool *ok = nullptr);

private:
    QString m_root;
};
