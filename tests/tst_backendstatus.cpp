#include <QSignalSpy>
#include <QVariantMap>

#include <QtTest>

#include <core/backendid.h>
#include <core/douyinenvironment.h>
#include <core/provisioning.h>

#include "backendstatusmodel.h"

using namespace octograb;

namespace {

BackendSupply makeSupply(BackendId backend,
                         SupplyState state,
                         const QString &installed,
                         const QString &latest = QString(),
                         const QString &executable = QString())
{
    BackendSupply supply;
    supply.backend = backend;
    supply.state = state;
    supply.installedVersion = installed;
    supply.latestVersion = latest;
    supply.executablePath = executable;
    return supply;
}

// 调用方必须把卡片列表存在具名变量上再传进来：这里返回的是列表里元素的指针，
// 拿 buildBackendCards(...) 的临时返回值直接调它，出表达式那一刻指针就悬空了
// （RelWithDebInfo 下不响，跑到后面某一条才崩，查起来毫无头绪）。
const BackendCard *cardFor(const QList<BackendCard> &cards, BackendId backend)
{
    for (const BackendCard &card : cards) {
        if (card.backend == backend)
            return &card;
    }
    return nullptr;
}

// 一份"什么都齐了"的 douyin 报告。检测本身在 tst_douyinenvironment 里测，
// 这里只测它压成卡片之后界面拿到的是什么。
DouyinEnvironment completeDouyinEnvironment()
{
    DouyinEnvironment environment;
    environment.directory = QStringLiteral("D:/tools/douyin-downloader");
    environment.summary = QStringLiteral("已登录，cookie 更新于 2026-10-28 21:00。");
    environment.upstreamVersion = QStringLiteral("2.0.0");
    environment.pythonExecutable = environment.directory
                                   + QStringLiteral("/.venv/Scripts/python.exe");
    environment.cookiePresent = true;
    environment.canStartCookieLogin = true;
    environment.checks = {
        EnvironmentCheck{checks::kEntryPoint, QStringLiteral("run.py"), CheckState::Ok,
                         QStringLiteral("上游的入口脚本在")},
        EnvironmentCheck{checks::kLogin, QStringLiteral("登录态"), CheckState::Ok,
                         QStringLiteral("cookie 更新于 2026-10-28 21:00")},
    };
    return environment;
}

} // namespace

class TstBackendStatus : public QObject
{
    Q_OBJECT

private slots:
    void cardsComeInAFixedOrder();
    void managedCopyInUseTakesVersionAndStateFromSupply();
    void ffmpegRowRidesOnTheYtDlpCardOnlyWhereItMatters();
    void overridePathInUseReportsAvailabilityNotSupplyState();
    void managedDownloadIsVisibleEvenWhenAnOverrideIsInUse();
    void missingManagedCopyOffersInstall();
    void updateAvailableNamesTheVersionItWouldMoveTo();
    void failedSupplyPutsTheReasonOnTheCard();
    void failedUpdateOnAUsableCopySaysAvailableWithAWarning();
    void douyinCardCarriesChecksCommandsAndLoginEntry();
    void douyinCardWithoutDirectorySaysUnconfiguredAndListsNothing();
    void douyinCardWithMissingItemsIsNotReportedAsReady();
    void loginRowOnlyAppearsWhereThereIsALoginState();
    void weChatCardOffersToStartTheProxyOnceItIsInstalled();
    void weChatCardShowsARunningProxyAndOnlyOffersToStop();
    void weChatCardWithoutAManagedCopyOffersNoProxyControls();
    void weChatCardIsBusyWhileTheProxyIsStarting();
    void supplyFailureOutranksTheProxySentence();
    void proxyRowOnlyAppearsOnTheWeChatCard();
    void tierHintAppearsOnWeChatAndDtkCards();
    void modelSyncOnlyReportsTheRowsThatChanged();
    void modelTranslatesRowToBackendId();
    void dtkCardCarriesAddressKeyAndTestControls();
    void dtkCardStateFollowsTheConnectionTest();
    void dtkConfigSectionOnlyAppearsOnTheDtkCard();
};

// 四张卡的排列不该随输入顺序抖：通用后端兜所有平台，排最上面；自托管的 dtk 排最后（票 23）。
void TstBackendStatus::cardsComeInAFixedOrder()
{
    const QList<BackendCard> cards =
        buildBackendCards({}, DouyinEnvironment{}, QString(), QString(), false);

    QCOMPARE(cards.size(), 4);
    QCOMPARE(cards.at(0).backend, BackendId::YtDlp);
    QCOMPARE(cards.at(1).backend, BackendId::DouyinDownloader);
    QCOMPARE(cards.at(2).backend, BackendId::WxChannelsDownload);
    QCOMPARE(cards.at(3).backend, BackendId::Dtk);
    // 后端名就是上游项目名（GLOSSARY.md），不是我们自己起的显示名。
    QCOMPARE(cards.at(0).backendName, QStringLiteral("yt-dlp"));
    QCOMPARE(cards.at(1).backendName, QStringLiteral("douyin-downloader"));
    QCOMPARE(cards.at(2).backendName, QStringLiteral("wx_channels_download"));
    QCOMPARE(cards.at(3).backendName, QStringLiteral("dtk"));
}

