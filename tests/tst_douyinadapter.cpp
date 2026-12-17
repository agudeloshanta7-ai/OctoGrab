#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUrl>

#include <QtTest>

#include <core/backendid.h>
#include <core/douyinadapter.h>
#include <core/douyinoutput.h>
#include <core/platform.h>

using namespace octograb;

namespace {

const QString kDouyinPlatform = QStringLiteral("douyin");
const QString kDouyinContentId = QStringLiteral("7412345678901234567");
const QUrl kDouyinUrl{QStringLiteral("https://www.douyin.com/video/7412345678901234567")};

// 假上游目录：tests/fixtures/douyin-upstream 里那个 run.py 顶替 douyin-downloader。
// 它照真上游演两件事——单条失败时退出码仍是 0、产物落在配置 path 底下还套着层级。
QString fakeUpstreamDirectory()
{
    return QDir{QStringLiteral(OCTOGRAB_FIXTURE_DIR)}.filePath(QStringLiteral("douyin-upstream"));
}

MediaEntry douyinEntry(const QString &contentId = kDouyinContentId)
{
    return MediaEntry{
        .platform = kDouyinPlatform,
        .contentId = contentId,
        .title = QStringLiteral("抖音作品"),
        .author = QStringLiteral("抖音作者"),
        .sourceUrl = QUrl{QStringLiteral("https://www.douyin.com/video/%1").arg(contentId)},
    };
}

// 关心链接、路径与附件开关的那几条测试用的档位：一律按默认那一档递进去。
QString defaultQuality()
{
    return douyin::videoQualityFor(TierSelection{}.quality);
}

} // namespace

class TstDouyinAdapter : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();

    void configCarriesTheLinkAndTheRunDirectory();
    void configSurvivesWindowsPaths();
    void configTurnsOffTheAttachmentsAndAsksUpstreamForItsOwnCookie();
    void argumentsPointAtTheUpstreamRunPy();

    // 档位（票 06）：翻译与可用性都在适配器内部，纯函数那一半能不起进程就断言。
    void tiersTranslateToTheUpstreamQualityNames();
    void audioAndFourKAreUnsupportedWithAReason();
    void theRemainingTiersAreSupported();

    void loginExpiryPointsAtTheFix();
    void userInfoFailureFromARealRunPointsAtTheCookieLogin();
    void postListGateRejectionPointsAtRetryAndTheBrowserWindow();
    void singleVideoFailuresReportTheSpecificCause();
    void skipAnchorsAreRecognisedAndEverythingElseIsNot();
    void outputWithoutAKnownAnchorGetsAGenericReason();

    void onlyDouyinLinksAreAccepted();
    // 直投（票 17）：解析不发任何请求，只合成一条 URL-only 载体行。
    void resolveSynthesisesAUrlOnlyRowWithoutAskingAnyone();
    void urlOnlyContentIdIsStablePerLinkAndShortEnoughForAPath();
    void productMetaReadsTheUpstreamJsonAndFallsBackToTheFileName();
    void itDoesNotFallBackToTheGenericBackend();
    void itAlwaysReportsWatermarkFree();
    void missingDirectoryFailsWithoutStartingAProcess();

    // 下面这几条真起进程，跑的是假上游。
    void productIsFoundRecursivelyAndIgnoredFilesAreNotTaken();
    void anAuthorPageRunYieldsEveryProductWithItsOwnMetadata();
    void productsWithoutUpstreamJsonStillIngestFromTheirFileNames();
    void aRunTheUpstreamSkippedCompletesWithNoProductsAndANotice();
    void originalTierReachesTheUpstreamConfig();
    void blockedLinkFailsEvenThoughTheExitCodeIsZero();

private:
    QString m_python;
};

// 有两条测试要真起一个 Python 进程去跑假上游，所以机器上得有解释器。
// 找不到就在这里硬失败并说清为什么，不 skip：验不到的测试换绿比红更危险。
void TstDouyinAdapter::initTestCase()
{
    m_python = QStandardPaths::findExecutable(QStringLiteral("python"));
    QVERIFY2(!m_python.isEmpty(),
             "PATH 上没有 python：douyin 适配器那两条测试用假 run.py 顶替上游，需要解释器");
}

void TstDouyinAdapter::configCarriesTheLinkAndTheRunDirectory()
{
    const QString yaml = douyin::configYaml(kDouyinUrl.toString(),
                                           QStringLiteral("C:/temp/staging/douyin-741"),
                                           defaultQuality());

    // 链接进 link 列表、临时区进 path：上游的 -u 只是往 link 里追加，而配置文件不存在会直接退出，
    // 所以「只下一条」也得有一个配置文件。
    QVERIFY(yaml.contains(QStringLiteral("link:\n  - '%1'").arg(kDouyinUrl.toString())));
    QVERIFY(yaml.contains(QStringLiteral("path: 'C:/temp/staging/douyin-741'")));
}

