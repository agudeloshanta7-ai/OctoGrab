#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QSettings>
#include <QTemporaryDir>

#include <QtTest>

#include <core/backendid.h>
#include <core/platform.h>
#include <core/wechatadapter.h>

using namespace octograb;

namespace {

// 上游把写完的文件从 `.tmp` 改名成真扩展名，所以造一个"产物"就是写一个 .mp4。
QString writeProduct(const QString &directory, const QString &fileName, const QByteArray &payload)
{
    const QString path = QDir(directory).filePath(fileName);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return {};
    file.write(payload);
    file.close();
    return path;
}

// 一次下载中间态的两个名字：分段是 .part，改名前是 .tmp。
QString writeIntermediate(const QString &directory, const QString &fileName)
{
    return writeProduct(directory, fileName, QByteArray(4096, 'x'));
}

// 短间隔：判"写完了"靠两次扫描之间大小没变，默认 500ms 会让每条断言都等上一秒。
constexpr int kScanIntervalMs = 20;

} // namespace

class TstWeChatAdapter : public QObject
{
    Q_OBJECT

private slots:
    void restoresProxyAcrossRestarts();
    void finishedProductIsReportedWithTheMetadataInTheFileName();
    void intermediateFilesAreNotProducts();
    void aProductIsReportedOnlyOnce();
    void productsLeftOverFromLastRunArePickedUp();
    void audioProductsAreReportedAsAudio();
    void missingExecutableFailsWithoutStartingAProcess();
    void stoppingWhenNothingRunsIsNotAnError();
};