void TstBackendStatus::managedCopyInUseTakesVersionAndStateFromSupply()
{
    const QString managed = QStringLiteral("C:/Users/x/AppData/Local/OctoGrab/backends/yt-dlp/"
                                           "yt-dlp.exe");
    const QList<BackendSupply> supplies{
        makeSupply(BackendId::YtDlp, SupplyState::Ready, QStringLiteral("2026.10.26"), QString(),
                   managed),
    };

    // 探针问出来的值与清单不一致时（清单被补写过、或文件被换过），托管副本在用以清单为准：
    // 升级比较用的就是清单，显示另一个值会让"有新版本 x"读成"新版本就是我现在这版"。
    const QList<BackendCard> cards1 = buildBackendCards(supplies, DouyinEnvironment{}, managed,
                                                        QStringLiteral("9.9.9"), true);
    const BackendCard *card = cardFor(cards1, BackendId::YtDlp);
    QVERIFY(card);
    QCOMPARE(card->stateKey, QStringLiteral("ready"));
    QCOMPARE(card->stateTone, QStringLiteral("success"));
    QCOMPARE(card->versionText, QStringLiteral("2026.10.26"));
    QCOMPARE(card->pathText, managed);
    // 已经装好且没有新版本：不该再给一颗「下载」按钮。
    QVERIFY(!card->canInstall);
    QVERIFY(!card->canUpdate);
}

// 生效的是用户覆盖或 PATH 上那一份时，托管副本的状态与"现在能不能用"无关：
// 卡上说可用，但版本要来自问它 --version 的结果，不是托管清单。
void TstBackendStatus::overridePathInUseReportsAvailabilityNotSupplyState()
{
    const QString managed = QStringLiteral("C:/managed/yt-dlp.exe");
    const QString overridePath = QStringLiteral("C:/Users/x/.local/bin/yt-dlp.exe");
    const QList<BackendSupply> supplies{
        makeSupply(BackendId::YtDlp, SupplyState::NotInstalled, QString(), QString(), QString()),
    };

    const QList<BackendCard> cards2 = buildBackendCards(supplies, DouyinEnvironment{}, overridePath,
                                  QStringLiteral("2026.10.21"), true);
    const BackendCard *card = cardFor(cards2, BackendId::YtDlp);
    QVERIFY(card);
    QCOMPARE(card->stateKey, QStringLiteral("ready"));
    QCOMPARE(card->versionText, QStringLiteral("2026.10.21"));
    QCOMPARE(card->pathText, overridePath);
    // 托管副本还没装，所以「下载」仍然给：装一份才有升级检查可比。
    QVERIFY(card->canInstall);
    QVERIFY(!card->canUpdate);

    // 同一个覆盖路径、但那个文件不在：说未找到，不说可用。
    const QList<BackendCard> cards3 = buildBackendCards(supplies, DouyinEnvironment{}, overridePath, QString(), false);
    const BackendCard *missing = cardFor(cards3, BackendId::YtDlp);
    QVERIFY(missing);
    QCOMPARE(missing->stateKey, QStringLiteral("missing"));
    QCOMPARE(missing->stateTone, QStringLiteral("severe"));
    QVERIFY(missing->versionText.isEmpty());
}

// 用户点了「下载」之后卡上必须看得见它在下载：生效路径是覆盖值时，
// 托管副本的进度若被"可用"盖住，那一下点击就像没点上。
void TstBackendStatus::managedDownloadIsVisibleEvenWhenAnOverrideIsInUse()
{
    const QString overridePath = QStringLiteral("C:/Users/x/.local/bin/yt-dlp.exe");
    BackendSupply supply =
        makeSupply(BackendId::YtDlp, SupplyState::Downloading, QString());
    supply.percent = 42;
    const QList<BackendSupply> supplies{supply};

    const QList<BackendCard> cards = buildBackendCards(supplies, DouyinEnvironment{},
                                                       overridePath, QStringLiteral("2026.10.21"),
                                                       true);
    const BackendCard *card = cardFor(cards, BackendId::YtDlp);
    QVERIFY(card);
    QCOMPARE(card->stateKey, QStringLiteral("downloading"));
    QCOMPARE(card->percent, 42);
    QVERIFY(card->busy);
    // 下载期间不给第二颗「下载」按钮。
    QVERIFY(!card->canInstall);
    // 版本与路径仍然说的是正在用的那一份，不是还没装好的托管副本。
    QCOMPARE(card->versionText, QStringLiteral("2026.10.21"));
    QCOMPARE(card->pathText, overridePath);
}

void TstBackendStatus::missingManagedCopyOffersInstall()
{
    const QList<BackendSupply> supplies{
        makeSupply(BackendId::WxChannelsDownload, SupplyState::NotInstalled, QString()),
    };

    const QList<BackendCard> cards4 = buildBackendCards(supplies, DouyinEnvironment{}, QString(), QString(), false);
    const BackendCard *card = cardFor(cards4, BackendId::WxChannelsDownload);
    QVERIFY(card);
    QCOMPARE(card->stateKey, QStringLiteral("missing"));
    QVERIFY(card->canInstall);
    QVERIFY(!card->canUpdate);
}

