#include "entrylistmodel.h"
#include "formatchoices.h"
#include "tierchoices.h"

#include <algorithm>
#include <array>
#include <cstddef>

#include <QRegularExpression>
#include <QDir>
#include <QSet>
#include <QStringView>
#include <QUrl>

#include <core/backendid.h>

namespace octograb {

namespace {

// 行的身份。前缀把两种键分开：库路径与「平台 + 内容 ID」都是自由文本，
// 不加前缀就可能撞上（库里那个文件名恰好等于另一个键的拼法）。去重键本身在 core（dedupeKey）。
QString rowKey(const MediaEntry &entry)
{
    if (!entry.libraryPath.isEmpty())
        return QStringLiteral("path\n") + entry.libraryPath;
    return QStringLiteral("key\n") + dedupeKey(entry);
}

QString displaySource(const QUrl &url)
{
    return url.toDisplayString(QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment);
}

QString taskParameters(const DownloadRequest &task)
{
    const auto &entry = task.entry;
    const auto &options = *task.options;
    static const QRegularExpression language(QStringLiteral(R"(^(?:[a-zA-Z0-9_-]{1,35}|zh\.\*|en\.\*)$)"));
    QStringList parts;
    if (entry.requestedAudioFormat) {
        parts << mediaTypeLabel(MediaType::Audio) << audioFormatLabel(*entry.requestedAudioFormat);
    } else {
        parts << mediaTypeLabel(options.tier.mediaType) << qualityTierLabel(options.tier.quality)
              << formatSummary(options.format);
        if (options.format.container != ContainerFormat::Keep)
            parts << videoCodecLabels().value(videoCodecIndexFor(options.format.codec));
        if (entry.requestedSubtitles.isEmpty()) {
            parts << QStringLiteral("不下载字幕");
        } else {
            const QStringList languages = entry.requestedSubtitles.filter(language);
            parts << (languages.isEmpty() ? QStringLiteral("已选字幕")
                                          : QStringLiteral("字幕 %1").arg(languages.join(", ")));
            parts << (options.embedSubtitles ? QStringLiteral("可用时嵌入") : QStringLiteral("外挂"));
        }
    }
    if (entry.web && language.match(entry.web->audioLanguage).hasMatch())
        parts << QStringLiteral("音轨 %1").arg(entry.web->audioLanguage);
    return parts.join(QStringLiteral(" · "));
}

struct CategoryChoice {
    QStringView label;
    EntryListModel::Category value;
};

// 顺序就是 tab 从左到右的顺序，也是 tab 下标。
constexpr std::array kCategoryChoices{
    CategoryChoice{u"全部", EntryListModel::Category::All},
    CategoryChoice{u"下载队列", EntryListModel::Category::Queue},
    CategoryChoice{u"视频", EntryListModel::Category::Video},
    CategoryChoice{u"音频", EntryListModel::Category::Audio},
    CategoryChoice{u"播放列表", EntryListModel::Category::Playlist},
    CategoryChoice{u"频道", EntryListModel::Category::Channel},
    CategoryChoice{u"已处理", EntryListModel::Category::Processed},
};

// 正值同时是筛选项下标，0 在筛选器里表示全部任务。
enum QueueSection { NoSection, InProgress, Waiting, Paused, Failed };
using QueueAction = EntryListModel::QueueAction;
const QMap<QString, QueueAction> queueCommands{
    {"pause", QueueAction::Pause}, {"resume", QueueAction::Resume}, {"retry", QueueAction::Retry},
    {"cancel", QueueAction::Cancel}, {"remove", QueueAction::Remove}
};
const QStringList queueLabels{"全部任务", "进行中", "等待中", "已暂停", "失败"};

QueueSection queueSection(const QString &state)
{
    using Model = EntryListModel;
    if (state == Model::stateDownloading || state == Model::stateWaitingConvert
        || state == Model::stateConverting)
        return InProgress;
    if (state == Model::stateQueued)
        return Waiting;
    if (state == Model::statePaused)
        return Paused;
    if (state == Model::stateFailed)
        return Failed;
    return NoSection;
}

struct SortChoice {
    QStringView label;
    EntryListModel::SortOrder value;
};

// 顺序就是排序菜单从上到下的顺序，也是下标（与分类表同一个做法）。
constexpr std::array kSortChoices{
    SortChoice{u"默认", EntryListModel::SortOrder::Default},
    SortChoice{u"名称", EntryListModel::SortOrder::Title},
    SortChoice{u"上传日期", EntryListModel::SortOrder::UploadDate},
};

QString formatDuration(qint64 seconds)
{
    const qint64 hours = seconds / 3600;
    const qint64 minutes = (seconds % 3600) / 60;
    const qint64 remainder = seconds % 60;
    if (hours > 0) {
        return QStringLiteral("%1:%2:%3")
            .arg(hours)
            .arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(remainder, 2, 10, QLatin1Char('0'));
    }
    return QStringLiteral("%1:%2").arg(minutes).arg(remainder, 2, 10, QLatin1Char('0'));
}

// 1024 进位，标签写 KB / MB / GB：下载器都这么显示，用户不按 SI 读这些数。
// 小数位按数量级收：1.2 GB 与 21.4 MB 的那一位是有信息的，232.5 MB 的 .5 是噪音。
QString formatSpeed(double bytesPerSecond)
{
    return formatBytes(static_cast<qint64>(bytesPerSecond)) + QStringLiteral("/s");
}

// 一条下载上路时的行状态迁移。markQueued（单行）与 markQueuedFor（一批）共用：
// 排队态不保留进度与失败原因（它们说的是上一次尝试），也不再留在勾选里
//（留着勾，「下载所选」会把它再排一次队）。
void putOnItsWay(bool &selected,
                 QString &downloadState,
                 qreal &progress,
                 QString &speedText,
                 QString &failureReason)
{
    downloadState = EntryListModel::stateQueued;
    progress = -1.0;
    speedText.clear();
    failureReason.clear();
    selected = false;
}

} // namespace

// 1024 进位，标签写 KB / MB / GB：下载器都这么显示，用户不按 SI 读这些数。
// 小数位按数量级收：1.2 GB 与 21.4 MB 的那一位是有信息的，232.5 MB 的 .5 是噪音。
// 票 04 起档位附注的大小也用它：同一份数字两处显示不该有两种读法。
QString formatBytes(qint64 bytes)
{
    static const QStringList units{
        QStringLiteral("B"),
        QStringLiteral("KB"),
        QStringLiteral("MB"),
        QStringLiteral("GB"),
        QStringLiteral("TB"),
    };

    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024.0 && unit + 1 < units.size()) {
        value /= 1024.0;
        ++unit;
    }

    const int precision = (unit == 0 || value >= 100.0) ? 0 : 1;
    return QStringLiteral("%1 %2").arg(value, 0, 'f', precision).arg(units.at(unit));
}

// 出处那一格显示什么：入库了是既成事实，还没入库是「照当前选择将会由谁完成」。
// 两种情况走同一个返回值，界面上就不用分岔——区别只在于入库之后那一格不可点。
std::optional<Provenance> EntryListModel::displayedProvenance(const Row &row)
{
    if (row.entry.provenance)
        return row.entry.provenance;
    if (row.runningBackend && (queueSection(row.downloadState) == InProgress || row.downloadState == statePaused))
        return row.runningBackend;
    if (row.routeIndex < row.routes.size())
        return row.routes.at(row.routeIndex);
    return std::nullopt;
}

EntryListModel::EntryListModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

QStringList EntryListModel::categoryLabels()
{
    QStringList labels;
    labels.reserve(static_cast<qsizetype>(kCategoryChoices.size()));
    for (const auto &choice : kCategoryChoices)
        labels.append(choice.label.toString());
    return labels;
}

std::optional<EntryListModel::Category> EntryListModel::categoryAt(int index)
{
    const auto position = static_cast<std::size_t>(index);
    if (index < 0 || position >= kCategoryChoices.size())
        return std::nullopt;
    return kCategoryChoices[position].value;
}

int EntryListModel::defaultCategoryIndex()
{
    // 表的第一行就是默认分类：打开应用先看见库里的全部条目。
    return 0;
}