// 反斜杠在 YAML 双引号标量里是转义符，会把 Windows 路径吃掉一半，所以配置里一律用单引号标量。
void TstDouyinAdapter::configSurvivesWindowsPaths()
{
    const QString yaml =
        douyin::configYaml(kDouyinUrl.toString(),
                           QStringLiteral("C:\\Users\\someone\\AppData\\Local\\Temp\\staging"),
                           defaultQuality());

    QVERIFY(yaml.contains(QStringLiteral("path: 'C:/Users/someone/AppData/Local/Temp/staging'")));
    QVERIFY(!yaml.contains(QLatin1Char('\\')));
}

void TstDouyinAdapter::configTurnsOffTheAttachmentsAndAsksUpstreamForItsOwnCookie()
{
    const QString yaml =
        douyin::configYaml(kDouyinUrl.toString(), QStringLiteral("C:/staging"), defaultQuality());

    // 认产物靠「目录里出现了哪个视频」，上游多落一个附件就多一个认错人的机会。
    QVERIFY(yaml.contains(QStringLiteral("video: true")));
    for (const char *key : {"music", "cover", "avatar"})
        QVERIFY2(yaml.contains(QStringLiteral("%1: false").arg(QLatin1StringView{key})), key);

    // json 反而是开的（票 17）：那份 `_data.json` 是唯一能读到真标题 / 作者 / 日期的地方，
    // 作者主页链接一次落下一整批，靠文件名认元数据会把整批的标题都写成同一串。
    // 它不是附件——认产物只认视频扩展名，多落的 json 不会被当成产物。
    QVERIFY(yaml.contains(QStringLiteral("json: true")));

    // auto_cookie 是我们替上游开的唯一一个 cookie 相关键（2026-11-10 读上游
    // config/config_loader.py 校准）：开了它上游才自己去找 config/cookies.json——搜索根是
    // 配置文件目录、其父目录与进程工作目录，而适配器把工作目录设成正好是上游根，第三个候选
    // 就是票 07 那份登录态。不写这一行 get_cookies() 恒空字典、整次 run 没登录：作者主页链接
    // 死在 user/profile/other，排在用户信息解析之后的浏览器兜底一生轮不到（真窗口验收踩到）。
    QVERIFY(yaml.contains(QStringLiteral("auto_cookie: true")));
    // 但 cookie 内容本身一律不写进配置：把用户登录态抄一份进临时区的配置，既是把凭证
    // 扩散出去，也会把「没登录」这个真原因藏起来。
    QVERIFY(!yaml.contains(QStringLiteral("cookies:")));
}

// 上游认 original / highest / lowest / 1440p…360p（2026-10-31 读上游 config.example.yml
// 与 core/downloader_base.py 的 _QUALITY_TARGET_WIDTH 核实）。认不出的值它按 highest 处理，
// 那是一次界面上看不见的降级——所以翻不出来的档在这边就标成不可用（下一条测试），不递过去。
void TstDouyinAdapter::tiersTranslateToTheUpstreamQualityNames()
{
    // 「原始」在上游是一个独立选项（探测上传原片，可能比最高转码档大数倍），
    // 与「最高可用」（只在转码档阶梯里挑）不是同一档。yt-dlp 那边两档同值，区别只在这里成立。
    QCOMPARE(douyin::videoQualityFor(QualityTier::Original), QStringLiteral("original"));
    QCOMPARE(douyin::videoQualityFor(QualityTier::BestAvailable), QStringLiteral("highest"));
    QCOMPARE(douyin::videoQualityFor(QualityTier::Resolution1080), QStringLiteral("1080p"));
    QCOMPARE(douyin::videoQualityFor(QualityTier::Resolution720), QStringLiteral("720p"));
}

// spec 的 Out of Scope：抖音后端的音频档不实现，UI 灰掉。4K 同理——上游的质量阶梯最高 1440p。
void TstDouyinAdapter::audioAndFourKAreUnsupportedWithAReason()
{
    const DouyinAdapter adapter{fakeUpstreamDirectory(), m_python, QDir::tempPath()};

    const TierSupport audio = adapter.supportsMediaType(MediaType::Audio);
    QCOMPARE(audio.supported, false);
    // 原因是给界面直接显示的短语，所以它得说出「为什么没有」，不能只有一个空串。
    QVERIFY(!audio.reason.isEmpty());

    const TierSupport fourK = adapter.supportsQuality(QualityTier::Resolution2160);
    QCOMPARE(fourK.supported, false);
    // 说出上游真实的上限，用户才知道该退到哪一档。
    QVERIFY2(fourK.reason.contains(QStringLiteral("1440p")), fourK.reason.toUtf8().constData());

    // 适配器只是把纯函数的结论转出来：两边必须是同一个答案，否则界面灰掉的与真跑的不是同一件事。
    QCOMPARE(douyin::mediaTypeSupport(MediaType::Audio), audio);
    QCOMPARE(douyin::qualitySupport(QualityTier::Resolution2160), fourK);
}

void TstDouyinAdapter::theRemainingTiersAreSupported()
{
    const DouyinAdapter adapter{fakeUpstreamDirectory(), m_python, QDir::tempPath()};

    QCOMPARE(adapter.supportsMediaType(MediaType::Video).supported, true);
    for (const QualityTier quality : {QualityTier::Original,
                                      QualityTier::BestAvailable,
                                      QualityTier::Resolution1080,
                                      QualityTier::Resolution720})
        QCOMPARE(adapter.supportsQuality(quality).supported, true);
}

