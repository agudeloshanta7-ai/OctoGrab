#pragma once

#include <optional>

#include <QAbstractListModel>
#include <QHash>
#include <QList>
#include <QSet>
#include <QStringList>
#include <QVariant>

#include <core/backendadapter.h>
#include <core/collectionaggregate.h>
#include <core/downloadqueue.h>
#include <core/mediaentry.h>
#include <core/namingtemplate.h>
#include <core/routedentry.h>

namespace octograb {

// 字节数 → 行内大小文字（1024 进位，KB/MB/GB）。票 04 起档位附注共用这一份。
QString formatBytes(qint64 bytes);

// 列表的行集合。一个模型实例只住一种行（票 18，ADR-0011）：主列表的模型住「库 + 在飞下载」
// （sync 收库条目、勾选关掉），解析窗的模型住一批解析结果（sync 不收库条目）。
// 排序两段：非库行（在飞 / 待下载 / 失败 / 载体）在前、库行在后，段内按首次出现、
// 之后不乱跳（行号会跳的列表点不准）。在飞在前是票 18 要的：批次搬进解析窗后主列表
// 没有别的滚动机制，领走的行接在库末尾就等于把进度与失败藏起来。
//
// 行的身份（票 05 改过一次）：**库条目认库路径**（在库里唯一），解析出来还没入库的条目
// 认去重键（平台 + 内容 ID，那时它还没有库路径）。原先两边都认去重键，于是同一条内容的
// 无水印与带水印两个版本会叠成一行、其中一条在界面上删不掉（spec 故事 21 要两条都能找到）。
// 同一次解析里键已在库的条目不再单独成行——库那一行就是它，重跑同一个合集时同一条内容
// 不该在列表里出现两次。
//
// 分类与搜索在这一层过滤：界面上看得见的是过滤后的行，递进来的行号也是过滤后的行号。
//
// 这一层只依赖 QtCore：QML_ELEMENT 不在这里（在 AppSession），所以无 GUI 的测试能直接跑；
// 界面通过 QAbstractItemModel* 用它，不需要注册类型。
class EntryListModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int queueCount READ queueCount NOTIFY queueChanged)
    Q_PROPERTY(bool queueNeedsAttention READ queueNeedsAttention NOTIFY queueChanged)
    Q_PROPERTY(QStringList queueFilters READ queueFilters CONSTANT)
    Q_PROPERTY(int queueFilter READ queueFilter WRITE setQueueFilter NOTIFY queueFilterChanged)
    Q_PROPERTY(int queueResultCount READ queueResultCount NOTIFY selectionChanged)
    Q_PROPERTY(int queueSelectedCount READ selectedCount NOTIFY selectionChanged)
    Q_PROPERTY(bool queueAllSelected READ allVisibleSelected NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap queueCounts READ queueCounts NOTIFY selectionChanged)
