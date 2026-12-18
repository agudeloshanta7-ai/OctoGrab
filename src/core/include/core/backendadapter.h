#pragma once

#include <optional>

#include <QList>
#include <QObject>
#include <QUrl>

#include <core/backendid.h>
#include <core/mediaentry.h>
#include <core/tier.h>

namespace octograb {

// 下载进度事件。数值一律照后端报的原样传，不做补间也不做估算：
// 界面直接显示，速度读数才不会滞后于真实进度。
struct DownloadProgress {
    QString platform;
    QString contentId;
    qint64 downloadedBytes = 0;
    std::optional<qint64> totalBytes;
    std::optional<double> bytesPerSecond;
    std::optional<int> secondsRemaining;
};

// 一个产物：临时区里的一个文件，加上它自己的元数据。
//
// 单条链接的后端一次只报一个，元数据就是这次下载请求的那个条目。直投的抖音后端一次 run
// 落下整批（作者主页链接正是一批），每条的元数据由上游落下的逐作品 JSON 给——请求里那条
// 只是个没有元数据的载体行（票 17，ADR-0010），拿它入库会把整批的标题都写成同一个链接。
struct DownloadArtifact {
    MediaEntry entry;
    QString stagedFilePath;
    // 字幕附件（v0.3 票 05）：临时区里这条内容的 .srt 绝对路径。不是独立产物——
    // 不成库条目，入库时随媒体搬成同主名 .<lang>.srt。无字幕的后端恒空。
    QStringList subtitleFiles;
};

// 下载完成事件：产物仍在临时区，出处已由适配器确定。
struct DownloadOutcome {
    QString platform;
    QString contentId;
    // 这次 run 的全部产物。空 = 一个都没有，那时 emptyRunNotice 得给出说法。
    QList<DownloadArtifact> artifacts;
    Provenance provenance;
    // 一个产物都没有、而后端认为这不是失败时，它自己要说的那一句（票 17：上游认这条链接
    // 已在它自己的下载历史里）。它是 info 级而不是失败——不需要用户修复任何东西，
    // 所以不走 downloadFailed 那条路（那条会在行上留一个 danger 色的失败态与「重试」）。
    QString emptyRunNotice;

    // 产物里有没有一条就是这次请求的条目本身（平台 + 内容 ID 相同）。常规后端恒真——
    // 产物即请求条目；直投的一次 run 落下整批、各有各的内容 ID，恒假。
    // 服务层据此认出占位行（票 17）：键对不上的那一行不会被任何库行吸收（票 05 的吸收靠同键）。
    bool artifactsIncludeTheRequest() const
    {
        for (const DownloadArtifact &artifact : artifacts) {
            if (artifact.entry.platform == platform && artifact.entry.contentId == contentId)
                return true;
        }
        return false;
    }
};

// 解析失败，保留来源链接用于识别路由和回退。
struct ResolveFailure {
    QUrl requestUrl;
    QString reason;
};

// 下载失败。platform + contentId 认条目，与完成事件同一把钥匙。
struct DownloadFailure {
    QString platform;
    QString contentId;
    QString reason;
    bool submissionUncertain = false;
    bool transient = false; // 仅后端确认整次下载可安全再试时设置。
    bool loginRequired = false;
    bool diskFull = false; // 本机写入失败，队列需等用户腾出空间。
};

inline bool reportsDiskFull(QStringView output)
{
    return output.contains(u"no space left", Qt::CaseInsensitive)
        || output.contains(u"disk full", Qt::CaseInsensitive)
        || output.contains(u"not enough space on the disk", Qt::CaseInsensitive)
        || output.contains(u"磁盘空间不足");
}

// 适配器：封装单个后端、向其实现统一接口的模块。每个后端独享一个适配器。
// 适配器在其内部完成档位翻译、后端参数构造与后端原始输出解析，向上只报告统一的事件。
//
// 与 ADR-0002 冲突，显式记下而非静默覆盖：下面这个形状只覆盖「可 URL 驱动」的后端
// （解析 URL → 条目列表，下载条目 → 完成事件）。微信适配器是代理模式，既不实现这两个
// 动作，其产物也没有 URL 与内容 ID，因此进不了这个接口、也进不了按 sourceUrl 分派的服务层。
// 接入微信后端时需要另一种适配器形状，届时再按真实需求设计，不在此预先抽象。
class BackendAdapter : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;

    virtual BackendId id() const = 0;

    // 适配器按平台声明自己处理哪些 URL，主程序据此把链接分派给某个适配器。
    virtual bool accepts(const QUrl &url) const = 0;

    // 能不能承担「解析」这个动作。默认能：真去问后端要元数据。
    //
    // douyin-downloader 也答能，但它兑现的方式不一样（票 17，ADR-0010）：上游的 CLI 一跑就是
    // 下载、没有「只取元数据」那一步，而 yt-dlp 对抖音恒被门禁与登录态挡住，所以它的
    // resolve() 不发任何请求，只合成一条没有元数据的 URL-only 载体行交给下载。
    // 于是「解析」在这个后端上是直投入口，不是元数据解析——语义按平台分岔是 ADR-0010 记下的代价。
    virtual bool canResolve() const { return true; }