QStringList EntryListModel::sortLabels()
{
    QStringList labels;
    labels.reserve(static_cast<qsizetype>(kSortChoices.size()));
    for (const auto &choice : kSortChoices)
        labels.append(choice.label.toString());
    return labels;
}

std::optional<EntryListModel::SortOrder> EntryListModel::sortOrderAt(int index)
{
    const auto position = static_cast<std::size_t>(index);
    if (index < 0 || position >= kSortChoices.size())
        return std::nullopt;
    return kSortChoices[position].value;
}

int EntryListModel::defaultSortOrderIndex()
{
    return 0;
}

int EntryListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(m_visible.size());
}

QHash<int, QByteArray> EntryListModel::roleNames() const
{
    return {
        {TitleRole, "title"},
        {AuthorRole, "author"},
        {DurationTextRole, "durationText"},
        {SizeTextRole, "sizeText"},
        {ResolutionTextRole, "resolutionText"},
        {FpsTextRole, "fpsText"},
        {ThumbnailUrlRole, "thumbnailUrl"},
        {DownloadStateRole, "downloadState"},
        {ProgressRole, "downloadProgress"},
        {SpeedTextRole, "speedText"},
        {BackendNameRole, "backendName"},
        {WatermarkFreeRole, "watermarkFree"},
        {LibraryPathRole, "libraryPath"},
        {BackendChoicesRole, "backendChoices"},
        {BackendChoiceIndexRole, "backendChoiceIndex"},
        {FailureReasonRole, "failureReason"},
        {SelectedRole, "selected"},
        {SelectableRole, "selectable"},
        {PauseSupportedRole, "pauseSupported"},
        {GroupHeaderRole, "groupHeader"},
        {SourceGroupRole, "sourceGroup"},
        {GroupExpandedRole, "groupExpanded"},
        {GroupCheckStateRole, "groupCheckState"},
        {PreviewStatusRole, "previewStatus"},
        {RemainingTextRole, "remainingText"},
        {SectionCountRole, "sectionCount"},
        {PlatformRole, "platform"},
        {FormatTextRole, "formatText"},
        {TaskDetailsRole, "taskDetails"},
        {DetailsExpandedRole, "detailsExpanded"},
        {TaskKeyRole, "taskKey"},
    };
}

QVariant EntryListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_visible.size())
        return {};

    const int source = m_visible.at(index.row());
    const Row &row = source < 0 ? m_queueHeaders.constFind(-source).value() : m_rows.at(source);
    const MediaEntry &entry = row.entry;
    const bool audioTask = entry.requestedAudioFormat && row.downloadState != stateLibrary;

    switch (role) {
    case TaskKeyRole:
        return row.task ? dedupeKey(entry) : QString();
    case DetailsExpandedRole:
        return row.detailsExpanded;
    case TaskDetailsRole: {
        if (!row.task || !row.task->options)
            return QVariantMap{};
        const auto &task = *row.task;
        const auto &options = *task.options;
        // 预计保存路径（v0.6 票 04）：相对库根的目录段 + 模板主名，是**估算**——扩展名、
        // 撞名 " (N)" 序号与整路径收紧预算都在入库时才定，这里不预猜（故撞名两条预计同名、
        // 极深库根下实际主名可能更短，均属有意）。直投载体行无法预知产出，留空——界面据此
        // 显示「入库时确定」。落点组装的唯一权威在 MediaLibrary::destinationFor。
        QString savePath;
        if (!row.direct) {
            const QString segment = directorySegmentFor(task.entry, m_directoryRule);
            const QString stem = renderNamingPattern(task.entry, m_namingPattern);
            if (!stem.isEmpty())
                savePath = QDir::toNativeSeparators(segment.isEmpty()
                                                        ? stem
                                                        : segment + QLatin1Char('/') + stem);
        }
        return QVariantMap{{"parameters", taskParameters(task)},
                           {"missingSource", task.missingSource()},
                           {"confirmDirect", options.confirmDirect},
                           {"submissionUncertain", options.submissionUncertain},
                           {"web", task.entry.web.has_value()},
                           {"failure", row.failureReason},
                           {"login", row.loginRequired},
                           {"retrySeconds", row.retrySeconds},
                           {"retryAtMs", options.retryAtMs},
                           {"playlist", task.entry.web && !task.entry.web->discovered},
                           {"backend", backendName(options.backend)},
                           {"source", safeTaskSource(task.entry)},
                           {"savePath", savePath},
                           {"created", options.created.toString("yyyy-MM-dd HH:mm:ss")},
                           {"retries", options.retries}};
    }
    case RemainingTextRole:
        return row.downloadState == stateDownloading ? row.remainingText : QString();
    case SectionCountRole:
        return row.sectionCount;
    case PlatformRole:
        return entry.platform;
    case FormatTextRole:
        return row.formatText;
    case GroupHeaderRole:
        return row.header;
    case SourceGroupRole:
        return row.group;
    case GroupExpandedRole:
        return !row.collapsed;
    case GroupCheckStateRole: {
        if (!row.header || source < 0)
            return -1;
        int total = 0;
        int selected = 0;
        for (int i = m_visible.at(index.row()) + 1; i < m_rows.size(); ++i) {
            const Row &child = m_rows.at(i);
            if (child.header)
                break;
            if (offersSelection(child) && matches(child)) {
                ++total;
                selected += child.selected;
            }
        }
        return !total ? -1 : !selected ? int(Qt::Unchecked)
            : selected == total ? int(Qt::Checked) : int(Qt::PartiallyChecked);
    }
    case PreviewStatusRole:
        return row.previewStatus;
    case TitleRole:
        if (row.direct && row.task && row.task->options && row.task->options->localProcessing)
            return tr("抖音直投（本地处理）");
        if (row.direct && entry.missingSource())
            return tr("抖音直投（需补回链接）");
        if (row.direct)
            return row.group >= 0 ? QStringLiteral("抖音直投（视频数量未知）") : displaySource(entry.sourceUrl);
        return entry.title;
    case AuthorRole:
        return entry.author;
    case DurationTextRole:
        return entry.durationSeconds ? formatDuration(*entry.durationSeconds) : QString();
    case SizeTextRole:
        if (audioTask)
            return QString();
        return entry.sizeBytes ? formatBytes(*entry.sizeBytes) : QString();
    case ResolutionTextRole:
        if (audioTask)
            return QString();
        return entry.resolutionHeight ? QStringLiteral("%1p").arg(*entry.resolutionHeight)
                                      : QString();
    case FpsTextRole:
        if (audioTask)
            return QString();
        return entry.fps ? QStringLiteral("%1fps").arg(*entry.fps) : QString();
    case ThumbnailUrlRole:
        // 本地优先、远端兜底（票 21，ADR-0013；翻转票 20 的远端优先）：本地 jpg 在就用本地
        //（库行是同主名 jpg，未入库行是临时区封面），从此不依赖网络；没有本地才回远端；
        // 都没有停骨架。远端地址有效但加载失败维持骨架，不做二段兜底。
        if (!entry.localThumbnailPath.isEmpty())
            return QUrl::fromLocalFile(entry.localThumbnailPath);
        if (entry.thumbnailUrl.isValid())
            return entry.thumbnailUrl;
        return QUrl();
    case DownloadStateRole:
        return row.downloadState;
    case ProgressRole:
        return row.progress;
    case SpeedTextRole:
        return row.speedText;
    case BackendNameRole: {
        const auto provenance = displayedProvenance(row);
        return provenance ? backendName(provenance->backend) : QString();
    }
    case WatermarkFreeRole: {
        const auto provenance = displayedProvenance(row);
        return provenance ? provenance->watermarkFree : false;
    }
    case LibraryPathRole:
        return entry.libraryPath;
    case BackendChoicesRole: {
        // 只有一个候选就没有可选的，界面不出下拉。已入库的条目 routes 本来就是空的：
        // 出处是既成事实，不该看上去还能改。
        if (row.routes.size() < 2)
            return QStringList{};
        QStringList names;
        names.reserve(row.routes.size());
        for (const Provenance &route : row.routes)
            names.append(backendName(route.backend));
        return names;
    }
    case BackendChoiceIndexRole:
        return row.routeIndex;
    case FailureReasonRole:
        if (row.task && row.task->entry.web && row.task->missingSource())
            return row.task->entry.web->discovered
                ? tr("网页会话已结束。请回到来源页重新播放并确认视频。")
                : tr("未保留临时地址。请重新提供 M3U8 地址。");
        return row.failureReason;
    case SelectedRole:
        return row.selected;
    case SelectableRole:
        return offersSelection(row);
    case PauseSupportedRole: {
        if (row.downloadState == stateQueued || row.downloadState == statePaused)
            return true;
        const auto provenance = displayedProvenance(row);
        return provenance && m_pauseCapableBackends.contains(provenance->backend);
    }
    }
    return {};
}