void TstDouyinAdapter::argumentsPointAtTheUpstreamRunPy()
{
    const QStringList arguments =
        douyin::downloadArguments(QStringLiteral("D:/tools/douyin-downloader"),
                                  QStringLiteral("C:/staging/config.yml"));

    // 具名变量而不是就地 QStringList{...}：QCOMPARE 是宏，初始化列表里的逗号会被当成宏分隔符。
    const QStringList expected{QStringLiteral("D:/tools/douyin-downloader/run.py"),
                               QStringLiteral("-c"),
                               QStringLiteral("C:/staging/config.yml")};
    QCOMPARE(arguments, expected);
}

// 失败原因的输入分两代：Argus 与 skip 那几条是按上游源码里的特征串拼的（core/item_reasons.py、
// api_client.py）；登录态那两条是 2026-11-10 录制的真实 stdout（上游装在 build/douyin-upstream
// 之后第一次真跑就录到了），那张表按它校准过。
void TstDouyinAdapter::loginExpiryPointsAtTheFix()
{
    const QString reason =
        douyin::failureReason(QStringLiteral("ERROR: LoginRequiredError: status_code=2483"));

    // 登录态过期要指向修复入口（spec 故事 32），所以原因里得有「重新登录」这个动作。
    QVERIFY(reason.contains(QStringLiteral("登录")));
    QVERIFY(reason.contains(QStringLiteral("cookie")));
}

// 这条的输入是 2026-11-10 真跑录制的 stdout 原样（作者主页短链、未登录态的一次 run）：开头是
// cli/main.py 启动时 validate_cookies 的告警，失败句是 core/user_downloader.py 取不到用户信息时
// 抛的 RuntimeError。当时这两句都不在锚点表里，整次失败落进兜底句「检查它的目录与依赖」——
// 目录与依赖一样都不缺，用户照那句查下去什么都查不到。真实话术校准表就是防这个。
void TstDouyinAdapter::userInfoFailureFromARealRunPointsAtTheCookieLogin()
{
    const QStringList realOutputs{
        QStringLiteral("⚠ Cookies may be invalid or incomplete\n"
                       "✓ Database initialized\n"
                       "✗ Download failed for https://www.iesdouyin.com/share/user/MS4w...: "
                       "获取用户信息失败，请检查 Cookie 是否有效或重新登录抖音"),
        QStringLiteral("⚠ Cookies may be invalid or incomplete"),
    };
    for (const QString &output : realOutputs) {
        const QString reason = douyin::failureReason(output);
        const QByteArray why = reason.toUtf8();
        QVERIFY2(reason.contains(QStringLiteral("登录")), why.constData());
        QVERIFY2(reason.contains(QStringLiteral("cookie")), why.constData());
        // 不许落进兜底句：那句指向「目录与依赖」，而这一次缺的是登录态。
        QVERIFY2(!reason.contains(QStringLiteral("目录与依赖")), why.constData());
        // ui.md 文案格式：两句封顶，不贴后端原文。
        QCOMPARE(reason.count(u'。'), qsizetype{2});
    }
}

// 单条视频链接的 aweme/detail 自 2026-09-14 起被 ArgusSecurityPlugin 门禁，签名组件 page_bridge
// 只存在于上游桌面版、CLI 恒为 None，被门禁后落回 aiohttp 恒 403（2026-10-29 实测：换 cookie、
// 把 cookie 转成 Netscape 喂 yt-dlp 都一样）。所以话术里那两条旧出路都不成立（票 17，ADR-0010）：
// 「稍后再试」没有期限，「改用 yt-dlp」是同一条同样 403。唯一实测能成的形状是作者主页链接。
// 以上记录限定于当时环境。新版 CLI 的作品详情失败并不唯一指向平台拦截。
void TstDouyinAdapter::singleVideoFailuresReportTheSpecificCause()
{
    const QString warning = QStringLiteral("Cookies may be invalid or incomplete\n");
    const QString detail = douyin::failureReason(
        warning + QStringLiteral("抖音未返回作品详情（可能触发了风控验证，或作品已删除 / 不可见）"));
    QVERIFY(detail.contains(QStringLiteral("作品详情")));
    QVERIFY(detail.contains(QStringLiteral("登录")));
    QVERIFY(!detail.contains(QStringLiteral("已过期")));
    QVERIFY(!detail.contains(QStringLiteral("作者主页")));
    QVERIFY(douyin::failureReason(warning + QStringLiteral("抖音拒绝了本程序的请求签名"))
                .contains(QStringLiteral("更新")));
    QVERIFY(douyin::failureReason(warning + QStringLiteral("付费作品未返回可下载的视频地址"))
                .contains(QStringLiteral("付费")));
    QVERIFY(douyin::failureReason(warning + QStringLiteral("视频所有下载线路均失败"))
                .contains(QStringLiteral("网络")));
    QVERIFY(douyin::failureReason(QStringLiteral("blocked by ArgusSecurityPlugin"))
                .contains(QStringLiteral("拦截")));
    QVERIFY(douyin::failureReason(QStringLiteral("status_code=2483")).contains("cookie"));
    QVERIFY(!douyin::failureReason(QStringLiteral("status_code=24830")).contains("cookie"));
    QVERIFY(!douyin::failureReason(QStringLiteral("video/74248318 抖音未返回作品详情"))
                 .contains(QStringLiteral("已过期")));
}

