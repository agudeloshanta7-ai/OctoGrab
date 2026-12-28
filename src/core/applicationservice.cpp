#include <core/applicationservice.h>

#include <algorithm>
#include <limits>

#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include <QStorageInfo>
#include <utility>

#include <core/platform.h>
#include <core/processshutdown.h>
#include <core/dtkadapter.h>

namespace octograb {

namespace {

VolumeSpace volumeSpace(const QString &path)
{
    // 首次下载前临时目录可能尚未创建。只查询已有的父目录。
    QDir dir(path);
    while (!dir.exists()) {
        const QString parent = QFileInfo(dir.absolutePath()).absolutePath();
        if (parent == dir.absolutePath())
            return {};
        dir.setPath(parent);
    }
    const QStorageInfo storage(dir.absolutePath());
    if (!storage.isValid() || !storage.isReady())
        return {};
    return {storage.device().isEmpty() ? storage.rootPath().toUtf8() : storage.device(),
            storage.bytesAvailable()};
}

qint64 estimatedBytes(const MediaEntry &entry, const TierSelection &tier)
{
    if (tier.mediaType == MediaType::Audio && entry.mediaType != MediaType::Audio)
        return 0; // 视频原件的大小不能代表单独的音轨。
    if (entry.mediaType == MediaType::Video && entry.tierFormats.contains(tier.quality))
        return entry.tierFormats.value(tier.quality).sizeBytes;
    return entry.sizeBytes.value_or(0);
}

qint64 addBytes(qint64 a, qint64 b)
{
    return a + qMin(b, std::numeric_limits<qint64>::max() - a);
}

bool separateStreams(const MediaEntry &entry, const TierSelection &tier)
{
    return tier.mediaType == MediaType::Video
        && !entry.tierFormats.value(tier.quality).audioFormatId.isEmpty();
}

bool embedsSubtitles(const IngestProduct &product, const TaskOptions &options)
{
    if (!options.embedSubtitles || product.subtitles.isEmpty())
        return false;
    const auto container = convertsAnything(options.format)
        ? options.format.container
        : containerFormatForName(QFileInfo(product.original.path).suffix().toLower())
              .value_or(ContainerFormat::Keep);
    return containerAcceptsSrt(container);
}

bool needsConversion(const MediaEntry &entry, const FormatSelection &format,
                     AudioFormat audio, bool embed)
{
    if (entry.requestedAudioFormat || entry.mediaType == MediaType::Audio)
        return entry.requestedAudioFormat.value_or(audio) != AudioFormat::Keep;
    return convertsAnything(format) || embed;
}

struct SpaceBudget {
    SpaceEstimate estimate;
    qint64 conversion = 0;
    QList<qint64> merges;

    void addStaged(qint64 size, bool converts)
    {
        estimate.libraryBytes = addBytes(estimate.libraryBytes, size);
        // 下载可并行，转换串行。按原件大小估算成品，只加最大的一份。
        if (converts)
            conversion = qMax(conversion, size);
    }

    void add(const MediaEntry &entry, const TaskOptions &options, AudioFormat audio,
             std::optional<qint64> total = {}, qint64 downloaded = 0)
    {
        // 分流进度只报当前一条流，不能用它覆盖已知的音视频合计。
        const auto selected = estimatedBytes(entry, options.tier);
        const auto size = options.separateStreams || !(total > 0)
            ? qMax(selected, total.value_or(0)) : *total;
        if (size <= 0) {
            ++estimate.unknownCount;
            return;
        }
        estimate.stagingBytes = addBytes(estimate.stagingBytes, size - std::clamp<qint64>(downloaded, 0, size));
        if (options.separateStreams) {
            // 后端合并完成才交给串行转换，两阶段共用一份额外空间。
            merges.append(size);
            addStaged(size, false);
            return;
        }
        addStaged(size, needsConversion(entry, options.format, audio,
                                         options.embedSubtitles && !entry.requestedSubtitles.isEmpty()));
    }

    SpaceEstimate check(VolumeSpace staging, VolumeSpace library, int concurrent)
    {
        auto result = estimate;
        result.stagingBytes = addBytes(result.stagingBytes, conversion);
        std::ranges::sort(merges, std::greater{});
        for (int i = 0; i < concurrent && i < merges.size(); ++i)
            result.stagingBytes = addBytes(result.stagingBytes, merges.at(i));
        result.sharedVolume = !staging.volume.isEmpty() && staging.volume == library.volume;
        result.stagingAvailable = staging.available;
        result.libraryAvailable = library.available;
        return result;
    }
};

} // namespace

bool SpaceEstimate::insufficient() const
{
    return (stagingAvailable >= 0 && (stagingAvailable == 0 || stagingBytes > stagingAvailable))
           || (!sharedVolume && libraryAvailable >= 0
               && (libraryAvailable == 0 || libraryBytes > libraryAvailable));
}

void ApplicationService::setSpaceProbe(std::function<VolumeSpace(const QString &)> probe)
{
    m_spaceProbe = std::move(probe);
}

SpaceEstimate ApplicationService::previewSpace(const QList<DownloadRequest> &requests,
                                                const TierSelection &tier,
                                                const FormatSelection &format) const
{
    SpaceBudget budget;
    for (const auto &request : requests) {
        TaskOptions options{tier, format, m_embedSubtitles};
        options.separateStreams = request.backend.value_or(BackendId::YtDlp) == BackendId::YtDlp
                                  && separateStreams(request.entry, tier);
        budget.add(request.entry, options, m_audioFormat);
    }
    return budget.check(m_spaceProbe(m_stagingRoot), m_spaceProbe(m_library.directory()),
                        m_maxConcurrentDownloads);
}

ApplicationService::ApplicationService(MediaLibrary library,
                                       HttpTransfer *coverTransfer,
                                       const QString &coverCacheDirectory,
                                       MediaTranscoder *transcoder,
                                       QObject *parent,
                                       std::function<qint64()> now)
    : QObject(parent),
      m_library(std::move(library)),
      m_stagingRoot(QDir::tempPath()),
      m_spaceProbe(volumeSpace),
      m_now(std::move(now)),
      m_covers(coverCacheDirectory.isEmpty() ? defaultCoverCacheDirectory() : coverCacheDirectory,
               coverTransfer,
               this),
      m_transcoder(transcoder ? transcoder : &m_transcoderOwned)
{
    // 启动即重建：库目录是唯一事实来源，内存索引只是它的缓存，所以每次起来都从目录扫一遍，
    // 不继承上一次进程留下的任何状态。放在构造函数里而不是留给调用方，是因为忘掉这一步的
    // 后果是「库看起来空了」，而不是一个报错。
    m_library.rebuild();
    m_retryTimer.setInterval(1000);
    m_retryTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_retryTimer, &QTimer::timeout, this, &ApplicationService::updateRetries);
    // 等本轮同步回调、批量继续和派发全部返回，再核对真实队列。暂停、取消本身不触发通知。
    m_completionCheck.setSingleShot(true);
    connect(this, &ApplicationService::activeDownloadsChanged, this, [this] {
        if (m_running.isEmpty() && m_queued.isEmpty())
            m_completionCheck.start();
    });
    connect(&m_completionCheck, &QTimer::timeout, this, [this] {
        if (m_shuttingDown || !m_running.isEmpty() || !m_pendingRuns.isEmpty() || !m_queued.isEmpty()
            || (!m_batchResult.succeeded && !m_batchResult.skipped && m_batchFailures.isEmpty()))
            return;
        const int attention = std::ranges::count(m_batchFailures, true);
        auto result = std::exchange(m_batchResult, {});
        result.failed = m_batchFailures.size() - attention;
        result.needsAttention = attention + m_paused.size();
        m_batchFailures.clear();
        emit queueFinished(result);
    });

    // 首帧图落盘（票 20）：登记到对应条目上再通知界面刷新那一行。条目在抽帧期间被删了
    // 就什么都不发——jpg 留在库目录里也只是孤儿，不影响索引。
    connect(&m_thumbnails,
            &ThumbnailExtractor::thumbnailReady,
            this,
            [this](const QString &libraryPath, const QString &thumbnailPath) {
                if (m_library.setLocalThumbnailPath(libraryPath, thumbnailPath))
                    emit libraryChanged();
            });

    // 封面落盘（票 21，ADR-0013）：封面到达就落盘——条目已在库就写库里的同主名 jpg
    //（覆盖首帧，重解析升级与迟到封面同一条路）；没入库就记到已解析条目上，解析窗/主列表
    // 显示临时封面、住临时区等入库转正。两边都不在（过期解析的迟到封面）就什么都不做。
    // 在库与已解析互斥处理是对的：键已在库的解析条目被库行吸收、不单独成行（EntryListModel::sync），
    // 所以没有解析窗行要更新，升级库那一行就是用户看得见的全部。
    connect(&m_covers,
            &CoverFetcher::coverReady,
            this,
            [this](const QString &platform, const QString &contentId, const QString &coverPath) {
                for (const MediaEntry &entry : m_library.entries()) {
                    if (entry.platform == platform && entry.contentId == contentId) {
                        if (placeLibraryCover(coverPath, entry.libraryPath))
                            emit libraryChanged();
                        return;
                    }
                }
                bool changed = false;
                for (RoutedEntry &routed : m_resolvedEntries) {
                    if (routed.entry.platform == platform && routed.entry.contentId == contentId) {
                        routed.entry.localThumbnailPath = coverPath;
                        changed = true;
                    }
                }
                if (changed)
                    emit resolvedEntriesChanged();
            });

