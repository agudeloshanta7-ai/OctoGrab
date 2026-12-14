#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>

#include <QtTest>

#include <core/coverfetcher.h>
#include <core/mediaentry.h>

using namespace octograb;

namespace {

const QUrl kCoverUrl{QStringLiteral("https://i.ytimg.com/vi/dQw4w9WgXcQ/maxres.jpg")};

// 按 URL 精确应答的假下载：同步给字节，测试不联网、不用等事件循环。
class FakeTransfer : public HttpTransfer
{
    Q_OBJECT
public:
    explicit FakeTransfer(QObject *parent = nullptr) : HttpTransfer(parent) {}

    void script(const QUrl &url, QByteArray payload) { m_responses.insert(url, std::move(payload)); }
    void scriptError(const QUrl &url, QString error) { m_errors.insert(url, std::move(error)); }

    void get(const QUrl &url) override
    {
        m_requested.append(url);
        if (m_errors.contains(url)) {
            emit finished(url, QByteArray(), m_errors.value(url));
            return;
        }
        if (m_responses.contains(url)) {
            emit finished(url, m_responses.value(url), QString());
            return;
        }
        emit finished(url, QByteArray(), QStringLiteral("没有为这个 URL 备好应答"));
    }

    const QList<QUrl> &requested() const { return m_requested; }

private:
    QHash<QUrl, QByteArray> m_responses;
    QHash<QUrl, QString> m_errors;
    QList<QUrl> m_requested;
};

// 造一张指定尺寸的真 JPEG 字节：封面解码与缩放断言要有真的图可解。
QByteArray jpegBytes(int width, int height)
{
    QImage image(width, height, QImage::Format_RGB32);
    image.fill(Qt::red);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "JPG");
    return bytes;
}

MediaEntry entryWithCover(const QString &contentId = QStringLiteral("dQw4w9WgXcQ"),
                          const QUrl &url = kCoverUrl)
{
    MediaEntry entry;
    entry.platform = QStringLiteral("youtube");
    entry.contentId = contentId;
    entry.thumbnailUrl = url;
    return entry;
}

} // namespace

class TstCoverFetcher : public QObject
{
    Q_OBJECT
private slots:
    // 解析时抓封面：带远端的条目下载、解码、缩到宽 320px、落进临时区，发 coverReady。
    void fetchesDecodesAndScalesCoverTo320()
    {
        QTemporaryDir cache;
        QVERIFY(cache.isValid());
        FakeTransfer transfer;
        transfer.script(kCoverUrl, jpegBytes(640, 360));
        CoverFetcher fetcher(cache.path(), &transfer);
        QSignalSpy ready(&fetcher, &CoverFetcher::coverReady);

        fetcher.fetch(entryWithCover());

        QCOMPARE(ready.size(), 1);
        const QString path = ready.front().at(2).toString();
        QCOMPARE(path, fetcher.stagedCoverPath(QStringLiteral("youtube"), QStringLiteral("dQw4w9WgXcQ")));
        QVERIFY(QFileInfo::exists(path));
        QCOMPARE(QImage(path).width(), 320);
        QCOMPARE(transfer.requested().size(), 1);
    }

    // 后端没报远端封面：不发起任何请求（微信、抖音直投天然走这条）。
    void skipsEntriesWithoutRemoteCover()
    {
        QTemporaryDir cache;
        QVERIFY(cache.isValid());
        FakeTransfer transfer;
        CoverFetcher fetcher(cache.path(), &transfer);
        QSignalSpy ready(&fetcher, &CoverFetcher::coverReady);

        MediaEntry noCover = entryWithCover();
        noCover.thumbnailUrl = QUrl();
        fetcher.fetch(noCover);

        QCOMPARE(ready.size(), 0);
        QVERIFY(transfer.requested().isEmpty());
    }

    // 解不了码（webp 等本机没有插件的格式）：不写盘、不发信号，让首帧兜底顶上。
    void undecodablePayloadWritesNothing()
    {
        QTemporaryDir cache;
        QVERIFY(cache.isValid());
        FakeTransfer transfer;
        transfer.script(kCoverUrl, QByteArray("not-an-image"));
        CoverFetcher fetcher(cache.path(), &transfer);
        QSignalSpy ready(&fetcher, &CoverFetcher::coverReady);

        fetcher.fetch(entryWithCover());

        QCOMPARE(ready.size(), 0);
        QVERIFY(!QFileInfo::exists(fetcher.stagedCoverPath(QStringLiteral("youtube"), QStringLiteral("dQw4w9WgXcQ"))));
    }