bool EntryListModel::isSelectable(const Row &row)
{
    return row.downloadState != stateLibrary && row.downloadState != stateQueued
           && row.downloadState != stateDownloading && row.downloadState != statePaused
           && row.downloadState != stateWaitingConvert && row.downloadState != stateConverting;
}

bool EntryListModel::offersSelection(const Row &row) const
{
    if (m_category == Category::Queue)
        return !row.header && queueSection(row.downloadState);
    return m_selectionEnabled && !row.header && !row.blocked && isSelectable(row);
}

void EntryListModel::setSelectionEnabled(bool enabled)
{
    m_selectionEnabled = enabled;
}

void EntryListModel::syncGrouped(const QList<ResolveGroup> &groups,
                                 const QList<RoutedEntry> &entries,
                                 const QHash<QString, ActiveDownload> &active, bool smart)
{
    QHash<QString, int> previous;
    QSet<int> collapsed;
    for (int i = 0; i < m_rows.size(); ++i) {
        const Row &old = m_rows.at(i);
        if (old.header && old.collapsed)
            collapsed.insert(old.group);
        if (!old.header && offersSelection(old))
            previous.insert(dedupeKey(old.entry), i);
    }

    QList<Row> rows;
    auto next = entries.cbegin();
    for (int i = 0; i < groups.size(); ++i) {
        const ResolveGroup &group = groups.at(i);
        const bool hasEntries = next != entries.cend() && next->sourceGroup == i;
        if (!hasEntries && group.count > group.duplicates)
            continue; // 该组已全部入队。失败、零条和全重复仍有信息要显示。
        Row header;
        header.header = true;
        header.group = i;
        header.collapsed = collapsed.contains(i);
        const QString source = displaySource(group.url);
        const QString title = hasEntries && next->entry.collection
            ? next->entry.collection->title : QString();
        header.entry.title = QStringLiteral("%1 · %2").arg(i + 1).arg(
            title.isEmpty() ? source : title + QStringLiteral(" · ") + source);
        header.failureReason = group.failure;
        if (!group.failure.isEmpty())
            header.previewStatus = QStringLiteral("解析失败 · %1").arg(group.failure);
        else if (group.count < 0) {
            header.previewStatus = group.running ? QStringLiteral("解析中…") : QStringLiteral("等待解析…");
        }
        else if (hasEntries && next->urlOnly)
            header.previewStatus = QStringLiteral("抖音直投 · 数量未知");
        else {
            header.previewStatus = QStringLiteral("解析出 %1 条").arg(group.count);
            if (group.duplicates)
                header.previewStatus += QStringLiteral(" · 重复 %1 条").arg(group.duplicates);
        }
        rows.append(std::move(header));
        while (next != entries.cend() && next->sourceGroup == i) {
            const RoutedEntry &item = *next++;
            const QString key = dedupeKey(item.entry);
            Row row;
            row.group = i;
            row.entry = item.entry;
            row.direct = item.urlOnly;
            row.blocked = item.processed || active.contains(key) || item.routes.isEmpty();
            if (item.processed)
                row.previewStatus = QStringLiteral("已入库");
            else if (active.contains(key)) {
                switch (active.value(key)) {
                case ActiveDownload::Queued: row.previewStatus = QStringLiteral("排队中"); break;
                case ActiveDownload::Downloading: row.previewStatus = QStringLiteral("下载中"); break;
                case ActiveDownload::Paused: row.previewStatus = QStringLiteral("已暂停"); break;
                case ActiveDownload::Processing: row.previewStatus = QStringLiteral("处理中"); break;
                }
            } else if (item.routes.isEmpty()) {
                row.previewStatus = QStringLiteral("无可用后端");
            } else {
                row.routes = item.routes;
                row.selected = true;
                if (previous.contains(key)) {
                    const Row &old = m_rows.at(previous.value(key));
                    row.selected = old.selected;
                    for (int j = 0; !smart && j < row.routes.size(); ++j) {
                        if (row.routes.at(j).backend == backendChoiceOf(old))
                            row.routeIndex = j;
                    }
                }
            }
            rows.append(std::move(row));
        }
    }
    beginResetModel();
    m_rows = std::move(rows);
    rebuildVisibleRows();
    endResetModel();
    emit selectionChanged();
}

int EntryListModel::selectedDirectCount() const
{
    return std::ranges::count_if(m_rows, [](const Row &row) { return row.direct && row.selected; });
}

void EntryListModel::toggleGroup(int header)
{
    if (header >= 0 && header < rowCount() && m_visible.at(header) < 0) {
        Row &section = m_queueHeaders[-m_visible.at(header)];
        section.collapsed = !section.collapsed;
        applyFilter();
        return;
    }
    if (!isEntryRow(header))
        return;
    Row &row = m_rows[m_visible.at(header)];
    if (!row.header)
        return;
    row.collapsed = !row.collapsed;
    applyFilter();
}

void EntryListModel::setGroupSelected(int header, bool selected)
{
    if (!isEntryRow(header))
        return;
    const Row &row = m_rows.at(m_visible.at(header));
    if (!row.header)
        return;
    for (int source : std::as_const(m_filtered)) {
        Row &child = m_rows[source];
        if (child.group == row.group && offersSelection(child))
            child.selected = selected;
    }
    emit dataChanged(index(header), index(rowCount() - 1));
    emit selectionChanged();
}