    // 转换进度直接转发给界面（行显「转换中 x%」）。直投的载体行键与产物键不同
    // （产物各有各的内容 ID），转换期间唯一可见的行是载体行——进度镜像一份给它，
    // 不然整段转换期载体行冻在「下载中」的旧进度上（票 22 定案⑥）。
    connect(m_transcoder,
            &MediaTranscoder::progressed,
            this,
            [this](const QString &platform, const QString &contentId, int percent) {
                emit conversionProgressed(platform, contentId, percent);
                for (auto it = m_pendingConversions.cbegin(); it != m_pendingConversions.cend();
                     ++it) {
                    const auto &run = m_pendingRuns.constFind(it->runId).value();
                    const auto &entry = run.task->products.at(it->index).entry;
                    if (entry.platform != platform || entry.contentId != contentId)
                        continue;
                    if (run.carrierRow
                        && (run.platform != platform || run.contentId != contentId))
                        emit conversionProgressed(run.platform, run.contentId, percent);
                    break;
                }
            });
    // 转换收尾：产物落定（成功用转换产物、失败用原文件），入库走与直接入库同一条接缝。
    // 认临时文件路径：它是任务的身份，键不在账上 = 迟到的收尾（换库目录清过账），忽略。
    connect(m_transcoder,
            &MediaTranscoder::finished,
            this,
            [this](const QString &inputPath, const QString &outputPath, bool succeeded) {
                const auto it = m_pendingConversions.find(inputPath);
                if (it == m_pendingConversions.end())
                    return;
                const PendingArtifact artifact = it.value();
                m_pendingConversions.erase(it);
                if (!succeeded)
                    emit conversionFailed(false);
                ingestArtifact(artifact, succeeded ? outputPath : inputPath);
            });
}

ApplicationService::~ApplicationService()
{
    // AppSession 的通知字段可能已析构，最后一次补写不能再回调界面。
    const QSignalBlocker blocker(this);
    if (m_progressSave.isActive())
        saveQueue();
}

QList<QueueRecord> ApplicationService::restoreQueue(const QString &path, const QString &stagingRoot)
{
    if (path.isEmpty() || !m_queuePath.isEmpty())
        return {};
    m_queuePath = path;
    if (!stagingRoot.isEmpty())
        m_stagingRoot = stagingRoot;
    m_progressSave.setSingleShot(true);
    m_progressSave.setInterval(2000);
    connect(&m_progressSave, &QTimer::timeout, this, &ApplicationService::saveQueue);
    QList<QueueRecord> restored;
    const auto loaded = readQueue(path, stagingRoot);
    if (!loaded.writable) {
        m_queueWritable = false;
        emit queueWarning(tr("下载队列无法读写，已保留原件。请检查应用数据目录权限后重启。"));
    } else if (loaded.damaged) {
        emit queueWarning(tr("部分队列记录损坏，已备份原件。请核对找回的任务并重新添加缺失项。"));
    }
    for (const auto &record : loaded.tasks) {
        const auto &request = record.request;
        auto *adapter = adapterWithId(*request.backend);
        if (record.products.isEmpty()) {
            if (!adapter || (!request.entry.sourceUrl.isEmpty() && !adapter->accepts(request.entry.sourceUrl)))
                continue;
            adapter->restoreStaging(request.entry, record.stagingToken);
        }
        if (record.state == QueueState::Failed)
            m_failed.append(record);
        else
            m_paused.append({adapter, request.entry, *request.options, record.started,
                             record.downloadedBytes, record.totalBytes,
                             record.state != QueueState::Paused && !request.options->confirmDirect,
                             record.stagingToken, record.remote, record.products, record.failure});
        restored.append(record);
    }
    return restored;
}

RoutedEntry ApplicationService::restoredEntry(const DownloadRequest &request) const
{
    const auto &entry = request.entry;
    if (!request.backend || !request.options)
        return RoutedEntry{entry};
    if (request.options->localProcessing) {
        RoutedEntry row{entry, {entry.provenance.value_or(Provenance{*request.backend})}};
        row.urlOnly = *request.backend == BackendId::DouyinDownloader;
        return row;
    }
    auto *adapter = adapterWithId(*request.backend);
    if (!adapter)
        return RoutedEntry{entry};
    const bool direct = adapter->resolvesToUrlOnly();
    RoutedEntry row{entry, {adapter->provenanceFor(entry.platform)}};
    row.urlOnly = direct;
    if ((direct || adapter->id() == BackendId::Dtk)
        && !entry.missingSource() && !request.options->submissionUncertain) {
        for (const auto &route : routesFor(entry.sourceUrl, entry.platform, direct)) {
            if (route.backend != request.backend)
                row.routes.append(route);
        }
    }
    return row;
}

QueueSummary ApplicationService::queueSummary() const
{
    const auto pending = std::ranges::count_if(m_paused, &Attempt::awaitingConsent);
    std::optional<double> speed = 0;
    for (const auto &task : m_running) {
        if (!task.bytesPerSecond || !qIsFinite(*task.bytesPerSecond) || *task.bytesPerSecond < 0) {
            speed.reset();
            break;
        }
        *speed += *task.bytesPerSecond;
    }
    return {m_running.size() + m_pendingRuns.size(), m_queued.size(),
            m_paused.size(), m_failed.size(), pending, m_running.size(), speed};
}

void ApplicationService::continueRestoredDownloads()
{
    QList<MediaEntry> resumed;
    for (auto &task : m_paused) {
        if (task.awaitingConsent) {
            resumed.append(task.entry);
            m_queued.append(task);
            m_queued.last().awaitingConsent = false;
        }
    }
    if (resumed.isEmpty())
        return;
    m_paused.removeIf([](const Attempt &task) { return task.awaitingConsent; });
    saveQueue();
    for (const auto &entry : std::as_const(resumed))
        emit downloadResumed(entry.platform, entry.contentId);
    updateRetries();
    pumpQueue();
}

QueueRecord ApplicationService::Attempt::record(QueueState state, const QString &failure) const
{
    DownloadRequest request{entry, options.backend};
    // 队列不保存临时格式 ID，但要保留所选档位的大小，重启后仍按同一估值检查。
    if (entry.tierFormats.contains(options.tier.quality)) {
        const auto bytes = estimatedBytes(entry, options.tier);
        request.entry.sizeBytes = bytes > 0 ? std::optional{bytes} : std::nullopt;
    }
    request.options = options;
    return QueueRecord{request, state, downloadedBytes, totalBytes,
                       options.retryAtMs ? retryReason : safeFailureReason(failure),
                       started, stagingToken, remote, products};
}

bool ApplicationService::saveAndShutdown(bool allowUnsaved)
{
    if (m_shuttingDown)
        return true;
    m_shuttingDown = true;
    if (!saveQueue() && !allowUnsaved) {
        m_shuttingDown = false;
        return false;
    }
    m_retryTimer.stop();
    m_progressSave.stop();
    // 进程退出时的失败或完成回调不能覆盖刚保存的任务。
    for (auto *adapter : std::as_const(m_adapters))
        disconnect(adapter, nullptr, this, nullptr);
    disconnect(m_transcoder, nullptr, this, nullptr);
    m_transcoder->shutdown();
    m_thumbnails.clear();
    for (auto *adapter : std::as_const(m_adapters))
        stopOwnedProcesses(*adapter);
    return true;
}

bool ApplicationService::saveQueue()
{
    if (m_queuePath.isEmpty())
        return true;
    if (!m_queueWritable)
        return false;
    m_progressSave.stop();
    QList<QueueRecord> records;
    for (const auto &task : std::as_const(m_running))
        records.append(task.record(QueueState::Running));
    for (const auto &task : std::as_const(m_queued))
        records.append(task.record(QueueState::Queued));
    for (const auto &task : std::as_const(m_paused))
        records.append(task.record(task.awaitingConsent ? QueueState::Queued : QueueState::Paused));
    records.append(m_failed);
    for (const auto &run : std::as_const(m_pendingRuns)) {
        if (run.task)
            records.append(*run.task);
    }
    if (!writeQueue(m_queuePath, records)) {
        emit queueWarning(tr("未能保存下载队列。请检查磁盘空间和写入权限。"));
        return false;
    }
    return true;
}

