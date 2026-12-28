#pragma once

#include <functional>
#include <optional>

#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <QUrl>

#include <core/backendadapter.h>
#include <core/coverfetcher.h>
#include <core/downloadqueue.h>
#include <core/format.h>
#include <core/medialibrary.h>
#include <core/mediatranscoder.h>
#include <core/router.h>
#include <core/routedentry.h>
#include <core/thumbnailextractor.h>
#include <core/tier.h>
#include <core/wechatadapter.h>

namespace octograb {

struct QueueSummary {
    qsizetype running;
    qsizetype waiting;
    qsizetype paused;
    qsizetype failed;
    qsizetype awaitingConsent; // 已暂停中仅等待本次启动确认的数量。
    qsizetype downloading;
    std::optional<double> bytesPerSecond;
};

struct QueueResult {
    int succeeded = 0;
    int failed = 0;
    int needsAttention = 0;
    int skipped = 0;

    friend bool operator==(const QueueResult &, const QueueResult &) = default;
};

struct VolumeSpace {
    QByteArray volume;
    qint64 available = -1; // 无法读取余量时仍允许下载。
};

struct SpaceEstimate {
    qint64 stagingBytes = 0;
    qint64 libraryBytes = 0;
    int unknownCount = 0;
    qint64 stagingAvailable = -1;
    qint64 libraryAvailable = -1;
    bool sharedVolume = false;

    bool insufficient() const;
};

// 应用服务层：主接缝。对外只暴露用户动作与媒体库状态，适配器在其后注入。
class ApplicationService : public QObject
{
    Q_OBJECT
public:
    explicit ApplicationService(MediaLibrary library,
                                HttpTransfer *coverTransfer = nullptr,
                                const QString &coverCacheDirectory = {},
                                MediaTranscoder *transcoder = nullptr,
                                QObject *parent = nullptr,
                                std::function<qint64()> now = QDateTime::currentMSecsSinceEpoch);

    ~ApplicationService() override;

    // 适配器注入点。
    void addAdapter(BackendAdapter *adapter);

    // 适配器与当前连接设置就绪后调用一次。先让界面接手，再按启动偏好继续。
    QList<QueueRecord> restoreQueue(const QString &path, const QString &stagingRoot = {});
    RoutedEntry restoredEntry(const DownloadRequest &request) const;
    void continueRestoredDownloads();
    QueueSummary queueSummary() const;
    // 关闭确认后调用。保存失败时仍可继续使用当前队列。
    bool saveAndShutdown(bool allowUnsaved = false);

    // 代理后端的注入点（ADR-0002 的另一种适配器形状）。
    //
    // 它没有"解析 URL / 下载条目"这两个动作，所以进不了上面那个接口，也不参与路由：
    // 视频号没有 URL 入口，粘进来的链接一条也不会分派给它。服务层从它这儿只收一件事——
    // 临时区里出现了一个写完的产物，收到就入库（规范命名 + sidecar + 哈希去重键）。
    // 代理的起停与状态不经过服务层，那是设置窗与工具条直接问适配器的事。
    void addWeChatAdapter(WeChatAdapter *adapter);

    const MediaLibrary &library() const;
    const QList<RoutedEntry> &resolvedEntries() const;

    // 有一次解析在飞。界面据此显示骨架行，而这个状态只能由服务层给：真适配器是异步的、
    // 测试里的假适配器是同步的，调用方按「调用前设真、事件里设假」推断，在同步那条路上
    // 会在事件已经发完之后才把标志立起来，于是永远收不了尾。
    bool isResolving() const;

    // 最近一次解析为什么没成。回退穷尽之后才有值；每次新解析开始时清空。
    // 空串是「后端说没有条目」而不是失败，界面上两种说法不一样。
    QString resolveFailureReason() const;

    // 改路由默认表（spec 故事 34）。改完立刻对界面生效：已经解析出来的条目列表会按新表
    // 重算能走哪些后端，之后的每一次解析也按新表走。
    bool setRouteDefault(const QString &platform, BackendId backend);

    // 现在这个平台的默认后端是谁。设置窗的路由表要显示它，持久化也要按平台存。
    BackendId routeDefault(const QString &platform) const;

    // 路由表编辑器要的候选：接得了这个平台的后端，按注册顺序。
    // 适配器只按 URL 声明自己接不接，所以这里要一条代表性链接
    // （platform.h 的 sampleUrlForPlatform）；链接无效就返回空表。
    QList<BackendId> candidateBackends(const QUrl &sampleUrl) const;