void EntryListModel::sync(const QList<RoutedEntry> &resolvedEntries,
                          const QList<MediaEntry> &libraryEntries,
                          bool includeLibraryRows,
                          const QSet<QString> &unfinished)
{
    // 库里的去重键，以及每个键最新那一行的身份。同一条内容有多个版本时（无水印 / 带水印）
    // 取最新入库的那一个：解析出来的那一行要接到用户刚刚看着它入库的那一条上。
    QSet<QString> libraryDedupeKeys;
    QHash<QString, QString> newestLibraryRowForKey;
    for (const MediaEntry &entry : libraryEntries) {
        const QString dedupe = dedupeKey(entry);
        libraryDedupeKeys.insert(dedupe);
        if (!newestLibraryRowForKey.contains(dedupe))
            newestLibraryRowForKey.insert(dedupe, rowKey(entry));
    }

    QList<QString> keys;
    QHash<QString, RoutedEntry> current;
    QSet<QString> inLibrary;
    for (const RoutedEntry &routed : resolvedEntries) {
        // 键已在库里的解析条目不单独成行：库那一行就是它（已处理、带出处与库路径）。
        // 再排一行出来，重跑同一个合集时同一条内容就会在列表里出现两次。
        if (libraryDedupeKeys.contains(dedupeKey(routed.entry)))
            continue;
        const QString key = rowKey(routed.entry);
        if (!current.contains(key))
            keys.append(key);
        current.insert(key, routed);
    }
    for (const MediaEntry &entry : libraryEntries) {
        // 解析窗的模型不收库行（票 18）：库条目住主列表，窗口里只有这一批。
        // 去重与吸收在上面已经做完，这里只是不让库条目单独成行。
        if (!includeLibraryRows)
            break;
        const QString key = rowKey(entry);
        if (!current.contains(key))
            keys.append(key);
        // 库条目没有「能走哪些后端」：出处已经是既成事实，那一格不该看上去还能改。
        current.insert(key, RoutedEntry{entry, {}});
        inLibrary.insert(key);
    }

    QList<Row> activeRows;
    QList<Row> libraryRows;
    QSet<QString> carried;

    // 先按原顺序过一遍已有的行：新来的接在后面，老行不动。
    for (const Row &old : m_rows) {
        // 切库后可能看到同一内容的旧版本。它与尚未完成的任务要各占一行。
        if (old.task && unfinished.contains(dedupeKey(old.entry))
            && libraryDedupeKeys.contains(dedupeKey(old.entry))) {
            activeRows.append(old);
            continue;
        }
        QString key = rowKey(old.entry);
        if (!current.contains(key)) {
            // 这一行刚刚入库了：身份从去重键换成了库路径。按去重键把它接到新身份上，
            // 否则行会在入库那一刻从列表里消失、再作为新行接到末尾去（行号会跳）。
            key = newestLibraryRowForKey.value(dedupeKey(old.entry));
        }

        if (key.isEmpty() || carried.contains(key)) {
            // 排队与下载中的行即使这一次两份输入里都没有也要留着：用户中途粘了新链接会把
            // 解析结果换掉，而这些行的进度事件还在来，删了行进度就没地方显示。
            // 转换两态同理（票 22）：产物还在转换队列里，事件还会来。
            // 已暂停同理（票 09）：尝试在服务层的暂停账上，恢复之后进度事件还会来。
            // 已经被 retireRow() 收掉的那一行除外：它的下载结束了，没有进度还会来。
            // 已提交的失败任务也要跨解析批次保留，直到重试入库或用户放弃。
            if (!old.retired && queueSection(old.downloadState)
                && (old.downloadState != stateFailed || old.queueOrder > 0))
                activeRows.append(old);
            continue;
        }
        carried.insert(key);

        const RoutedEntry &routed = current[key];
        Row row = old;
        // 覆盖记的是候选里的下标，而改路由默认表会把候选重排：按后端 id 把用户的选择
        // 搬到新顺序里去，否则一次改表会静默把他选的后端换成另一个。
        const std::optional<BackendId> chosen =
            old.routeIndex < old.routes.size()
                ? std::optional{old.routes.at(old.routeIndex).backend}
                : std::nullopt;
        row.entry = routed.entry;
        row.direct = routed.urlOnly;
        row.routes = routed.routes;
        row.routeIndex = 0;
        if (chosen) {
            for (int index = 0; index < row.routes.size(); ++index) {
                if (row.routes.at(index).backend == *chosen) {
                    row.routeIndex = index;
                    break;
                }
            }
        }
        if (inLibrary.contains(key)) {
            row.task.reset();
            row.detailsExpanded = false;
            row.downloadState = stateLibrary;
            row.progress = -1.0;
            row.speedText.clear();
            row.failureReason.clear();
            // 库条目不可勾（见 isSelectable），勾选留着只会让「已选 N 条」数上一条下不动的行。
            row.selected = false;
            libraryRows.append(std::move(row));
        } else {
            activeRows.append(std::move(row));
        }
    }

    for (const QString &key : keys) {
        if (carried.contains(key))
            continue;
        const RoutedEntry &routed = current.value(key);
        Row row;
        row.entry = routed.entry;
        row.direct = routed.urlOnly;
        row.routes = routed.routes;
        if (inLibrary.contains(key)) {
            row.downloadState = stateLibrary;
            libraryRows.append(std::move(row));
        } else {
            // 走到这里的就是还没入库的新行：已处理的解析条目在上面就被库行吸收了，
            // 所以新行一律默认勾上（spec 故事 8 的「勾选或全选」）。
            // 主列表模型不提供勾选（票 18），新行不勾。
            row.selected = m_selectionEnabled;
            activeRows.append(std::move(row));
        }
    }

    // 非库行（在飞 / 待下载 / 失败 / 直投载体）排在库行前面（票 18）：批次搬进解析窗之后
    // 主列表没有别的滚动机制，被下载领走的行若接在库末尾，进度与失败就藏在几百行库条目
    // 下面看不见。两段内部各自按首次出现排序，老行相对顺序不动。
    QList<Row> rows;
    rows.reserve(activeRows.size() + libraryRows.size());
    rows.append(std::move(activeRows));
    rows.append(std::move(libraryRows));

    beginResetModel();
    m_rows = std::move(rows);
    rebuildVisibleRows();
    endResetModel();
    // 行的集合换了，「已选 N 条」与全选三态跟着变。
    emit queueChanged();
    emit selectionChanged();
}

bool EntryListModel::isEntryRow(int row) const
{
    return row >= 0 && row < rowCount() && m_visible.at(row) >= 0;
}

int EntryListModel::queueCount() const
{
    return std::ranges::count_if(m_rows, [](const Row &row) {
        return queueSection(row.downloadState) != 0;
    });
}

QSet<QString> EntryListModel::failedTaskKeys() const
{
    QSet<QString> keys;
    for (const Row &row : m_rows) {
        if (row.task && row.downloadState == stateFailed)
            keys.insert(dedupeKey(row.entry));
    }
    return keys;
}

bool EntryListModel::queueNeedsAttention() const
{
    return std::ranges::any_of(m_rows, [](const Row &row) { return row.downloadState == stateFailed; });
}

void EntryListModel::queueStateChanged()
{
    if (m_category == Category::Queue)
        applyFilter();
    emit queueChanged();
}

QStringList EntryListModel::queueFilters() const
{
    return queueLabels;
}

void EntryListModel::setQueueFilter(int filter)
{
    if (filter < 0 || filter >= queueLabels.size() || filter == m_queueFilter)
        return;
    m_queueFilter = filter;
    if (m_category == Category::Queue)
        applyFilter();
    emit queueFilterChanged();
}

void EntryListModel::setCategory(Category category)
{
    if (m_category == category)
        return;
    if (m_category == Category::Queue || category == Category::Queue) {
        for (Row &row : m_rows)
            row.selected = false;
        m_queueAnchor.clear();
    }
    m_category = category;
    applyFilter();
}

void EntryListModel::setSortOrder(SortOrder order)
{
    if (m_sortOrder == order)
        return;
    m_sortOrder = order;
    applyFilter();
}

void EntryListModel::setSearchText(const QString &text)
{
    // 首尾的空白不算搜索词：从别处粘一个词进来常常带着换行。
    const QString trimmed = text.trimmed();
    if (m_searchText == trimmed)
        return;
    m_searchText = trimmed;
    applyFilter();
}

void EntryListModel::setCollectionScope(std::optional<CollectionScope> scope)
{
    m_collectionScope = scope;
    applyFilter();
}

bool EntryListModel::matches(const Row &row) const
{
    // 合集详情（v0.6 票 06）：只收属于这个合集的库条目。进行中任务不计入（仍在「全部」
    // 与下载队列可见），别的合集也不收。搜索与排序在这之后照常叠加。
    if (m_collectionScope
        && (row.downloadState != stateLibrary || !m_collectionScope->matches(row.entry)))
        return false;
    switch (m_category) {
    case Category::Queue:
        if (!queueSection(row.downloadState))
            return false;
        break;
    case Category::Video:
        if (row.entry.mediaType != MediaType::Video)
            return false;
        break;
    case Category::Audio:
        if (row.entry.mediaType != MediaType::Audio)
            return false;
        break;
    case Category::Playlist:
    case Category::Channel: {
        // 这两个分类靠 sidecar 里的合集信息分：没有合集的条目（单条链接下的、
        // 微信代理进来的）两个都不属于。
        if (!row.entry.collection)
            return false;
        const auto wanted = m_category == Category::Playlist ? CollectionKind::Playlist
                                                            : CollectionKind::Channel;
        if (row.entry.collection->kind != wanted)
            return false;
        break;
    }
    case Category::Processed:
        // 已处理 = 该内容 ID 已在媒体库里（GLOSSARY.md），在行上就是「已经入库」这一态。
        if (row.downloadState != stateLibrary)
            return false;
        break;
    case Category::All:
        break;
    }

    if (m_searchText.isEmpty())
        return true;
    const QString title = row.direct ? displaySource(row.entry.sourceUrl) : row.entry.title;
    return title.contains(m_searchText, Qt::CaseInsensitive)
           || row.entry.author.contains(m_searchText, Qt::CaseInsensitive);
}

