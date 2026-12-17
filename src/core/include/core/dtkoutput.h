#pragma once

#include <optional>

#include <QDate>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QUrl>

#include <core/backendadapter.h>
#include <core/mediaentry.h>
#include <core/tier.h>

namespace octograb::dtk {

struct RemoteDownload {
    QString id;
    QString endpointHash;
    bool valid() const;
};

// 这一份是纯函数（照 douyinoutput / ytdlpoutput 先例）：dtk 的归一化 JSON → 条目、
// 错误码 → 话术、档位可用性、下载进度映射都在这里；QNAM 异步编排在 DtkAdapter 里。
// 分开是为了能测——不起假服务也断言得到映射与翻译矩阵。
//
// 端点形状依据（票 23 实现期实测，2026-11-17）：用户实例 v5.1.11 的 openapi 文档，
// 加上 dtk 控制台前端对这些端点的真实消费代码。所有响应都是
// {success, data, error:{code,message}, meta} 信封；API 前缀 /api/v1。

// ---- 响应信封（所有 dtk 响应同一形状：success/data/error/meta）----

// data 段（成功时的载荷）。纯 JSON 拆解，不起网络就能测。
QJsonObject envelopeData(const QByteArray &body);
// error.code（稳定机器码，翻译的输入）。
QString envelopeErrorCode(const QByteArray &body);
// 2xx 且 success 为真才算成功（202 长轮询回落也是 success）。
bool envelopeOk(int httpStatus, const QByteArray &body);

// ---- 链接识别（GET /tools/parse-url 的 data）----

// parse-url 认出来的链接目标。短链（v.douyin.com）不跟 redirect 认不出 id，
// 报 NeedsExpansion，交给 POST /parse 展开；其余本地认 id，不花上游身份。
struct LinkTarget {
    enum class Kind {
        Video,          // 单条作品：resource_id 是 aweme_id
        Profile,        // 作者主页：resource_id 是 sec_user_id
        NeedsExpansion, // 短链：要 POST /parse 跟一次 redirect
        Unsupported,    // 认不出 / 不允许 / 不是视频或主页
    };
    Kind kind = Kind::Unsupported;
    QString resourceId;
};
LinkTarget identifyLink(const QJsonObject &parseUrlData);

// POST /parse 展开短链后的结果分类：作品（有 content_id）、作者（有 uid + nickname）。
enum class ParseResultKind { Post, Profile, Unknown };
ParseResultKind classifyParseResult(const QJsonObject &data);

// ---- 条目映射 ----

// 一条归一化作品（/douyin/video 的 data、/parse 的作品结果、主页 items 里的一条）→ 条目。
// sourceUrl 是这次解析的链接：作品自带 web_url 时用它（每条产物自己的规范链接），
// 没有才退到请求链接。合集段不在这里填——单条与主页批次的差别由调用方决定。
MediaEntry entryFromContent(const QJsonObject &content, const QUrl &sourceUrl);

// 作品是不是视频（kind=="video"）。image_album / live 过滤出批次（票 23 定案⑩）。
bool isVideoContent(const QJsonObject &content);

// 主页一页（/douyin/user/posts 的 data）里的视频条目，图文/直播过滤掉。
// 每条带上合集段（Channel + 作者昵称）：主页 = 整批语义，哪怕这一页只剩一条视频
// 也不走「单条自动下载」那条路。
QList<MediaEntry> videoEntriesFromPage(const QJsonObject &page, const QUrl &sourceUrl);

// 下一页的 cursor：has_more 不为 false 且 cursor 是非空字符串才有下一页
//（dtk 控制台同款判据）。空串 = 翻完了。
QString nextPageCursor(const QJsonObject &page);

// ---- 下载 ----

// 下载记录（GET /downloads/{id} 的 data）里该取回的那个视频文件名：
// kind=="video" 且 state=="done" 的第一件。没有就空串（那时这次下载没有可用产物）。
// cover.jpeg 不取（票 23 定案：封面走票 21 CoverFetcher 既有路，少一次请求）。
QString videoFileName(const QJsonObject &downloadRecord);

// 记录里某件文件自报的 sha256（取回后核对用）。名字不在清单里就空串（不核对）。
QString videoFileSha256(const QJsonObject &downloadRecord, const QString &name);

// 下载进度（record.progress）→ 统一进度事件。数值照报不补间；
// progress 为 null（settled 后）时调用方不该调这里。
DownloadProgress progressFromJson(const QJsonObject &progress,
                                  const QString &platform,
                                  const QString &contentId);

// ---- 档位可用性 ----

// dtk 下载端点没有质量参数（openapi 核实 DownloadRequest 无质量键）：解析返回的
// streams 有 13 档但选不了，全灰是如实反映——「选了但没兑现」是撒谎形状（票 23 定案⑥）。
// 音频档同 douyin-downloader：只下视频作品。
TierSupport mediaTypeSupport(MediaType mediaType);
TierSupport qualitySupport(QualityTier quality);

// ---- 失败话术（ui.md：两句封顶，不贴原始错误码）----

// dtk 稳定错误码 + HTTP 状态 → 一句用户能看懂的原因。httpStatus 为 0 表示传输层失败
//（连不上、超时），那时 errorCode 为空。认不出的码按状态退到通用句，不贴码。
QString failureReason(const QString &errorCode, int httpStatus);

// 下载记录 settled 成 failed / cancelled 时的话术（记录自带的 error 是上游原文，只进日志）。
QString downloadStateFailureReason(const QString &state);

// 几个固定场景的话术（与错误码翻译同一个分工，集中在一处好测）。
QString notConfiguredReason();      // 地址没配
QString imageAlbumReason();         // 单条解析出图文帖
QString liveReason();               // 单条解析出直播
QString resolveTimeoutReason();     // 任务轮询超时
QString downloadTimeoutReason();    // 单条下载超时
QString noVideoFileReason();        // 下完了但没有可取回的视频文件
QString unsupportedLinkReason();    // 链接形状认不出 / 不是视频或主页（本地判定，非 HTTP 错误）
QString downloadNotStartedReason(); // POST /downloads 没返回 download_id（还没开始下）
QString fileFetchFailureReason();   // 取回文件失败 / 校验和对不上 / 写盘不全
QString stagingFailureReason();     // 临时区建不出来

// 测试连接成功时卡上那一句（带版本；版本空就只说连通）。
QString connectionOkDetail(const QString &version);

} // namespace octograb::dtk
