#pragma once

#include <optional>

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QStringList>
#include <QStringView>
#include <QUrl>

#include <core/backendadapter.h>
#include <core/mediaentry.h>
#include <core/tier.h>

namespace octograb::ytdlp {

// yt-dlp 原始输出的解析与后端参数构造。全是纯函数：不起子进程、不碰文件系统，
// 因此适配器接缝测试可以直接喂 tests/fixtures/ytdlp/ 下录制的真实输出。

// --dump-json 的输出（一行一个 JSON 对象）→ 条目列表。解析不出的行跳过。
// 某个对象没报 webpage_url 时用 requestUrl 代替，保证条目一定带着能重新路由的 URL。
// 合集类 URL 的输出是一行一条条目、每条重复合集自己的字段，所以同一个函数就是批量解析：
// 条目带上 collection（种类与标题），单条链接的输出没有那些字段，collection 就是空的。
QList<MediaEntry> parseDumpJson(const QByteArray &output, const QUrl &requestUrl);

// info 对象的 formats 数组 → 五档的真实格式候选（v0.3 票 04）。--dump-json 本就带 formats，
// 不二次起进程。没有 formats / 没有真视频格式时返回空表（那条目不增强、不钉死）。
// 排序：height≤cap → fps → 编码偏好 av01>VP9>H.264 → https 优先于 m3u8 → tbr；
// 音频另选 bestaudio（非 drc 优先 → abr）。大小实报优先、tbr×时长估算兜底。
QHash<QualityTier, TierFormatCandidate> tierFormatsFromInfo(const QJsonObject &info);

// 条目认下钉死（pinTierFormats）且档是视频且有候选时才给候选；否则 nullopt（走既有 -f）。
std::optional<TierFormatCandidate> pinnedFormatFor(const MediaEntry &entry, const TierSelection &tier);

// info 对象的 subtitles 键 → 人工字幕语言代码（排序，v0.3 票 05）。--dump-json 本就带它，
// 不二次起进程。automatic_captions 整段无视：只收人工字幕，只有自动字幕的条目候选为空。
QStringList subtitleLanguagesFromInfo(const QJsonObject &info);

// 字幕语言清单 → yt-dlp 参数（--write-subs --sub-langs … --convert-subs srt）。
// 空清单返回空表：不下载字幕的下载参数一字不动。清单可含 glob（zh.*,en.*），
// 匹配交给 yt-dlp 自己（2026-12-10 probe-05 实测 zh.*,en.* 命中 zh-CN/zh-TW/en）。
QStringList subtitleArguments(const QStringList &languages);

// 临时区文件名列表 → 这条内容的字幕附件（v0.3 票 05）。命名约定 %(id)s.<lang>.srt
// （probe-05 实测）：前缀 contentId.、后缀 .srt、中段非空。返回排序后的文件名，
// 目录扫描与绝对路径拼接是适配器胶水。
QStringList stagedSubtitleFiles(const QStringList &stagedFileNames, const QString &contentId);

// 临时区文件名列表 → 这条内容的全部文件（v0.3 票 09，取消下载时删净半截产物）。
// 与字幕附件同一条命名约定（%(id)s 开头）：.part 半截媒体、.ytdl 续传账、分流中间态、
// 字幕、结果文件都认「contentId.」前缀。返回排序后的文件名；contentId 空返回空表。
QStringList stagedFilesForContent(const QStringList &stagedFileNames, const QString &contentId);

// Smart Mode 字幕预设（v0.3 票 05，设置窗 yt-dlp 类，默认 None）。
// 解析窗的字幕勾选不走它——那里有真实语言清单，逐条取交集。
enum class SubtitlePreset {
    None,
    ChineseEnglish,
    All,
};

// 名字持久化（照 containerFormatName 先例）：QSettings 存名字不存下标。
QString subtitlePresetName(SubtitlePreset preset);
std::optional<SubtitlePreset> subtitlePresetForName(const QString &name);

// 预设 → 这条条目派发时点名的字幕语言。中文+英文给 glob（zh.*,en.*），匹配交给
// yt-dlp 自己（probe-05 实测命中 zh-CN/zh-TW/en）；全部可用语言 = 该条人工字幕候选。
QStringList subtitleRequestForPreset(SubtitlePreset preset, const MediaEntry &entry);

// 进度行 → 进度事件。以下都返回 nullopt：yt-dlp 自己打的行（[youtube] / [download] /
// [Merger] 等）、status 为 finished 的行（那是「当前这段格式下完了」，多格式合并时会在
// 中途出现，整条完成由 downloadCompleted 报）、以及 status 为 error 的行（失败路径属票 04）。
std::optional<DownloadProgress> parseProgressLine(QStringView line);

// 解析参数。合集类 URL 会展开成条目列表（批量就是靠它），理由与代价写在实现处。
// proxyUrl（v0.3 票 08）：非空时带 --proxy——会配代理的用户几乎都是直连不通的网络
// 环境，解析不走代理则第一步就失败（定案 1）。空串一个字都不加。
QStringList resolveArguments(const QUrl &url, const QString &proxyUrl = {});

// `yt-dlp --version` 的输出 → 版本号。它只打一行（形如 "2026.10.26"），但被包管理器
// 装的 shim 会在前面多打几行告警，所以取第一行非空的、且看起来像版本号的那一行。
// 认不出来返回空串——那时状态卡上省掉版本这一段，不显示"未知"。
QString parseVersionOutput(const QByteArray &output);

// yt-dlp 的 stderr → 失败的种类。
//
// 票 04 留到本票的那个坑：解析失败一律说"检查它是否指向一条公开的内容"，而"要登录态"
// 与"内容真的不可见"的出路完全不同——前者有一条能走通的修复路径，后者没有，
// 混在一句里等于给要 cookie 的那种情况指了一条假的路。
enum class FailureKind {
    LoginRequired,
    Unsupported,
    Unavailable,
    Network,
    TemporaryService,
    AccessDenied,
    PermissionDenied,
    DiskFull,
    Unknown,
};

FailureKind classifyFailure(QStringView backendOutput);

// 两个动作各有一句翻译好的原因（ui.md：<出了什么>。<你可以怎么办>，两句封顶，禁贴 stderr）。
// platform 影响"你可以怎么办"那半句：抖音的登录态在本应用里有入口（设置窗的状态卡），
// 别的平台没有，那种情况下不给一个走不通的指引。
QString resolveFailureReason(QStringView backendOutput, const QString &platform);
QString downloadFailureReason(QStringView backendOutput, const QString &platform);
DownloadFailure downloadFailure(QStringView backendOutput, const MediaEntry &entry);

// 退出码是 0、临时区里却没有产物时的那一句。最常见的原因是没有 ffmpeg、多流合不起来：
// 那种情况下 yt-dlp 只留一条警告就以 0 退出（2026-11-04 实测，yt-dlp 2026.10.26），
// 它报回来的产物路径指向一个从未出生的合并输出——不认这个锚点，行上那句就会
// 怪到临时区头上，把用户指去重试一条永远走不通的路。
QString productMissingReason(QStringView backendOutput);

// 下载参数，档位到 yt-dlp 参数的翻译在这里。
// resultFilePath 是 yt-dlp 用 --print-to-file 写最终产物路径的地方——合并多格式时
// 产物名与扩展名都由 yt-dlp 决定，靠扫目录猜不可靠。
// pinned（v0.3 票 04）：钉死显示的那个格式，-f 写「id+id/既有档位表达式」——候选失效时
// yt-dlp 沿兜底链静默回退。音频档无视它（音频路不动）。
// subtitleLanguages（v0.3 票 05）：非空时带上字幕参数，产物 %(id)s.<lang>.srt 落临时区。
// proxyUrl / limitRate（v0.3 票 08）：非空时分别带 --proxy / --limit-rate。限速只作用于
// 下载进程（解析元数据量小，不加）；--limit-rate 是每进程限速，不是全局限速（定案 4）。
QStringList downloadArguments(const TierSelection &tier,
                              const QString &stagingDirectory,
                              const QString &resultFilePath,
                              const QUrl &url,
                              const QString &ffmpegLocation,
                              std::optional<TierFormatCandidate> pinned = std::nullopt,
                              const QStringList &subtitleLanguages = {},
                              const QString &proxyUrl = {},
                              const QString &limitRate = {});

// ---- 下载代理与限速（v0.3 票 08，设置窗「连接」类）----

// 代理类型三项（定案 5：比照做不照抄多收 HTTP——本地 Clash 类混合端口最常见形态，
// yt-dlp 原生认 http://）。默认 SOCKS5 是调用方的初值，不是这里的翻译规则。
enum class ProxyType {
    Http,
    Https,
    Socks5,
};

// 名字持久化（照 subtitlePresetName 先例）：QSettings 存名字不存下标。
QString proxyTypeName(ProxyType type);
std::optional<ProxyType> proxyTypeForName(const QString &name);

// 已提交字段 → --proxy 的 URL。A 案（定案 5）：地址空（含纯空白）/ 端口非 1–65535 →
// nullopt，调用方红字不提交不持久化、保留上次合法值。账密可空 = 无鉴权段；只有密码
// 没有账号时无从附着，同样无鉴权段。userinfo 里的保留字符 percent-encode。
std::optional<QString> proxyUrlFor(ProxyType type,
                                   const QString &host,
                                   const QString &port,
                                   const QString &user,
                                   const QString &password);

// 限速输入 → 规范化字符串（定案 4）：纯数字或 K/M 后缀（大小写不敏感、允许小数，
// 照 yt-dlp 语法），后缀统一大写。空 / 纯空白 = 不限速（合法，返回空串）。
// 认不出的写法（abc、5G、2MB 等）→ nullopt，调用方红字不生效不持久化。
std::optional<QString> normalizeLimitRate(const QString &text);

} // namespace octograb::ytdlp