// 同一次真跑录的第二句：作者主页链接的作品列表第 1 页被门禁拒绝、浏览器回补也没补到时，
// 展示层抛这句（base_strategy.py 的 page_failure_advice）。当时它也不在锚点表里，行上显示的
// 是兜底句「检查它的目录与依赖」。注意它与单条链接拦截话术的分岔：这一次已经站在主页链接上，
// 再劝「换作者主页链接」等于指向用户原样站着的地方；真能走通的动作是重试——首次回补常撞在
// 验证墙上，窗口里完成验证后再试通常就过（同一条链接下一次 run 实测补到 54 条）。
void TstDouyinAdapter::postListGateRejectionPointsAtRetryAndTheBrowserWindow()
{
    const QString reason = douyin::failureReason(
        QStringLiteral("✗ Download failed for https://www.douyin.com/user/MS4w...: 作品列表 第 1 "
                       "页被抖音拒绝：抖音安全校验只放行网页内发起的请求，重试或重新登录都无效，"
                       "当前运行方式不支持该内容"));
    const QByteArray why = reason.toUtf8();
    QVERIFY2(reason.contains(QStringLiteral("重试")), why.constData());
    QVERIFY2(reason.contains(QStringLiteral("浏览器")), why.constData());
    QVERIFY2(!reason.contains(QStringLiteral("作者主页链接")), why.constData());
    QVERIFY2(!reason.contains(QStringLiteral("目录与依赖")), why.constData());
    // ui.md 文案格式：两句封顶，不贴后端原文。
    QCOMPARE(reason.count(u'。'), qsizetype{2});
}

// 零产物分两路（票 17）。上游认这条链接已在它自己的下载历史里时那不是失败——那次 run 本来
// 就没有新东西可下。特征串是上游 core/item_reasons.py 里那两句 SKIP_*。
void TstDouyinAdapter::skipAnchorsAreRecognisedAndEverythingElseIsNot()
{
    QVERIFY(douyin::runWasSkipped(QStringLiteral("跳过 / 失败原因\n下载目录里已有该作品")));
    QVERIFY(douyin::runWasSkipped(
        QStringLiteral("下载历史里已有该作品（已关闭文件缺失时重新下载）")));

    // 没命中锚点就是真失败，不能被涂成「这次没有新作品」：那种涂法会把一个坏掉的后端
    // 说成一切正常。风控那句与一句无关的 traceback 都不算 skip。
    QVERIFY(!douyin::runWasSkipped(QStringLiteral("抖音未返回作品详情（可能触发了风控验证）")));
    QVERIFY(!douyin::runWasSkipped(QStringLiteral("Traceback: KeyError: 'aweme_id'")));
    QVERIFY(!douyin::runWasSkipped(QString()));

    // 那一句是 info 级、不穿 danger 色，所以它说的是「没有新东西」而不是「出错了」。
    const QString notice = douyin::emptyRunNotice();
    QVERIFY(notice.contains(QStringLiteral("没有新作品入库")));
    QVERIFY(!notice.contains(QStringLiteral("失败")));
}

void TstDouyinAdapter::outputWithoutAKnownAnchorGetsAGenericReason()
{
    const QString reason =
        douyin::failureReason(QStringLiteral("Traceback: KeyError: 'aweme_id'"));

    QVERIFY(reason.contains(QStringLiteral("douyin-downloader")));
    // ui.md 文案格式：两句封顶，不贴后端原文。
    QVERIFY(!reason.contains(QStringLiteral("Traceback")));
    QCOMPARE(reason.count(u'。'), qsizetype{2});
}

void TstDouyinAdapter::onlyDouyinLinksAreAccepted()
{
    const DouyinAdapter adapter{fakeUpstreamDirectory(), m_python, QDir::tempPath()};

    QCOMPARE(backendName(adapter.id()), QStringLiteral("douyin-downloader"));
    QCOMPARE(adapter.accepts(kDouyinUrl), true);
    // 分享链接与短链是另外的域名，指向同一批内容。
    QCOMPARE(adapter.accepts(QUrl{QStringLiteral("https://www.iesdouyin.com/share/video/741")}),
             true);
    QCOMPARE(adapter.accepts(QUrl{QStringLiteral("https://v.douyin.com/abcd/")}), true);
    QCOMPARE(adapter.accepts(QUrl{QStringLiteral("https://www.youtube.com/watch?v=x")}), false);
    // 认后缀而不是包含：notdouyin.com 不该被认进来。
    QCOMPARE(adapter.accepts(QUrl{QStringLiteral("https://notdouyin.com/video/1")}), false);
}