void ApplicationService::addAdapter(BackendAdapter *adapter)
{
    if (auto *dtkAdapter = qobject_cast<DtkAdapter *>(adapter)) {
        connect(dtkAdapter, &DtkAdapter::submitted, this,
                [this, adapter](const MediaEntry &entry, const dtk::RemoteDownload &remote) {
            auto task = peekAttempt(m_running, entry.platform, entry.contentId, adapter);
            if (task != m_running.end()) {
                task->remote = remote;
                saveQueue();
            }
        });
    }
    connect(adapter, &BackendAdapter::stagingReady, this,
            [this, adapter](const QString &platform, const QString &id, const QString &token) {
                auto task = peekAttempt(m_running, platform, id, adapter);
                if (task != m_running.end() && task->stagingToken != token) {
                    task->stagingToken = token;
                    saveQueue();
                }
            });
    connect(adapter,
            &BackendAdapter::resolved,
            this,
            [this, adapter](const QUrl &requestUrl, const QList<MediaEntry> &entries, quint64 id) {
                const int index = takeSource(id, adapter, requestUrl);
                if (index < 0)
                    return;
                ResolveGroup &group = m_resolveGroups[index];
                group.count = entries.size();
                const auto oldSize = m_resolvedEntries.size();
                for (const MediaEntry &entry : entries) {
                    const QString key = dedupeKey(entry);
                    if (m_resolvedKeys.contains(key)) {
                        ++group.duplicates;
                        continue;
                    }
                    m_resolvedKeys.insert(key);
                    const bool urlOnly = adapter->resolvesToUrlOnly();
                    if (urlOnly && adapter->id() == BackendId::DouyinDownloader)
                        recoverDirectSource(entry);
                    RoutedEntry routed{entry,
                                       routesFor(entry.sourceUrl, entry.platform,
                                                 urlOnly && m_resolveGroups.size() > 1),
                                       // 已处理（GLOSSARY.md）：去重键已在库里。界面上的默认
                                       // 勾选照它走，所以重跑同一个合集不会重复下载（spec 故事 9）。
                                       m_library.contains(entry.platform, entry.contentId)};
                    // 直投的载体行（票 17）：承担解析的适配器自己声明产出的是 URL-only 行。
                    routed.urlOnly = urlOnly;
                    if (m_resolveGroups.size() > 1)
                        routed.sourceGroup = index;
                    m_resolvedEntries.append(std::move(routed));
                }
                // 按粘贴顺序展示，后返回的一整组一次搬到位，不打乱组内顺序。
                auto middle = m_resolvedEntries.begin() + oldSize;
                auto position = std::lower_bound(m_resolvedEntries.begin(), middle, index,
                    [](const RoutedEntry &entry, int group) { return entry.sourceGroup < group; });
                std::rotate(position, middle, m_resolvedEntries.end());

                // 解析时下载封面（票 21）：带远端封面的条目趁新鲜抓下来住临时区，已在库的
                // 条目也抓（重解析升级它的旧图）。coverReady 会把临时封面记到对应已解析行上。
                m_covers.fetchAll(entries);

                finishSource(index);
            });

    connect(adapter,
            &BackendAdapter::resolveFailed,
            this,
            [this, adapter](const ResolveFailure &failure, quint64 id) {
                const int index = takeSource(id, adapter, failure.requestUrl);
                if (index < 0)
                    return;

                // 专用后端没解析出来就换通用后端再解析一次。回退是既成事实而不是待办，
                // 用户不需要做任何事，界面上也不单独标（ui.md 状态与反馈 1）。
                BackendAdapter *fallback = genericFallback(adapter, failure.requestUrl);
                if (fallback && fallback->canResolve()) {
                    m_runningSources.insert(id, {index, fallback});
                    fallback->resolve(failure.requestUrl, id);
                    return;
                }

                finishSource(index, failure.reason.isEmpty()
                    ? QStringLiteral("后端未返回原因。请检查链接是否可访问。") : failure.reason);
            });

    connect(adapter,
            &BackendAdapter::downloadProgressed,
            this,
            [this, adapter](const DownloadProgress &progress) {
                // 与完成、失败一样，只接收仍在执行的尝试，避免已取消的任务被迟到进度复活。
                auto task = peekAttempt(m_running, progress.platform, progress.contentId, adapter);
                if (task != m_running.end()) {
                    task->downloadedBytes = progress.downloadedBytes;
                    task->totalBytes = progress.totalBytes;
                    task->bytesPerSecond = progress.bytesPerSecond;
                    if (!m_queuePath.isEmpty() && !m_progressSave.isActive())
                        m_progressSave.start();
                    emit downloadProgressed(progress);
                }
            });

    connect(adapter,
            &BackendAdapter::downloadCompleted,
            this,
            [this, adapter](const DownloadOutcome &outcome) {
                const auto attempt = takeRunning(adapter, outcome.platform, outcome.contentId);
                // 没有这次尝试的记录：迟到的完成不该入库。
                if (!attempt)
                    return;

                // 入库的候选用产物自己带来的条目，而不是去已解析列表里找：
                // 用户中途粘了新链接会把解析结果整个换掉，那时产物仍然要入库；
                // 而直投的一次 run 落下整批，每条的元数据只有产物自己知道（票 17）。
                //
                // 票 22（ADR-0014）：产物可能先经转换再入库，所以载体行退役与通知不在这里发，
                // 记一笔 run 账，最后一条产物落定时由 finalizeRun 收尾（时序与票 17 原样一致）。
                auto task = attempt->record(QueueState::Running);
                for (const DownloadArtifact &artifact : outcome.artifacts) {
                    auto product = artifact.entry;
                    if (attempt->entry.web) {
                        product.web.reset();
                        product.thumbnailUrl.clear();
                        product.title = safeFailureReason(product.title);
                        product.author = safeFailureReason(product.author);
                        const auto &source = attempt->entry;
                        product.sourceUrl = QUrl(safeTaskSource(source));
                        if (product.sourceUrl.isEmpty()) {
                            product.sourceUrl = source.sourceUrl.adjusted(QUrl::RemoveUserInfo | QUrl::RemovePath
                                                                        | QUrl::RemoveQuery | QUrl::RemoveFragment);
                        }
                    }
                    IngestProduct local{product, outcome.provenance, {artifact.stagedFilePath}};
                    for (const auto &subtitle : artifact.subtitleFiles)
                        local.subtitles.append(IngestFile{subtitle});
                    task.products.append(local);
                }
                if (task.products.isEmpty())
                    finalizeRun(newRun(outcome.platform, outcome.contentId, true, 0));
                else
                    processProducts(std::move(task));

                // 一个产物都没有、后端却说这不是失败：那句话由适配器翻译好，
                // 界面上是 info 级（票 17，ui.md 状态与反馈 9）——它不需要用户修复任何东西。
                if (outcome.artifacts.isEmpty() && !outcome.emptyRunNotice.isEmpty())
                    emit downloadProducedNothing(outcome.emptyRunNotice);

                // 腾出来的名额给队列里的下一条。下载名额不等转换（票 22：下载是网络瓶颈、
                // 转码是 CPU 瓶颈，分开互不拖累）。入库成不成都要接着跑：
                // 一条产物取不到就把整批卡死，用户看到的是「剩下的一直在排队」。
                pumpQueue();
            });

    connect(adapter,
            &BackendAdapter::downloadFailed,
            this,
            [this, adapter](const DownloadFailure &failure) {
                const auto attempt = takeRunning(adapter, failure.platform, failure.contentId);
                // 没有这次尝试的记录：迟到的失败不该再触发任何动作。
                if (!attempt)
                    return;

                if (failure.diskFull && !m_queued.isEmpty())
                    setSpaceBlocked(true);
                if (BackendAdapter *fallback = genericFallback(adapter, attempt->entry.sourceUrl);
                    fallback && !failure.submissionUncertain && !failure.diskFull) {
                    // 回退优先接手空出的名额，也必须经过空间检查。
                    auto options = attempt->options;
                    options.backend = fallback->id();
                    m_queued.prepend(Attempt{fallback, attempt->entry, options});
                    saveQueue();
                    emit downloadRetryChanged(failure.platform, failure.contentId, 0, options, {});
                    pumpQueue();
                    return;
                }

                const int used = attempt->options.automaticRetries;
                if (failure.transient && !failure.submissionUncertain && !failure.diskFull
                    && used >= 0 && used < std::ssize(retryDelaysSeconds)
                    && (adapter->id() == BackendId::YtDlp || attempt->remote)) {
                    auto &waiting = m_queued.emplaceBack(*attempt);
                    waiting.options.retryAtMs = m_now() + retryDelaysSeconds[used] * 1000;
                    waiting.retryReason = safeFailureReason(failure.reason);
                    saveQueue();
                    updateRetries();
                    pumpQueue();
                    return;
                }

                if (!m_queuePath.isEmpty() || attempt->entry.web || adapter->id() == BackendId::Dtk
                    || attempt->options.automaticRetries) {
                    auto record = attempt->record(QueueState::Failed, failure.reason);
                    record.loginRequired = failure.loginRequired;
                    if (adapter->id() == BackendId::Dtk && !record.remote) {
                        record.started = failure.submissionUncertain;
                        record.request.options->submissionUncertain = failure.submissionUncertain;
                    }
                    m_failed.append(record);
                    saveQueue();
                }
                m_batchFailures.insert(dedupeKey(attempt->entry), failure.loginRequired || failure.submissionUncertain);
                emit downloadFailed(failure);
                pumpQueue();
            });

    m_adapters.append(adapter);
}

void ApplicationService::addWeChatAdapter(WeChatAdapter *adapter)
{
    connect(adapter, &WeChatAdapter::incompleteDownloadFound, this, [this] {
        emit queueWarning(tr("微信视频号临时区有未完成的文件。若作品仍未入库，请在微信中重新点击下载。"));
    });
    connect(adapter,
            &WeChatAdapter::artifactReady,
            this,
            [this](const ProxyArtifact &artifact) {
                if (m_shuttingDown)
                    return;
                // 启动补扫也能看到尚在等待用户继续的原件，不能按当前预设再次提交。
                const auto key = dedupeKey(artifact.entry);
                if (activeDownloads().contains(key) || std::ranges::any_of(m_failed, [&](const auto &task) {
                        return dedupeKey(task.request.entry) == key;
                    }))
                    return;
                // 去重键命中就跳过入库（票 08 留给本票的决定）。视频号产物没有 URL 与内容 ID，
                // 它的键是文件内容的哈希，所以命中就是「库里已经有一份字节完全相同的」——
                // 那不是同一条内容的另一个版本，就是同一条内容的第二次下载。
                // 临时区里那份要删掉：留着它每次启动重扫都会被再报一次，而它没有任何用处。
                //
                // URL 驱动的那条路不做这个跳过：同一个内容 ID 换一个后端或换一个档位下到的
                // 是另一份产物（无水印 / 带水印、1080p / 720p），spec 要它们共存。
                if (m_library.contains(artifact.entry.platform, artifact.entry.contentId)) {
                    if (!QFile::remove(artifact.stagedFilePath))
                        qWarning() << "微信的重复产物没删掉，下次启动还会被报一次:"
                                   << artifact.stagedFilePath;
                    return;
                }

                // 条目候选是适配器从产物本身认出来的（没有解析那一步），所以这里不再去
                // 已解析的列表里找它。入库走与 URL 下载同一条接缝（票 22）：要转换的先进
                // 转换队列，格式取当前全局选择（微信路没有「收下」那一刻，产物到达即快照）。
                auto entry = artifact.entry;
                if (entry.mediaType == MediaType::Audio)
                    entry.requestedAudioFormat = m_audioFormat;
                DownloadRequest request{entry, artifact.provenance.backend};
                request.options = TaskOptions{{}, m_format, m_embedSubtitles, QDateTime::currentDateTime(),
                                              0, artifact.provenance.backend};
                QueueRecord task{request, QueueState::Running};
                task.products.append({entry, artifact.provenance, {artifact.stagedFilePath}});
                processProducts(std::move(task));
            });
}

const MediaLibrary &ApplicationService::library() const
{
    return m_library;
}

const QList<RoutedEntry> &ApplicationService::resolvedEntries() const
{
    return m_resolvedEntries;
}

bool ApplicationService::isResolving() const
{
    return !m_waitingSources.isEmpty() || !m_runningSources.isEmpty();
}

QString ApplicationService::resolveFailureReason() const
{
    return m_resolveGroups.size() == 1 ? m_resolveGroups.first().failure : QString();
}

bool ApplicationService::setRouteDefault(const QString &platform, BackendId backend)
{
    if (!m_router.setDefaultBackend(platform, backend))
        return false;

    recomputeRoutes();
    return true;
}

BackendId ApplicationService::routeDefault(const QString &platform) const
{
    return m_router.backendForPlatform(platform);
}

QList<BackendId> ApplicationService::candidateBackends(const QUrl &sampleUrl) const
{
    QList<BackendId> candidates;
    if (!sampleUrl.isValid())
        return candidates;

    for (BackendAdapter *adapter : m_adapters) {
        if (adapter->accepts(sampleUrl))
            candidates.append(adapter->id());
    }
    return candidates;
}