void EntryListModel::applyFilter()
{
    beginResetModel();
    rebuildVisibleRows();
    endResetModel();
    // 可见的行换了，全选那颗勾选框的三态与「有没有可勾的行」跟着变。
    emit selectionChanged();
}

void EntryListModel::rebuildVisibleRows()
{
    if (m_category == Category::Queue) {
        m_visible.clear();
        m_filtered.clear();
        m_queueResults = 0;
        for (int section = 1; section < queueLabels.size(); ++section) {
            if (m_queueFilter && section != m_queueFilter)
                continue;
            QList<int> tasks;
            for (int i = 0; i < m_rows.size(); ++i) {
                const Row &row = m_rows.at(i);
                if (queueSection(row.downloadState) == section && matches(row))
                    tasks.append(i);
            }
            if (tasks.isEmpty())
                continue;
            std::stable_sort(tasks.begin(), tasks.end(), [this](int left, int right) {
                return m_rows.at(left).queueOrder < m_rows.at(right).queueOrder;
            });
            Row &header = m_queueHeaders[section];
            header.sectionCount = tasks.size();
            header.header = true;
            header.group = section;
            header.entry.title = queueLabels.at(section);
            m_visible.append(-section);
            m_queueResults += tasks.size();
            if (!header.collapsed) {
                m_filtered.append(tasks);
                m_visible.append(tasks);
            }
        }
        const QSet<int> visible(m_filtered.cbegin(), m_filtered.cend());
        bool anchored = false;
        for (int i = 0; i < m_rows.size(); ++i) {
            if (!visible.contains(i))
                m_rows[i].selected = false;
            else if (!m_queueAnchor.isEmpty() && dedupeKey(m_rows.at(i).entry) == m_queueAnchor)
                anchored = true;
        }
        if (!anchored)
            m_queueAnchor.clear();
        return;
    }
    if (m_rows.isEmpty() || !m_rows.first().header) {
        m_filtered = m_visible = visibleSourceRows();
        return;
    }
    m_filtered.clear();
    m_visible.clear();
    int header = -1;
    bool shown = false;
    for (int i = 0; i < m_rows.size(); ++i) {
        const Row &row = m_rows.at(i);
        if (row.header) {
            header = i;
            shown = m_searchText.isEmpty();
            if (shown)
                m_visible.append(i);
        } else if (matches(row)) {
            m_filtered.append(i);
            if (!shown) {
                m_visible.append(header);
                shown = true;
            }
            if (!m_rows.at(header).collapsed)
                m_visible.append(i);
        }
    }
}

QList<int> EntryListModel::visibleSourceRows() const
{
    QList<int> visible;
    visible.reserve(m_rows.size());
    for (int source = 0; source < m_rows.size(); ++source) {
        if (matches(m_rows.at(source)))
            visible.append(source);
    }
    // 排序只作用于库段（v0.3 票 01）：非库行（在飞/待下载/失败/载体）整体仍在库行
    // 之前（票 18「在飞在前」），且段内恒首次出现序——重排在飞段会让进度行乱跳
    // （行号会跳的列表点不准）。库段内 stable_sort 保住同键行的首次出现序，
    // Default 档比较器恒假即原序。分段判据与 Processed 分类同认 downloadState。
    const auto segmentOf = [](const Row &row) {
        return row.downloadState == stateLibrary ? 1 : 0;
    };
    std::stable_sort(visible.begin(), visible.end(), [&](int left, int right) {
        const Row &a = m_rows.at(left);
        const Row &b = m_rows.at(right);
        const int segmentA = segmentOf(a);
        const int segmentB = segmentOf(b);
        if (segmentA != segmentB)
            return segmentA < segmentB;
        if (segmentA == 0)
            return false;
        switch (m_sortOrder) {
        case SortOrder::Title:
            return QString::localeAwareCompare(a.entry.title, b.entry.title) < 0;
        case SortOrder::UploadDate:
            // 缺值排段尾；都有值时新的在前。
            if (a.entry.uploadDate.has_value() != b.entry.uploadDate.has_value())
                return a.entry.uploadDate.has_value();
            if (a.entry.uploadDate && b.entry.uploadDate)
                return *a.entry.uploadDate > *b.entry.uploadDate;
            return false;
        case SortOrder::Default:
            return false;
        }
        return false;
    });
    return visible;
}

void EntryListModel::markQueued(int row)
{
    if (!isEntryRow(row))
        return;

    Row &target = m_rows[m_visible.at(row)];
    // 已入库的行不改：把一条库条目拉回排队态，行上会同时出现播放 / 删除与「排队中」。
    // 已经在路上的行也不改：那会把下载中的进度抹掉。
    if (!isSelectable(target))
        return;

    target.queueOrder = ++m_lastQueueOrder;
    putOnItsWay(target.selected,
                target.downloadState,
                target.progress,
                target.speedText,
                target.failureReason);

    queueStateChanged();
    if (m_category != Category::Queue)
        emit dataChanged(index(row), index(row));
    emit selectionChanged();
}

void EntryListModel::setSelected(int row, bool selected)
{
    if (!isEntryRow(row))
        return;

    Row &target = m_rows[m_visible.at(row)];
    if (!offersSelection(target) || target.selected == selected)
        return;

    target.selected = selected;
    const QModelIndex changed = index(row);
    emit dataChanged(changed, changed);
    if (target.group >= 0 && m_category != Category::Queue) {
        int header = row - 1;
        while (header >= 0 && !m_rows.at(m_visible.at(header)).header)
            --header;
        emit dataChanged(index(header), index(header), {GroupCheckStateRole});
    }
    emit selectionChanged();
}

EntryListModel::Eligibility EntryListModel::eligibility(const Row &row, QueueAction action, bool single) const
{
    const auto &state = row.downloadState;
    if (action == QueueAction::Pause || action == QueueAction::Cancel) {
        if (state == stateDownloading) {
            const auto backend = displayedProvenance(row);
            return backend && m_pauseCapableBackends.contains(backend->backend)
                ? Eligibility::Allowed : Eligibility::Unsupported;
        }
        if (state == stateQueued || (action == QueueAction::Cancel && state == statePaused))
            return Eligibility::Allowed;
        if (state == stateConverting || state == stateWaitingConvert)
            return Eligibility::Converting;
    } else if (action == QueueAction::Resume ? state == statePaused : state == stateFailed) {
        if (action != QueueAction::Remove && row.task && row.task->missingSource())
            return Eligibility::MissingSource;
        if (action != QueueAction::Remove && row.task && row.task->options
            && row.task->options->submissionUncertain)
            return Eligibility::CheckDtk;
        if (!single && action != QueueAction::Remove && row.task && row.task->options
            && row.task->options->confirmDirect)
            return Eligibility::ConfirmDirect;
        return Eligibility::Allowed;
    }
    return Eligibility::WrongState;
}

EntryListModel::QueuePlan EntryListModel::queuePlan(const QString &command, const QString &singleKey,
                                                   QueueScope scope) const
{
    const auto action = queueCommands.constFind(command);
    if (action == queueCommands.cend())
        return {};
    QueuePlan plan{action.value()};
    const bool selected = scope == QueueScope::SelectionOrAll && singleKey.isEmpty() && selectedCount() > 0;
    const bool global = singleKey.isEmpty() && !selected;
    if (global && (plan.action == QueueAction::Cancel || plan.action == QueueAction::Remove))
        return plan;
    for (const Row &row : m_rows) {
        if (!row.task || (selected && !row.selected)
            || (!singleKey.isEmpty() && dedupeKey(row.entry) != singleKey))
            continue;
        switch (eligibility(row, plan.action, !singleKey.isEmpty())) {
        case Eligibility::ConfirmDirect:
            ++plan.skipped[tr("抖音直投需逐项确认")];
            break;
        case Eligibility::CheckDtk:
            ++plan.skipped[tr("需核对 dtk 服务端任务")];
            break;
        case Eligibility::Allowed:
            plan.targets.append({*row.task, row.queueOrder, row.downloadState, row.runningBackend.has_value()});
            break;
        case Eligibility::Unsupported:
            ++plan.skipped[tr("后端不支持")];
            break;
        case Eligibility::Converting:
            ++plan.skipped[tr("已进入转换阶段")];
            break;
        case Eligibility::MissingSource:
            ++plan.skipped[row.task->entry.web && row.task->entry.web->discovered
                               ? tr("需要重新获取视频") : tr("需要重新粘贴来源链接")];
            break;
        case Eligibility::WrongState:
            if (!global)
                ++plan.skipped[tr("任务状态不适用")];
            break;
        }
    }
    // 暂停或取消在途任务会释放名额，先处理目标中的等待项，防止它们被提前派发。
    std::ranges::sort(plan.targets, [](const QueueTarget &a, const QueueTarget &b) {
        if (a.state != b.state && (a.state == stateQueued || b.state == stateQueued))
            return a.state == stateQueued;
        return a.order < b.order;
    });
    return plan;
}

