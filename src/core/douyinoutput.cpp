#include <core/douyinoutput.h>

#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QRegularExpression>

#include <core/platform.h>

namespace octograb::douyin {

namespace {

const QString loginExpired = QStringLiteral("抖音登录信息缺失或已过期。"
                                           "请到设置里的抖音页面点「登录 / 刷新 cookie」后重试。");
const QString loginIncomplete = QStringLiteral("抖音未返回作品详情，登录信息可能不完整。"
                                              "请确认作品可见且允许下载，再到设置里点「登录 / 刷新 cookie」。");

// YAML 单引号标量里只有单引号本身需要转义（写成两个）。用单引号而不是双引号：
// Windows 路径里的反斜杠在双引号标量中是转义符，会把路径吃掉一半。
QString yamlQuoted(const QString &text)
{
    QString quoted = text;
    quoted.replace(QLatin1Char('\''), QStringLiteral("''"));
    return QLatin1Char('\'') + quoted + QLatin1Char('\'');
}

// 上游那份 `_data.json` 里我们用得着的几个键，名字照抖音的作品详情原样
//（2026-11-09 读上游 core/downloader_base.py 的 _aweme_file_metadata 核实：
// 存的就是 aweme_data 本身，标题在 desc、发布时间是秒级时间戳 create_time）。
const QLatin1StringView kKeyAwemeId{"aweme_id"};
const QLatin1StringView kKeyDesc{"desc"};
const QLatin1StringView kKeyCreateTime{"create_time"};
const QLatin1StringView kKeyAuthor{"author"};
const QLatin1StringView kKeyNickname{"nickname"};

// 上游的默认文件名模板是 {date}_{title}_{id}（2026-11-09 读 config/default_config.py 与
// core/output_naming.py 核实），日期是 %Y-%m-%d，所以主名长得像 2024-02-07_作品标题_741…。
// 模板里没有作者，所以文件名这一层退路给不出作者——那是 JSON 才有的字段。
//
// 标题自己带下划线会串位，所以只从两头取：第一段是日期、最后一段是内容 ID，中间整段并回去
// 当标题。段数不够就整段主名顶标题、也顶内容 ID（内容 ID 空了 sidecar 读不回来，宁可粗不可空）。
ProductMeta metaFromFileName(const QString &fileStem)
{
    ProductMeta meta;
    meta.contentId = fileStem;
    meta.title = fileStem;

    const QStringList fields = fileStem.split(QLatin1Char('_'));
    if (fields.size() < 3)
        return meta;

    if (const QDate date = QDate::fromString(fields.first(), Qt::ISODate); date.isValid())
        meta.uploadDate = date;

    const QString contentId = fields.last();
    if (!contentId.isEmpty())
        meta.contentId = contentId;

    const QString title =
        QStringList{fields.mid(1, fields.size() - 2)}.join(QLatin1Char('_'));
    if (!title.isEmpty())
        meta.title = title;
    return meta;
}

// 载体行的内容 ID：链接的哈希，不是链接本身。内容 ID 会进 run 目录名，
// 而一条带查询串的分享链接直接当目录名会把 Windows 那 260 字符的路径预算吃掉一半。
// 用 SHA-1 而不是 qHash：qHash 的种子每个进程都不一样，重启就认不回上一次那个目录。
QString directInjectContentId(const QUrl &url)
{
    const QByteArray digest = QCryptographicHash::hash(url.toString(QUrl::FullyEncoded).toUtf8(),
                                                      QCryptographicHash::Sha1);
    return QString::fromLatin1(digest.left(8).toHex());
}

} // namespace

MediaEntry urlOnlyEntry(const QUrl &url)
{
    MediaEntry entry;
    entry.platform = platforms::kDouyin;
    entry.contentId = directInjectContentId(url);
    entry.title = url.toString();
    entry.sourceUrl = url;
    return entry;
}

ProductMeta productMeta(const QJsonObject &dataJson, const QString &fileStem)
{
    // 文件名那一层先成形，JSON 里读到了什么就盖掉什么：两层退路共用一个结果，
    // 调用方不必知道哪一层给的是哪个字段。
    ProductMeta meta = metaFromFileName(fileStem);

    const QString contentId = dataJson.value(QString::fromLatin1(kKeyAwemeId)).toString();
    if (!contentId.isEmpty())
        meta.contentId = contentId;

    const QString title = dataJson.value(QString::fromLatin1(kKeyDesc)).toString().trimmed();
    if (!title.isEmpty())
        meta.title = title;

    const QString author = dataJson.value(QString::fromLatin1(kKeyAuthor))
                               .toObject()
                               .value(QString::fromLatin1(kKeyNickname))
                               .toString()
                               .trimmed();
    if (!author.isEmpty())
        meta.author = author;

    // 0 是上游的「没给」，不是 1970-01-01：那种日期会在界面上显示成一个看得见的谎
    //（与 wechat 侧 parseStagedFileName 同一条规则）。JSON 给了有效时间戳就盖掉文件名那个日期。
    const qlonglong seconds =
        dataJson.value(QString::fromLatin1(kKeyCreateTime)).toVariant().toLongLong();
    if (seconds > 0) {
        if (const QDateTime moment = QDateTime::fromSecsSinceEpoch(seconds, Qt::UTC);
            moment.isValid())
            meta.uploadDate = moment.date();
    }
    return meta;
}

QString configYaml(const QString &url, const QString &runDirectory, const QString &videoQuality)
{
    // absolutePath() 一律用正斜杠，YAML 与上游的 Python 都吃得下；
    // 直接用外面递进来的字符串就可能带着反斜杠。
    const QString path = QDir(runDirectory).absolutePath();

    return QStringLiteral("link:\n"
                          "  - %1\n"
                          "path: %2\n"
                          "video: true\n"
                          "video_quality: %3\n"
                          "music: false\n"
                          "cover: false\n"
                          "avatar: false\n"
                          "json: true\n"
                          "auto_cookie: true\n")
        .arg(yamlQuoted(url), yamlQuoted(path), yamlQuoted(videoQuality));
}

QString videoQualityFor(QualityTier quality)
{
    switch (quality) {
    case QualityTier::Original:
        // 上游的 original 是"探测上传原片，比最高转码档大就下原片"，代价是每条作品多一次
        // 探测请求。这正是 OctoGrab「原始」档的语义，所以照它自己的名字递过去。
        return QStringLiteral("original");
    case QualityTier::BestAvailable:
        return QStringLiteral("highest");
    case QualityTier::Resolution1080:
        return QStringLiteral("1080p");
    case QualityTier::Resolution720:
        return QStringLiteral("720p");
    case QualityTier::Resolution2160:
        // 走不到这里：这一档在这个后端上不可用（qualitySupport），界面上是灰的，
        // 会话层也拒绝灰掉的下标。真被递进来说明有人绕过了这两道，那是一次契约违约，
        // 留一条日志让它看得见；值照上游对未知值的读法办（按 highest），不编一个
        // 上游不认的 "2160p" 留在配置文件里装作精确。
        qWarning() << "douyin 适配器收到了它不支持的 4K 档，按 highest 处理";
        return QStringLiteral("highest");
    }
    return QStringLiteral("highest");
}

TierSupport mediaTypeSupport(MediaType mediaType)
{
    // spec 的 Out of Scope 写着「douyin 与微信后端的音频档位：能力不对等，UI 灰掉而非实现」。
    // 上游有 music 模式（下作品的音频），但那是"顺带把背景音乐也下下来"，不是"只要音频不要画面"，
    // 拿它兑 OctoGrab 的音频档会下到一个用户没要的额外文件。
    if (mediaType == MediaType::Audio)
        return TierSupport::unsupported(QStringLiteral("抖音后端只下视频作品"));
    return {};
}

TierSupport qualitySupport(QualityTier quality)
{
    // 上游的质量阶梯是 1440p / 1080p / 720p / 540p / 480p / 360p，没有 2160p 这一档，
    // 而它把认不出的值按 highest 处理：递一个 "2160p" 过去等于悄悄给用户下了「最高可用」。
    if (quality == QualityTier::Resolution2160)
        return TierSupport::unsupported(QStringLiteral("抖音最高到 1440p"));
    return {};
}

QStringList downloadArguments(const QString &douyinDirectory, const QString &configPath)
{
    return {
        QDir(douyinDirectory).filePath(QStringLiteral("run.py")),
        QStringLiteral("-c"),
        configPath,
    };
}

static QString translateFailure(QStringView backendOutput, bool &loginRequired)
{
    const auto login = [&](const QString &reason) {
        loginRequired = true;
        return reason;
    };
    // 登录态不可用要指向修复入口（spec 故事 32）。入口是设置窗 douyin-downloader 状态卡上的
    // 「登录 / 刷新 cookie」：它拉起的正是上游自己的 cookie 获取工具，所以这条指引是真的能走通的，
    // 不像"刷一下 cookie 再试"那样把活儿丢回给用户自己想。
    //
    // 后两条锚点是 2026-11-10 真跑录制的 stdout（作者主页短链、未登录态的一次 run）：前者是
    // cli/main.py 启动时 validate_cookies 的告警，后者是 core/user_downloader.py 取不到用户信息
    // 时抛的 RuntimeError。2026-12-08 版 core/item_reasons.py 有了更具体的失败分类：
    // 启动告警可能和作品级错误同现，只有明确的登录失败优先于作品级错误。
    // 作品 ID 也可能包含 2483，只匹配明确的登录错误。
    static const QRegularExpression loginCode(
        QStringLiteral(R"(\b(?:status_code\s*=\s*|status\s+)2483\b)"));
    if (backendOutput.contains(u"LoginRequiredError") || loginCode.matchView(backendOutput).hasMatch()
        || backendOutput.contains(u"登录态失效"))
        return login(loginExpired);

    if (backendOutput.contains(u"拒绝了本程序的请求签名"))
        return QStringLiteral("抖音拒绝了当前后端的请求。请检查 douyin-downloader 是否有更新。");
    if (backendOutput.contains(u"付费作品") || backendOutput.contains(u"加密视频"))
        return QStringLiteral("该作品属于付费或加密内容。请在抖音内查看。");
    if (backendOutput.contains(u"未返回可下载的视频地址"))
        return QStringLiteral("这条作品没有可用的下载地址。请确认作者允许下载。");
    if (backendOutput.contains(u"视频所有下载线路均失败") || backendOutput.contains(u"视频下载超过单条时限"))
        return QStringLiteral("视频文件下载失败。请检查网络连接后重试。");
    // 2026-11-10 同一次真跑录的第二句：作者主页链接的作品列表第 1 页被门禁拒绝、浏览器回补
    // 也没补到时展示层抛这句（base_strategy.py 的 page_failure_advice）。不复用上面单条链接
    // 那句：这一次已经站在主页链接上，劝「换作者主页链接」等于指向用户原样站着的地方。真能
    // 走通的动作是重试——首次回补常撞在验证墙上，窗口里完成验证后再试通常就过。
    if (backendOutput.contains(u"当前运行方式不支持该内容"))
        return QStringLiteral("未能获取抖音作品列表。若浏览器提示验证，请完成验证后重试。");
    if (backendOutput.contains(u"抖音日常作品没有取到详情"))
        return QStringLiteral("未能获取抖音日常作品。请确认作品仍在有效期内且对你可见。");
    // 单条视频链接的 aweme/detail 自 2026-09-14 起被 ArgusSecurityPlugin 门禁，而签名组件
    // page_bridge 只存在于上游桌面版、CLI 恒为 None，被门禁后落回 aiohttp 恒 403
    //（2026-10-29 实测：换 cookie、把 cookie 转成 Netscape 喂 yt-dlp 都一样）。
    //
    // 所以原写的那两条出路都不成立，话术照实测重写（票 17，ADR-0010）：「稍后再试」没有期限
    //（门禁是平台侧常驻且在扩张的事实），「改用 yt-dlp」是同一条同样 403。唯一实测能成的链接
    // 形状是作者主页链接——上游的浏览器兜底只接在那里（2026-10-29 实测 18/18 全成）。
    // 上述为票 17 当时的实测范围。新版详情失败还可能是删除或不可见，不能据此断言
    // 两个后端均被拦截，也不建议为单条失败改投整个作者主页。
    if (backendOutput.contains(u"抖音未返回作品详情")) {
        if (backendOutput.contains(u"Cookies may be invalid or incomplete"))
            return login(loginIncomplete);
        return QStringLiteral("抖音未返回作品详情。请在抖音中确认作品可见且允许下载。");
    }
    if (backendOutput.contains(u"ArgusSecurityPlugin") || backendOutput.contains(u"风控"))
        return QStringLiteral("这次请求被抖音拦截。请在抖音内确认作品可见且允许下载。");
    if (backendOutput.contains(u"获取用户信息失败")
        || backendOutput.contains(u"Cookies may be invalid or incomplete"))
        return login(loginExpired);

    return QStringLiteral("douyin-downloader 没能下完这条内容。检查它的目录与依赖是否装齐。");
}

QString failureReason(QStringView backendOutput)
{
    bool loginRequired = false;
    return translateFailure(backendOutput, loginRequired);
}

DownloadFailure downloadFailure(QStringView backendOutput, const MediaEntry &entry)
{
    DownloadFailure failure{entry.platform, entry.contentId};
    if (reportsDiskFull(backendOutput)) {
        failure.reason = QStringLiteral("磁盘空间不足。请腾出空间后重试。");
        failure.diskFull = true;
        return failure;
    }
    failure.reason = translateFailure(backendOutput, failure.loginRequired);
    return failure;
}

bool runWasSkipped(QStringView backendOutput)
{
    // 两句都是上游 core/item_reasons.py 里的 SKIP_*（2026-11-09 核实），由
    // cli/progress_display.py 的「跳过 / 失败原因」表打到 stdout 上。
    return backendOutput.contains(u"下载目录里已有该作品")
           || backendOutput.contains(u"下载历史里已有该作品");
}

QString emptyRunNotice()
{
    return QStringLiteral("这次没有新作品入库：douyin-downloader 认这条链接已在它自己的下载历史里。");
}

} // namespace octograb::douyin