QList<BackendAdapter *> ApplicationService::routedAdapters() const
{
    QList<BackendAdapter *> routed;
    if (m_previewBackends) {
        for (BackendId id : *m_previewBackends) {
            if (auto *adapter = adapterWithId(id))
                routed.append(adapter);
        }
        return routed;
    }
    for (const RoutedEntry &entry : m_resolvedEntries) {
        // routes 为空 = 没有后端接这一条，它对可用性没有意见（那条下载本来也起不来）。
        if (entry.routes.isEmpty())
            continue;
        if (BackendAdapter *adapter = adapterWithId(entry.routes.first().backend);
            adapter && !routed.contains(adapter))
            routed.append(adapter);
    }
    return routed;
}

TierSupport ApplicationService::mediaTypeSupport(MediaType mediaType) const
{
    // 第一个说"不"的后端赢，连同它给的原因：界面上灰掉的那一项要能说出为什么，
    // 而原因归适配器翻译（与失败原因同一个分工）。
    for (const BackendAdapter *adapter : routedAdapters()) {
        const TierSupport support = adapter->supportsMediaType(mediaType);
        if (!support.supported)
            return support;
    }
    return {};
}

TierSupport ApplicationService::qualitySupport(QualityTier quality) const
{
    for (const BackendAdapter *adapter : routedAdapters()) {
        const TierSupport support = adapter->supportsQuality(quality);
        if (!support.supported)
            return support;
    }
    return {};
}

void ApplicationService::setLibraryDirectory(const QString &directory)
{
    if (directory.isEmpty() || m_library.directory() == directory)
        return;

    // 换目录不搬文件：库目录是唯一事实来源，搬文件等于替用户做一次他没要求的迁移，
    // 而"旧目录里那批怎么办"只有用户答得了。
    m_library.setDirectory(directory);
    m_library.rebuild();
    // 旧库的抽帧队列说的已经是上一个目录：丢弃，对新库的缺图行重跑一轮补齐（票 20）。
    // 转换队列不清（票 22）：任务认的是临时区文件路径，与库目录无关，转完照常入新库。
    m_thumbnails.clear();
    backfillThumbnails();
    recomputeProcessed();
    emit libraryChanged();
}

bool ApplicationService::setNamingPattern(const QString &pattern)
{
    return m_library.setNamingPattern(pattern);
}

void ApplicationService::setDirectoryRule(DirectoryRule rule)
{
    m_library.setDirectoryRule(rule);
}

void ApplicationService::setFfmpegPath(const QString &path)
{
    // 从缺到有（启动扫盘、或后台供给刚装好）：对存量缺图库行跑一轮补齐。
    // 这是 rebuild 之后的独立一步，只新增 jpg，不改任何媒体文件与 sidecar（票 03 规矩不破）。
    if (m_thumbnails.setFfmpegPath(path) && !path.isEmpty())
        backfillThumbnails();

    // 转换器（票 22）：从有到缺时排队与在飞的任务都走失败路——原文件照常入库 + notice。
    // 账必须先摘再递空路径：真转换器的 cancelAll 会同步发 finished(失败)，账还在的话
    // 收尾lambda会按「转换失败」认掉这些任务，「ffmpeg 缺失」那句 notice 就永远出不来。
    // 摘完账迟到的 finished 认不到键就忽略，不会入库两次。
    if (path.isEmpty() && !m_pendingConversions.isEmpty()) {
        const QHash<QString, PendingArtifact> pending = std::move(m_pendingConversions);
        m_pendingConversions.clear();
        for (auto it = pending.cbegin(); it != pending.cend(); ++it) {
            emit conversionFailed(true);
            ingestArtifact(it.value(), it.key());
        }
    }
    m_transcoder->setFfmpegPath(path);
}

void ApplicationService::setFormatSelection(const FormatSelection &format)
{
    m_format = format;
}

void ApplicationService::setAudioFormat(AudioFormat format)
{
    m_audioFormat = format;
}

void ApplicationService::setEmbedSubtitles(bool embed)
{
    m_embedSubtitles = embed;
}

bool ApplicationService::embedSubtitles() const
{
    return m_embedSubtitles;
}

TierSupport ApplicationService::formatSupport() const
{
    if (!m_transcoder->hasFfmpeg())
        return TierSupport::unsupported(QStringLiteral("缺少 ffmpeg"));
    return {};
}

void ApplicationService::backfillThumbnails()
{
    m_thumbnails.enqueueAll(m_library.entries());
}

void ApplicationService::queueThumbnailFor(const MediaEntry &ingested)
{
    // 临时区有现成封面（解析时抓到的）就转正成同主名 jpg；没有就抽首帧。转正成功后
    // 条目已带本地图，needsFirstFrame 自然不再收它——封面优先、首帧只补缺（ADR-0013）。
    MediaEntry entry = ingested;
    const QString staged = m_covers.stagedCoverPath(entry.platform, entry.contentId);
    if (QFileInfo::exists(staged) && placeLibraryCover(staged, entry.libraryPath)) {
        QFile::remove(staged); // 转正即移走，临时区不留孤儿。
        entry.localThumbnailPath = libraryThumbnailPath(entry.libraryPath);
    }
    m_thumbnails.enqueue(entry);
}

bool ApplicationService::placeLibraryCover(const QString &coverPath, const QString &libraryPath)
{
    const QString destination = libraryThumbnailPath(libraryPath);
    // 先把新封面写到旁边的临时名，写成了再替换旧图：直接 remove+copy 的话，copy 失败会把
    // 旧首帧 jpg 也丢掉，而索引还指着它——本地优先显示就永久停骨架。先写后换保住旧图。
    const QString temporary = destination + QStringLiteral(".tmp");
    QFile::remove(temporary);
    if (!QFile::copy(coverPath, temporary))
        return false;
    QFile::remove(destination);
    if (!QFile::rename(temporary, destination))
        QFile::copy(temporary, destination); // 同目录 rename 偶发失败时兜一次拷贝。
    QFile::remove(temporary);
    if (!QFileInfo::exists(destination))
        return false;
    return m_library.setLocalThumbnailPath(libraryPath, destination);
}

int ApplicationService::newRun(const QString &platform,
                               const QString &contentId,
                               bool carrierRow,
                               int total)
{
    const int runId = m_nextRunId++;
    m_pendingRuns.insert(runId, PendingRun{platform, contentId, carrierRow, total, total, 0});
    return runId;
}

void ApplicationService::processProducts(QueueRecord task, bool restoring)
{
    task.markLocalProcessing();
    const auto &entry = task.request.entry;
    const bool carrier = std::ranges::none_of(task.products, [&](const auto &product) {
        return dedupeKey(product.entry) == dedupeKey(entry);
    });
    const int runId = newRun(entry.platform, entry.contentId, carrier, task.products.size());
    m_pendingRuns[runId].task = task;
    // 大批媒体计算摘要可能耗时。先登记整批归属，校验期间退出也不能再派发网络下载。
    // 没有完整摘要的记录按无法核验处理，不凭同名文件补认。
    bool saved = saveQueue();
    if (saved && !restoring) {
        for (auto &product : task.products) {
            product.original = IngestFile::capture(product.original.path);
            for (auto &subtitle : product.subtitles)
                subtitle = IngestFile::capture(subtitle.path);
            product.subtitles.removeIf([](const auto &file) { return file.sha256.isEmpty(); });
        }
        m_pendingRuns[runId].task = task;
        saved = saveQueue();
    }
    for (qsizetype i = 0; i < task.products.size(); ++i) {
        const auto &product = task.products.at(i);
        if (!saved) {
            finishArtifact(runId);
        } else if (product.ready) {
            ingestArtifact({runId, i, restoring}, product.ready->path);
        } else if (product.original.sha256.isEmpty()
                   || (restoring && !product.original.matches(product.original.path))
                   || (restoring && !std::ranges::all_of(product.subtitles, [](const auto &s) {
                          return s.matches(s.path);
                      }))
                   || m_pendingConversions.contains(product.original.path)) {
            finishArtifact(runId);
        } else {
            beginIngest({runId, i, restoring});
        }
    }
}

void ApplicationService::beginIngest(PendingArtifact artifact)
{
    const auto &task = *m_pendingRuns.constFind(artifact.runId)->task;
    const auto &options = *task.request.options;
    const auto &product = task.products.at(artifact.index);
    const auto &entry = product.entry;
    const auto stagedFilePath = product.original.path;
    const auto subtitleFiles = product.subtitlePaths();
    // 音频产物（v0.3 票 06）：派发承诺 engaged（类型=音频下载，或条目本身是音频）即音频路，
    // 视频格式选择对它不生效。格式取承诺、承诺缺席退全局（微信路没有派发那一刻）。
    // 保持原样直接入库；选了目标格式走票 22 队列（缺 ffmpeg / 失败保留原文件 + notice）。
    const bool audioProduct =
        entry.requestedAudioFormat.has_value() || entry.mediaType == MediaType::Audio;
    if (audioProduct) {
        const AudioFormat audioFormat = entry.requestedAudioFormat.value_or(m_audioFormat);
        if (audioFormat != AudioFormat::Keep) {
            if (m_transcoder->hasFfmpeg()) {
                queueConversion(ConversionJob{stagedFilePath,
                                              entry.platform,
                                              entry.contentId,
                                              FormatSelection{},
                                              QStringList{},
                                              audioFormat},
                                artifact);
                return;
            }
            emit conversionFailed(true);
        }
        ingestArtifact(artifact, stagedFilePath);
        return;
    }

    // 视频路（票 22，ADR-0014）：要转换的只有「选了目标封装 + ffmpeg 在」这一种组合。
    // 保持原样不动；ffmpeg 缺失走失败路——原文件照常入库 + notice，
    // 下载本身是成功的，不能因为转换不了把整条下载标成失败态。
    // 票 05：嵌入开关开着 + 有字幕 + 最终封装收得下（MP4/MKV）时，保持原样也进队列
    // （mux 必须起 ffmpeg）；收不下的容器静默缺席——能力缺席不是失败，不发 notice。
    const auto &format = options.format;
    const bool embedThisTime = embedsSubtitles(product, options);
    if (convertsAnything(format) || embedThisTime) {
        if (m_transcoder->hasFfmpeg()) {
            queueConversion(ConversionJob{stagedFilePath,
                                          entry.platform,
                                          entry.contentId,
                                          format,
                                          embedThisTime ? subtitleFiles : QStringList{}},
                            artifact);
            return;
        }
        emit conversionFailed(true);
    }
    ingestArtifact(artifact, stagedFilePath);
}