    // 工具条那两个下拉要的档位可用性（票 06）。上下文是「已解析的这批条目按路由表会走的后端」：
    // 一批里只要有一个后端兑现不了这一档，这一档就不可用，原因是第一个说"不"的后端给的那一句。
    //
    // 还没有已解析条目时一律可用：那时没有上下文，说"不可用"就是凭空造一个限制，
    // 界面上会表现为一个从开机起就灰着的下拉项。
    //
    // 每行取的是路由表选定的默认后端，用户在出处那一格的覆盖不算进来：覆盖是单行的选择，
    // 而工具条上的档位是用在整批上的，让一行去改整个下拉会让它随着勾选与覆盖闪。
    // 代价是把某一行覆盖成通用后端，也不会让工具条上灰掉的那一档亮回来。
    TierSupport mediaTypeSupport(MediaType mediaType) const;
    // 分组预览按已勾选条目的实际后端限制档位，空选择不限制。
    void setPreviewBackends(const QList<BackendId> &backends) { m_previewBackends = backends; }
    TierSupport qualitySupport(QualityTier quality) const;

    // 换库目录。文件不跟着搬——库目录是唯一事实来源，搬文件等于替用户做一次他没要求的迁移。
    // 换完立刻按新目录重建索引，所以界面上看到的库会整个换掉。
    void setLibraryDirectory(const QString &directory);
    // 归档命名与分目录（v0.6 票 03 / 04）：转发给库，入库时按当前设置生效。
    // 设置入口归票 05；已落盘落点的任务不随设置漂移（ADR-0017）。
    bool setNamingPattern(const QString &pattern);
    void setDirectoryRule(DirectoryRule rule);
    void setSpaceProbe(std::function<VolumeSpace(const QString &)> probe);
    SpaceEstimate previewSpace(const QList<DownloadRequest> &requests,
                               const TierSelection &tier, const FormatSelection &format) const;
    bool spaceBlocked() const { return m_spaceBlocked; }
    void continueAfterSpace();

    // 适配器背后的可执行文件与自备目录换了（设置窗改的、或供给刚装好）。
    // 路由与"哪个后端能用"随之变，所以要重算已经解析出来的那些条目。
    void backendsChanged();

    // 托管 ffmpeg 的可执行文件（票 20，ADR-0012）：首帧抽帧只认这一份，空串 = 缺失。
    // 路径从缺到有的那一刻对存量缺图库行跑一轮补齐（rebuild 之后的独立一步，只新增 jpg）；
    // 缺失时静默跳过，ffmpeg 到位后自然自愈。
    // 票 22（ADR-0014）起也递给转换器：从有到缺时排队中的转换任务走失败路（原文件入库）。
    void setFfmpegPath(const QString &path);

    // 格式选择（票 22，ADR-0014）：全局当前选择，微信路产物入库时快照它；
    // URL 下载路在收下时快照（downloadBatch 的参数），后改不影响在飞与排队。
    void setFormatSelection(const FormatSelection &format);
    // 音频输出格式（v0.3 票 06）：全局当前选择，微信路音频产物入库时快照它；
    // URL 下载路认条目上的派发承诺（requestedAudioFormat），承诺缺席时退到这份全局值。
    // 与视频格式选择互不覆盖（类型来回切各自记住）。
    void setAudioFormat(AudioFormat format);
    // 格式盒子可用性：ffmpeg 缺失时不可用 + 原因短语（照 TierSupport 先例）。
    // v0.3 票 06 起音频也参与转换，可用性只问 ffmpeg，不再按类型叠原因。
    TierSupport formatSupport() const;

    // 字幕嵌入开关（v0.3 票 05）：全局，持久化由 AppSession 做。开着且有外挂字幕、
    // 最终封装是 MP4/MKV 时随转换一次 ffmpeg mux 进容器；其它容器静默缺席（外挂照留），
    // 失败保留外挂 + notice（照票 22 政策）。嵌入成功后外挂也保留（定案 4）。
    void setEmbedSubtitles(bool embed);
    bool embedSubtitles() const;

    // 同时在飞的下载上限（v0.3 票 08，原硬编码 3 收进配置）：1–8 默认 3，越界收到边界。
    // 四后端共用的全局队列。调大即泵队列多起；调小不取消在飞，自然跑完落到新上限。
    void setMaxConcurrentDownloads(int count);

