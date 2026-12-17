#include <QtTest>

#include "pastedlink.h"

using namespace octograb;

class TstPastedLink : public QObject
{
    Q_OBJECT

private slots:
    void cleanUrlPassesThrough();
    void shareTextYieldsEmbeddedUrl();
    void multipleUrlsTakeFirst();
    void shareBatchKeepsDistinctLinksInOrder();
    void noUrlReturnsEmpty();
    void asciiWrappersAndTrailingPunctuationDropped();
    void schemeIsCaseInsensitive();
};

void TstPastedLink::cleanUrlPassesThrough()
{
    QCOMPARE(extractFirstHttpUrl(QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ")),
             QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ"));
}

void TstPastedLink::shareTextYieldsEmbeddedUrl()
{
    // 抖音分享口令的真实形状：链接夹在中文推广文案里，前后都可能没有空格。
    QCOMPARE(extractFirstHttpUrl(QStringLiteral(
                 "7.43 复制打开抖音，看看【某作者的作品】https://v.douyin.com/iAbCdEf/ 复制此链接，打开Dou音搜索，直接观看视频！")),
             QStringLiteral("https://v.douyin.com/iAbCdEf/"));
    QCOMPARE(extractFirstHttpUrl(QStringLiteral("【标题】https://b23.tv/AbCdEf，快来下载")),
             QStringLiteral("https://b23.tv/AbCdEf"));
}

void TstPastedLink::multipleUrlsTakeFirst()
{
    // 网页嗅探仍只打开第一条。
    QCOMPARE(extractFirstHttpUrl(QStringLiteral(
                 "https://www.youtube.com/watch?v=first https://www.youtube.com/watch?v=second")),
             QStringLiteral("https://www.youtube.com/watch?v=first"));
}

void TstPastedLink::shareBatchKeepsDistinctLinksInOrder()
{
    const auto urls = extractHttpUrls(QStringLiteral(
        "【分享】https://v.douyin.com/ABC/，快看！\nHTTP://B23.TV/Clip；"
        "https://v.douyin.com/ABC/ https://example.org/watch?v=a&list=b,https://b23.tv/Clip."
        " 再看 http://b23.tv/Clip"));
    QCOMPARE(urls, QList<QUrl>({QUrl("https://v.douyin.com/ABC/"), QUrl("http://b23.tv/Clip"),
                               QUrl("https://example.org/watch?v=a&list=b"), QUrl("https://b23.tv/Clip")}));
    QVERIFY(extractHttpUrls(QStringLiteral("无链接 https://... ftp://example.org")).isEmpty());
}

void TstPastedLink::noUrlReturnsEmpty()
{
    QCOMPARE(extractFirstHttpUrl(QString()), QString());
    QCOMPARE(extractFirstHttpUrl(QStringLiteral("   ")), QString());
    QCOMPARE(extractFirstHttpUrl(QStringLiteral("今天天气不错，没有链接")), QString());
    // 不是 http(s) 的 scheme 不收：ftp/mailto 不是视频平台链接的形状。
    QCOMPARE(extractFirstHttpUrl(QStringLiteral("ftp://example.com/file.mp4")), QString());
}

void TstPastedLink::asciiWrappersAndTrailingPunctuationDropped()
{
    // 英文文案里链接常被引号/括号包裹、或紧跟句点：包裹符与句尾标点不是 URL 的一部分。
    QCOMPARE(extractFirstHttpUrl(QStringLiteral("watch 'https://b23.tv/AbCdEf' now")),
             QStringLiteral("https://b23.tv/AbCdEf"));
    QCOMPARE(extractFirstHttpUrl(QStringLiteral("see https://example.com/a.")),
             QStringLiteral("https://example.com/a"));
    QCOMPARE(extractFirstHttpUrl(QStringLiteral("link: https://example.com/a, thanks")),
             QStringLiteral("https://example.com/a"));
}

void TstPastedLink::schemeIsCaseInsensitive()
{
    QCOMPARE(extractFirstHttpUrl(QStringLiteral("HTTPS://EXAMPLE.COM/a")),
             QStringLiteral("HTTPS://EXAMPLE.COM/a"));
}

QTEST_APPLESS_MAIN(TstPastedLink)
#include "tst_pastedlink.moc"