void ApplicationService::queueConversion(ConversionJob job, PendingArtifact artifact)
{
    job.keepInputUntilIngest = true;
    artifact.sourceBytes = QFileInfo(job.inputPath).size();
    m_pendingConversions.insert(job.inputPath, artifact);
    const PendingRun run = m_pendingRuns.value(artifact.runId);
    emit conversionQueued(job.platform, job.contentId);
    if (run.carrierRow && (run.platform != job.platform || run.contentId != job.contentId))
        emit conversionQueued(run.platform, run.contentId);
    m_transcoder->enqueue(job);
}

void ApplicationService::ingestArtifact(PendingArtifact artifact, const QString &path)
{
    auto &run = m_pendingRuns[artifact.runId];
    auto &product = run.task->products[artifact.index];
    if (!product.ready)
        product.ready = path == product.original.path ? product.original : IngestFile::capture(path);

    // 成品与入库落点必须先落盘，之后才允许移动文件。库不可写时仍记住已完成转换。
    const bool prepared = m_library.prepareIngest(product);
    if (saveQueue() && prepared) {
        if (const auto ingested = m_library.ingest(product, artifact.restoring)) {
            if (path != product.original.path && QFileInfo(ingested->libraryPath) != QFileInfo(product.original.path)
                && product.original.matches(product.original.path))
                QFile::remove(product.original.path);
            ++run.ingested;
            queueThumbnailFor(*ingested);
        }
    }
    finishArtifact(artifact.runId);
}

void ApplicationService::finishArtifact(int runId)
{
    if (--m_pendingRuns[runId].pending == 0)
        finalizeRun(runId);
}

void ApplicationService::finalizeRun(int runId)
{
    PendingRun run = m_pendingRuns.take(runId);
    m_completionCheck.start();
    const bool succeeded = run.ingested > 0;
    if (run.ingested < run.total) {
        const QString reason = tr("%1 个文件未能入库。请核对原件、成品、字幕和库目录权限，再重试本地处理。")
                                   .arg(run.total - run.ingested);
        if (run.task) {
            run.task->state = QueueState::Failed;
            run.task->failure = reason;
            m_failed.append(*run.task);
            m_batchFailures.insert(dedupeKey(run.task->request.entry), false);
            saveQueue();
        }
        emit downloadFailed({run.platform, run.contentId, reason});
        // 微信没有下载行，批量直投也可能仅有部分文件失败。
        emit ingestFailed(reason);
    } else {
        if (succeeded)
            ++m_batchResult.succeeded;
        else
            ++m_batchResult.skipped;
        saveQueue();
    }

    // 直投的载体行在 run 结束时消失（票 17，ADR-0010）：产物各有各的内容 ID，
    // 没有一个是载体行自己的，所以它不会被任何库行吸收（票 05 的吸收靠去重键相同），
    // 留着就是一条永远停在「待下载」的僵尸行。常规后端的产物就是那一条本身，
    // 键对得上，行照旧留着并被库行吸收——那条规则一个字都不改。
    //
    // 只有全部产物都已入库才收掉任务。上游明确跳过（零产物）仍沿用原来的提示。
    // 新解析可能已替换服务层列表，而旧载体仍在界面中，退役不取决于是否找到旧条目。
    const bool retire = run.carrierRow && run.ingested == run.total;
    if (retire)
        dropResolvedEntry(run.platform, run.contentId);

    // 排在 resolvedEntriesChanged 之前：界面那一层要先把这一行标记成「已收尾」，
    // 再按新的条目列表重排——它的模型会留住「还在飞」的行，顺序反了那一行就成了
    // 永远停在「排队中…」的僵尸行。
    if (retire)
        emit resolvedEntryRetired(run.platform, run.contentId);

    // 一次收尾只发一次通知：ingest 与载体行消失是同一个用户看得见的事实
    //（「这一批进库了，那一行没了」），分两发会让列表重排两遍。
    if (succeeded)
        markProcessed();
    if (succeeded || retire)
        emit resolvedEntriesChanged();
    else
        emit activeDownloadsChanged();
    if (succeeded)
        emit libraryChanged();
}

void ApplicationService::backendsChanged()
{
    recomputeRoutes();
}

bool ApplicationService::resolveUrl(const QUrl &url)
{
    return resolveUrls({url});
}

bool ApplicationService::resolveUrls(const QList<QUrl> &urls)
{
    if (urls.isEmpty() || (std::ranges::all_of(urls, [&](const QUrl &url) {
            return url == urls.first();
        }) && !resolveAdapterFor(urls.first())))
        return false;

    clearPreview();
    return appendUrls(urls);
}

void ApplicationService::clearPreview()
{
    if (m_resolveGroups.isEmpty())
        return;
    const bool resolving = isResolving();
    m_resolveGroups.clear();
    m_previewBackends.reset();
    m_waitingSources.clear();
    // 先撤销归属再通知适配器，取消时即使同步回调也不会进入新批次。
    const auto running = std::exchange(m_runningSources, {});
    for (auto it = running.cbegin(); it != running.cend(); ++it)
        it->adapter->cancelResolve(it.key());
    m_resolvedKeys.clear();
    m_submittedKeys.clear();
    m_resolvedEntries.clear();
    emit resolvedEntriesChanged();
    if (resolving)
        emit resolvingChanged();
}

bool ApplicationService::appendUrls(const QList<QUrl> &urls)
{
    if (urls.isEmpty())
        return false;
    QSet<QUrl> seen;
    for (const auto &group : std::as_const(m_resolveGroups))
        seen.insert(group.url);
    const auto oldCount = m_resolveGroups.size();
    for (const auto &url : urls) {
        if (seen.contains(url))
            continue;
        seen.insert(url);
        m_resolveGroups.append(ResolveGroup{url});
    }
    if (oldCount == m_resolveGroups.size())
        return true;
    if (oldCount == 1) {
        m_resolvedEntries.removeIf([this](const RoutedEntry &entry) {
            return m_submittedKeys.contains(dedupeKey(entry.entry));
        });
        for (auto &entry : m_resolvedEntries)
            entry.sourceGroup = 0;
    }
    queueSources(oldCount, m_resolveGroups.size());
    return true;
}

bool ApplicationService::retrySource(int index)
{
    if (index < 0 || index >= m_resolveGroups.size() || m_resolveGroups.at(index).failure.isEmpty())
        return false;
    m_resolveGroups[index].failure.clear();
    queueSources(index, index + 1);
    return true;
}

void ApplicationService::queueSources(int first, int end)
{
    const bool resolving = isResolving();
    for (int i = first; i < end; ++i)
        m_waitingSources.append(i);
    emit resolvedEntriesChanged();
    if (!resolving)
        emit resolvingChanged();
    pumpSources();
}

void ApplicationService::pumpSources()
{
    // 限制同时启动的解析进程。dtk 只有一个解析槽，等待它时允许其它来源先行。
    if (m_startingSource)
        return;
    m_startingSource = true;
    constexpr int maxResolving = 3;
    for (int i = 0; i < m_waitingSources.size() && m_runningSources.size() < maxResolving;) {
        const int index = m_waitingSources.at(i);
        const QUrl url = m_resolveGroups.at(index).url;
        auto *adapter = resolveAdapterFor(url);
        if (adapter && adapter->id() == BackendId::Dtk
            && std::ranges::any_of(m_runningSources, [adapter](const SourceRequest &request) {
                return request.adapter == adapter;
            })) {
            ++i;
            continue;
        }
        m_waitingSources.removeAt(i);
        if (!adapter) {
            finishSource(index, QStringLiteral("没有后端能处理这条链接。请检查平台是否受支持。"));
            continue;
        }
        const auto id = ++m_nextRequestId;
        m_runningSources.insert(id, {index, adapter});
        m_resolveGroups[index].running = true;
        adapter->resolve(url, id);
    }
    m_startingSource = false;
    // 同步返回的多组结果一起通知，避免每个直投链接都重建整个列表。
    emit resolvedEntriesChanged();
    if (!isResolving())
        emit resolvingChanged();
}

int ApplicationService::takeSource(quint64 requestId, BackendAdapter *adapter, const QUrl &url)
{
    const auto it = m_runningSources.find(requestId);
    if (it == m_runningSources.end() || it->adapter != adapter
        || m_resolveGroups.at(it->index).url != url)
        return -1;
    const int index = it->index;
    m_runningSources.erase(it);
    return index;
}

void ApplicationService::finishSource(int index, const QString &failure)
{
    m_resolveGroups[index].failure = failure;
    m_resolveGroups[index].running = false;
    pumpSources();
}

bool ApplicationService::resolveIsDirectInjection(const QUrl &url) const
{
    const BackendAdapter *adapter = resolveAdapterFor(url);
    return adapter && adapter->resolvesToUrlOnly();
}

BackendAdapter *ApplicationService::resolveAdapterFor(const QUrl &url) const
{
    for (BackendAdapter *candidate : adaptersInRouteOrder(url, platformForUrl(url))) {
        if (candidate->canResolve())
            return candidate;
    }
    return nullptr;
}

bool ApplicationService::download(const MediaEntry &entry,
                                  const TierSelection &tier,
                                  std::optional<BackendId> backend,
                                  const FormatSelection &format)
{
    // 单条就是批量里的一条：走同一条路，队列与覆盖的处理才不会分成两套。
    return !downloadBatch({DownloadRequest{entry, backend}}, tier, format).isEmpty();
}