// "有新版本"不说清是哪一版，用户没法判断值不值得点。
void TstBackendStatus::updateAvailableNamesTheVersionItWouldMoveTo()
{
    const QString managed = QStringLiteral("C:/managed/yt-dlp.exe");
    const QList<BackendSupply> supplies{
        makeSupply(BackendId::YtDlp, SupplyState::UpdateAvailable, QStringLiteral("2026.10.21"),
                   QStringLiteral("2026.10.26"), managed),
    };

    const QList<BackendCard> cards5 = buildBackendCards(supplies, DouyinEnvironment{}, managed,
                                  QStringLiteral("2026.10.21"), true);
    const BackendCard *card = cardFor(cards5, BackendId::YtDlp);
    QVERIFY(card);
    QCOMPARE(card->stateKey, QStringLiteral("update"));
    QVERIFY2(card->stateLabel.contains(QStringLiteral("2026.10.26")),
             qPrintable(card->stateLabel));
    // 版本行显示的仍是已装的那一版：卡上同时出现两个版本号会分不清哪个在用。
    QCOMPARE(card->versionText, QStringLiteral("2026.10.21"));
    QVERIFY(card->canUpdate);
    QVERIFY(!card->canInstall);
}

void TstBackendStatus::failedSupplyPutsTheReasonOnTheCard()
{
    const QList<BackendSupply> supplyList{
        [&] {
            BackendSupply supply =
                makeSupply(BackendId::YtDlp, SupplyState::Failed, QString());
            supply.detail = QStringLiteral("没能从上游取到 yt-dlp。检查网络之后再试一次。");
            return supply;
        }(),
    };

    const QList<BackendCard> cards6 = buildBackendCards(supplyList, DouyinEnvironment{}, QString(), QString(), false);
    const BackendCard *card = cardFor(cards6, BackendId::YtDlp);
    QVERIFY(card);
    QCOMPARE(card->stateKey, QStringLiteral("failed"));
    QCOMPARE(card->stateTone, QStringLiteral("danger"));
    QCOMPARE(card->detailText, supplyList.first().detail);
    // 失败了要能再试一次。
    QVERIFY(card->canInstall);

    // 同一个失败、但生效的是 PATH 上那份能用的副本：芯片说"可用"是真的，
    // 那句失败原因仍然得是警告色，两件事同时为真，靠 detailWarning 分开表达。
    const QList<BackendCard> withOverride =
        buildBackendCards(supplyList, DouyinEnvironment{},
                          QStringLiteral("C:/Users/x/.local/bin/yt-dlp.exe"),
                          QStringLiteral("2026.10.21"), true);
    const BackendCard *usable = cardFor(withOverride, BackendId::YtDlp);
    QVERIFY(usable);
    QCOMPARE(usable->stateKey, QStringLiteral("ready"));
    QVERIFY(usable->detailIsWarning);
    QCOMPARE(usable->detailText, supplyList.first().detail);
}

// 更新失败不等于后端死了：磁盘上那份旧副本还在干活（微信卡上「启动代理」都还亮着），
// 芯片说"不可用"是谎话。yt-dlp 卡非托管分支早就写明原则：芯片说"可用"是真的，
// 那句失败原因转警告色也是真的——托管分支与微信卡照齐（票 11）。
void TstBackendStatus::failedUpdateOnAUsableCopySaysAvailableWithAWarning()
{
    const QString detail = QStringLiteral("没能从上游取到 wx_channels_download。"
                                          "检查网络之后再试一次。");
    BackendSupply wx = makeSupply(BackendId::WxChannelsDownload, SupplyState::Failed,
                                  QStringLiteral("v260907"), QStringLiteral("v261106"),
                                  QStringLiteral("C:/managed/wx_video_download.exe"));
    wx.detail = detail;

    const QList<BackendCard> cards = buildBackendCards({wx}, DouyinEnvironment{}, QString(),
                                                       QString(), false);
    const BackendCard *card = cardFor(cards, BackendId::WxChannelsDownload);
    QVERIFY(card);
    QCOMPARE(card->stateKey, QStringLiteral("ready"));
    QCOMPARE(card->stateTone, QStringLiteral("success"));
    QVERIFY(card->detailIsWarning);
    QCOMPARE(card->detailText, detail);
    // 旧副本还能用：起停那一行照摆，主按钮是再试一次更新，不是重头「下载」。
    QCOMPARE(card->proxyKey, QStringLiteral("stopped"));
    QVERIFY(card->canStartProxy);
    QVERIFY(card->canUpdate);
    QVERIFY(!card->canInstall);
    QCOMPARE(card->versionText, QStringLiteral("v260907"));

    // 同一个失败、但托管副本不在磁盘上：那时"不可用"是真的，「下载」是该做的动作。
    BackendSupply gone = makeSupply(BackendId::WxChannelsDownload, SupplyState::Failed,
                                    QString(), QStringLiteral("v261106"));
    gone.detail = detail;
    const QList<BackendCard> withoutCopy = buildBackendCards({gone}, DouyinEnvironment{},
                                                             QString(), QString(), false);
    const BackendCard *missing = cardFor(withoutCopy, BackendId::WxChannelsDownload);
    QVERIFY(missing);
    QCOMPARE(missing->stateKey, QStringLiteral("failed"));
    QCOMPARE(missing->stateTone, QStringLiteral("danger"));
    QVERIFY(!missing->detailIsWarning);
    QVERIFY(missing->canInstall);
    QVERIFY(!missing->canUpdate);

    // yt-dlp 托管副本在用时同理：更新失败不该把正在干活的那份说成不可用。
    const QString managed = QStringLiteral("C:/managed/yt-dlp.exe");
    BackendSupply ytdlp = makeSupply(BackendId::YtDlp, SupplyState::Failed,
                                     QStringLiteral("2026.10.21"), QStringLiteral("2026.10.26"),
                                     managed);
    ytdlp.detail = QStringLiteral("没能从上游取到 yt-dlp。检查网络之后再试一次。");
    const QList<BackendCard> ytdlpCards = buildBackendCards({ytdlp}, DouyinEnvironment{}, managed,
                                                            QStringLiteral("2026.10.21"), true);
    const BackendCard *ytdlpCard = cardFor(ytdlpCards, BackendId::YtDlp);
    QVERIFY(ytdlpCard);
    QCOMPARE(ytdlpCard->stateKey, QStringLiteral("ready"));
    QVERIFY(ytdlpCard->detailIsWarning);
    QVERIFY(ytdlpCard->canUpdate);
    QVERIFY(!ytdlpCard->canInstall);
}