    // 传输失败静默：不写盘、不发信号、不重试。
    void transferErrorIsSilent()
    {
        QTemporaryDir cache;
        QVERIFY(cache.isValid());
        FakeTransfer transfer;
        transfer.scriptError(kCoverUrl, QStringLiteral("HTTP 404"));
        CoverFetcher fetcher(cache.path(), &transfer);
        QSignalSpy ready(&fetcher, &CoverFetcher::coverReady);

        fetcher.fetch(entryWithCover());

        QCOMPARE(ready.size(), 0);
        QCOMPARE(transfer.requested().size(), 1);
    }

    // 窄图不放大：宽不足 320 的原样保留（放大一张小图纯浪费且糊）。
    void doesNotUpscaleNarrowCover()
    {
        QTemporaryDir cache;
        QVERIFY(cache.isValid());
        FakeTransfer transfer;
        transfer.script(kCoverUrl, jpegBytes(200, 120));
        CoverFetcher fetcher(cache.path(), &transfer);
        QSignalSpy ready(&fetcher, &CoverFetcher::coverReady);

        fetcher.fetch(entryWithCover());

        QCOMPARE(ready.size(), 1);
        QCOMPARE(QImage(ready.front().at(2).toString()).width(), 200);
    }

    void rejectsEmptyCacheDirectory()
    {
        FakeTransfer transfer;
        CoverFetcher fetcher({}, &transfer);
        fetcher.fetch(entryWithCover());
        QVERIFY(transfer.requested().isEmpty());
        QVERIFY(fetcher.stagedCoverPath("youtube", "id").isEmpty());
    }

    void removesOnlyGeneratedCoversOnConstruction()
    {
        QTemporaryDir cache;
        QVERIFY(cache.isValid());
        const QString stale = cache.filePath(QString(40, u'a') + QStringLiteral(".jpg"));
        QFile unrelated(cache.filePath(QStringLiteral("photo.jpg")));
        QVERIFY(unrelated.open(QIODevice::WriteOnly));
        unrelated.close();
        QFile file(stale);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("old");
        file.close();

        FakeTransfer transfer;
        CoverFetcher fetcher(cache.path(), &transfer);

        QVERIFY(!QFileInfo::exists(stale));
        QVERIFY(unrelated.exists());
        QVERIFY(QDir(cache.path()).exists());
    }

    // 同一条重复抓：在飞或已落盘都不重下。落盘后再抓直接报 coverReady、不再起请求。
    void doesNotRefetchAlreadyStagedCover()
    {
        QTemporaryDir cache;
        QVERIFY(cache.isValid());
        FakeTransfer transfer;
        transfer.script(kCoverUrl, jpegBytes(640, 360));
        CoverFetcher fetcher(cache.path(), &transfer);
        QSignalSpy ready(&fetcher, &CoverFetcher::coverReady);

        fetcher.fetch(entryWithCover());
        fetcher.fetch(entryWithCover());

        QCOMPARE(ready.size(), 2);
        QCOMPARE(transfer.requested().size(), 1);
    }

    // 临时区路径只认键：同 platform+contentId 推导同一路径，不同键不同路径。
    void stagedPathIsDerivedFromKey()
    {
        QTemporaryDir cache;
        QVERIFY(cache.isValid());
        FakeTransfer transfer;
        CoverFetcher fetcher(cache.path(), &transfer);

        const QString a = fetcher.stagedCoverPath(QStringLiteral("youtube"), QStringLiteral("abc"));
        QCOMPARE(a, fetcher.stagedCoverPath(QStringLiteral("youtube"), QStringLiteral("abc")));
        QVERIFY(a != fetcher.stagedCoverPath(QStringLiteral("youtube"), QStringLiteral("xyz")));
        QVERIFY(a.startsWith(cache.path()));
        QVERIFY(a.endsWith(QStringLiteral(".jpg")));
    }
};

QTEST_GUILESS_MAIN(TstCoverFetcher)

#include "tst_coverfetcher.moc"