public:
    // 角色名就是 QML 里 model.xxx 的名字。文本类角色一律返回已排好的显示字符串
    // （"3:33"、"21.4 MB"、"2160p"），没有值时返回空串——界面按「缺字段整段省略」拼分隔符。
    enum Role {
        TitleRole = Qt::UserRole + 1,
        AuthorRole,
        DurationTextRole,
        SizeTextRole,
        ResolutionTextRole,
        FpsTextRole,
        ThumbnailUrlRole,
        DownloadStateRole,
        ProgressRole,
        SpeedTextRole,
        BackendNameRole,
        WatermarkFreeRole,
        LibraryPathRole,
        // 出处那一格在还没入库时是「照当前选择将会由谁完成」，用户可以在候选里换选（覆盖）。
        // backendChoices 为空就是没有可选的：已入库（出处是既成事实）或只有一个后端接这条链接。
        BackendChoicesRole,
        BackendChoiceIndexRole,
        FailureReasonRole,
        // 批量勾选（票 05）。selectable 为假的行不画勾选框、只留白占位
        //（ui.md 条目行的密度），理由见 isSelectable。
        SelectedRole,
        SelectableRole,
        // 这一行显示的后端支不支持暂停/恢复/取消（v0.3 票 09）。能力由 AppSession
        // 从适配器问来注入（setPauseCapableBackends），模型只查表——「哪个后端能做什么」
        // 是适配器的知识，模型不内置后端行为表。
        PauseSupportedRole,
        GroupHeaderRole,
        SourceGroupRole,
        GroupExpandedRole,
        GroupCheckStateRole,
        PreviewStatusRole,
        SectionCountRole,
        RemainingTextRole,
        PlatformRole,
        FormatTextRole,
        TaskDetailsRole,
        DetailsExpandedRole,
        TaskKeyRole,
    };

    // downloadState 的八个取值。字符串而不是枚举：跨到 QML 那边枚举要注册类型，
    // 字符串不用，而这一层本来就是给界面读的。
    static inline const QString statePending = QStringLiteral("pending");
    // 已被服务层接受，等名额。派发后即使没有进度上报也显示下载中。
    static inline const QString stateQueued = QStringLiteral("queued");
    static inline const QString stateDownloading = QStringLiteral("downloading");
    // 转换两态（票 22，ADR-0014）：下载完成、产物进了转换队列（等待转换），
    // 与正在转换（进度条复用，百分比来自 ffmpeg -progress）。入库后由库行接手。
    static inline const QString stateWaitingConvert = QStringLiteral("waitingConvert");
    static inline const QString stateConverting = QStringLiteral("converting");
    // 已暂停（v0.3 票 09）：进程已杀、.part 在临时区，进度冻结在当前百分比。
    // 是一态不是失败（照「取消不是失败」先例）：不标红、不写失败原因，恢复即回排队态。
    static inline const QString statePaused = QStringLiteral("paused");
    static inline const QString stateLibrary = QStringLiteral("library");
    // 回退穷尽之后的失败态。它与「取消」不是一回事（ui.md：取消不是失败，不标红），
    // 也与下载中不是一回事——票 02 留下的「失败行永远停在下载中」就是这个态补上的。
    static inline const QString stateFailed = QStringLiteral("failed");

    // 分类 tabs。播放列表与频道靠 sidecar 里的合集信息分，
    // 那份信息票 05 才开始写：在此之前这两个分类做出来就是永远空的 tab，所以票 03 撤下过。
    enum class Category {
        All,
        Queue,
        Video,
        Audio,
        Playlist,
        Channel,
        Processed,
    };

    // tab 的显示名与「下标 → 分类」出自同一张表，两边不可能跑偏（与 tierchoices 同一个做法）。
    static QStringList categoryLabels();
    static std::optional<Category> categoryAt(int index);
    static int defaultCategoryIndex();
    int queueCount() const;
    QSet<QString> failedTaskKeys() const;
    bool queueNeedsAttention() const;
    QStringList queueFilters() const;
    int queueFilter() const { return m_queueFilter; }
    void setQueueFilter(int filter);
    int queueResultCount() const { return m_queueResults; }
    Q_INVOKABLE void selectQueueRow(int row, bool selected, bool extend);
    enum class QueueAction { Pause, Resume, Retry, Cancel, Remove };
    struct QueueTarget {
        DownloadRequest request;
        qint64 order;
        QString state;
        bool started;
    };
    struct QueuePlan {
        QueueAction action;
        QList<QueueTarget> targets;
        QMap<QString, int> skipped;
    };
    enum class QueueScope { SelectionOrAll, All };
    QueuePlan queuePlan(const QString &action, const QString &singleKey = {},
                        QueueScope scope = QueueScope::SelectionOrAll) const;
    QVariantMap queueCounts() const;
    void removeFailedTasks(const QSet<QString> &keys);
    void setWaitingOrder(const QStringList &keys);

    // 排序（v0.3 票 01，对齐 4KVD+ 的名称/日期排序）。**只作用于库段**：非库行在前、
    // 库行在后的分区不变（票 18「在飞在前」），在飞段恒首次出现序（重排它进度行会乱跳）；
    // 库段内默认 = 首次出现序。上传日期新的在前、缺值排段尾；名称用 localeAwareCompare。
    // 不持久化（会话内有效）。
    enum class SortOrder {
        Default,
        Title,
        UploadDate,
    };
    static QStringList sortLabels();
    static std::optional<SortOrder> sortOrderAt(int index);
    static int defaultSortOrderIndex();
    void setSortOrder(SortOrder order);

    explicit EntryListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;
    void syncGrouped(const QList<ResolveGroup> &groups, const QList<RoutedEntry> &entries,
                     const QHash<QString, ActiveDownload> &active, bool smart = false);
    void setGroupSelected(int header, bool selected);
    Q_INVOKABLE void toggleGroup(int header);
    int selectedDirectCount() const;
    bool hasRows() const { return !m_rows.isEmpty(); }

    // 两份输入一起同步：解析结果与库条目。同一个键在两边都有时以库那边为准——
    // 出处与库路径只有入库后才有值，而「能走哪些后端」也只有入库前才有意义。
    // includeLibraryRows 为假时库条目不成行（解析窗的模型：批次只住窗口，库住主列表），
    // 但「键已在库的解析条目不单独成行」那条吸收规则照旧——N 是去重后的数。
    void sync(const QList<RoutedEntry> &resolvedEntries,
              const QList<MediaEntry> &libraryEntries,
              bool includeLibraryRows = true,
              const QSet<QString> &unfinished = {});

    // 设置解析批次的勾选。主列表关闭它，下载队列独立提供默认不选的任务勾选。
    void setSelectionEnabled(bool enabled);

    // 过滤条件，两者叠加：先按分类筛，再按搜索词筛。搜索按标题与作者，大小写不算。
    void setCategory(Category category);
    void setSearchText(const QString &text);

    // 合集详情的过滤谓词（v0.6 票 06）：非空时只收属于这个合集的库条目（进行中任务
    // 不计入，仍在「全部」与下载队列可见），搜索与排序段内政策照常。nullopt = 不在详情，
    // 还原分类平铺。详情是独立视图栈，不是分组头（GroupHeader 只服务队列分区）。
    void setCollectionScope(std::optional<CollectionScope> scope);

    // 用户点了下载：条目进了服务层的队列。行上先是排队态，
    // 否则那一下之后还能再点一次、把同一条排两遍队。
    void markQueued(int row);
    void applyStarted(const QString &platform, const QString &contentId, Provenance provenance);
    void applyProgress(const DownloadProgress &progress);
    // 转换两态（票 22）：下载收尾、产物进转换队列 → 等待转换；ffmpeg 开工 → 转换中。
    // percent 0–99 画进度条；-1 = 探不到时长，只显「转换中…」不显百分比。
    void applyConversionQueued(const QString &platform, const QString &contentId);
    void applyConversionProgress(const QString &platform, const QString &contentId, int percent);
    // 暂停/恢复/取消三态：等待中和下载中都可暂停，冻结进度清速度；
    // 恢复回排队态（重新入队等名额，进度事件到了才提成下载中）；取消回未下载态
    //（不标红、不写失败原因——取消不是失败）。库行一律不收（迟到事件不动既成事实）。
    void applyPaused(const QString &platform, const QString &contentId);
    void applyResumed(const QString &platform, const QString &contentId);
    void applyCancelled(const QString &platform, const QString &contentId);
    // 支持暂停/恢复/取消的后端集合（v0.3 票 09）：AppSession 启动时从适配器问来注入。
    void setPauseCapableBackends(const QList<BackendId> &backends);
    // 归档命名上下文（v0.6 票 04）：AppSession 从库注入当前模板与目录规则，任务详情据此
    // 算预计保存路径（相对库根的目录段 + 主名）。设置变更时随 syncModels 刷新。
    void setNamingContext(const QString &pattern, DirectoryRule rule);
    // 回退穷尽之后的失败：行上留着原因，用户能就地看懂并再试一次（ui.md 反馈三级：内联）。
    void applyFailure(const DownloadFailure &failure);
    void applyRetry(const QString &platform, const QString &contentId, int seconds,
                    const TaskOptions &options, const QString &reason);
    // 这一行的下载已经收尾、而它不会变成库行（票 17：直投的占位行在 run 结束时消失）。
    //
    // sync() 本来会留住「还在飞」的行——用户中途粘了新链接会把解析结果换掉，而那些行的
    // 进度事件还在来，删了行进度就没地方显示。占位行不在这个理由里：它的内容 ID 是链接的
    // 哈希，与任何一条入库产物都对不上，所以票 05 那套「入库后被库行吸收」收不走它，
    // 而它的下载确实已经结束了。不显式收掉，它就是一条永远停在「排队中…」的僵尸行。
    //
    // 这里只做个标记，行由紧随其后的那一次 sync() 丢掉：服务层发完这个信号就发
    // resolvedEntriesChanged，所以标记不会留在模型里过冬。
    void retireRow(const QString &platform, const QString &contentId);

    // ---- 批量勾选（票 05）----
    //
    // 勾选状态归这一层，与后端覆盖同一个分工：服务层持有事实（哪一条已处理），
    // 模型持有用户的选择。新解析出来的行默认勾上；已处理的条目不会走到「新行」这一步
    //（它在 sync 里被库行吸收，而库行不可勾），所以「重跑同一合集不重复下载」是结构上的：
    // 界面上根本没有一个勾着的已处理行（spec 故事 9；不可勾是用户 2026-10-30 的决定）。
    //
    // 选择跨过滤保留：换了分类或搜索词不会把勾好的那批悄悄丢掉，「下载所选」下的
    // 永远是全部勾选行，不只是看得见的那些。全选 / 全不选作用于当前可见的行——
    // 用户看到的是哪一批，那一颗勾选框管的就是哪一批。
    void setSelected(int row, bool selected);
    Q_INVOKABLE void setAllVisibleSelected(bool selected);
    // 反选（票 14）：作用域与全选同一个——当前可见的可勾行。库条目、排队与下载中的行
    // 本就不可勾，反选不会给它们勾上；被分类或搜索藏起来的勾选原样留着（跨过滤保留）。
    void invertVisibleSelection();
    // 勾选的那些条目，各自带上用户为它换选过的后端（覆盖）。服务层的 downloadBatch 就吃这个。
    QList<DownloadRequest> selectedRequests() const;
    QList<BackendId> selectedBackends() const;
    // 服务层真收下的那一批已经上路：对应的行转排队态并退出勾选。
    // 收请求列表而不是「全部勾选行」：downloadBatch 会丢掉没有后端接的条目，
    // 把没被收下的行也标成排队中，它就会永远停在那一态（僵尸行）。
    // 按去重键认行——批量的那一批里可能有被分类或搜索藏起来的行，那些行号在界面上不存在。
    void markQueuedFor(const QList<DownloadRequest> &accepted, const FormatSelection &format = {});
    void restoreTasks(const QList<QueueRecord> &tasks);
    void applyRecoveredSource(const DownloadRequest &request);
    QVariantMap webRecoveryInfo(const QString &key) const;
    std::optional<DownloadRequest> retryRequestAt(int row) const;
    Q_INVOKABLE void toggleTaskDetails(int row);
    int selectedCount() const;
    // 「本次 N 条」的 N（票 15）：可勾的行数。与 selectedCount() 同域——数 m_rows 全体、
    // 不限可见，否则过滤态下 M 会大于 N。可勾的行恰好就是「这一批」（见 isSelectable：
    // 库条目不可勾、排队与下载中不可勾、上一次解析遗留的行在新解析时被 sync 丢掉），
    // 所以这个数就是批次大小，而它不是后端返回的原始条数（已在库的解析条目不单独成行）。
    int selectableRowCount() const;
    // 全选那颗勾选框的三态：可见行里全勾了、勾了一部分、一个都没勾。
    bool allVisibleSelected() const;
    bool someVisibleSelected() const;
    // 有没有可勾的可见行。批量操作条照它决定出不出现（库条目一行都不可勾时它是假的）。
    bool hasVisibleSelectableRows() const;

    // 用户在出处那一格换选后端。已提交的任务在重试前保留失败原因。
    void setBackendChoice(int row, int choice);
    // 这一行现在选中的后端。没有候选（已入库、或只有一个后端接这条链接）时返回 std::nullopt，
    // 那时由服务层按路由表自己决定。
    std::optional<BackendId> backendChoiceAt(int row) const;

    // 下载、播放、打开位置、删除要的都是完整条目（服务层按 sourceUrl 重新路由、
    // 库按 libraryPath 认条目），界面只递行号。
    std::optional<MediaEntry> entryAt(int row) const;