void TstBackendStatus::douyinCardCarriesChecksCommandsAndLoginEntry()
{
    DouyinEnvironment environment = completeDouyinEnvironment();
    // 报告的两半要一起造：missing 驱动命令表，checks 驱动逐项显示，
    // applyProbeResult 在真实流程里同时写这两处，测试数据也得保持一致。
    environment.missing.chromium = true;
    environment.checks.append(EnvironmentCheck{checks::kBrowserFallback,
                                               QStringLiteral("浏览器兜底"),
                                               CheckState::Missing,
                                               QStringLiteral("playwright 的 chromium 还没下载")});
    environment.setupCommands = {QStringLiteral("cd /d \"D:/tools/douyin-downloader\""),
                                 QStringLiteral("uv run playwright install chromium")};

    const QList<BackendCard> cards7 = buildBackendCards({}, environment, QString(), QString(), false);
    const BackendCard *card = cardFor(cards7, BackendId::DouyinDownloader);
    QVERIFY(card);
    QCOMPARE(card->versionText, QStringLiteral("2.0.0"));
    QCOMPARE(card->pathText, environment.directory);
    QVERIFY(card->routeHint.contains(QStringLiteral("单条视频下载")));
    QVERIFY(card->routeHint.contains(QStringLiteral("作者主页批量下载")));
    QVERIFY(card->routeHint.contains(QStringLiteral("登录")));
    QVERIFY(card->routeHint.contains(QStringLiteral("浏览器")));
    // 登录态在卡上有自己的一行，逐项列表里不再重复一条同样的结论。
    QCOMPARE(card->checks.size(), 2);
    QCOMPARE(card->setupCommands.size(), 2);
    QCOMPARE(card->loginKey, QStringLiteral("ok"));
    QCOMPARE(card->loginLabel, QStringLiteral("已登录"));
    QVERIFY(card->canLogin);
    QVERIFY(card->canBrowse);
    // 有缺失项（chromium）就不能说可用——"可用"会被读成"现在就能下"。
    QCOMPARE(card->stateKey, QStringLiteral("incomplete"));
    QCOMPARE(card->stateTone, QStringLiteral("severe"));
    // 自备目录不由 OctoGrab 拉取，所以不给下载与更新按钮（ADR-0003）。
    QVERIFY(!card->canInstall);
    QVERIFY(!card->canUpdate);

    const QVariantMap firstCheck = card->checks.first().toMap();
    QCOMPARE(firstCheck.value(QStringLiteral("item")).toString(), QStringLiteral("run.py"));
    QCOMPARE(firstCheck.value(QStringLiteral("state")).toString(), QStringLiteral("ok"));
}

void TstBackendStatus::douyinCardWithoutDirectorySaysUnconfiguredAndListsNothing()
{
    DouyinEnvironment environment;
    environment.summary =
        QStringLiteral("还没指向 douyin-downloader 目录。在下面选一个它的仓库根目录。");

    const QList<BackendCard> cards8 = buildBackendCards({}, environment, QString(), QString(), false);
    const BackendCard *card = cardFor(cards8, BackendId::DouyinDownloader);
    QVERIFY(card);
    QCOMPARE(card->stateKey, QStringLiteral("missing"));
    QCOMPARE(card->stateLabel, QStringLiteral("未配置"));
    QVERIFY(card->checks.isEmpty());
    QVERIFY(card->setupCommands.isEmpty());
    // 目录都没配，登录入口不该亮：点了只能得到一句报错。
    QVERIFY(!card->canLogin);
    // 但"选目录"要能点，那正是这一步要做的事。
    QVERIFY(card->canBrowse);
    QVERIFY(!card->canRecheck);
    // 登录态整行不出现，不摆一行"登录态：无"。
    QCOMPARE(card->loginKey, QStringLiteral("none"));
}

void TstBackendStatus::douyinCardWithMissingItemsIsNotReportedAsReady()
{
    DouyinEnvironment environment = completeDouyinEnvironment();
    environment.checks.append(EnvironmentCheck{checks::kDependencies, QStringLiteral("依赖"),
                                               CheckState::Missing,
                                               QStringLiteral("缺 aiohttp、pyyaml")});

    const QList<BackendCard> cards9 = buildBackendCards({}, environment, QString(), QString(), false);
    const BackendCard *card = cardFor(cards9, BackendId::DouyinDownloader);
    QVERIFY(card);
    QCOMPARE(card->stateKey, QStringLiteral("incomplete"));

    // 探针还在跑时不许先说"有缺失项"：那半秒里结论还没到。
    DouyinEnvironment pending = completeDouyinEnvironment();
    pending.probePending = true;
    const QList<BackendCard> cards10 = buildBackendCards({}, pending, QString(), QString(), false);
    const BackendCard *waiting = cardFor(cards10, BackendId::DouyinDownloader);
    QVERIFY(waiting);
    QCOMPARE(waiting->stateKey, QStringLiteral("checking"));
    QVERIFY(waiting->busy);
}