    // resolve() 产出的是不是 URL-only 载体行（票 17 的直投）。默认不是：真去问后端要元数据。
    // 这是适配器自己的知识——服务层据此在解析结果上打 urlOnly 标记（票 18 靠它把载体行
    // 分进主列表而不是解析窗），界面那一层在解析开始之前就问服务层「这一次是不是直投」，
    // 直投不开解析窗（ADR-0011：需要挑选的解析结果才开窗）。
    virtual bool resolvesToUrlOnly() const { return false; }

    // 失败之后要不要自动回退到通用后端（GLOSSARY.md「回退」）。默认要。
    //
    // douyin-downloader 答不要（票 17，ADR-0010）：两个后端对抖音实测必败，回退只是白等一轮，
    // 而穷尽之后的最终话术会是通用后端那句误导句。手动覆盖与路由表不受影响——那是「覆盖」，
    // 由人发起，不是「回退」。
    virtual bool fallsBackToGeneric() const { return true; }

    // 这个后端在这个平台上下到的东西，出处会是什么。下载完成事件里报的就是它，界面在还没
    // 下载时也照它显示那一格——同一个适配器算两次，预告与既成事实不会跑偏。
    virtual Provenance provenanceFor(const QString &platform) const = 0;

    // 这个后端支不支持某一档（spec 档位节：某档是否可用随当前路由到的后端动态变化）。
    //
    // 默认全支持：不支持是例外，由那个适配器自己说——它是唯一知道自己能把档位翻译成什么
    // 后端参数的人（douyin 没有音频档、质量阶梯最高 1440p）。服务层不维护一张跨后端的表，
    // 否则加一个后端就要改两处，而漏掉的那一处表现为"选了但没兑现"。
    virtual TierSupport supportsMediaType(MediaType mediaType) const
    {
        Q_UNUSED(mediaType);
        return {};
    }
    virtual TierSupport supportsQuality(QualityTier quality) const
    {
        Q_UNUSED(quality);
        return {};
    }

    // 能不能对一条在飞的下载做「杀进程 + 同参重启续传」（v0.3 票 09 的暂停/恢复/取消）。
    // 默认不能：这是例外，由那个适配器自己说——探针 09 实测只有 yt-dlp 路成立
    //（.part 断点续传是上游文档化特性），douyin 杀进程 = 整批取消、微信没有逐条进程、
    // dtk 是服务端下载，三路各自灰掉 + 原因 tooltip，不装作全能。
    virtual bool canPauseDownloads() const { return false; }
    // 仅计可确认归属的临时产物。无法安全清理的后端不提供估算。
    virtual qint64 discardableBytes(const QString &, const QString &) const { return 0; }
    // 只接受本后端能核实归属的临时目录标识，不从队列读取绝对路径。
    virtual void restoreStaging(const MediaEntry &, const QString &) {}

    // 杀掉这一条在飞的下载进程（暂停与取消共用的接缝，v0.3 票 09）。
    // 被杀的进程此后不再发任何事件（进度 / 完成 / 失败全吞掉）——状态迁移由服务层驱动：
    // 暂停 = 杀 + 留半截产物 + 行转已暂停；取消 = 杀 + 删半截产物 + 行回未下载。
    // discardStagedFiles 为真时只清理可确认归属的临时文件，没有在飞进程时只删文件。
    // 不支持的后端默认什么都不做——服务层先问 canPauseDownloads，不会递到这里。
    virtual void cancelDownload(const QString &platform,
                                const QString &contentId,
                                bool discardStagedFiles)
    {
        Q_UNUSED(platform);
        Q_UNUSED(contentId);
        Q_UNUSED(discardStagedFiles);
    }

    // 解析成功和失败都原样回传 requestId，区分同一链接清空重贴和重试前后的请求。
    virtual void resolve(const QUrl &url, quint64 requestId = 0) = 0;
    // 清空预览时停止仍在工作的解析，不影响同一后端的下载。同步适配器无需处理。
    virtual void cancelResolve(quint64) {}
    virtual void download(const MediaEntry &entry, const TierSelection &tier) = 0;

signals:
    void stagingReady(const QString &platform, const QString &contentId, const QString &token);
    void resolved(const QUrl &requestUrl, const QList<MediaEntry> &entries, quint64 requestId);
    void downloadProgressed(const DownloadProgress &progress);
    void downloadCompleted(const DownloadOutcome &outcome);

    // 失败一律带一句适配器翻译好的原因。ui.md 把文案格式定死了（<出了什么>。<你可以怎么办>，
    // 两句封顶），并禁止贴后端 stderr 与错误代码——翻译归适配器，界面只消费翻译结果。
    void resolveFailed(const ResolveFailure &failure, quint64 requestId);
    void downloadFailed(const DownloadFailure &failure);
};

} // namespace octograb

// 这些事件要能跨 QSignalSpy 与（将来）C++/QML 边界传递。
Q_DECLARE_METATYPE(octograb::DownloadProgress)
Q_DECLARE_METATYPE(octograb::DownloadOutcome)
Q_DECLARE_METATYPE(octograb::ResolveFailure)
Q_DECLARE_METATYPE(octograb::DownloadFailure)