void TstWeChatAdapter::finishedProductIsReportedWithTheMetadataInTheFileName()
{
    QTemporaryDir runtime;
    QTemporaryDir staging;
    QVERIFY(runtime.isValid() && staging.isValid());

    WeChatAdapter adapter(QString(), runtime.path(), staging.path());
    adapter.setScanInterval(kScanIntervalMs);
    QSignalSpy spy(&adapter, &WeChatAdapter::artifactReady);
    QVERIFY(spy.isValid());

    // 1761724800 = 2025-10-29T08:00:00Z；模板是 created_at~author~title（wechatoutput）。
    QVERIFY(!writeProduct(staging.path(),
                          QStringLiteral("1761724800~张三~今天的晚霞.mp4"),
                          QByteArray(2048, 'v'))
                 .isEmpty());

    QVERIFY2(spy.wait(5'000), "临时区里出现了写完的产物，适配器没报出来");
    QCOMPARE(spy.count(), 1);

    const auto artifact = spy.at(0).at(0).value<ProxyArtifact>();
    QCOMPARE(artifact.entry.platform, platforms::kWeChatChannels);
    QCOMPARE(artifact.entry.title, QStringLiteral("今天的晚霞"));
    QCOMPARE(artifact.entry.author, QStringLiteral("张三"));
    QCOMPARE(artifact.entry.uploadDate, QDate({2025, 10, 29}));
    QCOMPARE(artifact.entry.mediaType, MediaType::Video);
    QCOMPARE(artifact.entry.sizeBytes, std::optional<qint64>{2048});
    // 去重键是文件哈希：产物没有 URL 与内容 ID（spec 的去重那一节）。
    QCOMPARE(artifact.entry.contentId.size(), 16);
    QVERIFY(artifact.entry.sourceUrl.isEmpty());
    QVERIFY(!artifact.entry.thumbnailUrl.isValid());

    QCOMPARE(artifact.provenance, (Provenance{BackendId::WxChannelsDownload, true}));
    QCOMPARE(artifact.stagedFilePath, QDir(staging.path()).filePath(
                                          QStringLiteral("1761724800~张三~今天的晚霞.mp4")));
}

// 下载中的文件不是产物：认错了就会入库半个文件，而它在界面上看着和完整的一条一模一样。
void TstWeChatAdapter::intermediateFilesAreNotProducts()
{
    QTemporaryDir runtime;
    QTemporaryDir staging;
    QVERIFY(runtime.isValid() && staging.isValid());

    WeChatAdapter adapter(QString(), runtime.path(), staging.path());
    adapter.setScanInterval(kScanIntervalMs);
    QSignalSpy spy(&adapter, &WeChatAdapter::artifactReady);

    QVERIFY(!writeIntermediate(staging.path(), QStringLiteral("abcdef.part")).isEmpty());
    QVERIFY(!writeIntermediate(staging.path(), QStringLiteral("1761724800~张三~标题.mp4.tmp"))
                 .isEmpty());
    // 封面图也不该入库：它是另一类资源，不是用户要的那条视频。
    QVERIFY(!writeIntermediate(staging.path(), QStringLiteral("1761724800~张三~标题.jpg")).isEmpty());

    // 等够几轮扫描：这几轮里一个都不该报出来。
    QVERIFY(!spy.wait(300));
    QCOMPARE(spy.count(), 0);

    // 改名成 .mp4 之后（上游就是这么收尾的）才算产物。
    QVERIFY(QFile::rename(QDir(staging.path()).filePath(QStringLiteral("1761724800~张三~标题.mp4.tmp")),
                          QDir(staging.path()).filePath(QStringLiteral("1761724800~张三~标题.mp4"))));
    QVERIFY2(spy.wait(5'000), "改名成 .mp4 之后适配器还是没报出来");
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).value<ProxyArtifact>().entry.title, QStringLiteral("标题"));
}

void TstWeChatAdapter::aProductIsReportedOnlyOnce()
{
    QTemporaryDir runtime;
    QTemporaryDir staging;
    QVERIFY(runtime.isValid() && staging.isValid());

    WeChatAdapter adapter(QString(), runtime.path(), staging.path());
    adapter.setScanInterval(kScanIntervalMs);
    QSignalSpy spy(&adapter, &WeChatAdapter::artifactReady);

    QVERIFY(!writeProduct(staging.path(), QStringLiteral("1761724800~张三~标题.mp4"), "payload")
                 .isEmpty());
    QVERIFY(spy.wait(5'000));

    // 再扫几轮：入库失败时文件会留在临时区，那也不该被反复报（界面上会刷出一串失败）。
    adapter.scanStagingDirectory();
    adapter.scanStagingDirectory();
    QTest::qWait(150);
    QCOMPARE(spy.count(), 1);
}

// OctoGrab 上次没退干净、产物没来得及入库：这一次起来要把它收进来。
void TstWeChatAdapter::productsLeftOverFromLastRunArePickedUp()
{
    QTemporaryDir runtime;
    QTemporaryDir staging;
    QVERIFY(runtime.isValid() && staging.isValid());
    QVERIFY(!writeProduct(staging.path(), QStringLiteral("1761724800~李四~上次留下的.mp4"), "leftover")
                 .isEmpty());

    WeChatAdapter adapter(QString(), runtime.path(), staging.path());
    adapter.setScanInterval(kScanIntervalMs);
    QSignalSpy spy(&adapter, &WeChatAdapter::artifactReady);

    QVERIFY2(spy.wait(5'000), "构造时就在临时区里的产物没被收进来");
    QCOMPARE(spy.at(0).at(0).value<ProxyArtifact>().entry.author, QStringLiteral("李四"));
}

void TstWeChatAdapter::audioProductsAreReportedAsAudio()
{
    QTemporaryDir runtime;
    QTemporaryDir staging;
    QVERIFY(runtime.isValid() && staging.isValid());

    WeChatAdapter adapter(QString(), runtime.path(), staging.path());
    adapter.setScanInterval(kScanIntervalMs);
    QSignalSpy spy(&adapter, &WeChatAdapter::artifactReady);

    QVERIFY(!writeProduct(staging.path(), QStringLiteral("1761724800~张三~一段声音.mp3"), "audio")
                 .isEmpty());
    QVERIFY(spy.wait(5'000));
    QCOMPARE(spy.at(0).at(0).value<ProxyArtifact>().entry.mediaType, MediaType::Audio);
}

// 可执行文件不在（供给还没装、或用户指错了路径）：一句可读的话，且不起进程。
// 起一个空程序名只会得到一句看不懂的 Qt 错误。
void TstWeChatAdapter::missingExecutableFailsWithoutStartingAProcess()
{
    QTemporaryDir runtime;
    QTemporaryDir staging;
    QVERIFY(runtime.isValid() && staging.isValid());

    WeChatAdapter adapter(QString(), runtime.path(), staging.path());
    QSignalSpy spy(&adapter, &WeChatAdapter::stateChanged);

    adapter.start();
    QCOMPARE(adapter.state(), ProxyState::Failed);
    QVERIFY(!adapter.detail().isEmpty());
    QVERIFY(!adapter.ownsProxyProcess());
    QCOMPARE(spy.count(), 1);

    // 指向一个不存在的文件也是一样的待遇。
    adapter.setExecutablePath(QStringLiteral("C:/definitely/not/here/wx_video_download.exe"));
    adapter.start();
    QCOMPARE(adapter.state(), ProxyState::Failed);
}

void TstWeChatAdapter::stoppingWhenNothingRunsIsNotAnError()
{
    QTemporaryDir runtime;
    QTemporaryDir staging;
    QVERIFY(runtime.isValid() && staging.isValid());

    WeChatAdapter adapter(QString(), runtime.path(), staging.path());
    QCOMPARE(adapter.state(), ProxyState::Stopped);

    // 没在跑就点停止（界面上那颗按钮本该禁掉，但服务层不能假设界面判对了）：不报错、不改状态。
    QSignalSpy spy(&adapter, &WeChatAdapter::stateChanged);
    adapter.stop();
    QCOMPARE(adapter.state(), ProxyState::Stopped);
    QCOMPARE(spy.count(), 0);
}

void TstWeChatAdapter::restoresProxyAcrossRestarts()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
#ifndef Q_OS_WIN
    QSKIP("Windows DPAPI is required");
#endif
    QSettings system(temp.filePath("fake-system.ini"), QSettings::IniFormat);
    const auto path = temp.filePath("backup.ini");
    const auto address = QStringLiteral("127.0.0.1:%1").arg(wechat::kProxyPort);
    system.setValue("ProxyEnable", 0);
    system.setValue("ProxyServer", "old:8080");
    {
        QSettings backup(path, QSettings::IniFormat);
        QVERIFY(wechat::saveProxyBackup(system, backup));
        system.setValue("ProxyEnable", 1);
        system.setValue("ProxyServer", address);
        QVERIFY(!wechat::saveProxyBackup(system, backup));
    }
    QSettings restarted(path, QSettings::IniFormat);
    QVERIFY(wechat::restoreProxyBackup(system, restarted));
    QCOMPARE(system.value("ProxyEnable").toInt(), 0);
    QCOMPARE(system.value("ProxyServer").toString(), QStringLiteral("old:8080"));
    QVERIFY(restarted.allKeys().isEmpty());

    QVERIFY(wechat::saveProxyBackup(system, restarted));
    system.setValue("ProxyServer", "other:8081");
    QVERIFY(wechat::restoreProxyBackup(system, restarted));
    QCOMPARE(system.value("ProxyServer").toString(), QStringLiteral("other:8081"));

    system.clear();
    QVERIFY(wechat::saveProxyBackup(system, restarted));
    system.setValue("ProxyServer", address);
    system.setValue("ProxyEnable", 1);
    QVERIFY(wechat::restoreProxyBackup(system, restarted));
    QVERIFY(system.allKeys().isEmpty());

    // 解密失败时不触碰系统值，保留备份供重试。
    QVERIFY(wechat::saveProxyBackup(system, restarted));
    const auto backupKey = restarted.allKeys().first();
    restarted.setValue(backupKey, QByteArray("corrupt"));
    system.setValue("ProxyServer", address);
    system.setValue("ProxyEnable", 1);
    QVERIFY(!wechat::restoreProxyBackup(system, restarted));
    QCOMPARE(system.value("ProxyEnable").toInt(), 1);
    QCOMPARE(system.value("ProxyServer").toString(), address);
    QVERIFY(restarted.contains(backupKey));
    restarted.clear();

    // 没有备份时，启动检查不改代理。明确停止已接管的代理时才关闭它。
    system.setValue("ProxyServer", address);
    system.setValue("ProxyEnable", 1);
    QVERIFY(wechat::restoreProxyBackup(system, restarted));
    QCOMPARE(system.value("ProxyEnable").toInt(), 1);
    QVERIFY(wechat::restoreProxyBackup(system, restarted, true));
    QCOMPARE(system.value("ProxyEnable").toInt(), 0);
    system.setValue("ProxyServer", "other:8081");
    system.setValue("ProxyEnable", 1);
    QVERIFY(wechat::restoreProxyBackup(system, restarted, true));
    QCOMPARE(system.value("ProxyEnable").toInt(), 1);
    QCOMPARE(system.value("ProxyServer").toString(), QStringLiteral("other:8081"));
}

QTEST_GUILESS_MAIN(TstWeChatAdapter)
#include "tst_wechatadapter.moc"