signals:
    void queueChanged();
    void queueFilterChanged();
    // 勾选数或可勾行变了。批量操作条上的「已选 N 条」与全选三态都绑它。
    void selectionChanged();

private:
    struct Row {
        int group = -1;
        bool header = false;
        bool collapsed = false;
        bool direct = false;
        bool blocked = false;
        QString previewStatus;
        MediaEntry entry;
        // 还没入库时这一条能走哪些后端、各自会报什么出处；入库之后清空，出处从 entry 里读。
        QList<Provenance> routes;
        int routeIndex = 0;
        QString downloadState = statePending;
        // <0 表示没有可显示的进度：分片与流式格式报不出总大小。
        // 这时缩略图下沿的 overlay 整条不画，行上只剩速度文字一个反馈。
        qreal progress = -1.0;
        QString speedText;
        QString remainingText;
        QString formatText;
        std::optional<Provenance> runningBackend;
        std::optional<DownloadRequest> task;
        bool detailsExpanded = false;
        qint64 queueOrder = 0;
        int sectionCount = 0;
        QString failureReason;
        int retrySeconds = 0;
        bool loginRequired = false;
        bool selected = false;
        // 下载已收尾、而这一行不会变成库行：下一次 sync() 不要再把它当「还在飞」留住。
        bool retired = false;
    };

    // 这一行能不能勾。库条目不可勾：它是既成事实，勾上再批量下载等于悄悄给同一条内容
    // 生出第二个版本（用户 2026-10-30 明确选了「不能勾」）。排队与下载中的行也不可勾：
    // 它们已经在这一批里了，再勾一次只会让服务层排两遍队。失败行可勾——全选加
    // 「下载所选」就是批量重试。
    static bool isSelectable(const Row &row);
    // 这一行在**这个模型**里能不能勾：状态允许（isSelectable）且模型提供勾选。
    // 状态机内部（markQueued / markQueuedFor / 进度与失败的迁移）只问 isSelectable，
    // 对外的勾选查询与操作问它——主列表模型关掉勾选后一行可勾的都没有。
    bool offersSelection(const Row &row) const;
    enum class Eligibility { Allowed, Unsupported, Converting, MissingSource, ConfirmDirect, CheckDtk, WrongState };
    Eligibility eligibility(const Row &row, QueueAction action, bool single = false) const;

    bool matches(const Row &row) const;
    void queueStateChanged();
    bool isEntryRow(int row) const;
    QList<int> visibleSourceRows() const;
    void rebuildVisibleRows();
    void applyFilter();
    int sourceRowFor(const QString &platform, const QString &contentId) const;
    // 转换两态共用的落行形状：认行、库行不收、改态、刷可见行与勾选面。
    void applyConversionState(const QString &platform,
                              const QString &contentId,
                              const QString &state,
                              double progress,
                              bool clearFailureReason);
    int visibleRowFor(int sourceRow) const;
    static std::optional<Provenance> displayedProvenance(const Row &row);
    // 这一行用户换选过的后端（覆盖）。没换选、或这一行压根没有候选（已入库的条目）
    // 时返回 std::nullopt，那时由服务层按路由表自己决定。
    static std::optional<BackendId> backendChoiceOf(const Row &row);

    QList<Row> m_rows;
    // 队列标题不占任务的位置。m_visible 中负值 -n 指向第 n 个分区的标题。
    QHash<int, Row> m_queueHeaders;
    int m_queueFilter = 0;
    int m_queueResults = 0;
    QString m_queueAnchor;
    qint64 m_lastQueueOrder = 0;
    // 暴露给界面的行，值是 m_rows 的下标。被过滤掉的行仍然留在 m_rows 里：
    // 它的进度事件还在来，换个分类回来时状态得是对的。
    QList<int> m_visible;
    // 解析窗包括折叠的搜索命中项，下载队列只包括展开的任务。
    QList<int> m_filtered;
    Category m_category = Category::All;
    SortOrder m_sortOrder = SortOrder::Default;
    QString m_searchText;
    // 合集详情过滤（v0.6 票 06）：非空时 matches 只收该合集的库条目。
    std::optional<CollectionScope> m_collectionScope;
    bool m_selectionEnabled = true;
    // 支持暂停/恢复/取消的后端（v0.3 票 09）：pauseSupported 角色查它。
    QList<BackendId> m_pauseCapableBackends;
    // 归档命名上下文（v0.6 票 04）：任务详情预计保存路径用，默认 = 现行命名 + 不分目录。
    QString m_namingPattern = defaultNamingPattern();
    DirectoryRule m_directoryRule = defaultDirectoryRule();
};

} // namespace octograb