void TstBackendStatus::loginRowOnlyAppearsWhereThereIsALoginState()
{
    DouyinEnvironment environment = completeDouyinEnvironment();
    const QList<BackendCard> cards =
        buildBackendCards({makeSupply(BackendId::YtDlp, SupplyState::Ready,
                                      QStringLiteral("2026.10.26"), QString(),
                                      QStringLiteral("C:/managed/yt-dlp.exe")),
                           makeSupply(BackendId::WxChannelsDownload, SupplyState::Ready,
                                      QStringLiteral("v260907"), QString(),
                                      QStringLiteral("C:/managed/wx.exe"))},
                          environment,
                          QStringLiteral("C:/managed/yt-dlp.exe"),
                          QStringLiteral("2026.10.26"),
                          true);

    // v0.1 不给 yt-dlp 与微信后端存凭证：摆一行"登录态：无"是在暗示这里有个不存在的开关。
    QCOMPARE(cardFor(cards, BackendId::YtDlp)->loginKey, QStringLiteral("none"));
    QCOMPARE(cardFor(cards, BackendId::WxChannelsDownload)->loginKey, QStringLiteral("none"));
    QCOMPARE(cardFor(cards, BackendId::DouyinDownloader)->loginKey, QStringLiteral("ok"));
}

// 供给（可执行文件装好了）与使用（代理在不在跑）是两件事，卡上各占一处。
// 「已停止」用 severe 而不是 muted 是契约写死的（ui.md 屏幕骨架 7）。
void TstBackendStatus::weChatCardOffersToStartTheProxyOnceItIsInstalled()
{
    const QList<BackendSupply> supplies{
        makeSupply(BackendId::WxChannelsDownload, SupplyState::Ready, QStringLiteral("v260907"),
                   QString(), QStringLiteral("C:/managed/wx_video_download.exe")),
    };

    const QList<BackendCard> cards11 = buildBackendCards(supplies, DouyinEnvironment{}, QString(),
                                                        QString(), false);
    const BackendCard *card = cardFor(cards11, BackendId::WxChannelsDownload);
    QVERIFY(card);
    QCOMPARE(card->stateKey, QStringLiteral("ready"));
    QCOMPARE(card->versionText, QStringLiteral("v260907"));
    QCOMPARE(card->proxyKey, QStringLiteral("stopped"));
    QCOMPARE(card->proxyLabel, QStringLiteral("已停止"));
    QCOMPARE(card->proxyTone, QStringLiteral("severe"));
    QVERIFY(card->canStartProxy);
    QVERIFY(!card->canStopProxy);
    QVERIFY(!card->busy);
    // 代理没起就说清"微信里不会出现下载按钮"，别让用户以为卡上写着"可用"就能去点下载。
    QVERIFY(!card->detailText.isEmpty());
}

void TstBackendStatus::weChatCardShowsARunningProxyAndOnlyOffersToStop()
{
    const QList<BackendSupply> supplies{
        makeSupply(BackendId::WxChannelsDownload, SupplyState::Ready, QStringLiteral("v260907"),
                   QString(), QStringLiteral("C:/managed/wx_video_download.exe")),
    };
    const QString detail = QStringLiteral("代理在跑（127.0.0.1:2023）。在微信里播放并暂停一条视频号内容。");

    const QList<BackendCard> cards =
        buildBackendCards(supplies,
                          DouyinEnvironment{},
                          QString(),
                          QString(),
                          false,
                          WeChatProxyStatus{ProxyState::Running, detail, true});
    const BackendCard *card = cardFor(cards, BackendId::WxChannelsDownload);
    QVERIFY(card);
    QCOMPARE(card->proxyKey, QStringLiteral("running"));
    QCOMPARE(card->proxyLabel, QStringLiteral("运行中"));
    QCOMPARE(card->proxyTone, QStringLiteral("success"));
    QVERIFY(card->canStopProxy);
    // 运行中不给「启动代理」：点了会撞端口，而界面上看不出为什么没反应。
    QVERIFY(!card->canStartProxy);
    QVERIFY(!card->busy);
    // 卡上那句话是适配器翻译好的，模型不自己另编一句。
    QCOMPARE(card->detailText, detail);
    const auto external = buildBackendCards(supplies, {}, {}, {}, false,
                                            WeChatProxyStatus{ProxyState::Running, "外部代理", false});
    const auto *observed = cardFor(external, BackendId::WxChannelsDownload);
    QVERIFY(observed);
    QVERIFY(!observed->canStartProxy);
    QVERIFY(!observed->canStopProxy);
}

// 可执行文件不在时不摆起停那一行：那时该做的是「下载」，摆一颗点了必失败的按钮是给用户挖坑。
void TstBackendStatus::weChatCardWithoutAManagedCopyOffersNoProxyControls()
{
    const QList<BackendSupply> supplies{
        makeSupply(BackendId::WxChannelsDownload, SupplyState::NotInstalled, QString()),
    };

    const QList<BackendCard> cards =
        buildBackendCards(supplies,
                          DouyinEnvironment{},
                          QString(),
                          QString(),
                          false,
                          WeChatProxyStatus{ProxyState::Stopped, QStringLiteral("代理没在跑。")});
    const BackendCard *card = cardFor(cards, BackendId::WxChannelsDownload);
    QVERIFY(card);
    QCOMPARE(card->stateKey, QStringLiteral("missing"));
    QCOMPARE(card->proxyKey, QStringLiteral("none"));
    QVERIFY(!card->canStartProxy);
    QVERIFY(!card->canStopProxy);
    QVERIFY(card->canInstall);
}