// 直投（票 17，ADR-0010）：上游的 CLI 一跑就是下载、没有「只取元数据」那一步，
// 所以「解析」在这个后端上不发任何请求，只合成一条 URL-only 载体行。
void TstDouyinAdapter::resolveSynthesisesAUrlOnlyRowWithoutAskingAnyone()
{
    DouyinAdapter adapter{fakeUpstreamDirectory(), m_python, QDir::tempPath()};
    QCOMPARE(adapter.canResolve(), true);

    const QSignalSpy resolved{&adapter, &BackendAdapter::resolved};
    const QSignalSpy failed{&adapter, &BackendAdapter::resolveFailed};
    adapter.resolve(kDouyinUrl);

    QCOMPARE(failed.size(), 0);
    QCOMPARE(resolved.size(), 1);
    QCOMPARE(resolved.first().at(0).toUrl(), kDouyinUrl);

    const auto entries = resolved.first().at(1).value<QList<MediaEntry>>();
    QCOMPARE(entries.size(), 1);

    const MediaEntry &row = entries.first();
    QCOMPARE(row.platform, kDouyinPlatform);
    QCOMPARE(row.sourceUrl, kDouyinUrl);
    // 标题暂顶链接本身：此刻没有任何后端报过标题，而一行没有标题的行在列表里认不出来。
    QCOMPARE(row.title, kDouyinUrl.toString());
    // 内容 ID 要有值（进度与失败事件靠它找回那一行，run 目录也按它命名），
    // 但它不是平台的内容 ID——那是 run 结束从 _data.json 里读的事。
    QVERIFY(!row.contentId.isEmpty());
    QVERIFY(row.contentId != kDouyinContentId);

    // 元数据一律不填：后端没报就是没有，界面按「缺字段整段省略」处理，
    // 填零值会在界面上显示成一个看得见的谎。
    QVERIFY(!row.thumbnailUrl.isValid());
    QVERIFY(row.author.isEmpty());
    QVERIFY(!row.durationSeconds.has_value());
    QVERIFY(!row.sizeBytes.has_value());
    QVERIFY(!row.resolutionHeight.has_value());
    QVERIFY(!row.uploadDate.has_value());
    // 没有合集信息、也未处理，Smart Mode 的 smartModeRequests() 会领走它自动入队（v0.3 票 03）。
    QVERIFY(!row.collection.has_value());
}

// 内容 ID 是链接的哈希：同一条链接两次解析要认得回同一行、同一个 run 目录，
// 不同链接不能撞。用哈希而不是链接本身，是因为内容 ID 会进 run 目录名，
// 一条带查询串的分享链接直接当目录名会把 Windows 那 260 字符的路径预算吃掉一半。
void TstDouyinAdapter::urlOnlyContentIdIsStablePerLinkAndShortEnoughForAPath()
{
    const QUrl authorUrl{QStringLiteral("https://www.douyin.com/user/MS4wLjABAAAA")};
    const QUrl shortUrl{QStringLiteral("https://v.douyin.com/abcd/")};

    QCOMPARE(douyin::urlOnlyEntry(kDouyinUrl).contentId,
             douyin::urlOnlyEntry(kDouyinUrl).contentId);
    QVERIFY(douyin::urlOnlyEntry(kDouyinUrl).contentId
            != douyin::urlOnlyEntry(authorUrl).contentId);
    QVERIFY(douyin::urlOnlyEntry(authorUrl).contentId
            != douyin::urlOnlyEntry(shortUrl).contentId);

    // 短链与它指向的长链是两条不同的链接，认成同一条要等上游去展开——我们不猜。
    QVERIFY(douyin::urlOnlyEntry(shortUrl).contentId.size() <= 32);
}

