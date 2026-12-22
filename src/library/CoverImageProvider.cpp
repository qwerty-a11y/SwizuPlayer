#include "CoverImageProvider.h"
#include "IndependentDatabase.h"

#include <QBuffer>
#include <QImageReader>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QThread>
#include <QElapsedTimer>
#include <QVariant>

namespace {

/*! 无内嵌封面时统一使用的占位图，随 QML 模块一起打进资源 */
const char *const kPlaceholderPath = ":/qt/qml/SwizuPlayer/covers/cover_placeholder.png";

/*! 取图线程上的一条只读连接。

    取图跑在 Qt 的图片加载线程上。如果这里直接用主线程那条 QSqlDatabase，
    两条线程就会同时操作同一个连接对象——QSqlDatabase 不是线程安全的，
    结果是 qsqlite.dll 里的 0xC0000005。

    SQLite 本身允许不同的连接并发读同一个库文件，所以按线程各开一条即可。
    连接名带上线程 id，彼此不会撞车；WAL 模式下读也不会被主线程的写阻塞。 */
QSqlDatabase threadConnection(const QString &path)
{
    /* 主库与每张独立歌单的库路径不同，连接名必须把路径也算进去，
       否则同一取图线程会复用先建的那条连接到错误的库。 */
    const QString name = QStringLiteral("swizu_cover_%1_%2")
                             .arg(quintptr(QThread::currentThreadId()))
                             .arg(qHash(path), 0, 16);

    QSqlDatabase db;
    if (QSqlDatabase::contains(name)) {
        db = QSqlDatabase::database(name);
        if (db.isOpen())
            return db;
    } else {
        db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
    }

    db.setDatabaseName(path);
    db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
    db.open();
    return db;
}

/*! 可分离箱式滤波：滑动窗口让单像素代价与半径无关。

    边界用夹取而不是回绕，边缘不会出现从对侧串过来的颜色。 */
QImage boxBlurPass(const QImage &src, int radius, bool horizontal)
{
    if (radius <= 0)
        return src;

    const QImage in = src.convertToFormat(QImage::Format_ARGB32);
    const int w = in.width();
    const int h = in.height();
    const int diameter = radius * 2 + 1;

    QImage out(in.size(), QImage::Format_ARGB32);

    if (horizontal) {
        for (int y = 0; y < h; ++y) {
            const auto *row = reinterpret_cast<const QRgb *>(in.constScanLine(y));
            auto *dst = reinterpret_cast<QRgb *>(out.scanLine(y));

            int r = 0, g = 0, b = 0, a = 0;
            for (int i = -radius; i <= radius; ++i) {
                const QRgb c = row[qBound(0, i, w - 1)];
                r += qRed(c); g += qGreen(c); b += qBlue(c); a += qAlpha(c);
            }
            for (int x = 0; x < w; ++x) {
                dst[x] = qRgba(r / diameter, g / diameter, b / diameter, a / diameter);
                const QRgb add = row[qBound(0, x + radius + 1, w - 1)];
                const QRgb sub = row[qBound(0, x - radius, w - 1)];
                r += qRed(add) - qRed(sub);
                g += qGreen(add) - qGreen(sub);
                b += qBlue(add) - qBlue(sub);
                a += qAlpha(add) - qAlpha(sub);
            }
        }
    } else {
        for (int x = 0; x < w; ++x) {
            int r = 0, g = 0, b = 0, a = 0;
            for (int i = -radius; i <= radius; ++i) {
                const QRgb c = in.pixel(x, qBound(0, i, h - 1));
                r += qRed(c); g += qGreen(c); b += qBlue(c); a += qAlpha(c);
            }
            for (int y = 0; y < h; ++y) {
                out.setPixel(x, y, qRgba(r / diameter, g / diameter, b / diameter, a / diameter));
                const QRgb add = in.pixel(x, qBound(0, y + radius + 1, h - 1));
                const QRgb sub = in.pixel(x, qBound(0, y - radius, h - 1));
                r += qRed(add) - qRed(sub);
                g += qGreen(add) - qGreen(sub);
                b += qBlue(add) - qBlue(sub);
                a += qAlpha(add) - qAlpha(sub);
            }
        }
    }
    return out;
}

/*! 按目标边长解码，不让整图落地。

    QImageReader::setScaledSize 直接作用于解码器：JPEG 的 DCT 缩放、PNG 的
    行采样都在解码过程中完成，不会先生成一张全尺寸位图再缩掉。对一张
    2400×2400 的封面，这一步省掉的是 22 MB 的临时位图。 */
QImage decodeLimited(const QByteArray &blob, const QSize &target)
{
    if (blob.isEmpty())
        return {};

    QBuffer buffer;
    buffer.setData(blob);
    buffer.open(QIODevice::ReadOnly);

    QImageReader reader(&buffer);
    reader.setAutoTransform(true);

    if (target.isValid() && target.width() > 0 && target.height() > 0) {
        const QSize src = reader.size();
        if (src.isValid() && src.width() > target.width()) {
            QSize scaled = src;
            scaled.scale(target, Qt::KeepAspectRatio);
            reader.setScaledSize(scaled);
        }
    }

    return reader.read();
}

/*! 详情页背景的低频底图：多级降采样 + 三次箱式滤波。

    大半径模糊的通行做法是「降采样 + 与半径无关的近似滤波」。只降采样不够：
    双线性放大保留着原图的高频，每格之间的亮度差仍在，放大四十倍就是一层
    肉眼可见的格子。补上三次箱式之后高频被彻底抹掉——一次箱式的频响是 sinc，
    三次相乘旁瓣早被压平，肉眼分辨不出与真高斯的差别，而单像素代价不随半径
    增长。

    三步叠加：992 → 496 → 248 → 124，然后在 124 的图上用半径 16 滑三遍。
    整块算下来不到十万次像素操作，构建一张底图是微秒级。 */
QImage blurBackdrop(const QImage &src)
{
    constexpr int kTargetSide = 124;
    constexpr int kBlurRadius = 16;
    constexpr int kPasses = 3;

    QImage img = src;
    for (int i = 0; i < 8; ++i) {
        if (qMax(img.width(), img.height()) / 2 < kTargetSide)
            break;
        img = img.scaled(qMax(1, img.width() / 2), qMax(1, img.height() / 2),
                         Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    }

    for (int i = 0; i < kPasses; ++i) {
        img = boxBlurPass(img, kBlurRadius, true);
        img = boxBlurPass(img, kBlurRadius, false);
    }
    return img;
}

} // namespace

CoverImageProvider::CoverImageProvider(const QString &databasePath)
    : QQuickImageProvider(QQuickImageProvider::Image)
    , m_databasePath(databasePath)
{
}

QByteArray CoverImageProvider::coverBlob(const QString &hash) const
{
    if (m_databasePath.isEmpty() || hash.isEmpty())
        return {};

    const QSqlDatabase db = threadConnection(m_databasePath);
    if (!db.isOpen())
        return {};

    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT full FROM cover_cache WHERE content_hash = ?"));
    q.addBindValue(hash);
    if (q.exec() && q.next())
        return q.value(0).toByteArray();
    return {};
}

QImage CoverImageProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize)
{
    QElapsedTimer perfTimer;
    perfTimer.start();
    /* id 形式：<contentHash>[@v<版本>][@blur]；版本只用于让 QML 换新 URL，取图仍读最新库内容 */
    QString hash = id;
    QString variant;
    const int at = hash.indexOf(QLatin1Char('@'));
    if (at > 0) {
        const QStringList tags = hash.mid(at + 1).split(QLatin1Char('@'), Qt::SkipEmptyParts);
        if (tags.contains(QStringLiteral("blur")))
            variant = QStringLiteral("blur");
        hash = hash.left(at);
    }

    const QByteArray blob = coverBlob(hash);

    /* 解码尺寸按用途定，而不是先解整图再缩小。
       底图只用到 124 像素，解到 248 留一级降采样余量；
       其余按调用方要求的尺寸走。 */
    QSize target;
    if (variant == QLatin1String("blur"))
        target = QSize(248, 248);
    else if (requestedSize.isValid() && requestedSize.width() > 0)
        target = requestedSize;

    QImage img = decodeLimited(blob, target);

    /* 没有内嵌封面的曲目（MIDI、无标签的 wav 等）落到占位图：
       界面任何位置都得到一张确定尺寸的图，不会出现空洞或加载失败告警。 */
    if (img.isNull())
        img = QImage(QString::fromLatin1(kPlaceholderPath));

    if (img.isNull())
        return {};

    /* 把图裁成控件的确切尺寸再交出去。

       调用方给的是控件的像素尺寸（sourceSize），但 QML 那边并不知道
       这张图回来时是什么比例。返回一张比例不同的图，Image 会按自己的
       规则摆，遮罩层再按控件尺寸取纹理，两边对不上就是拉伸。

       所以在这里一次算准：等比放大到盖满目标矩形，居中，多出来的裁掉。
       返回的图与目标尺寸完全一致，界面只管贴上去，不必再做任何几何判断。 */
    if (target.isValid() && target.width() > 0 && target.height() > 0) {
        if (img.width() != target.width() || img.height() != target.height()) {
            const QSize cover = img.size().scaled(target, Qt::KeepAspectRatioByExpanding);
            img = img.scaled(cover, Qt::KeepAspectRatioByExpanding,
                             Qt::SmoothTransformation);

            const int x = (img.width() - target.width()) / 2;
            const int y = (img.height() - target.height()) / 2;
            img = img.copy(x, y, target.width(), target.height());
        }
    }

    /* 模糊底图自己决定尺寸，交给 QML 侧拉伸铺满 */
    if (variant == QLatin1String("blur")) {
        const QImage backdrop = blurBackdrop(img);
        qInfo().noquote() << QStringLiteral("[cover] 背景底图 %1×%2（源 %3×%4，%5）")
                                 .arg(backdrop.width()).arg(backdrop.height())
                                 .arg(img.width()).arg(img.height())
                                 .arg(blob.isEmpty() ? QStringLiteral("占位图")
                                                     : QStringLiteral("库内封面 %1 KB")
                                                           .arg(blob.size() / 1024));
        if (size)
            *size = backdrop.size();
        return backdrop;
    }

    /* 已经是解码阶段定好的尺寸，这里不再缩一次 */
    if (size)
        *size = img.size();
    if (qEnvironmentVariableIsSet("SWIZU_COVER_LOG")) {
        qInfo().noquote() << "[perf-cover]" << QString::number(quintptr(QThread::currentThreadId()), 16)
                          << hash.left(12) << requestedSize << "->" << img.size()
                          << perfTimer.elapsed() << "ms";
    }
    return img;
}


IndependentCoverImageProvider::IndependentCoverImageProvider()
    : CoverImageProvider(QString())
{
}

QByteArray IndependentCoverImageProvider::coverBlob(const QString &id) const
{
    /* id 形式：<歌单号>/<文件名 base64url>（@blur 已在基类剥掉） */
    const int slash = id.indexOf(QLatin1Char('/'));
    if (slash <= 0)
        return {};

    bool ok = false;
    const qint64 playlistId = id.left(slash).toLongLong(&ok);
    if (!ok)
        return {};

    const QByteArray encoded = id.mid(slash + 1).toLatin1();
    const QString filename = QString::fromUtf8(
        QByteArray::fromBase64(encoded, QByteArray::Base64UrlEncoding));

    const QString databasePath = IndependentDatabase::coverSource(playlistId);
    if (databasePath.isEmpty() || filename.isEmpty())
        return {};

    const QSqlDatabase db = threadConnection(databasePath);
    if (!db.isOpen())
        return {};

    QSqlQuery q(db);
    q.prepare(QStringLiteral("SELECT full FROM cover_cache WHERE filename = ?"));
    q.addBindValue(filename);
    if (q.exec() && q.next())
        return q.value(0).toByteArray();
    return {};
}