    // 用户动作。没有适配器接受该 URL 时返回 false。
    bool resolveUrl(const QUrl &url);
    bool resolveUrls(const QList<QUrl> &urls);
    bool appendUrls(const QList<QUrl> &urls);
    bool retrySource(int index);
    void clearPreview();
    const QList<ResolveGroup> &resolveGroups() const { return m_resolveGroups; }
    QHash<QString, ActiveDownload> activeDownloads() const;
    QString webDownloadConflict(const MediaEntry &entry, const QString &replaceKey = {}) const;
    // 这一次解析是不是直投（票 18）：承担解析的适配器（路由顺序里第一个 canResolve 的）
    // 声明自己只合成 URL-only 载体行。解析开始之前就要问——直投全程不开窗，开关关时
    // 解析窗在解析一开始就开（ADR-0011），等结果到达再决定就晚了。没有适配器接这条链接时返回 false。
    bool resolveIsDirectInjection(const QUrl &url) const;
    // backend 是用户覆盖（GLOSSARY.md：覆盖由人发起，回退由失败处理发起）。不给就按路由表走。
    // format 是收下那一刻的格式快照（票 22）：不给 = 保持原样，现有调用一字不变。
    bool download(const MediaEntry &entry,
                  const TierSelection &tier,
                  std::optional<BackendId> backend = std::nullopt,
                  const FormatSelection &format = {});
    // 批量（spec 故事 8）：一次用户动作收下勾选的那些条目，返回真收下的那几项
    //（跳过重复和没有后端接的请求）。界面须在 downloadsAccepted 时标记排队，以免覆盖同步失败。
    // 收下不等于起了进程：见 m_queued 的说明。
    QList<DownloadRequest> downloadBatch(const QList<DownloadRequest> &requests,
                                         const TierSelection &tier,
                                         const FormatSelection &format = {});
    // 删除条目：库路径在库里唯一，就拿它认条目（界面递行号的话，模型一重排行号就指错人）。
    // 媒体文件与 sidecar 一起移除；删不掉时返回 false，条目留在库里。
    bool removeFromLibrary(const QString &libraryPath);

    // 未派发时直接操作队列。在飞时要求后端支持停止，暂停保留临时文件并让出名额。
    bool pauseDownload(const QString &platform, const QString &contentId);
    void updateRetries();
    bool retryNow(const QString &key, qint64 retryAtMs);
    // 恢复一条已暂停的下载：同参重新入队等名额（定案 7，尊重并发上限，不立即起进程），
    // 派发承诺（档位/格式/钉死/字幕/音频格式）原样继承。续传失败走既有失败态。
    bool resumeDownload(const QString &platform, const QString &contentId);
    bool confirmDirectDownload(const QString &key, BackendId backend = BackendId::DouyinDownloader);
    // 仅在用户确认新候选或新清单后调用。已暂停任务更新地址后仍等用户恢复。
    bool replaceWebSource(const QString &key, WebMedia media);
    // 调用方先确认进度损失。取消不记为失败。
    bool cancelDownload(const QString &platform, const QString &contentId);
    // 目标是另一个等待任务的键或 first/last。返回实际派发顺序，任一任务已离队则拒绝。
    QStringList moveQueued(const QString &key, const QString &destination);
    qint64 discardableBytes(const MediaEntry &entry) const;
    void forgetFailedTasks(const QList<MediaEntry> &entries);

    // ---- 导出 / 导入下载列表（v0.3 票 07，对齐 4KVD+）----
    //
    // 导出 = 聚合 sidecar：全部库条目按库序（最近入库在前）写进单个 JSON 信封
    // {"version":1,"entries":[...]}，每条与盘上 sidecar 字节形状一致（缺值整段省略、
    // 绝对路径不进）。无视 tab/搜索/排序，非库行不导。写失败返回 false。
    bool exportLibrary(const QString &filePath) const;