// 产物元数据的两层退路（票 17）：JSON 优先，缺的字段退回文件名，文件名也认不出就整段主名顶标题。
// 形状照 wechat 侧 parseStagedFileName——入库一条元数据少的，好过整条不入库。
void TstDouyinAdapter::productMetaReadsTheUpstreamJsonAndFallsBackToTheFileName()
{
    QJsonObject author;
    author.insert(QStringLiteral("nickname"), QStringLiteral("真作者"));
    QJsonObject data;
    data.insert(QStringLiteral("aweme_id"), QStringLiteral("7412345678901234567"));
    data.insert(QStringLiteral("desc"), QStringLiteral("真标题"));
    // 上游的 create_time 是秒级时间戳（2026-11-09 读 core/downloader_base.py 核实）。
    // 刻意取一个与文件名里那个日期不同天的值（1790899200 = 2026-10-02）：
    // JSON 是真元数据、文件名只是退路，两层都给得出日期时以 JSON 为准。
    data.insert(QStringLiteral("create_time"), 1790899200);
    data.insert(QStringLiteral("author"), author);

    const douyin::ProductMeta fromJson =
        douyin::productMeta(data, QStringLiteral("2026-10-01_文件名标题_7400000000000000001"));
    QCOMPARE(fromJson.contentId, QStringLiteral("7412345678901234567"));
    QCOMPARE(fromJson.title, QStringLiteral("真标题"));
    QCOMPARE(fromJson.author, QStringLiteral("真作者"));
    QCOMPARE(fromJson.uploadDate, QDate::fromString(QStringLiteral("2026-10-02"), Qt::ISODate));

    // JSON 读不到（上游换了模板、或那份 json 写失败了）就退回文件名：
    // 默认模板是 {date}_{title}_{id}，所以两头是日期与内容 ID、中间整段是标题。
    const douyin::ProductMeta fromName = douyin::productMeta(
        {}, QStringLiteral("2026-10-02_第二条_带下划线的作品_7400000000000000002"));
    QCOMPARE(fromName.contentId, QStringLiteral("7400000000000000002"));
    // 标题自己带下划线也不能被切掉一截：只从两头取，中间整段并回去。
    QCOMPARE(fromName.title, QStringLiteral("第二条_带下划线的作品"));
    QCOMPARE(fromName.uploadDate, QDate::fromString(QStringLiteral("2026-10-02"), Qt::ISODate));
    // 模板里没有作者，所以文件名这一层给不出作者——那是 JSON 才有的字段。
    QVERIFY(fromName.author.isEmpty());

    // 段数不够（用户自己改了 filename_template）就整段主名顶标题、也顶内容 ID：
    // 内容 ID 空了 sidecar 读不回来，MediaLibrary 会把整条丢掉，宁可粗不可空。
    const douyin::ProductMeta fromWholeStem =
        douyin::productMeta({}, QStringLiteral("随便一个主名"));
    QCOMPARE(fromWholeStem.title, QStringLiteral("随便一个主名"));
    QCOMPARE(fromWholeStem.contentId, QStringLiteral("随便一个主名"));
    QVERIFY(!fromWholeStem.uploadDate.has_value());

    // create_time 是 0 时当成「没给」，不是 1970-01-01：那种日期会在界面上显示成一个看得见的谎。
    QJsonObject zeroTime;
    zeroTime.insert(QStringLiteral("create_time"), 0);
    const douyin::ProductMeta noDate =
        douyin::productMeta(zeroTime, QStringLiteral("2026-10-03_标题_7400000000000000003"));
    QCOMPARE(noDate.uploadDate, QDate::fromString(QStringLiteral("2026-10-03"), Qt::ISODate));
}

// 抖音不跑自动回退（票 17，ADR-0010）：两个后端对它实测必败，回退只是白等一轮，
// 而穷尽之后的最终话术会是 yt-dlp 那句误导句。手动覆盖与路由表不受影响——那是「覆盖」。
void TstDouyinAdapter::itDoesNotFallBackToTheGenericBackend()
{
    const DouyinAdapter adapter{fakeUpstreamDirectory(), m_python, QDir::tempPath()};
    QCOMPARE(adapter.fallsBackToGeneric(), false);
}

void TstDouyinAdapter::itAlwaysReportsWatermarkFree()
{
    const DouyinAdapter adapter{fakeUpstreamDirectory(), m_python, QDir::tempPath()};

    const Provenance provenance = adapter.provenanceFor(kDouyinPlatform);
    QCOMPARE(backendName(provenance.backend), QStringLiteral("douyin-downloader"));
    QCOMPARE(provenance.watermarkFree, true);
}

// 目录还没配是合法状态（用户没自备上游）。这时不许去起一个注定失败的进程，
// 而要给一句能照着做的原因——服务层拿到它就接着回退到通用后端。
void TstDouyinAdapter::missingDirectoryFailsWithoutStartingAProcess()
{
    QTemporaryDir staging;
    QVERIFY(staging.isValid());
    DouyinAdapter adapter{QString(), m_python, staging.path()};

    const QSignalSpy failed{&adapter, &BackendAdapter::downloadFailed};
    adapter.download(douyinEntry(), TierSelection{});

    QCOMPARE(failed.size(), 1);
    const DownloadFailure reported = failed.first().at(0).value<DownloadFailure>();
    QCOMPARE(reported.platform, kDouyinPlatform);
    QCOMPARE(reported.contentId, kDouyinContentId);
    // 原因是「怎么办」而不是「哪出错了」：得指出那个能改的地方，用户才改得动。
    // 票 07 之后那是设置窗，不再是环境变量名——环境变量还在，但它是覆盖用的。
    QVERIFY(reported.reason.contains(QStringLiteral("设置里")));
    // 临时区里连一个子目录都不该建出来。
    QCOMPARE(QDir(staging.path()).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 0);
}