void TstBackendStatus::weChatCardIsBusyWhileTheProxyIsStarting()
{
    const QList<BackendSupply> supplies{
        makeSupply(BackendId::WxChannelsDownload, SupplyState::Ready, QStringLiteral("v260907"),
                   QString(), QStringLiteral("C:/managed/wx_video_download.exe")),
    };

    const QList<BackendCard> cards =
        buildBackendCards(supplies,
                          DouyinEnvironment{},
                          QString(),
                          QString(),
                          false,
                          WeChatProxyStatus{ProxyState::Starting, QStringLiteral("正在启动代理…")});
    const BackendCard *card = cardFor(cards, BackendId::WxChannelsDownload);
    QVERIFY(card);
    QCOMPARE(card->proxyKey, QStringLiteral("starting"));
    QCOMPARE(card->proxyTone, QStringLiteral("accent"));
    // 起代理要几秒（可能还夹着一次 UAC），这几秒里起停与下载/更新都不该能点。
    QVERIFY(card->busy);
    QVERIFY(!card->canStartProxy);
    QVERIFY(!card->canStopProxy);
}

// 托管副本下载失败时，那句失败原因比"代理没在跑"重要：卡上只放得下一句。
void TstBackendStatus::supplyFailureOutranksTheProxySentence()
{
    BackendSupply supply = makeSupply(BackendId::WxChannelsDownload,
                                      SupplyState::Failed,
                                      QString(),
                                      QString(),
                                      QStringLiteral("C:/managed/wx_video_download.exe"));
    supply.detail = QStringLiteral("下载中断了。再点一次「下载」。");

    const QList<BackendCard> cards =
        buildBackendCards({supply},
                          DouyinEnvironment{},
                          QString(),
                          QString(),
                          false,
                          WeChatProxyStatus{ProxyState::Failed, QStringLiteral("端口被占用了。")});
    const BackendCard *card = cardFor(cards, BackendId::WxChannelsDownload);
    QVERIFY(card);
    QCOMPARE(card->detailText, supply.detail);
    // 供给那句话赢了文案，但代理那一行还是如实说"启动失败"。
    QCOMPARE(card->proxyKey, QStringLiteral("failed"));
    QCOMPARE(card->proxyTone, QStringLiteral("danger"));
    QVERIFY(card->canStartProxy);
}

// 起停那一行只有微信后端有：另外两张卡上摆一行"代理：已停止"是在暗示那里有个不存在的开关。
void TstBackendStatus::proxyRowOnlyAppearsOnTheWeChatCard()
{
    const QList<BackendSupply> supplies{
        makeSupply(BackendId::YtDlp, SupplyState::Ready, QStringLiteral("2026.10.26"), QString(),
                   QStringLiteral("C:/managed/yt-dlp.exe")),
        makeSupply(BackendId::WxChannelsDownload, SupplyState::Ready, QStringLiteral("v260907"),
                   QString(), QStringLiteral("C:/managed/wx_video_download.exe")),
    };

    const QList<BackendCard> cards =
        buildBackendCards(supplies,
                          completeDouyinEnvironment(),
                          QStringLiteral("C:/managed/yt-dlp.exe"),
                          QStringLiteral("2026.10.26"),
                          true,
                          WeChatProxyStatus{ProxyState::Running, QStringLiteral("代理在跑。")});

    QCOMPARE(cardFor(cards, BackendId::YtDlp)->proxyKey, QStringLiteral("none"));
    QCOMPARE(cardFor(cards, BackendId::DouyinDownloader)->proxyKey, QStringLiteral("none"));
    QCOMPARE(cardFor(cards, BackendId::WxChannelsDownload)->proxyKey, QStringLiteral("running"));
}

// spec 故事 14：微信来源的质量在微信内选，OctoGrab 要把这件事说出来，
// 别让人在工具条上找一个不存在的控件。dtk 同理（票 23）：下载端点没有质量参数，
// 档位全灰，卡上要说清。这两句话与托管副本装没装好无关，所以故意用"什么都没装"的输入。
void TstBackendStatus::tierHintAppearsOnWeChatAndDtkCards()
{
    const QList<BackendCard> cards =
        buildBackendCards({}, DouyinEnvironment{}, QString(), QString(), false);

    const QString hint = cardFor(cards, BackendId::WxChannelsDownload)->tierHint;
    QVERIFY2(hint.contains(QStringLiteral("微信")), hint.toUtf8().constData());
    const QString dtkHint = cardFor(cards, BackendId::Dtk)->tierHint;
    QVERIFY2(dtkHint.contains(QStringLiteral("质量参数")), dtkHint.toUtf8().constData());
    // 另外两张卡上没有这一行：那两个后端的档位就在工具条上，写一句"这里没有"是假话。
    QVERIFY(cardFor(cards, BackendId::YtDlp)->tierHint.isEmpty());
    QVERIFY(cardFor(cards, BackendId::DouyinDownloader)->tierHint.isEmpty());

    // 角色接线也要盯一眼：漏一个 case，QML 那边就是一片空白而且不报错。
    BackendStatusModel model;
    model.sync(cards);
    QCOMPARE(model.data(model.index(2, 0), BackendStatusModel::TierHintRole).toString(), hint);
    QCOMPARE(model.data(model.index(3, 0), BackendStatusModel::TierHintRole).toString(), dtkHint);
}