    // 导入的产出与三段计数（定案 5）。ok=false 是整文件坏（读不出 / 不是 JSON / 顶层形状
    // 不对 / version 认不出），failureReason 是可直接显示的一句；个别条目坏只跳过那一条。
    struct LibraryImport {
        bool ok = false;
        QString failureReason;
        // 校验通过、去重键不在库里的新条目（文件内同键只收第一条）。routes 已按路由表算好，
        // processed=false、urlOnly=false——它们是会话态待下载行，不是库记录、不触发下载。
        QList<RoutedEntry> entries;
        int absorbed = 0; // 去重键已在库（不生第二行）
        int skipped = 0;  // 坏条目（硬门槛缺一）
    };
    // 导入：FileDialog 选中的 JSON → 校验形状 → 按去重键吸收。只读文件与库、算路由，
    // 不改任何既有状态（注入主列表待下载行由界面层做，撞既有非库行在那里静默吸收）。
    LibraryImport importLibrary(const QString &filePath) const;

signals:
    void spaceBlockedChanged();
    void resolvingChanged();
    void activeDownloadsChanged();
    void queueFinished(QueueResult result);
    void queueWarning(const QString &message);
    // 解析出的条目列表变了：一次新解析开始时清空、解析结果到达时重填。
    // QML 绑不上 const 引用，条目列表要有通知才算能被界面消费。
    void resolvedEntriesChanged();
    void libraryChanged();
    // 先创建并标记界面行，再启动可能同步失败的后端。
    void downloadsAccepted(const QList<DownloadRequest> &requests);
    void downloadStarted(const QString &platform, const QString &contentId, Provenance provenance);
    void downloadProgressed(const DownloadProgress &progress);
    // 回退穷尽之后才发。回退本身是内部过程，界面上不单独标（ui.md 状态与反馈 1）。
    void downloadFailed(const DownloadFailure &failure);
    void downloadRetryChanged(const QString &platform, const QString &contentId, int seconds,
                              const TaskOptions &options, const QString &reason);
    // 暂停/恢复/取消三态（v0.3 票 09）：行上分别是「已暂停」（进度冻结）、回排队态、
    // 回未下载态。取消不是失败（ui.md 状态与反馈 5），所以不走 downloadFailed。
    void downloadPaused(const QString &platform, const QString &contentId);
    void pausedWebSourceUpdated(const DownloadRequest &request);
    void directSourceUpdated(const DownloadRequest &request);
    void downloadResumed(const QString &platform, const QString &contentId);
    void downloadCancelled(const QString &platform, const QString &contentId);
    // 一次下载跑完了、一个产物都没有，而后端认为这不是失败（票 17：抖音上游认这条链接已在
    // 它自己的下载历史里）。文案是适配器翻译好的那一句，界面只负责把它说出来，而且是 info 级——
    // 它不需要用户修复任何东西，所以不走 downloadFailed 那条路（那条会在行上留一个失败态）。
    void downloadProducedNothing(const QString &notice);
    void ingestFailed(const QString &reason);
    // 一条已解析条目被服务层收走了，因为它那次下载已经收尾、而产物里没有一条接得上它
    //（票 17 的直投占位行：内容 ID 是链接的哈希，与任何入库产物都对不上）。
    // 界面据此把那一行标记成已收尾——它的模型本来会留住「还在飞」的行。
    // 一定排在 resolvedEntriesChanged 之前发。
    void resolvedEntryRetired(const QString &platform, const QString &contentId);
    // 转换三态（票 22，ADR-0014）：产物进了转换队列（行显「等待转换」）、
    // 转换进度（percent 0–99，-1 = 刚开始或探不到时长）、转换失败（行内 notice 由界面层说）。
    // ffmpegMissing 分开两种话术：「ffmpeg 缺失」与「转换失败」，都保留原文件入库。
    void conversionQueued(const QString &platform, const QString &contentId);
    void conversionProgressed(const QString &platform, const QString &contentId, int percent);
    void conversionFailed(bool ffmpegMissing);

private:
    // 一次下载尝试：收下之后先在队列里等名额，起到进程上就在 m_running 里。
    // 回退要拿同一个档位再跑一次通用后端，而失败事件里不带档位，所以档位记在这里。
    // 是列表不是单个值：用户连点两行的下载，同一时刻就有两次在飞。
    struct Attempt {
        BackendAdapter *adapter;
        MediaEntry entry;
        TaskOptions options;
        bool started = false;
        qint64 downloadedBytes = 0;
        std::optional<qint64> totalBytes;
        bool awaitingConsent = false;
        QString stagingToken;
        std::optional<dtk::RemoteDownload> remote;
        QList<IngestProduct> products;
        QString retryReason;
        std::optional<int> retrySeconds; // 尚未通知为空。倒计时归零后仍须等派发名额。
        std::optional<double> bytesPerSecond;