void TstDouyinAdapter::productIsFoundRecursivelyAndIgnoredFilesAreNotTaken()
{
    QTemporaryDir staging;
    QVERIFY(staging.isValid());
    DouyinAdapter adapter{fakeUpstreamDirectory(), m_python, staging.path()};

    const QSignalSpy completed{&adapter, &BackendAdapter::downloadCompleted};
    const QSignalSpy failed{&adapter, &BackendAdapter::downloadFailed};
    adapter.download(douyinEntry(), TierSelection{});

    QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 1, 30000);
    QCOMPARE(failed.size(), 0);

    const DownloadOutcome outcome = completed.first().at(0).value<DownloadOutcome>();
    QCOMPARE(outcome.platform, kDouyinPlatform);
    QCOMPARE(outcome.contentId, kDouyinContentId);
    QCOMPARE(backendName(outcome.provenance.backend), QStringLiteral("douyin-downloader"));
    QCOMPARE(outcome.provenance.watermarkFree, true);
    QCOMPARE(outcome.artifacts.size(), 1);

    // 假上游把产物落在 path/作者/video/ 底下，旁边还有一个同主名的 .jpg 与一份 _data.json：
    // 认出这个 .mp4 说明扫描是递归的，也说明附件与元数据文件没被当成产物。
    const QFileInfo product(outcome.artifacts.first().stagedFilePath);
    QVERIFY(product.exists());
    QCOMPARE(product.suffix(), QStringLiteral("mp4"));
    QCOMPARE(product.dir().dirName(), QStringLiteral("video"));
}

// 一次 run 落下整批（票 17，ADR-0010）：作者主页链接正是批量形状，认产物从票 04 的
// 「多于一个取最新」改成「取全部」，一条产物一条库行——取最新等于把其余的白下了。
// 每条的元数据来自它自己旁边那份 _data.json，不是请求里那条载体行。
void TstDouyinAdapter::anAuthorPageRunYieldsEveryProductWithItsOwnMetadata()
{
    QTemporaryDir staging;
    QVERIFY(staging.isValid());
    DouyinAdapter adapter{fakeUpstreamDirectory(), m_python, staging.path()};

    // 载体行：直投的 resolve() 合成出来的那一条，标题是链接本身、没有元数据。
    const QUrl authorUrl{QStringLiteral("https://www.douyin.com/user/MS4wLjABAAAA")};
    const MediaEntry carrier = douyin::urlOnlyEntry(authorUrl);

    // 重启后手动确认重新执行，前次中断留在旧目录的文件不能被当成本批产物或被删。
    const auto oldRun = staging.filePath("douyin-" + carrier.contentId);
    QVERIFY(QDir().mkpath(oldRun));
    QFile previous(QDir(oldRun).filePath("previous.mp4"));
    QVERIFY(previous.open(QIODevice::WriteOnly));
    QCOMPARE(previous.write("retained"), 8);
    previous.close();
    const QSignalSpy completed{&adapter, &BackendAdapter::downloadCompleted};
    adapter.download(carrier, TierSelection{});
    QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 1, 30000);
    QVERIFY(previous.open(QIODevice::ReadOnly));
    QCOMPARE(previous.readAll(), QByteArray("retained"));

    const DownloadOutcome outcome = completed.first().at(0).value<DownloadOutcome>();
    // 完成事件的钥匙仍然是载体行那一把：服务层靠它找回在飞的那次尝试。
    QCOMPARE(outcome.platform, carrier.platform);
    QCOMPARE(outcome.contentId, carrier.contentId);
    QVERIFY(outcome.emptyRunNotice.isEmpty());

    QCOMPARE(outcome.artifacts.size(), 3);
    // 假上游按日期递增落三个产物，适配器按路径排过序，所以入库顺序是确定的。
    QCOMPARE(outcome.artifacts.at(0).entry.contentId, QStringLiteral("7400000000000000001"));
    QCOMPARE(outcome.artifacts.at(1).entry.contentId, QStringLiteral("7400000000000000002"));
    QCOMPARE(outcome.artifacts.at(2).entry.contentId, QStringLiteral("7400000000000000003"));
    QCOMPARE(outcome.artifacts.at(0).entry.title, QStringLiteral("第一条作品"));
    QCOMPARE(outcome.artifacts.at(1).entry.title, QStringLiteral("第二条_带下划线的作品"));
    // 日期也来自各自的 JSON，不是载体行（载体行没有日期）：三条各是 10-01 / 10-02 / 10-03。
    QCOMPARE(*outcome.artifacts.at(0).entry.uploadDate,
             QDate::fromString(QStringLiteral("2026-10-01"), Qt::ISODate));
    QCOMPARE(*outcome.artifacts.at(2).entry.uploadDate,
             QDate::fromString(QStringLiteral("2026-10-03"), Qt::ISODate));
    for (const DownloadArtifact &artifact : outcome.artifacts) {
        // 标题不能是载体行那个链接：拿它入库会把一整批的标题都写成同一串。
        QVERIFY(artifact.entry.title != carrier.title);
        QCOMPARE(artifact.entry.author, QStringLiteral("抖音作者"));
        QCOMPARE(artifact.entry.platform, kDouyinPlatform);
        // 平台与来源链接沿用这次请求的：产物自己不知道它是从哪条链接下到的。
        QCOMPARE(artifact.entry.sourceUrl, authorUrl);
        QVERIFY(artifact.entry.uploadDate.has_value());
        QVERIFY(QFileInfo::exists(artifact.stagedFilePath));
    }
}

