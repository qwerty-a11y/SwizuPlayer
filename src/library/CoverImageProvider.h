#pragma once

#include <QQuickImageProvider>
#include <QImage>
#include <QString>

/*! 从封面缓存按内容哈希供图。

    URL 形式：image://swizu-cover/<contentHash>[@v<版本>][@blur]

    取图跑在 Qt 的图片加载线程上，所以这里**不能**持有主线程的
    QSqlDatabase 连接——两条线程碰同一个连接对象会直接踩内存（表现为
    qsqlite.dll 里的 0xC0000005）。SQLite 允许多条连接并发读同一个库文件，
    因此每个取图线程各开一条只读连接。 */
class CoverImageProvider : public QQuickImageProvider
{
public:
    explicit CoverImageProvider(const QString &databasePath);

    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

protected:
    virtual QByteArray coverBlob(const QString &hash) const;

private:
    QString m_databasePath;
};

/*! 独立歌单封面：URL 形式 image://swizu-indep/<歌单号>/<文件名 base64url>[@v<版本>]。

    每个独立歌单有自己的数据库文件，里面 cover_cache 以文件名做键。
    歌单号对应的数据库路径由独立数据库在打开时登记；取图线程照样自己开
    只读连接，不共享主线程的 QSqlDatabase。 */
class IndependentCoverImageProvider : public CoverImageProvider
{
public:
    IndependentCoverImageProvider();

protected:
    QByteArray coverBlob(const QString &id) const override;
};