QVariantMap EntryListModel::queueCounts() const
{
    QVariantMap counts;
    const bool selected = selectedCount() > 0;
    for (auto it = queueCommands.cbegin(); it != queueCommands.cend(); ++it) {
        const auto action = it.value();
        int count = 0;
        if (selected || (action != QueueAction::Cancel && action != QueueAction::Remove)) {
            for (const Row &row : m_rows) {
                if (row.task && (!selected || row.selected) && eligibility(row, action) == Eligibility::Allowed)
                    ++count;
            }
        }
        counts.insert(it.key(), count);
    }
    return counts;
}

void EntryListModel::setWaitingOrder(const QStringList &keys)
{
    if (keys.isEmpty())
        return;
    QHash<QString, qint64> positions;
    for (const QString &key : keys)
        positions.insert(key, ++m_lastQueueOrder);
    for (Row &row : m_rows) {
        if (row.downloadState == stateQueued)
            row.queueOrder = positions.value(dedupeKey(row.entry), row.queueOrder);
    }
    if (m_category == Category::Queue)
        applyFilter();
}

void EntryListModel::removeFailedTasks(const QSet<QString> &keys)
{
    beginResetModel();
    m_rows.removeIf([&](const Row &row) {
        return row.downloadState == stateFailed && keys.contains(dedupeKey(row.entry));
    });
    rebuildVisibleRows();
    endResetModel();
    emit queueChanged();
    emit selectionChanged();
}

void EntryListModel::selectQueueRow(int row, bool selected, bool extend)
{
    if (m_category != Category::Queue || !isEntryRow(row))
        return;
    if (!extend || m_queueAnchor.isEmpty()) {
        m_queueAnchor = dedupeKey(m_rows.at(m_visible.at(row)).entry);
        setSelected(row, selected);
        return;
    }
    int anchor = 0;
    while (anchor < rowCount() && (!isEntryRow(anchor)
           || dedupeKey(m_rows.at(m_visible.at(anchor)).entry) != m_queueAnchor))
        ++anchor;
    const int first = qMin(row, anchor);
    const int last = qMax(row, anchor);
    for (int i = first; i <= last; ++i) {
        if (isEntryRow(i))
            m_rows[m_visible.at(i)].selected = selected;
    }
    emit dataChanged(index(first), index(last), {SelectedRole});
    emit selectionChanged();
}

void EntryListModel::setAllVisibleSelected(bool selected)
{
    m_queueAnchor.clear();
    bool anythingChanged = false;
    for (const int source : m_filtered) {
        Row &target = m_rows[source];
        if (!offersSelection(target) || target.selected == selected)
            continue;
        target.selected = selected;
        anythingChanged = true;
    }
    if (!anythingChanged)
        return;

    // 一次全选是一次模型变动：整段发一个 dataChanged，比逐行发便宜，视图也只需要重画一遍。
    emit dataChanged(index(0), index(static_cast<int>(m_visible.size()) - 1));
    emit selectionChanged();
}

// 反选（票 14）照 setAllVisibleSelected 的形状：只碰可见的可勾行，一次反选是一次模型变动。
// 可见行里一行可勾的都没有时什么都不发——没有变动就没有通知。
void EntryListModel::invertVisibleSelection()
{
    bool anythingChanged = false;
    for (const int source : m_filtered) {
        Row &target = m_rows[source];
        if (!offersSelection(target))
            continue;
        target.selected = !target.selected;
        anythingChanged = true;
    }
    if (!anythingChanged)
        return;

    emit dataChanged(index(0), index(static_cast<int>(m_visible.size()) - 1));
    emit selectionChanged();
}

QList<BackendId> EntryListModel::selectedBackends() const
{
    QList<BackendId> backends;
    for (const Row &row : m_rows) {
        if (row.selected && offersSelection(row)) {
            if (auto id = backendChoiceOf(row); id && !backends.contains(*id))
                backends.append(*id);
        }
    }
    return backends;
}

QList<DownloadRequest> EntryListModel::selectedRequests() const
{
    QList<DownloadRequest> requests;
    // 走 m_rows 而不是 m_visible：勾选跨过滤保留，被分类或搜索藏起来的行也是用户勾过的，
    // 悄悄把它们从这一批里剔掉等于吞掉一次明确的选择。
    for (const Row &row : m_rows) {
        if (!row.selected || !offersSelection(row))
            continue;
        requests.append(DownloadRequest{row.entry, backendChoiceOf(row)});
    }
    return requests;
}

// 服务层真收下的那一批上路了。逐行调 markQueued(row) 在这里行不通——批量里可能有被分类
// 或搜索藏起来的行，那些行号在界面上不存在；而没被收下的行必须留在原态，
// 标成排队中就成了永远等不到进度的僵尸行。按去重键认行，不要求行勾着：
// 主列表模型不提供勾选（票 18），自动下载与直投领走的行同样从这里转排队态。
void EntryListModel::markQueuedFor(const QList<DownloadRequest> &accepted, const FormatSelection &format)
{
    QHash<QString, int> positions;
    for (int i = 0; i < accepted.size(); ++i)
        positions.insert(dedupeKey(accepted.at(i).entry), i);

    bool anythingChanged = false;
    for (Row &row : m_rows) {
        const int position = positions.value(dedupeKey(row.entry), -1);
        if (!isSelectable(row) || position < 0)
            continue;
        const DownloadRequest &request = accepted.at(position);
        for (int i = 0; i < row.routes.size(); ++i) {
            if (row.routes.at(i).backend == request.backend)
                row.routeIndex = i;
        }
        row.queueOrder = m_lastQueueOrder + position + 1;
        const auto &entry = request.entry;
        row.task = request;
        row.runningBackend.reset();
        row.formatText = entry.requestedAudioFormat ? audioFormatSummary(*entry.requestedAudioFormat)
            : formatSummary(request.options ? request.options->format : format);
        putOnItsWay(row.selected,
                    row.downloadState,
                    row.progress,
                    row.speedText,
                    row.failureReason);
        anythingChanged = true;
    }
    if (!anythingChanged)
        return;

    m_lastQueueOrder += accepted.size();
    queueStateChanged();
    if (m_category != Category::Queue && !m_visible.isEmpty())
        emit dataChanged(index(0), index(static_cast<int>(m_visible.size()) - 1));
    emit selectionChanged();
}

QVariantMap EntryListModel::webRecoveryInfo(const QString &key) const
{
    for (const auto &row : m_rows) {
        if (!row.task || !row.task->entry.web || dedupeKey(row.task->entry) != key
            || (row.downloadState != statePaused && row.downloadState != stateFailed))
            continue;
        const auto &entry = row.task->entry;
        const auto &episode = entry.web->episode;
        return {{"title", entry.title}, {"domain", entry.platform},
                {"revision", row.queueOrder},
                {"show", entry.collection ? entry.collection->title : episode.show},
                {"episodeNumber", entry.collection ? entry.collection->index.value_or(0) : episode.number},
                {"page", safeTaskSource(entry)}, {"playlist", !entry.web->discovered},
                {"paused", row.downloadState == statePaused},
                {"url", entry.web->url.toString(QUrl::FullyEncoded)}};
    }
    return {};
}