QString ApplicationService::webDownloadConflict(const MediaEntry &entry, const QString &replaceKey) const
{
    const auto key = dedupeKey(entry);
    // 手选及旧任务只存地址摘要，重启后也能核对相同候选，不改写原键。
    const auto addressId = entry.web ? webAddressId(entry.web->url) : entry.contentId;
    const auto addressKey = dedupeKey(entry.platform, addressId);
    const auto matches = [&](const MediaEntry &other) {
        const auto otherKey = dedupeKey(other);
        return otherKey == key || otherKey == addressKey
               || (other.platform == entry.platform && other.webAddressKey == addressId)
               || (other.web && entry.web && !entry.web->url.isEmpty() && other.web->url == entry.web->url);
    };
    const auto active = [&](const Attempt &attempt) { return matches(attempt.entry); };
    if (std::ranges::any_of(m_paused, [&](const Attempt &attempt) {
            return dedupeKey(attempt.entry) != replaceKey && active(attempt);
        }))
        return tr("原任务已暂停。请在下载列表中继续。");
    if (std::ranges::any_of(m_running, active) || std::ranges::any_of(m_queued, active)
        || std::ranges::any_of(m_pendingRuns, [&](const PendingRun &run) {
               const auto runKey = dedupeKey(run.platform, run.contentId);
               return runKey == key || runKey == addressKey || (run.task && matches(run.task->request.entry));
           }))
        return tr("原任务进行中。请查看下载列表。");
    if (std::ranges::any_of(m_failed, [&](const QueueRecord &task) {
            return dedupeKey(task.request.entry) != replaceKey && matches(task.request.entry);
        }))
        return tr("原任务已失败。请回到下载列表处理原任务。");
    if (std::ranges::any_of(m_library.entries(), matches))
        return tr("该视频已入库。请在媒体库中查看。");
    return {};
}

QHash<QString, ActiveDownload> ApplicationService::activeDownloads() const
{
    QHash<QString, ActiveDownload> busy;
    for (const Attempt &attempt : m_running)
        busy.insert(dedupeKey(attempt.entry), ActiveDownload::Downloading);
    for (const Attempt &attempt : m_queued)
        busy.insert(dedupeKey(attempt.entry), ActiveDownload::Queued);
    for (const Attempt &attempt : m_paused)
        busy.insert(dedupeKey(attempt.entry), ActiveDownload::Paused);
    for (const PendingRun &run : m_pendingRuns)
        busy.insert(dedupeKey(run.platform, run.contentId), ActiveDownload::Processing);
    return busy;
}

QList<DownloadRequest> ApplicationService::downloadBatch(const QList<DownloadRequest> &requests,
                                                        const TierSelection &tier,
                                                        const FormatSelection &format)
{
    if (m_shuttingDown)
        return {};
    // 同一平台和内容 ID 共用进度、临时文件和取消句柄。只排除尚未结束的任务，
    // 用户在入库之后仍可选择其它档位或后端重新下载。
    const auto busy = activeDownloads();
    QSet<QString> added;

    QList<DownloadRequest> accepted;
    for (const DownloadRequest &request : requests) {
        const QString key = dedupeKey(request.entry);
        if (busy.contains(key) || added.contains(key))
            continue;
        const auto failed = std::ranges::find_if(std::as_const(m_failed), [&](const QueueRecord &record) {
            return dedupeKey(record.request.entry) == key;
        });
        // 新嗅探提交不能替原任务重试（包括仍持有待入库产物的失败项）。
        if (failed != m_failed.cend() && ((request.entry.web && request.entry.web->discovered && !request.options)
                                         || failed->request.options->confirmDirect
                                         || failed->request.options->submissionUncertain))
            continue;
        if (failed != m_failed.cend() && !failed->products.isEmpty()) {
            auto retry = failed->request;
            ++retry.options->retries;
            m_queued.append({adapterWithId(*retry.backend), retry.entry, *retry.options, true,
                             failed->downloadedBytes, failed->totalBytes, false, {}, {}, failed->products});
            accepted.append(retry);
            added.insert(key);
            continue;
        }
        if (request.entry.missingSource() || (request.options && request.options->localProcessing))
            continue;
        const auto &web = request.entry.web;
        if (web && !request.options && m_library.contains(request.entry.platform, request.entry.contentId))
            continue;
        const auto backend = web ? BackendId::YtDlp : request.backend;
        if (BackendAdapter *adapter = adapterForEntry(request.entry, backend)) {
            DownloadRequest task = request;
            task.backend = adapter->id();
            if (!web && adapter->id() == BackendId::YtDlp
                && task.entry.sourceUrl.path().endsWith(".m3u8", Qt::CaseInsensitive)) {
                auto &playlist = task.entry.web.emplace();
                playlist.discovered = false;
                playlist.url = task.entry.sourceUrl;
                task.entry.sourceUrl = playlist.requestSource();
            }
            if (task.options) {
                // 参数来自入队快照，次数以同一任务最新的失败记录为准。
                if (failed != m_failed.cend()) {
                    task.options->automaticRetries = failed->request.options->automaticRetries;
                    task.options->retries = failed->request.options->retries;
                }
                task.options->retryAtMs = 0;
                if (task.options->backend == adapter->id())
                    ++task.options->retries;
                task.options->backend = adapter->id();
            } else {
                const bool discovered = web && web->discovered;
                task.options = TaskOptions{discovered ? web->tier : tier,
                                           discovered ? web->format : format,
                                           m_embedSubtitles, QDateTime::currentDateTime(), 0, adapter->id()};
                if (!task.entry.requestedAudioFormat
                    && (task.options->tier.mediaType == MediaType::Audio
                        || task.entry.mediaType == MediaType::Audio))
                    task.entry.requestedAudioFormat = m_audioFormat;
            }
            if (adapter->id() != BackendId::YtDlp || !task.entry.tierFormats.isEmpty())
                task.options->separateStreams = adapter->id() == BackendId::YtDlp
                    && separateStreams(task.entry, task.options->tier);
            m_queued.append(Attempt{adapter, task.entry, *task.options});
            if (failed != m_failed.cend() && failed->request.backend == task.backend) {
                m_queued.last().stagingToken = failed->stagingToken;
                m_queued.last().remote = failed->remote;
                m_queued.last().started = failed->remote.has_value();
            }
            accepted.append(std::move(task));
            added.insert(key);
        }
    }
    if (!accepted.isEmpty()) {
        for (const auto &key : std::as_const(added))
            m_batchFailures.remove(key);
        m_failed.removeIf([&](const QueueRecord &task) { return added.contains(dedupeKey(task.request.entry)); });
        saveQueue();
        // 先让主列表接手路由和参数，再从分组预览中移除。拒收项仍归解析窗。
        emit downloadsAccepted(accepted);
        if (m_resolveGroups.size() == 1)
            m_submittedKeys.unite(added);
        if (m_resolveGroups.size() > 1 && m_resolvedEntries.removeIf([&](const RoutedEntry &row) {
                return added.contains(dedupeKey(row.entry));
            }))
            emit resolvedEntriesChanged();
    }
    // 排完再泵一次，不是每收一条泵一次：一次用户动作就是一个批次，
    // 谁先起由入队顺序决定，不由「哪一条恰好赶上还有空名额」决定。
    pumpQueue();
    return accepted;
}

bool ApplicationService::removeFromLibrary(const QString &libraryPath)
{
    if (!m_library.remove(libraryPath))
        return false;

    // 删掉之后那个去重键可能就不在库里了：已经解析出来的条目要变回「未处理」，
    // 界面上那一行才重新可以勾选。
    recomputeProcessed();
    emit libraryChanged();
    return true;
}

qint64 ApplicationService::discardableBytes(const MediaEntry &entry) const
{
    qint64 total = 0;
    for (const auto *adapter : m_adapters)
        total += adapter->discardableBytes(entry.platform, entry.contentId);
    return total;
}

void ApplicationService::discardProgress(const MediaEntry &entry)
{
    for (auto *adapter : std::as_const(m_adapters)) {
        if (adapter->discardableBytes(entry.platform, entry.contentId) > 0)
            adapter->cancelDownload(entry.platform, entry.contentId, true);
    }
}

void ApplicationService::forgetFailedTasks(const QList<MediaEntry> &entries)
{
    const auto busy = activeDownloads();
    bool changed = false;
    for (const auto &entry : entries) {
        const auto key = dedupeKey(entry);
        if (busy.contains(key))
            continue;
        if (std::ranges::none_of(m_failed, [&](const auto &task) {
                return !task.products.isEmpty() && dedupeKey(task.request.entry) == key;
            }))
            discardProgress(entry);
        m_failed.removeIf([&](const QueueRecord &task) { return dedupeKey(task.request.entry) == key; });
        m_batchFailures.remove(key);
        if (m_submittedKeys.remove(key))
            changed |= dropResolvedEntry(entry.platform, entry.contentId);
    }
    saveQueue();
    if (changed)
        emit resolvedEntriesChanged();
}

QStringList ApplicationService::moveQueued(const QString &key, const QString &destination)
{
    QStringList order;
    for (const Attempt &task : std::as_const(m_queued))
        order.append(dedupeKey(task.entry));
    const auto from = order.indexOf(key);
    const auto to = destination == "first" ? 0
                  : destination == "last" ? order.size() - 1 : order.indexOf(destination);
    if (from < 0 || to < 0)
        return {};
    m_queued.move(from, to);
    saveQueue();
    order.move(from, to);
    return order;
}

bool ApplicationService::pauseDownload(const QString &platform, const QString &contentId)
{
    if (auto queued = takeAttempt(m_queued, platform, contentId)) {
        queued->retrySeconds.reset();
        m_paused.append(std::move(*queued));
        if (m_queued.isEmpty())
            setSpaceBlocked(false);
        saveQueue();
        emit downloadPaused(platform, contentId);
        emit activeDownloadsChanged();
        return true;
    }
    const auto attempt = peekAttempt(m_running, platform, contentId);
    if (attempt == m_running.end() || !attempt->adapter->canPauseDownloads())
        return false;

    // 先摘账再杀（照 setFfmpegPath 摘账先例）：被杀的进程事件全吞，但账先离位，
    // 迟到的任何事件都认不到这次尝试。
    Attempt taken = std::move(*attempt);
    m_running.erase(attempt);
    taken.adapter->cancelDownload(platform, contentId, false);
    m_paused.append(std::move(taken));
    saveQueue();
    emit downloadPaused(platform, contentId);
    // 暂停让出并发名额（定案 2 选杀+重启的核心理由）：排队的下一条立刻补上。
    pumpQueue();
    return true;
}