// 下载进度每来一次就重发整个模型的话，卡上的按钮会闪、焦点会丢。
void TstBackendStatus::modelSyncOnlyReportsTheRowsThatChanged()
{
    BackendStatusModel model;
    model.sync(buildBackendCards({}, DouyinEnvironment{}, QString(), QString(), false));
    QCOMPARE(model.rowCount(), 4);

    // QSignalSpy 存不住 QModelIndex 的行列（Qt 只保留 internalPointer），
    // 所以自己记：这里要断言的恰恰是"哪一行变了"。
    QList<int> changedRows;
    QObject::connect(&model,
                     &QAbstractItemModel::dataChanged,
                     [&](const QModelIndex &first, const QModelIndex &last) {
                         for (int row = first.row(); row <= last.row(); ++row)
                             changedRows.append(row);
                     });

    model.sync(buildBackendCards({}, DouyinEnvironment{}, QString(), QString(), false));
    QVERIFY(changedRows.isEmpty());

    const QList<BackendSupply> supplies{
        makeSupply(BackendId::WxChannelsDownload, SupplyState::Downloading, QString(), QString(),
                   QString()),
    };
    model.sync(buildBackendCards(supplies, DouyinEnvironment{}, QString(), QString(), false));
    // 变的是第三张卡（微信后端），不是整表。
    const QList<int> expected{2};
    QCOMPARE(changedRows, expected);
    QCOMPARE(model.data(model.index(2, 0), BackendStatusModel::StateKeyRole).toString(),
             QStringLiteral("downloading"));
}

void TstBackendStatus::modelTranslatesRowToBackendId()
{
    BackendStatusModel model;
    model.sync(buildBackendCards({}, DouyinEnvironment{}, QString(), QString(), false));

    QCOMPARE(model.backendAt(0), std::optional{BackendId::YtDlp});
    QCOMPARE(model.backendAt(1), std::optional{BackendId::DouyinDownloader});
    QCOMPARE(model.backendAt(2), std::optional{BackendId::WxChannelsDownload});
    QCOMPARE(model.backendAt(3), std::optional{BackendId::Dtk});
    // 界面递上来的行号可能已经过期（卡片增减过）：认不出来就是认不出来，不猜。
    QVERIFY(!model.backendAt(4).has_value());
    QVERIFY(!model.backendAt(-1).has_value());
}

// ffmpeg 不是下载后端、不配自己的卡：它缺着时视频档整档不能用，这一行必须在 yt-dlp 卡上
// 说清，并且把安装按钮点亮。生效的是用户自备 yt-dlp 时整行不出现——那份怎么找 ffmpeg
// 是它自己的事。
void TstBackendStatus::ffmpegRowRidesOnTheYtDlpCardOnlyWhereItMatters()
{
    const QString managed = QStringLiteral("C:/managed/yt-dlp/yt-dlp.exe");
    const QList<BackendCard> missing = buildBackendCards(
        {makeSupply(BackendId::YtDlp, SupplyState::Ready, QStringLiteral("2026.10.26"), QString(),
                    managed),
         makeSupply(BackendId::Ffmpeg, SupplyState::NotInstalled, QString())},
        DouyinEnvironment{}, managed, QStringLiteral("2026.10.26"), true, WeChatProxyStatus{});
    const BackendCard *card = cardFor(missing, BackendId::YtDlp);
    QVERIFY(card);
    QCOMPARE(card->checks.size(), 1);
    const QVariantMap row = card->checks.first().toMap();
    QCOMPARE(row.value(QStringLiteral("state")).toString(), QStringLiteral("missing"));
    QVERIFY(row.value(QStringLiteral("detail")).toString().contains(QStringLiteral("合并")));
    // 缺着就要有入口：这颗按钮链到 ffmpeg 的供给（appsession 里那一层）。
    QVERIFY(card->canInstall);

    const QList<BackendCard> there = buildBackendCards(
        {makeSupply(BackendId::YtDlp, SupplyState::Ready, QStringLiteral("2026.10.26"), QString(),
                    managed),
         makeSupply(BackendId::Ffmpeg, SupplyState::Ready, QStringLiteral("9.0.2"), QString(),
                    QStringLiteral("C:/managed/ffmpeg/ffmpeg.exe"))},
        DouyinEnvironment{}, managed, QStringLiteral("2026.10.26"), true, WeChatProxyStatus{});
    const BackendCard *readyCard = cardFor(there, BackendId::YtDlp);
    QVERIFY(readyCard);
    QCOMPARE(readyCard->checks.size(), 1);
    const QVariantMap okRow = readyCard->checks.first().toMap();
    QCOMPARE(okRow.value(QStringLiteral("state")).toString(), QStringLiteral("ok"));
    QCOMPARE(okRow.value(QStringLiteral("detail")).toString(), QStringLiteral("9.0.2"));
    QVERIFY(!readyCard->canInstall);

    // 用户自备的 yt-dlp：整行不出现。
    const QList<BackendCard> overrideInUse = buildBackendCards(
        {makeSupply(BackendId::YtDlp, SupplyState::Ready, QStringLiteral("2026.10.26"), QString(),
                    managed),
         makeSupply(BackendId::Ffmpeg, SupplyState::NotInstalled, QString())},
        DouyinEnvironment{}, QStringLiteral("D:/tools/yt-dlp.exe"), QStringLiteral("2026.10.26"),
        true, WeChatProxyStatus{});
    const BackendCard *overrideCard = cardFor(overrideInUse, BackendId::YtDlp);
    QVERIFY(overrideCard);
    QVERIFY(overrideCard->checks.isEmpty());
}