void EntryListModel::applyRecoveredSource(const DownloadRequest &request)
{
    const auto source = sourceRowFor(request.entry.platform, request.entry.contentId);
    if (source < 0 || (m_rows.at(source).downloadState != statePaused
                       && m_rows.at(source).downloadState != stateFailed))
        return;
    auto &row = m_rows[source];
    row.entry = request.entry;
    row.task = request;
    row.failureReason = request.entry.web ? QString() : tr("链接已补回。请核对直投范围。");
    row.progress = -1;
    const int visible = visibleRowFor(source);
    if (visible >= 0)
        emit dataChanged(index(visible), index(visible));
    queueStateChanged();
}

void EntryListModel::restoreTasks(const QList<QueueRecord> &tasks)
{
    QList<DownloadRequest> accepted;
    for (const auto &task : tasks)
        accepted.append(task.request);
    markQueuedFor(accepted);
    // 不重放旧进程的启动、速度和剩余时间。一次更新整批，避免逐条重排。
    for (const auto &task : tasks) {
        const auto &entry = task.request.entry;
        const int index = sourceRowFor(entry.platform, entry.contentId);
        if (index < 0 || !m_rows.at(index).task)
            continue;
        auto &row = m_rows[index];
        row.downloadState = task.state == QueueState::Failed ? stateFailed : statePaused;
        row.failureReason = task.failure;
        row.loginRequired = task.loginRequired;
        if (task.request.missingSource() && task.request.options && task.request.options->confirmDirect)
            row.failureReason = tr("未保留临时地址。请重新粘贴原直投链接，或放弃此项后重新添加。");
        else if (task.request.missingSource() && !entry.web)
            row.failureReason = tr("请重新粘贴来源链接。") + task.failure;
        if (task.started)
            row.runningBackend = displayedProvenance(row);
        if (task.totalBytes && *task.totalBytes > 0)
            row.progress = qBound(0., double(task.downloadedBytes) / *task.totalBytes, 1.);
    }
    queueStateChanged();
    if (!m_visible.isEmpty())
        emit dataChanged(index(0), index(rowCount() - 1));
    emit selectionChanged();
}

std::optional<DownloadRequest> EntryListModel::retryRequestAt(int row) const
{
    if (!isEntryRow(row))
        return std::nullopt;
    const Row &target = m_rows.at(m_visible.at(row));
    if (target.downloadState != stateFailed || !target.task)
        return std::nullopt;
    return target.task;
}

void EntryListModel::toggleTaskDetails(int row)
{
    if (!isEntryRow(row))
        return;
    Row &target = m_rows[m_visible.at(row)];
    if (!target.task)
        return;
    target.detailsExpanded = !target.detailsExpanded;
    emit dataChanged(index(row), index(row), {DetailsExpandedRole});
}

int EntryListModel::selectedCount() const
{
    int count = 0;
    for (const Row &row : m_rows)
        count += row.selected ? 1 : 0;
    return count;
}

int EntryListModel::selectableRowCount() const
{
    int count = 0;
    for (const Row &row : m_rows)
        count += offersSelection(row) ? 1 : 0;
    return count;
}

bool EntryListModel::allVisibleSelected() const
{
    int selectable = 0;
    for (const int source : m_filtered) {
        const Row &row = m_rows.at(source);
        if (!offersSelection(row))
            continue;
        ++selectable;
        if (!row.selected)
            return false;
    }
    // 一行可勾的都没有时不算「全勾上了」：那时全选那颗框该是空的，不是打勾的。
    return selectable > 0;
}

bool EntryListModel::someVisibleSelected() const
{
    for (const int source : m_filtered) {
        if (m_rows.at(source).selected)
            return true;
    }
    return false;
}

bool EntryListModel::hasVisibleSelectableRows() const
{
    for (const int source : m_filtered) {
        if (offersSelection(m_rows.at(source)))
            return true;
    }
    return false;
}

void EntryListModel::applyStarted(const QString &platform, const QString &contentId, Provenance provenance)
{
    const int source = sourceRowFor(platform, contentId);
    if (source < 0)
        return;
    const bool fallback = m_rows.at(source).downloadState == stateDownloading;
    m_rows[source].runningBackend = provenance;
    // 有些后端不报告进度，派发时先显示下载中，指标保持空白。
    applyProgress({platform, contentId});
    if (fallback && m_category == Category::Queue)
        emit selectionChanged();
}

void EntryListModel::applyProgress(const DownloadProgress &progress)
{
    const int source = sourceRowFor(progress.platform, progress.contentId);
    if (source < 0)
        return;

    Row &target = m_rows[source];
    // 已入库的行不再接受进度：多格式合并时 finished 行之后还可能有迟到的进度。
    // 已暂停的行同理（票 09）：进程已杀，不该再有进度；恢复走 applyResumed 回排队态。
    if (target.downloadState == stateLibrary || target.downloadState == statePaused)
        return;

    const bool wasSelectable = isSelectable(target);
    // 进度到达就意味着在下载，所以待下载态与失败态都直接提上来：假适配器是同步发进度的，
    // 事件会比 markDownloading 先到，只认 markDownloading 就会把那一次进度丢掉。
    const bool started = target.downloadState != stateDownloading;
    target.downloadState = stateDownloading;
    target.remainingText = progress.secondsRemaining && *progress.secondsRemaining >= 0
                               ? formatDuration(*progress.secondsRemaining) : QString();
    target.failureReason.clear();
    target.progress = (progress.totalBytes && *progress.totalBytes > 0)
                          ? qBound(0.0,
                                   static_cast<qreal>(progress.downloadedBytes)
                                       / static_cast<qreal>(*progress.totalBytes),
                                   1.0)
                          : -1.0;
    target.speedText = progress.bytesPerSecond && *progress.bytesPerSecond >= 0
                           ? formatSpeed(*progress.bytesPerSecond) : QString();
    const bool selectableFlipped = isSelectable(target) != wasSelectable;
    if (started)
        queueStateChanged();

    // 这一行被过滤掉了就不发通知：那个行号在界面上不存在，QML 拿到会去索引一个没有的行。
    // 状态已经记在 m_rows 里，换个分类回来时是对的。
    const int row = visibleRowFor(source);
    if (row >= 0) {
        const QModelIndex changed = index(row);
        emit dataChanged(changed, changed);
    }
    // 待下载/失败 → 下载中这一跨改的是可勾性，而「本次 N 条」与操作条出没都数可勾行：
    // 进度事件只发 dataChanged，不补这一发 N 就停在上一个数上。
    if (selectableFlipped)
        emit selectionChanged();
}

void EntryListModel::applyRetry(const QString &platform, const QString &contentId, int seconds,
                                const TaskOptions &options, const QString &reason)
{
    const int source = sourceRowFor(platform, contentId);
    if (source < 0)
        return;
    Row &row = m_rows[source];
    if (!row.task || (row.downloadState != stateQueued && row.downloadState != stateDownloading))
        return;
    const bool requeue = row.downloadState == stateDownloading;
    row.task->options = options;
    row.retrySeconds = seconds;
    row.failureReason = safeFailureReason(reason);
    if (requeue) {
        row.downloadState = stateQueued;
        row.queueOrder = ++m_lastQueueOrder;
        row.speedText.clear();
        row.remainingText.clear();
        queueStateChanged();
    }
    const int visible = visibleRowFor(source);
    if (visible >= 0)
        emit dataChanged(index(visible), index(visible));
}

void EntryListModel::applyFailure(const DownloadFailure &failure)
{
    const int source = sourceRowFor(failure.platform, failure.contentId);
    if (source < 0)
        return;

    Row &target = m_rows[source];
    // 已经入库的行不再接受失败：回退成功之后再迟到的失败不该把一条好端端的库条目标红。
    if (target.downloadState == stateLibrary)
        return;

    const bool wasSelectable = isSelectable(target);
    target.downloadState = stateFailed;
    target.progress = -1.0;
    target.speedText.clear();
    target.failureReason = safeFailureReason(failure.reason);
    target.loginRequired = failure.loginRequired;
    if (target.task && target.task->options)
        target.task->options->submissionUncertain = failure.submissionUncertain;
    const bool selectableFlipped = isSelectable(target) != wasSelectable;

    queueStateChanged();
    const int row = visibleRowFor(source);
    if (row >= 0) {
        const QModelIndex changed = index(row);
        emit dataChanged(changed, changed);
    }
    // 下载中 → 失败这一跨让行重新可勾（批量重试），同 applyProgress 的理由补一发。
    if (selectableFlipped)
        emit selectionChanged();
}