// _data.json 读不到时元数据退回文件名（票 17 的两级退路），产物照样入库：
// 入库一条元数据少的，好过整条不入库。
void TstDouyinAdapter::productsWithoutUpstreamJsonStillIngestFromTheirFileNames()
{
    QTemporaryDir staging;
    QVERIFY(staging.isValid());
    DouyinAdapter adapter{fakeUpstreamDirectory(), m_python, staging.path()};

    const QUrl url{QStringLiteral("https://www.douyin.com/user/nometa")};
    const QSignalSpy completed{&adapter, &BackendAdapter::downloadCompleted};
    adapter.download(douyin::urlOnlyEntry(url), TierSelection{});
    QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 1, 30000);

    const DownloadOutcome outcome = completed.first().at(0).value<DownloadOutcome>();
    QCOMPARE(outcome.artifacts.size(), 3);
    const MediaEntry &first = outcome.artifacts.first().entry;
    QCOMPARE(first.contentId, QStringLiteral("7400000000000000001"));
    QCOMPARE(first.title, QStringLiteral("第一条作品"));
    // 文件名模板里没有作者，所以这一层给不出作者——留空，界面上整段省略。
    QVERIFY(first.author.isEmpty());
}

// 零产物 + skip 锚点：上游认这条链接已在它自己的下载历史里，那次 run 本来就没有新东西可下。
// 走完成事件（占位行于是收尾消失）而不是失败事件，并带上适配器翻译好的那句 info 级文案。
void TstDouyinAdapter::aRunTheUpstreamSkippedCompletesWithNoProductsAndANotice()
{
    QTemporaryDir staging;
    QVERIFY(staging.isValid());
    DouyinAdapter adapter{fakeUpstreamDirectory(), m_python, staging.path()};

    const QUrl url{QStringLiteral("https://www.douyin.com/user/skipped")};
    const QSignalSpy completed{&adapter, &BackendAdapter::downloadCompleted};
    const QSignalSpy failed{&adapter, &BackendAdapter::downloadFailed};
    adapter.download(douyin::urlOnlyEntry(url), TierSelection{});

    QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 1, 30000);
    QCOMPARE(failed.size(), 0);

    const DownloadOutcome outcome = completed.first().at(0).value<DownloadOutcome>();
    QCOMPARE(outcome.artifacts.size(), 0);
    QCOMPARE(outcome.emptyRunNotice, douyin::emptyRunNotice());
}

// 票 06 的验收项「douyin 的『原始』档翻译为其 original 语义」，走完整条链断言：
// 用户选的档位 → 适配器翻译 → 上游真读到的那份配置文件。翻译只发生在适配器内部，
// 所以能在界面上看得见的证据就是这一份配置。
void TstDouyinAdapter::originalTierReachesTheUpstreamConfig()
{
    QTemporaryDir staging;
    QVERIFY(staging.isValid());
    DouyinAdapter adapter{fakeUpstreamDirectory(), m_python, staging.path()};

    const QSignalSpy completed{&adapter, &BackendAdapter::downloadCompleted};
    adapter.download(douyinEntry(), TierSelection{MediaType::Video, QualityTier::Original});
    QTRY_COMPARE_WITH_TIMEOUT(completed.size(), 1, 30000);

    QFile config(QDir(staging.path()).filePath(QStringLiteral("douyin-%1/config.yml")
                                                   .arg(kDouyinContentId)));
    QVERIFY(config.open(QIODevice::ReadOnly));
    const QString yaml = QString::fromUtf8(config.readAll());
    QVERIFY2(yaml.contains(QStringLiteral("video_quality: 'original'")), yaml.toUtf8().constData());
}

// 上游单条失败时进程仍然以 0 退出，所以「退出码是 0」不等于「下到了」。
// 认成败的唯一依据是临时区里有没有出现产物。
void TstDouyinAdapter::blockedLinkFailsEvenThoughTheExitCodeIsZero()
{
    QTemporaryDir staging;
    QVERIFY(staging.isValid());
    DouyinAdapter adapter{fakeUpstreamDirectory(), m_python, staging.path()};

    // 假上游看到链接里有 "blocked" 就演风控命中：打印原因、不写产物、退出 0。
    const MediaEntry blocked = douyinEntry(QStringLiteral("blocked741"));

    const QSignalSpy completed{&adapter, &BackendAdapter::downloadCompleted};
    const QSignalSpy failed{&adapter, &BackendAdapter::downloadFailed};
    adapter.download(blocked, TierSelection{});

    QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 30000);
    QCOMPARE(completed.size(), 0);

    const DownloadFailure reported = failed.first().at(0).value<DownloadFailure>();
    QCOMPARE(reported.contentId, QStringLiteral("blocked741"));
    // 走的是作品详情那一条翻译，不是兜底的那一句。上游打的是中文，所以这一条也顺带盯住了
    // 「按 UTF-8 读它的 stdout」这件事——编码错了特征串就匹配不上，会掉进兜底话里。
    const QByteArray why = reported.reason.toUtf8();
    QVERIFY2(reported.reason.contains(QStringLiteral("作品详情")), why.constData());
    QVERIFY2(!reported.reason.contains(QStringLiteral("作者主页链接")), why.constData());
}

QTEST_GUILESS_MAIN(TstDouyinAdapter)

#include "tst_douyinadapter.moc"