bool ApplicationService::replaceWebSource(const QString &key, WebMedia media)
{
    if (!media.validSource())
        return false;
    if (media.discovered && !webDownloadConflict(webMediaEntry(media, {}, 0, {}, {}, {}), key).isEmpty())
        return false;
    const auto update = [&](MediaEntry &entry, const TaskOptions &options) {
        if (options.localProcessing || !entry.web || entry.web->discovered != media.discovered)
            return false;
        const auto &original = entry.web->episode;
        const auto &candidate = media.episode;
        const int number = original.number ? original.number
            : entry.collection ? entry.collection->index.value_or(0) : 0;
        if (number && candidate.number && number != candidate.number)
            return false;
        // 剧季内的集号键与站点单集键不可互比。旧任务可从播放列表核对剧季。
        if (entry.collection && entry.collection->id && !candidate.seasonKey.isEmpty()
            && *entry.collection->id != "web-season-" + candidate.seasonKey)
            return false;
        if (original.seasonKey.isEmpty() == candidate.seasonKey.isEmpty()
            && !original.episodeKey.isEmpty() && !candidate.episodeKey.isEmpty()
            && original.episodeKey != candidate.episodeKey)
            return false;
        media.episode = original;
        media.audioLanguage = entry.web->audioLanguage;
        media.tier = options.tier;
        media.format = options.format;
        entry.web = media;
        if (!entry.webAddressKey.isEmpty())
            entry.webAddressKey = webAddressId(media.url);
        entry.sourceUrl = media.requestSource();
        return true;
    };
    for (auto &paused : m_paused) {
        if (dedupeKey(paused.entry) != key)
            continue;
        if (paused.awaitingConsent || !update(paused.entry, paused.options))
            return false;
        paused.downloadedBytes = 0;
        paused.totalBytes.reset();
        paused.options.retryAtMs = 0;
        paused.retryReason.clear();
        DownloadRequest request{paused.entry, paused.options.backend};
        request.options = paused.options;
        saveQueue();
        emit pausedWebSourceUpdated(request);
        return true;
    }
    const auto failed = std::ranges::find_if(std::as_const(m_failed), [&](const QueueRecord &task) {
        return dedupeKey(task.request.entry) == key;
    });
    if (failed == m_failed.cend())
        return false;
    auto request = failed->request;
    return update(request.entry, *request.options) && !downloadBatch({request}, {}).isEmpty();
}

void ApplicationService::recoverDirectSource(const MediaEntry &entry)
{
    // 直投键是原链接摘要。只在内存补回相同链接，不解除逐项确认，也不保存查询参数。
    const auto key = dedupeKey(entry);
    for (auto &paused : m_paused) {
        if (paused.options.confirmDirect && paused.entry.missingSource() && dedupeKey(paused.entry) == key) {
            paused.entry.sourceUrl = entry.sourceUrl;
            DownloadRequest request{paused.entry, paused.options.backend};
            request.options = paused.options;
            emit directSourceUpdated(request);
            return;
        }
    }
    for (auto &task : m_failed) {
        auto &request = task.request;
        if (request.options->confirmDirect && request.entry.missingSource() && dedupeKey(request.entry) == key) {
            request.entry.sourceUrl = entry.sourceUrl;
            emit directSourceUpdated(request);
            return;
        }
    }
}

bool ApplicationService::confirmDirectDownload(const QString &key, BackendId backend)
{
    if (backend != BackendId::DouyinDownloader && backend != BackendId::YtDlp)
        return false;
    for (auto &task : m_paused) {
        if (task.options.confirmDirect && backend == task.options.backend
            && dedupeKey(task.entry) == key && !task.entry.missingSource()) {
            task.options.confirmDirect = false;
            const auto entry = task.entry;
            return resumeDownload(entry.platform, entry.contentId);
        }
    }
    for (auto &failed : m_failed) {
        auto &request = failed.request;
        if (request.options->confirmDirect && dedupeKey(request.entry) == key
            && !request.entry.missingSource() && adapterForEntry(request.entry, backend)) {
            request.options->confirmDirect = false;
            request.backend = backend;
            return !downloadBatch({request}, {}).isEmpty();
        }
    }
    return false;
}

bool ApplicationService::resumeDownload(const QString &platform, const QString &contentId)
{
    const auto task = peekAttempt(m_paused, platform, contentId);
    if (task == m_paused.end() || task->options.confirmDirect
        || (task->products.isEmpty() && task->entry.missingSource()))
        return false;

    // 恢复 = 重新入队等名额（定案 7，照下载派发）：不立即起进程，承诺随尝试原样继承。
    task->awaitingConsent = false;
    m_queued.append(std::move(*task));
    m_paused.erase(task);
    saveQueue();
    emit downloadResumed(platform, contentId);
    updateRetries();
    pumpQueue();
    return true;
}

bool ApplicationService::cancelDownload(const QString &platform, const QString &contentId)
{
    const auto running = peekAttempt(m_running, platform, contentId);
    if (running != m_running.end()) {
        if (!running->adapter->canPauseDownloads())
            return false;
        Attempt taken = std::move(*running);
        m_running.erase(running);
        taken.adapter->cancelDownload(platform, contentId, true);
        saveQueue();
        emit downloadCancelled(platform, contentId);
        pumpQueue();
        return true;
    }
    auto stopped = takeAttempt(m_queued, platform, contentId);
    if (!stopped)
        stopped = takeAttempt(m_paused, platform, contentId);
    if (!stopped)
        return false;
    if (m_queued.isEmpty())
        setSpaceBlocked(false);
    // 本地处理任务可能只剩唯一副本，不调用后端清理。
    if (stopped->products.isEmpty()) {
        if (stopped->started)
            stopped->adapter->cancelDownload(platform, contentId, true);
        else
            discardProgress(stopped->entry);
    }
    saveQueue();
    emit downloadCancelled(platform, contentId);
    emit activeDownloadsChanged();
    return true;
}

bool ApplicationService::exportLibrary(const QString &filePath) const
{
    // 顶层信封（定案 7）：version 必须是 1，entries 是库条目的 sidecar 形状数组。
    QJsonObject envelope;
    envelope.insert(QStringLiteral("version"), 1);
    envelope.insert(QStringLiteral("entries"), m_library.exportedEntries());

    QSaveFile file(filePath);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QJsonDocument(envelope).toJson(QJsonDocument::Indented));
    return file.commit();
}

ApplicationService::LibraryImport ApplicationService::importLibrary(const QString &filePath) const
{
    LibraryImport result;

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        result.failureReason = QStringLiteral("读不出这个文件。检查它还在不在、能不能读。");
        return result;
    }

    // 整文件坏才整败（定案 5）：不是 JSON、顶层不是对象、version 认不出、entries 不是数组。
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        result.failureReason = QStringLiteral("这个文件不是 JSON。用 OctoGrab 导出的清单再试。");
        return result;
    }
    const QJsonObject envelope = document.object();
    if (envelope.value(QStringLiteral("version")).toInt() != 1
        || !envelope.value(QStringLiteral("entries")).isArray()) {
        result.failureReason = QStringLiteral("认不出这个清单的形状。用 OctoGrab 导出的清单再试。");
        return result;
    }

    // 文件内同键收第一条、后面静默跳过（与解析去重同口径，定案 4）。
    QSet<QString> seen;
    const QJsonArray entries = envelope.value(QStringLiteral("entries")).toArray();
    for (const QJsonValue &value : entries) {
        // 个别条目坏跳过、好条照收（与库重建「弃那条不弃库」同构）。非对象值 toObject()
        // 给空对象，硬门槛自然把它判坏。
        const auto entry = entryFromSidecarObject(value.toObject());
        if (!entry) {
            ++result.skipped;
            continue;
        }
        const QString key = dedupeKey(*entry);
        if (seen.contains(key))
            continue;
        seen.insert(key);
        // 键已在库不生第二行（定案 4）：计「吸收」。撞既有非库行的吸收归界面层与模型 sync。
        if (m_library.contains(entry->platform, entry->contentId)) {
            ++result.absorbed;
            continue;
        }
        // 新条目是会话态待下载行：与解析结果同待遇——出处那一格显「照当前选择将会由谁完成」
        // （routes，可覆盖），不是历史既成事实，所以清掉 sidecar 带来的 provenance。
        // routes 按路由表算好（微信哈希键 sourceUrl 空 → routes 空，点下载走不通如实报失败，
        // 不发明预检），processed=false、urlOnly=false。
        MediaEntry pending = *entry;
        pending.provenance.reset();
        result.entries.append(
            RoutedEntry{pending, routesFor(pending.sourceUrl, pending.platform), false});
    }
    result.ok = true;
    return result;
}

BackendAdapter *ApplicationService::adapterForEntry(const MediaEntry &entry,
                                                    std::optional<BackendId> backend) const
{
    BackendAdapter *adapter = nullptr;
    if (backend) {
        adapter = adapterWithId(*backend);
    } else {
        const QList<BackendAdapter *> ordered =
            adaptersInRouteOrder(entry.sourceUrl, entry.platform);
        adapter = ordered.isEmpty() ? nullptr : ordered.first();
    }
    // 覆盖指到一个接不了这条链接的后端上不生效：界面只列候选，但服务层不能假设界面列对了。
    if (!adapter || !adapter->accepts(entry.sourceUrl))
        return nullptr;
    // dtk 会直接提交 content_id。直投的链接摘要只供本地判重，不能当成作品 ID。
    if (adapter->id() == BackendId::Dtk
        && std::ranges::any_of(m_resolvedEntries, [&](const RoutedEntry &row) {
            return row.sourceGroup >= 0 && row.urlOnly && row.entry.sourceUrl == entry.sourceUrl
                   && row.entry.contentId == entry.contentId;
        }))
        return nullptr;
    return adapter;
}

void ApplicationService::setMaxConcurrentDownloads(int count)
{
    // 界面上只有 1–8 的选项，服务层不假设界面递对了：越界收到边界上。
    m_maxConcurrentDownloads = qBound(1, count, 8);
    // 调大即生效：排队的那些立刻补进空名额。调小什么都不做——在飞的自然跑完
    // 落到新上限（pumpQueue 每轮重算），不打断任何一条正在跑的下载（定案 3）。
    pumpQueue();
}

bool ApplicationService::retryNow(const QString &key, qint64 retryAtMs)
{
    // 只提前用户看到的这一轮。到期派发后即使后端同步失败，旧点击也不能跳过下一轮。
    if (!retryAtMs)
        return false;
    for (auto &task : m_queued) {
        if (task.options.retryAtMs == retryAtMs && task.retrySeconds > 0 && dedupeKey(task.entry) == key) {
            task.options.retryAtMs = qMax<qint64>(1, m_now());
            saveQueue();
            updateRetries();
            return true;
        }
    }
    return false;
}

