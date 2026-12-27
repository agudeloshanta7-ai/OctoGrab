#include <QQuickStyle>
#include <QtQml/qqml.h>
#include <QtQuickTest>
#include <core/douyinoutput.h>

#include "../src/app/fontsetup.h"
#include "../src/app/entrylistmodel.h"

// 使用正式列表模型，任务只在内存里生成，不启动真实会话或读写媒体库。
class QueueFixture : public octograb::EntryListModel
{
    Q_OBJECT
public:
    Q_INVOKABLE void showAll() { setCategory(Category::All); }
    Q_INVOKABLE void loginExpired()
    {
        using namespace octograb;
        MediaEntry entry;
        entry.platform = "douyin";
        entry.contentId = "123";
        entry.sourceUrl = QUrl("https://www.douyin.com/video/123");
        sync({RoutedEntry{entry, {{BackendId::DouyinDownloader}}}}, {});
        DownloadRequest request{entry, BackendId::DouyinDownloader};
        request.options.emplace().backend = BackendId::DouyinDownloader;
        markQueuedFor({request});
        applyFailure(douyin::downloadFailure(u"登录态失效", entry));
        setCategory(Category::Queue);
    }
    Q_INVOKABLE void retryWait(int seconds)
    {
        octograb::TaskOptions options;
        options.created = QDateTime::currentDateTime();
        options.retries = 1;
        options.retryAtMs = 1234567890123;
        applyRetry("YouTube", "0", seconds, options, "网络中断。");
    }

    Q_INVOKABLE void dispatchNext()
    {
        applyStarted("YouTube", "4", {octograb::BackendId::YtDlp, true});
    }

    // v0.6 票 04：切到「按作者」+ 纯 ID 模板，预计路径变成「作者段\ID」，便于断言目录段组装。
    Q_INVOKABLE void predictAuthorDirectory()
    {
        setNamingContext(QStringLiteral("{id}"), octograb::DirectoryRule::Author);
    }

    Q_INVOKABLE void populate(int count)
    {
        using namespace octograb;
        QList<RoutedEntry> rows;
        QList<DownloadRequest> requests;
        for (int i = 0; i < count; ++i) {
            MediaEntry entry;
            entry.platform = "YouTube";
            entry.contentId = QString::number(i);
            entry.sourceUrl = QUrl(QStringLiteral("https://example.test/watch?v=%1").arg(i));
            entry.title = QStringLiteral("第 %1 集 · 城市与自然 ").arg(i + 1).repeated(12);
            entry.author = "纪录片工作室";
            entry.resolutionHeight = 1080;
            entry.durationSeconds = 601;
            QList<Provenance> routes{{BackendId::YtDlp, true}};
            if (i == 3)
                routes.append({BackendId::Dtk, false});
            rows.append(RoutedEntry{entry, routes});
            requests.append(DownloadRequest{entry});
            requests.last().backend = BackendId::YtDlp;
            requests.last().options = TaskOptions{{}, {ContainerFormat::Mp4}, false,
                                                  QDateTime::currentDateTime()};
        }
        setSelectionEnabled(false);
        setPauseCapableBackends({BackendId::YtDlp});
        sync(rows, {});
        markQueuedFor(requests, {ContainerFormat::Mp4});
        applyStarted("YouTube", "0", {BackendId::YtDlp, true});
        applyProgress({"YouTube", "0", 42, 100, 2097152., 64});
        applyConversionProgress("YouTube", "1", 35);
        applyStarted("YouTube", "2", {BackendId::YtDlp, true});
        applyProgress({"YouTube", "2", 24, 100});
        applyPaused("YouTube", "2");
        applyFailure({"YouTube", "3", "请登录后重试。 Cookie: sid=secret"});
        setCategory(Category::Queue);
    }
};

// 样张页与断言页都从这里进。源码目录由 CMake 经 QUICK_TEST_SOURCE_DIR 传进来，跑测试时不依赖当前工作目录。
class VisualFoundationSetup : public QObject
{
    Q_OBJECT

public slots:
    // 与 src/app/main.cpp 同一基线，两件事都必须在 QML 引擎之前：
    // 不显式钉 Basic，样张里 ScrollView 这类没覆写的控件会走平台默认 style，看起来像"我们的控件坏了"；
    // 不给应用默认字体带上多族列表，继承字体的控件中文就掉 SimSun，样张与断言都验不到真应用的样子。
    void applicationAvailable()
    {
        QQuickStyle::setStyle(QStringLiteral("Basic"));
        octograb::applyUiFont();
        qmlRegisterType<QueueFixture>("OctoGrab.Tests", 1, 0, "QueueFixture");
    }
};

QUICK_TEST_MAIN_WITH_SETUP(tst_visualfoundation, VisualFoundationSetup)

#include "tst_visualfoundation.moc"