// dtk 卡（票 23）：自托管服务，卡上只有地址 + API key + 测试连接，没有供给按钮。
void TstBackendStatus::dtkCardCarriesAddressKeyAndTestControls()
{
    DtkCardStatus dtk;
    dtk.address = QStringLiteral("http://127.0.0.1:8000");
    dtk.apiKey = QStringLiteral("secret-key");
    const QList<BackendCard> cards =
        buildBackendCards({}, DouyinEnvironment{}, QString(), QString(), false, WeChatProxyStatus{}, dtk);
    const BackendCard *card = cardFor(cards, BackendId::Dtk);
    QVERIFY(card);
    QCOMPARE(card->configKey, QStringLiteral("dtk"));
    QCOMPARE(card->addressText, QStringLiteral("http://127.0.0.1:8000"));
    QCOMPARE(card->apiKeyText, QStringLiteral("secret-key"));
    QVERIFY(card->canTest);
    // 不托管供给：下载/更新/重新检测/选目录这些按钮一律不亮。
    QVERIFY(!card->canInstall);
    QVERIFY(!card->canUpdate);
    QVERIFY(!card->canRecheck);
    QVERIFY(!card->canBrowse);
    QCOMPARE(card->kindLabel, QStringLiteral("专用后端 · 自托管服务"));

    // 角色接线：漏一个 case，QML 那边就是一片空白而且不报错。
    BackendStatusModel model;
    model.sync(cards);
    const QModelIndex index = model.index(3, 0);
    QCOMPARE(model.data(index, BackendStatusModel::ConfigKeyRole).toString(), QStringLiteral("dtk"));
    QCOMPARE(model.data(index, BackendStatusModel::AddressTextRole).toString(), dtk.address);
    QCOMPARE(model.data(index, BackendStatusModel::ApiKeyTextRole).toString(), dtk.apiKey);
    QCOMPARE(model.data(index, BackendStatusModel::CanTestRole).toBool(), true);
}

// 状态芯片 / 版本行 / 测试结论那行字都跟着最近一次测试连接走。
void TstBackendStatus::dtkCardStateFollowsTheConnectionTest()
{
    const auto cardsFor = [](const QString &testKey, const QString &detail, const QString &version) {
        DtkCardStatus dtk;
        dtk.testKey = testKey;
        dtk.testDetail = detail;
        dtk.version = version;
        return buildBackendCards({}, DouyinEnvironment{}, QString(), QString(), false,
                                 WeChatProxyStatus{}, dtk);
    };

    const QList<BackendCard> untested = cardsFor(QStringLiteral("untested"), QString(), QString());
    const BackendCard *u = cardFor(untested, BackendId::Dtk);
    QCOMPARE(u->stateKey, QStringLiteral("untested"));
    QCOMPARE(u->stateTone, QStringLiteral("muted"));
    QVERIFY(!u->testLabel.isEmpty()); // 未测试也有引导句
    QVERIFY(u->canTest);
    QVERIFY(!u->busy);

    const QList<BackendCard> testing = cardsFor(QStringLiteral("testing"), QStringLiteral("正在测试连接…"), QString());
    const BackendCard *t = cardFor(testing, BackendId::Dtk);
    QVERIFY(t->busy);
    QVERIFY(!t->canTest); // 测试中不许再点

    const QList<BackendCard> ok = cardsFor(QStringLiteral("ok"), QStringLiteral("已连通 · v5.1.11"), QStringLiteral("5.1.11"));
    const BackendCard *o = cardFor(ok, BackendId::Dtk);
    QCOMPARE(o->stateKey, QStringLiteral("ready"));
    QCOMPARE(o->stateTone, QStringLiteral("success"));
    QCOMPARE(o->versionText, QStringLiteral("5.1.11"));
    QCOMPARE(o->testTone, QStringLiteral("success"));

    const QList<BackendCard> failed = cardsFor(QStringLiteral("failed"), QStringLiteral("连不上 dtk 服务。"), QString());
    const BackendCard *f = cardFor(failed, BackendId::Dtk);
    QCOMPARE(f->stateKey, QStringLiteral("failed"));
    QCOMPARE(f->testTone, QStringLiteral("danger"));
    QCOMPARE(f->testLabel, QStringLiteral("连不上 dtk 服务。"));
    QVERIFY(f->canTest); // 失败后还能再测
}

// 配置段只有 dtk 卡有：另外三个后端没有可编辑的服务地址/key。
void TstBackendStatus::dtkConfigSectionOnlyAppearsOnTheDtkCard()
{
    const QList<BackendCard> cards =
        buildBackendCards({}, DouyinEnvironment{}, QString(), QString(), false);
    QCOMPARE(cardFor(cards, BackendId::YtDlp)->configKey, QStringLiteral("none"));
    QCOMPARE(cardFor(cards, BackendId::DouyinDownloader)->configKey, QStringLiteral("none"));
    QCOMPARE(cardFor(cards, BackendId::WxChannelsDownload)->configKey, QStringLiteral("none"));
    QCOMPARE(cardFor(cards, BackendId::Dtk)->configKey, QStringLiteral("dtk"));
}

QTEST_GUILESS_MAIN(TstBackendStatus)

#include "tst_backendstatus.moc"