void ApplicationService::updateRetries()
{
    bool waiting = false;
    bool ready = false;
    const auto now = qMax<qint64>(1, m_now());
    // 信号可能同步暂停或取消，发出通知时不持有队列迭代器。
    QList<Attempt> updates;
    for (auto &task : m_queued) {
        const auto deadline = task.options.retryAtMs;
        if (!deadline || task.retrySeconds == 0)
            continue;
        const auto remaining = std::clamp<qint64>(deadline - now, 0,
            retryDelaysSeconds[task.options.automaticRetries] * 1000);
        const int seconds = (remaining + 999) / 1000;
        waiting |= seconds > 0;
        ready |= seconds == 0;
        if (task.retrySeconds == seconds)
            continue;
        task.retrySeconds = seconds;
        updates.append(task);
    }
    if (!waiting)
        m_retryTimer.stop();
    else if (!m_retryTimer.isActive())
        m_retryTimer.start();
    for (const auto &task : std::as_const(updates)) {
        emit downloadRetryChanged(task.entry.platform, task.entry.contentId, *task.retrySeconds,
                                  task.options, task.retryReason);
    }
    if (ready)
        pumpQueue();
}

bool ApplicationService::hasSpaceFor(const Attempt &next) const
{
    SpaceBudget budget;
    for (const auto &task : m_running) {
        // dtk 报的是服务器进度，整份文件仍需拉回本机。
        const auto local = task.options.backend == BackendId::Dtk ? 0 : task.downloadedBytes;
        budget.add(task.entry, task.options, m_audioFormat, task.totalBytes, local);
    }
    // 下载名额在转换前已释放，原件已落盘，成品仍要计入峰值和跨卷入库。
    for (const auto &artifact : m_pendingConversions)
        budget.addStaged(artifact.sourceBytes, true);
    if (next.products.isEmpty()) {
        const auto local = next.options.backend == BackendId::YtDlp ? next.downloadedBytes : 0;
        budget.add(next.entry, next.options, m_audioFormat, next.totalBytes, local);
    } else {
        // 恢复本地处理时，原件或成品已经占用磁盘，只预留转换和跨卷入库所需的空间。
        for (const auto &product : next.products) {
            const qint64 bytes = QFileInfo(product.ready ? product.ready->path : product.original.path).size();
            const bool converts = !product.ready && m_transcoder->hasFfmpeg()
                && needsConversion(product.entry, next.options.format, m_audioFormat,
                                   embedsSubtitles(product, next.options));
            budget.addStaged(bytes, converts);
        }
    }
    return !budget.check(m_spaceProbe(m_stagingRoot), m_spaceProbe(m_library.directory()),
                         m_maxConcurrentDownloads).insufficient();
}

void ApplicationService::setSpaceBlocked(bool blocked)
{
    if (m_spaceBlocked == blocked)
        return;
    m_spaceBlocked = blocked;
    emit spaceBlockedChanged();
}

void ApplicationService::continueAfterSpace()
{
    if (!m_spaceBlocked)
        return;
    setSpaceBlocked(false);
    pumpQueue();
}

void ApplicationService::pumpQueue()
{
    // 同步失败时由外层循环继续派发，避免每条失败都递归进入一层。
    if (m_pumping)
        return;
    QScopedValueRollback<bool> pumping(m_pumping, true);
    while (!m_shuttingDown && !m_spaceBlocked && !m_queued.isEmpty()) {
        auto available = std::ranges::find_if(m_queued, [this](const Attempt &task) {
            return (!task.options.retryAtMs || task.retrySeconds == 0)
                && (m_running.size() < m_maxConcurrentDownloads || !task.products.isEmpty());
        });
        if (available == m_queued.end())
            break;
        Attempt next = *available;
        // 网页任务从头下载。普通续传只扣除仍在临时区的进度，后续并发派发沿用核实值。
        if (next.products.isEmpty() && next.options.backend == BackendId::YtDlp && next.downloadedBytes > 0) {
            next.downloadedBytes = next.entry.web ? 0 : qMin(next.downloadedBytes,
                next.adapter->discardableBytes(next.entry.platform, next.entry.contentId));
        }
        if (!hasSpaceFor(next)) {
            setSpaceBlocked(true);
            break;
        }
        m_queued.erase(available);
        if (!next.products.isEmpty()) {
            processProducts(next.record(QueueState::Running), true);
            continue;
        }
        next.started = true;
        next.bytesPerSecond.reset();
        const bool retry = next.options.retryAtMs != 0;
        if (retry) {
            next.options.retryAtMs = 0;
            next.retrySeconds.reset();
            next.retryReason.clear();
            ++next.options.automaticRetries;
            ++next.options.retries;
        }
        // 先记账再启动：同步应答的适配器会在 download() 里就把完成事件发完，
        // 那时 takeRunning 要能找到这一条。
        m_running.append(next);
        const bool saved = saveQueue();
        if (retry)
            emit downloadRetryChanged(next.entry.platform, next.entry.contentId, 0, next.options, {});
        emit downloadStarted(next.entry.platform, next.entry.contentId,
                             next.adapter->provenanceFor(next.entry.platform));
        // 先持久化“可能已提交”。即使在 POST 到达后、收到任务号前退出，也不会再投。
        if (!saved && next.adapter->id() == BackendId::Dtk && !next.remote) {
            emit next.adapter->downloadFailed({next.entry.platform, next.entry.contentId,
                tr("无法保存队列，尚未提交 dtk 任务。请检查磁盘空间和写入权限。")});
        } else if (next.remote) {
            if (auto *dtkAdapter = qobject_cast<DtkAdapter *>(next.adapter))
                dtkAdapter->resumeRemote(next.entry, *next.remote);
            else
                emit next.adapter->downloadFailed({next.entry.platform, next.entry.contentId,
                    tr("无法查询原任务。请核对 dtk 服务。")});
        } else {
            next.adapter->download(next.entry, next.options.tier);
        }
    }
    emit activeDownloadsChanged();
}

void ApplicationService::recomputeProcessed()
{
    if (m_resolvedEntries.isEmpty())
        return;

    markProcessed();
    emit resolvedEntriesChanged();
}

void ApplicationService::markProcessed()
{
    for (RoutedEntry &routed : m_resolvedEntries) {
        routed.processed =
            m_library.contains(routed.entry.platform, routed.entry.contentId);
    }
}

bool ApplicationService::dropResolvedEntry(const QString &platform, const QString &contentId)
{
    const auto entry =
        std::ranges::find_if(m_resolvedEntries, [&](const RoutedEntry &routed) {
            return routed.entry.platform == platform && routed.entry.contentId == contentId;
        });
    if (entry == m_resolvedEntries.cend())
        return false;

    m_resolvedEntries.erase(entry);
    return true;
}

QList<BackendAdapter *> ApplicationService::adaptersInRouteOrder(const QUrl &url,
                                                                 const QString &platform) const
{
    QList<BackendAdapter *> ordered;
    const BackendId routed = m_router.backendForPlatform(platform);
    if (BackendAdapter *chosen = adapterWithId(routed); chosen && chosen->accepts(url))
        ordered.append(chosen);

    // 路由表选定的那个之外的候选一律排在后面：专用后端优先于通用后端靠的是表的默认值，
    // 不是注册顺序，所以注册顺序在这里只决定「其余那几个」谁先谁后。
    for (BackendAdapter *candidate : m_adapters) {
        if (candidate->id() == routed || !candidate->accepts(url))
            continue;
        ordered.append(candidate);
    }
    return ordered;
}

BackendAdapter *ApplicationService::adapterWithId(BackendId id) const
{
    const auto adapter =
        std::ranges::find_if(m_adapters, [id](BackendAdapter *candidate) {
            return candidate->id() == id;
        });
    return adapter == m_adapters.cend() ? nullptr : *adapter;
}

BackendAdapter *ApplicationService::genericFallback(BackendAdapter *failed, const QUrl &url) const
{
    // 回退只有一个方向：专用 → 通用。反过来不叫回退，通用后端失败时没别的可退。
    if (failed->id() == kGenericBackend)
        return nullptr;
    // 尊重适配器的回退策略，让抖音直投等任务保留原后端的具体失败原因。
    if (!failed->fallsBackToGeneric())
        return nullptr;

    BackendAdapter *generic = adapterWithId(kGenericBackend);
    if (!generic || !generic->accepts(url))
        return nullptr;
    return generic;
}

QList<Provenance> ApplicationService::routesFor(const QUrl &url, const QString &platform,
                                                bool groupedDirect) const
{
    QList<Provenance> routes;
    const auto ordered = adaptersInRouteOrder(url, platform);
    routes.reserve(ordered.size());
    for (BackendAdapter *adapter : ordered) {
        if (groupedDirect && adapter->id() == BackendId::Dtk)
            continue;
        routes.append(adapter->provenanceFor(platform));
    }
    return routes;
}

void ApplicationService::recomputeRoutes()
{
    if (m_resolvedEntries.isEmpty())
        return;

    for (RoutedEntry &routed : m_resolvedEntries)
        routed.routes = routesFor(routed.entry.sourceUrl, routed.entry.platform,
                                  routed.urlOnly && routed.sourceGroup >= 0);
    emit resolvedEntriesChanged();
}

QList<ApplicationService::Attempt>::iterator ApplicationService::peekAttempt(
    QList<Attempt> &list,
    const QString &platform,
    const QString &contentId,
    BackendAdapter *adapter)
{
    return std::ranges::find_if(list, [&](const Attempt &candidate) {
        return candidate.entry.platform == platform && candidate.entry.contentId == contentId
               && (!adapter || candidate.adapter == adapter);
    });
}

std::optional<ApplicationService::Attempt> ApplicationService::takeAttempt(
    QList<Attempt> &list,
    const QString &platform,
    const QString &contentId)
{
    const auto attempt = peekAttempt(list, platform, contentId);
    if (attempt == list.end())
        return std::nullopt;
    Attempt taken = std::move(*attempt);
    list.erase(attempt);
    return taken;
}

std::optional<ApplicationService::Attempt> ApplicationService::takeRunning(
    BackendAdapter *adapter,
    const QString &platform,
    const QString &contentId)
{
    const auto attempt = peekAttempt(m_running, platform, contentId, adapter);
    if (attempt == m_running.end())
        return std::nullopt;

    Attempt taken = std::move(*attempt);
    m_running.erase(attempt);
    return taken;
}

} // namespace octograb