void EntryListModel::applyConversionQueued(const QString &platform, const QString &contentId)
{
    applyConversionState(platform, contentId, stateWaitingConvert, -1.0, true);
}

void EntryListModel::applyConversionProgress(const QString &platform,
                                             const QString &contentId,
                                             int percent)
{
    // 转换不显速度（转码速度波动大，显了误导）：这一格换成「转换中 x%」，由界面拼。
    applyConversionState(platform,
                         contentId,
                         stateConverting,
                         percent >= 0 ? qBound(0.0, percent / 100.0, 1.0) : -1.0,
                         false);
}

void EntryListModel::applyConversionState(const QString &platform,
                                          const QString &contentId,
                                          const QString &state,
                                          double progress,
                                          bool clearFailureReason)
{
    const int source = sourceRowFor(platform, contentId);
    if (source < 0)
        return;

    Row &target = m_rows[source];
    // 已入库的行不再接受转换状态（与 applyProgress 同一条理由：迟到的事件不该动库行）。
    if (target.downloadState == stateLibrary)
        return;

    const bool wasSelectable = isSelectable(target);
    const bool moved = queueSection(target.downloadState) != queueSection(state);
    const bool leavingDownload = target.downloadState == stateDownloading;
    target.downloadState = state;
    target.progress = progress;
    target.speedText.clear();
    if (clearFailureReason)
        target.failureReason.clear();
    const bool selectableFlipped = isSelectable(target) != wasSelectable;
    if (moved)
        queueStateChanged();
    else if (leavingDownload && m_category == Category::Queue)
        emit selectionChanged();

    const int row = visibleRowFor(source);
    if (row >= 0) {
        const QModelIndex changed = index(row);
        emit dataChanged(changed, changed);
    }
    if (selectableFlipped)
        emit selectionChanged();
}

// ---- 暂停/恢复/取消三态（v0.3 票 09）----

void EntryListModel::applyPaused(const QString &platform, const QString &contentId)
{
    const int source = sourceRowFor(platform, contentId);
    if (source < 0)
        return;
    Row &target = m_rows[source];
    if (target.downloadState != stateDownloading && target.downloadState != stateQueued)
        return;

    target.downloadState = statePaused;
    target.retrySeconds = 0;
    // 进度冻结在当前百分比（定案 4），速度文字让位给「已暂停」（界面拼）。
    target.speedText.clear();
    target.failureReason.clear();

    queueStateChanged();
    const int row = visibleRowFor(source);
    if (row >= 0) {
        const QModelIndex changed = index(row);
        emit dataChanged(changed, changed);
    }
    // 下载中与已暂停都不可勾，可勾性没翻，不补 selectionChanged。
}

void EntryListModel::applyResumed(const QString &platform, const QString &contentId)
{
    const int source = sourceRowFor(platform, contentId);
    if (source < 0)
        return;
    Row &target = m_rows[source];
    if (target.downloadState != statePaused)
        return;

    // 恢复时服务会把任务追加到等待队尾。
    if (target.task && target.task->options)
        target.task->options->confirmDirect = false;
    target.queueOrder = ++m_lastQueueOrder;
    putOnItsWay(target.selected,
                target.downloadState,
                target.progress,
                target.speedText,
                target.failureReason);

    queueStateChanged();
    const int row = visibleRowFor(source);
    if (row >= 0) {
        const QModelIndex changed = index(row);
        emit dataChanged(changed, changed);
    }
}

void EntryListModel::applyCancelled(const QString &platform, const QString &contentId)
{
    const int source = sourceRowFor(platform, contentId);
    if (source < 0)
        return;
    Row &target = m_rows[source];
    // 取消不是失败（ui.md 状态与反馈 5）：回未下载态，不标红、不写失败原因。
    if (target.downloadState != stateDownloading && target.downloadState != statePaused
        && target.downloadState != stateQueued)
        return;

    const bool wasSelectable = isSelectable(target);
    target.downloadState = statePending;
    target.task.reset();
    target.retrySeconds = 0;
    target.selected = false;
    target.runningBackend.reset();
    target.queueOrder = 0;
    target.detailsExpanded = false;
    target.progress = -1.0;
    target.speedText.clear();
    target.failureReason.clear();
    const bool selectableFlipped = isSelectable(target) != wasSelectable;

    queueStateChanged();
    const int row = visibleRowFor(source);
    if (row >= 0) {
        const QModelIndex changed = index(row);
        emit dataChanged(changed, changed);
    }
    // 回未下载态让行重新可勾（可再下），同 applyFailure 的理由补一发。
    if (selectableFlipped)
        emit selectionChanged();
}

void EntryListModel::setPauseCapableBackends(const QList<BackendId> &backends)
{
    m_pauseCapableBackends = backends;
}

void EntryListModel::setNamingContext(const QString &pattern, DirectoryRule rule)
{
    if (m_namingPattern == pattern && m_directoryRule == rule)
        return;
    m_namingPattern = pattern;
    m_directoryRule = rule;
    // 预计保存路径变了：刷新任务详情那一格（生产里紧随其后的 sync 会整体重置，这里
    // 单独改上下文时也要让视图跟上）。
    if (rowCount() > 0)
        emit dataChanged(index(0), index(rowCount() - 1), {TaskDetailsRole});
}

// 直投的占位行收尾（票 17）。只打标记不动行：紧随其后的那一次 sync() 会做完整的模型 reset，
// 在那里丢行比在这里手动 beginRemoveRows 安全——m_rows 与 m_visible 两套下标不必各自对齐一次。
// 也不发 selectionChanged：能被收掉的行一定是排队或下载中，那两种态本就不可勾，
// 「本次 N 条 · 已选 M 条」两个数都不因它而变。
void EntryListModel::retireRow(const QString &platform, const QString &contentId)
{
    const int source = sourceRowFor(platform, contentId);
    if (source < 0)
        return;
    m_rows[source].retired = true;
}

void EntryListModel::setBackendChoice(int row, int choice)
{
    if (!isEntryRow(row))
        return;

    Row &target = m_rows[m_visible.at(row)];
    if (choice < 0 || choice >= target.routes.size() || target.routeIndex == choice)
        return;

    target.routeIndex = choice;
    if (target.task && target.downloadState == stateFailed)
        target.task->backend = target.routes.at(choice).backend;
    // 已提交任务只有在重试被接受后才清除失败状态。
    if (target.downloadState == stateFailed && !target.queueOrder) {
        target.failureReason.clear();
        target.downloadState = statePending;
        queueStateChanged();
    }

    const QModelIndex changed = index(row);
    emit dataChanged(changed, changed);
    if (target.group >= 0)
        emit selectionChanged();
}

std::optional<BackendId> EntryListModel::backendChoiceAt(int row) const
{
    if (!isEntryRow(row))
        return std::nullopt;
    return backendChoiceOf(m_rows.at(m_visible.at(row)));
}

std::optional<BackendId> EntryListModel::backendChoiceOf(const Row &row)
{
    if (row.routeIndex >= row.routes.size())
        return std::nullopt;
    return row.routes.at(row.routeIndex).backend;
}

std::optional<MediaEntry> EntryListModel::entryAt(int row) const
{
    if (!isEntryRow(row))
        return std::nullopt;
    return m_rows.at(m_visible.at(row)).entry;
}

int EntryListModel::sourceRowFor(const QString &platform, const QString &contentId) const
{
    for (int source = 0; source < m_rows.size(); ++source) {
        const MediaEntry &entry = m_rows.at(source).entry;
        if (entry.platform == platform && entry.contentId == contentId)
            return source;
    }
    return -1;
}

int EntryListModel::visibleRowFor(int sourceRow) const
{
    return static_cast<int>(m_visible.indexOf(sourceRow));
}

} // namespace octograb
