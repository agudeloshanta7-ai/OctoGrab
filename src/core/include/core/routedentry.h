#pragma once

#include <algorithm>
#include <optional>
#include <utility>

#include <QDateTime>
#include <QList>

#include <core/backendid.h>
#include <core/mediaentry.h>
#include <core/ytdlpoutput.h>

namespace octograb {

enum class ActiveDownload { Queued, Downloading, Paused, Processing };

struct ResolveGroup {
    QUrl url;
    int count = -1; // 尚未返回。成功时为去重前条数，零条与失败分开。
    int duplicates = 0;
    QString failure;
    bool running = false;
};

// 一次解析出来的条目，带上它接下来会怎么走。
//
// 路由信息是这一次解析的属性，不是条目的：同一条内容换一个后端下载，出处就跟着换，
// 所以它不进 MediaEntry、也不进 sidecar——库里记的永远是既成事实。
struct RoutedEntry {
    // 默认构造是给 QHash::value() 用的：它要能造一个「什么都没有」的值出来。
    RoutedEntry() = default;

    // routes 可以空：已入库的条目出处是既成事实，没有可选的后端了。
    RoutedEntry(MediaEntry entry, QList<Provenance> routes = {}, bool processed = false)
        : entry(std::move(entry)), routes(std::move(routes)), processed(processed)
    {
    }

    MediaEntry entry;

    // 这一条目能走的后端，第一个是路由表选定的默认（用户覆盖就是在界面上换选其中一项）。
    // 每项带着那个后端在这个平台上会报的出处，界面在还没下载时照它显示出处那一格；
    // 下载完成后的既成事实覆盖它。已入库的条目这里是空的：出处已经是事实，没有可选的了。
    QList<Provenance> routes;

    // 已处理：去重键（平台 + 内容 ID，GLOSSARY.md）已经在媒体库里。
    // 批量解析时此类条目默认不勾选（spec 故事 9），所以重跑同一个合集不会重复下载。
    //
    // 它是服务层算出来的事实，不是界面自己比的：键的定义在核心（微信那条路的键是文件哈希），
    // 而「勾选状态」归界面那一层——与后端覆盖同一个分工（服务层持有事实、模型持有选择）。
    // 库里那条被删掉之后它要变回 false，所以每次库变动都重算。
    bool processed = false;

    // URL-only 载体行（票 17 的直投，票 18 给它定了住所）：承担解析的适配器声明自己的
    // resolve() 只合成载体行时由服务层打上。它是下载的替身、不是可挑选的解析结果，
    // 单链接住主列表，多链接与其它来源一起预览（ADR-0017）。
    bool urlOnly = false;
    // 多链接才分组。来源是粘贴的链接，可能与每一集自己的 sourceUrl 不同。
    int sourceGroup = -1;
};

// 与条目上的格式候选、字幕语言、音频格式一起，在服务接受请求时固定。
struct TaskOptions {
    TierSelection tier;
    FormatSelection format;
    bool embedSubtitles = false;
    QDateTime created;
    int retries = 0;
    // 上次提交的选择。失败后可在请求上另选后端，覆盖不计作同后端重试。
    BackendId backend = BackendId::YtDlp;
    bool confirmDirect = false; // 仅本次找回的直投需逐条确认，重新启动时重新判断。
    bool submissionUncertain = false;
    bool localProcessing = false; // 已收到产物，后续只核对本地文件，不再访问来源。
    int automaticRetries = 0;
    qint64 retryAtMs = 0;
    bool separateStreams = false; // 仅用于合并空间估算，不保存或复用临时格式 ID。
};

// 一次下载请求：一条条目，加上用户为**这一条**换选过的后端（覆盖，GLOSSARY.md）。
// backend 为空就按路由表走。
//
// 单条下载与批量下载共用这一个形状，于是两者的语义不会跑偏：批量不是「把覆盖丢掉、
// 全部按默认后端下」，用户在某一行的出处那一格换选过后端，勾选批量时那一条照样照他选的走。
struct DownloadRequest {
    DownloadRequest(MediaEntry entry, std::optional<BackendId> backend = std::nullopt)
        : entry(std::move(entry)), backend(backend)
    {
    }

    MediaEntry entry;
    std::optional<BackendId> backend;
    // 收下后 backend 是实际选定的首选后端。再次提交这份请求即按原参数重试。
    std::optional<TaskOptions> options;

    bool missingSource() const { return !(options && options->localProcessing) && entry.missingSource(); }
};

// Smart Mode 直下的入队判定（票 16，ADR-0009；v0.3 票 03 修订：合集不再豁免）。
// 开关开着时领走解析结果里**全部未处理**的条目——单条、合集、dtk 主页批、直投载体行
// 一视同仁，去重后全入队。已处理（去重键已在库）不领：与批量勾选「已处理行不可勾」
// 同一口径，重粘已在库的链接不悄悄重下。
//
// backend 传 nullopt：自动入队时还没有行，也就没有「覆盖」可言，由服务层按路由表决定。
inline QList<DownloadRequest> smartModeRequests(const QList<RoutedEntry> &entries)
{
    QList<DownloadRequest> requests;
    for (const RoutedEntry &routed : entries) {
        if (!routed.processed && routed.sourceGroup < 0)
            requests.append(DownloadRequest{routed.entry});
    }
    return requests;
}

// 解析结果的住所判定（票 18，ADR-0011；v0.3 票 03 随 Smart Mode 放宽）：需要挑选的
// 解析结果才开解析窗。开关开着时未处理行全被直下领走（单条 / 合集一视同仁），没有挑选
// 发生、不开窗；关掉则全是批次（批次只住窗口）。全已处理（无行可领）开着也开——
// 「都已在库」是用户该看到的信息。直投的载体行永不进窗。零条也算开：
// 失败原因与「没解析出条目」的空态住窗口里，窗口留着等用户手动关。
inline bool resolveOpensWindow(const QList<RoutedEntry> &entries, bool smartMode)
{
    if (!entries.isEmpty() && entries.first().sourceGroup >= 0)
        return true;
    if (std::ranges::any_of(entries, [](const RoutedEntry &entry) { return entry.urlOnly; }))
        return false;
    if (!smartMode)
        return true;
    // 与 smartModeRequests 共享同一判据：无行可领（全已处理 / 零条）才开。
    return smartModeRequests(entries).isEmpty();
}

// 解析窗勾选在这一条上点名的字幕（v0.3 票 05）：勾选 ∩ 该条候选。批量里各条语言
// 不齐——缺的静默跳过、不连坐；空勾选 = 不下载字幕。音频门禁由会话叠（它才知道当前类型）。
inline QStringList subtitleRequestsForSelection(const QStringList &selection,
                                                const MediaEntry &entry)
{
    QStringList requests;
    for (const QString &language : selection) {
        if (entry.subtitleCandidates.contains(language))
            requests.append(language);
    }
    return requests;
}

inline QStringList previewSubtitles(const MediaEntry &entry, const TierSelection &tier,
                                    bool smart, ytdlp::SubtitlePreset preset,
                                    const QStringList &selection)
{
    if (tier.mediaType != MediaType::Video)
        return {};
    return smart ? ytdlp::subtitleRequestForPreset(preset, entry)
                 : subtitleRequestsForSelection(selection, entry);
}

} // namespace octograb