        QueueRecord record(QueueState state, const QString &failure = {}) const;
    };

    // 一次 run 的入库账（票 22）：产物可能先经转换再入库，载体行退役与通知要等
    // 最后一条产物落定才发。pending 是还没入库的产物数，落定一条减一，归零收尾。
    struct PendingRun {
        QString platform;
        QString contentId;
        bool carrierRow = false;
        int total = 0;
        int pending = 0;
        int ingested = 0;
        std::optional<QueueRecord> task;
    };
    // 一个在转换队列里的产物：认临时文件路径（唯一），收尾时拿它找回条目与 run。
    struct PendingArtifact {
        int runId = 0;
        qsizetype index = 0;
        bool restoring = false;
        qint64 sourceBytes = 0;
    };

    // 路由顺序：路由表选定的那个在前，其余能接这条链接的按注册顺序跟在后面。
    QList<BackendAdapter *> adaptersInRouteOrder(const QUrl &url, const QString &platform) const;
    // 承担解析的适配器：路由顺序里第一个 canResolve 的。没有就 nullptr。
    BackendAdapter *resolveAdapterFor(const QUrl &url) const;
    void queueSources(int first, int end);
    void pumpSources();
    void finishSource(int index, const QString &failure = {});
    int takeSource(quint64 requestId, BackendAdapter *adapter, const QUrl &url);
    BackendAdapter *adapterWithId(BackendId id) const;
    // 这一条该由谁下：给了 backend 就是用户覆盖，否则按路由表。
    // 覆盖指到一个接不了这条链接的后端上、或压根没有后端接它时返回 nullptr。
    BackendAdapter *adapterForEntry(const MediaEntry &entry,
                                    std::optional<BackendId> backend) const;
    // 发信号那个适配器之外的通用后端，且它得接得了这条链接。
    // 它自己就是通用后端、或压根没注册时返回 nullptr：回退只有专用 → 通用这一个方向。
    BackendAdapter *genericFallback(BackendAdapter *failed, const QUrl &url) const;
    QList<Provenance> routesFor(const QUrl &url, const QString &platform,
                                bool groupedDirect = false) const;
    // 已解析的这批条目按路由表会走的后端，去重、按注册顺序。档位可用性照它算。
    QList<BackendAdapter *> routedAdapters() const;
    void recomputeRoutes();
    // 已处理标记跟着库走：入库一条、删掉一条、换库目录，都要重算已经解析出来的那些条目。
    void recomputeProcessed();
    // 只改标记、不发通知：调用方还要接着改别的（直投的载体行消失），一次变动发一次通知就够。
    void markProcessed();
    // 把已解析列表里的那一条去掉。直投的载体行在 run 结束时消失靠的是它（票 17）：
    // 载体行的内容 ID 是链接的哈希，与任何入库产物的键都对不上，
    // 所以票 05 那套「入库后被库行吸收」的机制收不走它。真去掉了一条才返回 true。
    bool dropResolvedEntry(const QString &platform, const QString &contentId);
    // 把队列里的条目补进空出来的名额，直到名额用完或队列空。
    void pumpQueue();
    bool hasSpaceFor(const Attempt &next) const;
    void setSpaceBlocked(bool blocked);
    bool saveQueue();
    void recoverDirectSource(const MediaEntry &entry);
    void discardProgress(const MediaEntry &entry);
    // 对库索引里所有缺图的库行入队抽首帧（票 20）。顺序跟库索引一致（最近入库在前）；
    // ffmpeg 缺失时队列什么都不收，等于这一步没发生。
    void backfillThumbnails();
    // 入库后给这一条安排预览图（票 21）：临时区有现成封面就转正成同主名 jpg，没有就抽首帧。
    // 不挡入库——条目先登记、行先出现，封面/首帧落盘后再刷新那一行。
    void queueThumbnailFor(const MediaEntry &ingested);
    // 把一张封面写成库条目的同主名 jpg（覆盖旧图）并登记到索引。失败返回 false。
    bool placeLibraryCover(const QString &coverPath, const QString &libraryPath);

    // 入库接缝（票 22，ADR-0014）：三条后端路的产物都从这里进库。要转换的先进转换队列
    // （行显等待转换），转换收尾再入库；不要转换的（保持原样/音频/ffmpeg 缺失）直接入库。
    int newRun(const QString &platform, const QString &contentId, bool carrierRow, int total);
    void processProducts(QueueRecord task, bool restoring = false);
    void beginIngest(PendingArtifact artifact);
    // 进转换队列的统一接缝（票 22/06）：记账 + 排队通知（含直投载体行镜像）+ 入队。
    void queueConversion(ConversionJob job, PendingArtifact artifact);
    void ingestArtifact(PendingArtifact artifact, const QString &path);
    void finishArtifact(int runId);
    // 最后一条产物落定：载体行退役 + 已处理标记 + 通知，一次收尾只发一次（票 17 的时序原样继承）。
    void finalizeRun(int runId);

    std::optional<Attempt> takeRunning(BackendAdapter *adapter,
                                       const QString &platform,
                                       const QString &contentId);
    // 按去重键找尝试（不摘账）：pause/cancel 先问能力再决定摘不摘。adapter 非空时
    // 还要求是同一个适配器（takeRunning 认迟到事件用）。找不到返回 end()。
    QList<Attempt>::iterator peekAttempt(QList<Attempt> &list,
                                         const QString &platform,
                                         const QString &contentId,
                                         BackendAdapter *adapter = nullptr);
    // 按去重键找并摘账：暂停/恢复/取消与 takeRunning 共用的形状。
    std::optional<Attempt> takeAttempt(QList<Attempt> &list,
                                       const QString &platform,
                                       const QString &contentId);

    MediaLibrary m_library;
    Router m_router;
    QList<BackendAdapter *> m_adapters;
    QList<RoutedEntry> m_resolvedEntries;
    QList<Attempt> m_running;
    // 收下但还没起的下载。全选一个几百条的频道不能起几百个子进程：后端会被平台限流，
    // 磁盘与内存也扛不住。同时在飞的上限可配（setMaxConcurrentDownloads），默认 3——
    // 桌面下载器的通行值（对标的 4K Video Downloader+ 同款默认）。
    QList<Attempt> m_queued;
    // 已暂停的尝试：未派发或已停止进程，恢复时原参重新入队。
    QList<Attempt> m_paused;
    QList<QueueRecord> m_failed;
    QueueResult m_batchResult;
    QHash<QString, bool> m_batchFailures; // 本轮失败的任务键 → 是否需要用户介入。
    QTimer m_completionCheck;
    QString m_queuePath;
    QString m_stagingRoot;
    std::function<VolumeSpace(const QString &)> m_spaceProbe;
    bool m_queueWritable = true;
    bool m_shuttingDown = false;
    QTimer m_progressSave;
    QTimer m_retryTimer;
    std::function<qint64()> m_now;
    bool m_pumping = false;
    bool m_spaceBlocked = false;
    int m_maxConcurrentDownloads = 3;
    QList<ResolveGroup> m_resolveGroups;
    std::optional<QList<BackendId>> m_previewBackends;
    QSet<QString> m_resolvedKeys;
    // 单来源保留完整解析记录供主列表使用，转成分组预览时排除已移交的条目。
    QSet<QString> m_submittedKeys;
    struct SourceRequest {
        int index;
        BackendAdapter *adapter;
    };
    QList<int> m_waitingSources;
    QHash<quint64, SourceRequest> m_runningSources;
    quint64 m_nextRequestId = 0;
    bool m_startingSource = false;
    // 首帧抽帧（票 20）：入库时抽一条、ffmpeg 到位 / 换库目录时补齐存量。
    ThumbnailExtractor m_thumbnails;
    // 封面抓取（票 21，ADR-0013）：解析结果到达即抓、住临时区，入库转正 / 在库覆盖。
    // coverTransfer 为空时整体缺席（测试默认路不触发任何网络）。
    CoverFetcher m_covers;
    // 格式转换（票 22，ADR-0014）：入库前转换，串行队列。注入点为空时用自带的那份；
    // 测试注假件同步发 finished，不起真进程也能验入库接缝。
    MediaTranscoder m_transcoderOwned;
    MediaTranscoder *m_transcoder;
    FormatSelection m_format;
    // 音频输出格式的全局当前选择（v0.3 票 06）：微信路快照它，URL 路承诺缺席时退到它。
    AudioFormat m_audioFormat = AudioFormat::Keep;
    bool m_embedSubtitles = false;
    QHash<QString, PendingArtifact> m_pendingConversions;
    QHash<int, PendingRun> m_pendingRuns;
    int m_nextRunId = 1;
};

} // namespace octograb
