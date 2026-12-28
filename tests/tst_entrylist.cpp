#include <QDate>
#include <QDirIterator>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <core/applicationservice.h>
#include <core/douyinadapter.h>
#include <core/douyinoutput.h>
#include <QUrl>
#include <QVariant>

#include <QtTest>

#include <core/backendid.h>
#include <core/mediaentry.h>
#include <core/namingtemplate.h>
#include <core/tier.h>

#include "entrylistmodel.h"
#include "queueactions.h"
#include "fakebackendadapter.h"
#include <core/ytdlpadapter.h>
#include "tierchoices.h"
#include "formatchoices.h"

using namespace octograb;

namespace {

const QString kPlatform = QStringLiteral("youtube");

MediaEntry entry(const QString &contentId, const QString &title)
{
    MediaEntry result;
    result.platform = kPlatform;
    result.contentId = contentId;
    result.title = title;
    result.sourceUrl = QUrl{QStringLiteral("https://www.youtube.com/watch?v=%1").arg(contentId)};
    return result;
}

// 同一条内容的第 n 个版本（无水印 / 带水印、不同档位）。
// 库路径在库里唯一，所以行身份认它：两个版本于是各占一行（票 03 之前它们会叠成一行）。
MediaEntry versionInLibrary(const MediaEntry &candidate, int version)
{
    MediaEntry result = candidate;
    result.provenance = Provenance{BackendId::YtDlp, version == 1};
    result.libraryPath = QStringLiteral("D:/Videos/OctoGrab/[youtube] %1 [%2]%3.webm")
                             .arg(candidate.title,
                                  candidate.contentId,
                                  version == 1 ? QString() : QStringLiteral(" (%1)").arg(version));
    return result;
}

// 入库后的那一份：出处与库路径只有入库才有值。
MediaEntry ingested(const MediaEntry &candidate)
{
    return versionInLibrary(candidate, 1);
}

// 从合集里解析出来的一条：分类 tabs 要靠 collection 那一段才分得出播放列表与频道。
MediaEntry fromCollection(const QString &contentId,
                          const QString &title,
                          CollectionKind kind,
                          const QString &collectionTitle)
{
    MediaEntry result = entry(contentId, title);
    result.collection = Collection{kind, collectionTitle};
    return result;
}

// 音频条目：分类 tabs 要能把两种类型分开。
MediaEntry audio(const QString &contentId, const QString &title)
{
    MediaEntry result = entry(contentId, title);
    result.mediaType = MediaType::Audio;
    return result;
}

QVariant roleAt(const EntryListModel &model, int row, EntryListModel::Role role)
{
    return model.data(model.index(row), role);
}

bool selectedAt(const EntryListModel &model, int row)
{
    return roleAt(model, row, EntryListModel::SelectedRole).toBool();
}

bool selectableAt(const EntryListModel &model, int row)
{
    return roleAt(model, row, EntryListModel::SelectableRole).toBool();
}

DownloadProgress halfWay(const QString &contentId)
{
    return DownloadProgress{kPlatform, contentId, 8, qint64{16}, 1024.0, 1};
}

// 抖音那一类有两个后端可选的条目：路由默认是专用后端（无水印），
// 用户覆盖就换成通用后端（带水印）。第一个永远是路由表选定的那个。
RoutedEntry withTwoRoutes(const MediaEntry &candidate)
{
    return RoutedEntry{candidate,
                       {Provenance{BackendId::DouyinDownloader, true},
                        Provenance{BackendId::YtDlp, false}}};
}

// 只有一个后端接这条链接时（比如 YouTube 只有 yt-dlp）：出处那一格照样显示，但不可点。
RoutedEntry withOneRoute(const MediaEntry &candidate)
{
    return RoutedEntry{candidate, {Provenance{BackendId::YtDlp, true}}};
}

void connectQueueModel(ApplicationService &service, EntryListModel &model)
{
    model.setSelectionEnabled(false);
    model.setPauseCapableBackends({BackendId::YtDlp});
    QObject::connect(&service, &ApplicationService::downloadsAccepted, &model,
                     [&model](const auto &requests) { model.markQueuedFor(requests); });
    QObject::connect(&service, &ApplicationService::downloadStarted, &model, &EntryListModel::applyStarted);
    QObject::connect(&service, &ApplicationService::downloadPaused, &model, &EntryListModel::applyPaused);
    QObject::connect(&service, &ApplicationService::downloadResumed, &model, &EntryListModel::applyResumed);
    QObject::connect(&service, &ApplicationService::downloadFailed, &model, &EntryListModel::applyFailure);
    QObject::connect(&service, &ApplicationService::downloadCancelled, &model, &EntryListModel::applyCancelled);
}

} // namespace

// 第一屏与媒体库的 QML 面前那一层：行集合、显示文本、进度落位、档位下标翻译、分类与搜索。
// 这一层只依赖 QtCore，所以能在无 GUI 的测试里跑；QML_ELEMENT 只在 AppSession 上。
class TstEntryList : public QObject
{
    Q_OBJECT

private slots:
    void retryLocalIngestDoesNotRequireExpiredWebSession()
    {
        QTemporaryDir data;
        const auto path = data.filePath("queue.jsonl");
        const auto library = data.filePath("library");
        FakeBackendAdapter adapter(BackendId::YtDlp, "www.youtube.com", data.path());
        auto page = entry("page", "本地成品");
        auto &web = page.web.emplace();
        web.page = page.sourceUrl;
        web.url = QUrl("https://cdn.test/file.mp4?token=secret");
        {
            QFile blocker(library);
            QVERIFY(blocker.open(QIODevice::WriteOnly));
            ApplicationService first{MediaLibrary(library)};
            first.addAdapter(&adapter);
            first.restoreQueue(path);
            QVERIFY(first.download(page, {}));
            QVERIFY(blocker.remove());
        }
        ApplicationService service{MediaLibrary(library)};
        const auto tasks = service.restoreQueue(path);
        QCOMPARE(tasks.size(), 1);
        QVERIFY(!tasks.first().request.entry.web);
        EntryListModel model;
        model.sync({service.restoredEntry(tasks.first().request)}, {});
        model.restoreTasks(tasks);
        QCOMPARE(model.queuePlan("retry").targets.size(), 1);
        QVERIFY(model.webRecoveryInfo(dedupeKey(page)).isEmpty());
        QVERIFY(roleAt(model, 0, EntryListModel::FailureReasonRole).toString().contains("入库"));
        QVERIFY(!roleAt(model, 0, EntryListModel::TaskDetailsRole).toMap()["missingSource"].toBool());
        QCOMPARE(service.downloadBatch({model.queuePlan("retry").targets.first().request}, {}).size(), 1);
        QCOMPARE(service.library().entries().size(), 1);
        QCOMPARE(adapter.startedDownloads(), 1);
    }

    void groupedPreviewSelectsEpisodesAndCountsDirectTasksSeparately();
    void appendKeepsFilteredSelectionAndRetryTarget();
    void groupedPreviewDistinguishesSourcesAndExistingDownloads();
    void groupedBackendChoiceControlsTiersAndFollowsAcceptedRow();
    void synchronousFailureRemainsVisible();
    void resolvedEntryBecomesARowWithDisplayTexts();
    void metadataTheBackendDidNotReportBecomesEmptyText();
    void longDurationCarriesHours();
    void ingestedEntryCarriesProvenanceAndLibraryPath();
    void newRowsAppendWithoutReorderingExistingOnes();
    void progressLandsOnTheRowItBelongsTo();
    void progressWithoutTotalStaysIndeterminate();
    void downloadingRowSurvivesANewResolve();
    // 票 17：直投的占位行在 run 结束时消失，别的在飞行照旧留着。
    void retiredInFlightRowDisappearsOnNextSync();
    void retiringOneRowLeavesOtherInFlightRowsAlone();
    void ingestClearsTheDownloadingState();
    void progressOnAnIngestedRowIsIgnored();
    void entryAtHandsBackWhatTheServiceNeeds();
    void tierLabelsFollowTheSpecOrder();
    void tierIndicesMapToCoreEnums();
    void defaultIndicesPointAtTheCoreDefaults();
    // 票 06：这张表要能双向走（可用性逐档问的是枚举，持久化的默认档位读回来要落回下标），
    // 而名字是 QSettings 里的持久化格式，改动等于让已存的偏好失效。
    void tierEnumsIndicesAndLabelsAgreeWithOneAnother();
    void tierNamesAreThePersistedFormatAndUnknownNamesAreRejected();
    void restoredQueueShowsProgressAndKeepsUnsafeTasksOutOfRetry();
    void restoredWebTasksExplainHowToProvideANewSource()
    {
        EntryListModel model;
        auto page = entry("page", "嗅探");
        page.web.emplace();
        page.web->page = QUrl("https://page.test/watch?v=abc");
        page.web->episode.number = 4;
        page.web->episode.show = "海边";
        auto playlist = entry("hls", "清单");
        playlist.web.emplace();
        playlist.web->discovered = false;
        DownloadRequest failed{page, BackendId::YtDlp};
        failed.options.emplace();
        DownloadRequest paused{playlist, BackendId::YtDlp};
        paused.options.emplace();
        model.sync({{page}, {playlist}}, {});
        model.restoreTasks({{failed, QueueState::Failed, 0, {}, "分片缺失。请重试。"},
                            {paused, QueueState::Paused}});
        model.sync({}, {});
        const auto details = [&](int index) {
            return roleAt(model, index, EntryListModel::TaskDetailsRole).toMap();
        };
        QVERIFY(roleAt(model, 0, EntryListModel::FailureReasonRole).toString().contains("重新播放"));
        QVERIFY(!roleAt(model, 0, EntryListModel::FailureReasonRole).toString().contains("请重试"));
        QCOMPARE(details(0).value("failure").toString(), "分片缺失。请重试。");
        const auto original = model.webRecoveryInfo(dedupeKey(page));
        QCOMPARE(original.value("show").toString(), "海边");
        QCOMPARE(original.value("episodeNumber").toInt(), 4);
        QVERIFY(model.webRecoveryInfo(dedupeKey(playlist)).value("playlist").toBool());
        QVERIFY(model.webRecoveryInfo(dedupeKey(playlist)).value("paused").toBool());
        QVERIFY(roleAt(model, 1, EntryListModel::FailureReasonRole).toString().contains("M3U8"));
        QCOMPARE(details(0).value("source").toString(), page.web->page.toString());
        QVERIFY(details(1).value("playlist").toBool());
        QVERIFY(model.queuePlan("resume").targets.isEmpty());
        QVERIFY(model.queuePlan("retry").targets.isEmpty());
        paused.entry.web->url = QUrl("https://cdn.test/stream.m3u8?token=secret");
        model.applyRecoveredSource(paused);
        QCOMPARE(roleAt(model, 1, EntryListModel::DownloadStateRole), "paused");
        QVERIFY(roleAt(model, 1, EntryListModel::FailureReasonRole).toString().isEmpty());
        QVERIFY(details(1).value("source").toString().isEmpty());
        QCOMPARE(model.queuePlan("resume").targets.size(), 1);
    }
    void queueFollowsAllAndCountsOnlyUnfinishedTasks();
    void failedTaskStaysInMainQueueUntilRetryOrIngest();
    void directQueueTitleOmitsCredentialsAndSignatures();
    void taskFailureIsSafeForDisplayAndClipboard();
    void taskFailureKeepsLoginGuidance();
    void taskDetailsExcludeSessionAndSignedMedia();
    void discoveredTaskCopiesPublicPageIdentifierOnly();
    void taskDetailsAndRetryFollowAcceptedRequestAcrossViews();
    void taskDetailsShowPredictedSavePath();
    void taskDetailsSavePathFollowsNamingContext();
    void directTaskSavePathIsNotPredicted();
    void changingLibraryDoesNotFinishTaskWhenAnOlderVersionExists();
    void queueSectionsFollowStateAcrossCollapseSearchAndSort();
    void trayActionsIgnoreSearchAndSelection()
    {
        QTemporaryDir temp;
        FakeBackendAdapter yt(BackendId::YtDlp, "www.youtube.com", temp.path());
        yt.scriptPauseSupport(true);
        yt.holdDownload(true);
        ApplicationService service{MediaLibrary{temp.filePath("library")}};
        service.addAdapter(&yt);
        service.setMaxConcurrentDownloads(1);
        EntryListModel model;
        connectQueueModel(service, model);
        QueueActions actions(model, service);
        const auto a = entry("a", "needle");
        const auto b = entry("b", "other");
        model.sync({{a}, {b}}, {});
        model.setCategory(EntryListModel::Category::Queue);
        QCOMPARE(service.downloadBatch({a, b}, {}).size(), 2);
        model.setSearchText("needle");
        model.setAllVisibleSelected(true);
        QCOMPARE(model.selectedCount(), 1);
        actions.pauseAll();
        QCOMPARE(service.queueSummary().paused, 2);
        QCOMPARE(yt.startedDownloads(), 1);
        QCOMPARE(model.selectedCount(), 1);
        actions.resumeAll();
        QCOMPARE(service.queueSummary().paused, 0);
        QCOMPARE(service.queueSummary().downloading, 1);
        QCOMPARE(service.queueSummary().waiting, 1);
    }

    void queueSelectionOnlyIncludesVisibleTasks();
    void queueActionsCountApplicableTasksAndExplainSkips();
    void cancelConfirmationProtectsTheTasksAndTheirFiles();
    void failedDirectTaskNeedsConfirmationEvenForBulkRetry()
    {
        QTemporaryDir temp;
        const auto path = temp.filePath("queue.jsonl");
        const auto item = douyin::urlOnlyEntry(QUrl("https://www.douyin.com/user/author"));
        {
            DouyinAdapter adapter({}, {}, temp.path());
            ApplicationService service{MediaLibrary{temp.filePath("library")}};
            service.addAdapter(&adapter);
            service.restoreQueue(path);
            QVERIFY(service.download(item, {}, BackendId::DouyinDownloader));
        }
        FakeBackendAdapter backend(BackendId::DouyinDownloader, "www.douyin.com", temp.path());
        backend.holdDownload(true);
        ApplicationService service{MediaLibrary{temp.filePath("library")}};
        service.addAdapter(&backend);
        EntryListModel model;
        connectQueueModel(service, model);
        model.sync({{item}}, {});
        model.restoreTasks(service.restoreQueue(path));
        QueueActions actions(model, service);
        QSignalSpy confirm(&actions, &QueueActions::confirmationRequested);
        QVERIFY(model.queuePlan("retry").targets.isEmpty());
        model.setCategory(EntryListModel::Category::Queue);
        model.setAllVisibleSelected(true);
        actions.request("retry", {});
        QCOMPARE(backend.startedDownloads(), 0);
        actions.request("retry", dedupeKey(item));
        QCOMPARE(confirm.size(), 1);
        QVERIFY(confirm.first().last().toString().contains("整批"));
        actions.confirm(false);
        QCOMPARE(backend.startedDownloads(), 0);
        actions.request("retry", dedupeKey(item));
        actions.confirm(true);
        QCOMPARE(backend.startedDownloads(), 1);
    }
    void missingDirectLinkExplainsHowToReleaseTheOldTask()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("queue.jsonl");
        const auto item = douyin::urlOnlyEntry(QUrl("https://www.douyin.com/user/name?token=private"));
        {
            DouyinAdapter adapter({}, {}, dir.path());
            ApplicationService service{MediaLibrary{dir.filePath("library")}};
            service.addAdapter(&adapter);
            service.restoreQueue(path);
            QVERIFY(service.download(item, {}, BackendId::DouyinDownloader));
        }
        DouyinAdapter adapter({}, {}, dir.path());
        ApplicationService next{MediaLibrary{dir.filePath("library")}};
        next.addAdapter(&adapter);
        const auto tasks = next.restoreQueue(path);
        QCOMPARE(tasks.size(), 1);
        const auto recovered = tasks.first().request.entry;
        QVERIFY(recovered.sourceUrl.isEmpty());
        EntryListModel model;
        RoutedEntry row{recovered};
        row.urlOnly = true;
        model.sync({row}, {});
        model.restoreTasks(tasks);
        QVERIFY(roleAt(model, 0, EntryListModel::FailureReasonRole).toString().contains("重新粘贴原直投链接"));
        QVERIFY(roleAt(model, 0, EntryListModel::TitleRole).toString().contains("直投"));
        QVERIFY(!next.confirmDirectDownload(dedupeKey(item)));
        QVERIFY(!next.download(item, {}, BackendId::DouyinDownloader));
        connect(&next, &ApplicationService::directSourceUpdated, &model, &EntryListModel::applyRecoveredSource);
        QVERIFY(next.resolveUrl(item.sourceUrl));
        QCOMPARE(model.queuePlan("retry", dedupeKey(item)).targets.size(), 1);
        QVERIFY(model.queuePlan("retry").targets.isEmpty());
        QVERIFY(!roleAt(model, 0, EntryListModel::TitleRole).toString().contains("private"));
        next.forgetFailedTasks({recovered});
        QVERIFY(next.download(item, {}, BackendId::DouyinDownloader));
    }
    void mixedQueueChecksTargetsAgainAfterConfirmation();
    void cancellingQueuedOverrideDiscardsPreviousProgress();
    void dispatchedTaskShowsSourceAndRequestedFormatBeforeFirstProgress();
    void videoAndAudioCategoriesSplitTheList();
    void processedCategoryShowsOnlyLibraryRows();
    void searchMatchesTitleAndAuthorIgnoringCase();
    void searchNarrowsWithinTheCurrentCategory();
    void filterAppliesToRowsSyncedLater();
    void hiddenRowStillRecordsProgress();
    void deletedLibraryEntryDisappearsOnNextSync();
    void filterAndSearchStayCorrectAtLibraryScale();

    // 票 04：出处那一格在还没入库时是「将会由谁完成」，可覆盖；失败是一态而不是停在下载中。
    void pendingRowPromisesTheRoutedBackend();
    void switchingTheBackendSwitchesWhatTheRowPromises();
    void backendChoiceOutOfRangeIsIgnored();
    void singleCandidateShowsTheBadgeWithoutAChoice();
    void libraryRowReportsTheFactAndOffersNoChoice();
    void routeReorderKeepsTheUsersChoice();
    void shrunkRouteListFallsBackToTheDefaultWhenTheChoiceIsGone();
    void failurePutsTheRowInAFailedStateWithAReason();
    void failureOnALibraryRowIsIgnored();
    void retryingClearsTheFailureReason();
    void switchingTheBackendClearsTheFailure();
    void hiddenRowStillRecordsFailure();

    // 票 05：行身份认库路径、批量勾选与两个合集分类。
    void twoVersionsOfTheSameContentOccupyTwoRows();
    void rerunningACollectionDoesNotDuplicateItsRows();
    void ingestedRowStaysInPlaceInsteadOfJumpingToTheEnd();
    void removingOneVersionLeavesTheOtherRow();
    void deletingTheLibraryEntryBringsTheRowBackAsSelectable();
    void freshRowsAreCheckedByDefaultAndProcessedOnesAreAbsorbed();
    void libraryRowsAreNotSelectable();
    void queuedRowsAreNotSelectable();
    void failedRowsStaySelectableForABatchRetry();
    void togglingOneRowDoesNotTouchTheOthers();
    void selectAllActsOnVisibleRowsOnly();
    void selectionSurvivesSearchFiltering();
    void selectAllReportsItsTriState();
    // 票 14：反选，作用域与全选同一个——当前可见的可勾行。
    void invertFlipsOnlyVisibleSelectableRows();
    void invertTwiceRestoresAndSparesHiddenSelections();
    void invertAnnouncesItselfLikeSelectAllDoes();
    void selectionSurvivesAFilterChange();
    void selectedRequestsCarryThePerRowBackendOverride();
    void markingQueuedClearsTheSelection();
    void markQueuedForPutsTheAcceptedBatchOnItsWay();
    void queuedRowSurvivesANewResolve();
    void queuedRowBecomesDownloadingOnFirstProgress();
    void playlistAndChannelCategoriesSplitByCollectionKind();
    void entriesWithoutACollectionStayOutOfBothCollectionCategories();

    // 票 15：操作条上的「本次 N 条」。滚动目标那一半随票 18 退役（批次搬进解析窗，置前取代滚动）。
    void selectableRowCountSpansFiltersAndIgnoresLibraryRows();
    void selectableRowCountFollowsSelectabilityFlipsOnProgressAndFailure();

    // 票 18：批次只住解析窗。窗口模型不收库行、主列表模型不提供勾选，
    // 被下载领走的行离开批次、在主列表里走完排队 → 下载中 → 入库。
    void batchSyncOmitsLibraryRowsButStillAbsorbsProcessedOnes();
    void batchSyncDropsRowsHandedToDownloads();
    void selectionDisabledModelOffersNoSelectableRows();
    void takenRowLivesInTheMainModelUntilTheLibraryAbsorbsIt();

    // 票 21（ADR-0013）：thumbnailUrl 角色翻成「本地优先、远端兜底」，Thumbnail.qml 不动。
    void thumbnailPrefersLocalCoverOverRemote();
    void thumbnailUsesRemoteWhenNoLocalCover();
    void thumbnailFallsBackToTheLocalFirstFrame();
    void thumbnailStaysEmptyWithoutRemoteOrLocal();

    // 票 22（ADR-0014）：转换两态（等待转换 / 转换中 x%）与格式显示名表。
    void conversionQueuedPutsRowInWaitingState();
    void conversionProgressShowsPercentWithoutSpeed();
    void conversionWithoutDurationStaysIndeterminate();
    void convertingRowSurvivesANewResolve();
    void conversionOnALibraryRowIsIgnored();
    void ingestClearsTheConvertingState();
    void formatLabelsIndicesAndSummaryAgree();
    void audioFormatLabelsIndicesAndSummaryAgree();

    // v0.3 票 01：帧率数值列与段内排序（非库行在前的分区不变，票 18）。
    void fpsTextRoleFormatsWholeFrames();
    void sortDefaultKeepsFirstSeenOrderWithinSegments();
    void sortByTitleKeepsInFlightSegmentFirst();
    void sortByUploadDateNewestFirstMissingLast();
    void sortLabelsAndIndicesAgree();
    void sortSurvivesNewSyncAndFiltering();

    // v0.3 票 04：附注拼装与编码友好名是纯函数，生成逻辑自己要有矩阵。
    void tierFormatDetailAndCodecLabels();
    void subtitleLabelsAndSummaryMatrix();

    // v0.3 票 09：已暂停是一态不是失败；取消回未下载态；pauseSupported 随出处后端。
    void pausedStateFreezesProgressAndClearsSpeed();
    void pausedRowIsNotSelectableAndSurvivesANewResolve();
    void resumedRowGoesBackToQueued();
    void cancelledRowReturnsToPendingWithoutFailure();
    void pauseResumeCancelOnLibraryRowsAreIgnored();
    void pauseOnlyAppliesToDownloadingRows();
    void pauseSupportedFollowsDisplayedBackendAndOverride();
};

void TstEntryList::resolvedEntryBecomesARowWithDisplayTexts()
{
    EntryListModel model;
    auto resolved = entry(QStringLiteral("dQw4w9WgXcQ"), QStringLiteral("Never Gonna Give You Up"));
    resolved.author = QStringLiteral("Rick Astley");
    resolved.durationSeconds = 213;
    resolved.sizeBytes = 243768398;
    resolved.resolutionHeight = 2160;
    resolved.thumbnailUrl = QUrl{QStringLiteral("https://i.ytimg.com/vi/dQw4w9WgXcQ/maxres.jpg")};

    model.sync({resolved}, {});

    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(), resolved.title);
    QCOMPARE(roleAt(model, 0, EntryListModel::AuthorRole).toString(), resolved.author);
    QCOMPARE(roleAt(model, 0, EntryListModel::DurationTextRole).toString(),
             QStringLiteral("3:33"));
    // 1024 进位、三位数不留小数：232.5 MB 的那个 .5 是噪音。
    QCOMPARE(roleAt(model, 0, EntryListModel::SizeTextRole).toString(), QStringLiteral("232 MB"));
    QCOMPARE(roleAt(model, 0, EntryListModel::ResolutionTextRole).toString(),
             QStringLiteral("2160p"));
    QCOMPARE(roleAt(model, 0, EntryListModel::ThumbnailUrlRole).toUrl(), resolved.thumbnailUrl);

    // 还没下载：待下载态、没有进度、没有出处。
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::statePending);
    QCOMPARE(roleAt(model, 0, EntryListModel::ProgressRole).toReal(), -1.0);
    QVERIFY(roleAt(model, 0, EntryListModel::BackendNameRole).toString().isEmpty());
    QVERIFY(roleAt(model, 0, EntryListModel::LibraryPathRole).toString().isEmpty());
}

// 界面靠空串判断「这段要不要显示」（ui.md：缺字段整段省略，分隔符只在两侧都有值时存在）。
// 这里若填了 "未知" 或 0，条目行就会出现「未知 · 未知 · 0p」。
void TstEntryList::metadataTheBackendDidNotReportBecomesEmptyText()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("abc"), QStringLiteral("标题"))}, {});

    QCOMPARE(model.rowCount(), 1);
    QVERIFY(roleAt(model, 0, EntryListModel::AuthorRole).toString().isEmpty());
    QVERIFY(roleAt(model, 0, EntryListModel::DurationTextRole).toString().isEmpty());
    QVERIFY(roleAt(model, 0, EntryListModel::SizeTextRole).toString().isEmpty());
    QVERIFY(roleAt(model, 0, EntryListModel::ResolutionTextRole).toString().isEmpty());
    QVERIFY(roleAt(model, 0, EntryListModel::ThumbnailUrlRole).toUrl().isEmpty());
    QCOMPARE(roleAt(model, 0, EntryListModel::WatermarkFreeRole).toBool(), false);
}

void TstEntryList::longDurationCarriesHours()
{
    EntryListModel model;
    auto longVideo = entry(QStringLiteral("abc"), QStringLiteral("长视频"));
    longVideo.durationSeconds = 3725;
    auto shortVideo = entry(QStringLiteral("def"), QStringLiteral("短视频"));
    shortVideo.durationSeconds = 59;

    model.sync({longVideo, shortVideo}, {});

    QCOMPARE(roleAt(model, 0, EntryListModel::DurationTextRole).toString(),
             QStringLiteral("1:02:05"));
    QCOMPARE(roleAt(model, 1, EntryListModel::DurationTextRole).toString(), QStringLiteral("0:59"));
}

void TstEntryList::ingestedEntryCarriesProvenanceAndLibraryPath()
{
    EntryListModel model;
    const auto resolved = entry(QStringLiteral("abc"), QStringLiteral("标题"));

    model.sync({resolved}, {ingested(resolved)});

    // 同一个键在两份输入里都有时只占一行，且以库那边为准。
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateLibrary);
    QCOMPARE(roleAt(model, 0, EntryListModel::BackendNameRole).toString(),
             QStringLiteral("yt-dlp"));
    QCOMPARE(roleAt(model, 0, EntryListModel::WatermarkFreeRole).toBool(), true);
    QCOMPARE(roleAt(model, 0, EntryListModel::LibraryPathRole).toString(),
             ingested(resolved).libraryPath);
}

// 行号会跳的列表点不准：新来的接在后面，老行留在原处。
// 票 18 改过一次排序契约：非库行排在库行前面（在飞下载要看得见，批次搬进解析窗后
// 主列表没有别的滚动机制）。段内老行相对顺序不动：第一条入库后仍是库段里的那一行，
// 新解析出来的第二条是非库段的新行，排在它前面。
void TstEntryList::newRowsAppendWithoutReorderingExistingOnes()
{
    EntryListModel model;
    const auto first = entry(QStringLiteral("first"), QStringLiteral("第一条"));
    const auto second = entry(QStringLiteral("second"), QStringLiteral("第二条"));

    model.sync({first}, {});
    QCOMPARE(model.rowCount(), 1);

    // 第一条已入库、第二条是新解析出来的（用户又粘了一条链接）。
    model.sync({second}, {ingested(first)});

    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(), second.title);
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::statePending);
    QCOMPARE(roleAt(model, 1, EntryListModel::TitleRole).toString(), first.title);
    QCOMPARE(roleAt(model, 1, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateLibrary);
}

void TstEntryList::progressLandsOnTheRowItBelongsTo()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("first"), QStringLiteral("第一条")),
                entry(QStringLiteral("second"), QStringLiteral("第二条"))},
               {});

    const QSignalSpy changed{&model, &QAbstractItemModel::dataChanged};
    model.applyProgress(DownloadProgress{kPlatform,
                                        QStringLiteral("second"),
                                        8,
                                        qint64{16},
                                        1024.0,
                                        1});

    QCOMPARE(changed.size(), 1);
    QCOMPARE(roleAt(model, 1, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateDownloading);
    QCOMPARE(roleAt(model, 1, EntryListModel::ProgressRole).toReal(), 0.5);
    QCOMPARE(roleAt(model, 1, EntryListModel::SpeedTextRole).toString(),
             QStringLiteral("1.0 KB/s"));

    // 别的行不被牵动。
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::statePending);
    QCOMPARE(roleAt(model, 0, EntryListModel::ProgressRole).toReal(), -1.0);
}

// 分片与流式格式报不出总大小：这时进度条只能是不定态，不能显示成 0%。
void TstEntryList::progressWithoutTotalStaysIndeterminate()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("abc"), QStringLiteral("标题"))}, {});

    model.applyProgress(DownloadProgress{kPlatform, QStringLiteral("abc"), 4096, {}, 2048.0, {}});

    QCOMPARE(roleAt(model, 0, EntryListModel::ProgressRole).toReal(), -1.0);
    QCOMPARE(roleAt(model, 0, EntryListModel::SpeedTextRole).toString(),
             QStringLiteral("2.0 KB/s"));
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateDownloading);
}

// 下载中用户又粘了一条新链接：解析结果被换掉，但这一行的进度事件还在来，
// 删了行进度就没地方显示。
void TstEntryList::downloadingRowSurvivesANewResolve()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("abc"), QStringLiteral("标题"))}, {});
    model.applyProgress(halfWay(QStringLiteral("abc")));

    model.sync({}, {});

    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateDownloading);
}

// 直投的占位行（票 17，ADR-0010）：下载收尾之后它不会变成库行——它的内容 ID 是链接的哈希，
// 与任何一条入库产物都对不上，所以票 05 那套「入库后被库行吸收」收不走它。
// 上面那条「还在飞的行要留住」的规则对它也不成立：它的下载确实结束了，
// 不收掉就是一条永远停在「排队中…」的僵尸行。
void TstEntryList::retiredInFlightRowDisappearsOnNextSync()
{
    EntryListModel model;
    const auto carrier =
        entry(QStringLiteral("carrier-hash"), QStringLiteral("https://www.douyin.com/user/x"));
    model.sync({carrier}, {});
    model.markQueuedFor({DownloadRequest{carrier}});
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateQueued);

    model.retireRow(carrier.platform, carrier.contentId);
    // 一次 run 落下的产物各自成了库行，占位行不在两份输入里的任何一份。
    model.sync({},
               {ingested(entry(QStringLiteral("7401"), QStringLiteral("第一条作品"))),
                ingested(entry(QStringLiteral("7402"), QStringLiteral("第二条作品")))});

    QCOMPARE(model.rowCount(), 2);
    for (int row = 0; row < model.rowCount(); ++row) {
        QCOMPARE(roleAt(model, row, EntryListModel::DownloadStateRole).toString(),
                 EntryListModel::stateLibrary);
    }
}

// retireRow 只收它点名的那一行：别的在飞行照旧留着，它们正是那条规则要保住的对象
//（用户中途粘了新链接把解析结果换掉，进度事件还在来）。
void TstEntryList::retiringOneRowLeavesOtherInFlightRowsAlone()
{
    EntryListModel model;
    const auto carrier = entry(QStringLiteral("carrier-hash"), QStringLiteral("占位行"));
    const auto other = entry(QStringLiteral("abc"), QStringLiteral("还在飞的那条"));
    model.sync({carrier, other}, {});
    model.applyProgress(halfWay(QStringLiteral("abc")));
    model.markQueuedFor({DownloadRequest{carrier}});

    model.retireRow(carrier.platform, carrier.contentId);
    model.sync({}, {});

    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(), QStringLiteral("还在飞的那条"));
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateDownloading);
}

void TstEntryList::ingestClearsTheDownloadingState()
{
    EntryListModel model;
    const auto resolved = entry(QStringLiteral("abc"), QStringLiteral("标题"));
    model.sync({resolved}, {});
    model.applyProgress(halfWay(QStringLiteral("abc")));

    model.sync({}, {ingested(resolved)});

    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateLibrary);
    // 入库之后缩略图下沿那条进度 overlay 就该消失，不能停在最后一个数值上。
    QCOMPARE(roleAt(model, 0, EntryListModel::ProgressRole).toReal(), -1.0);
    QVERIFY(roleAt(model, 0, EntryListModel::SpeedTextRole).toString().isEmpty());
}

// 多格式合并时 yt-dlp 会分段报进度，入库之后还可能有迟到的行：不能把库里的条目拉回下载中。
void TstEntryList::progressOnAnIngestedRowIsIgnored()
{
    EntryListModel model;
    const auto resolved = entry(QStringLiteral("abc"), QStringLiteral("标题"));
    model.sync({}, {ingested(resolved)});

    model.applyProgress(DownloadProgress{kPlatform, QStringLiteral("abc"), 8, qint64{16}, 1024.0, 1});

    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateLibrary);
    QCOMPARE(roleAt(model, 0, EntryListModel::ProgressRole).toReal(), -1.0);
}

void TstEntryList::entryAtHandsBackWhatTheServiceNeeds()
{
    EntryListModel model;
    const auto resolved = entry(QStringLiteral("abc"), QStringLiteral("标题"));
    model.sync({resolved}, {});

    // 下载要的是完整条目：服务层按 sourceUrl 重新路由，行号对它没有意义。
    const auto handed = model.entryAt(0);
    QVERIFY(handed.has_value());
    QCOMPARE(handed->sourceUrl, resolved.sourceUrl);
    QCOMPARE(handed->contentId, resolved.contentId);

    QVERIFY(!model.entryAt(1).has_value());
    QVERIFY(!model.entryAt(-1).has_value());
}

void TstEntryList::tierLabelsFollowTheSpecOrder()
{
    QCOMPARE(mediaTypeLabels(), (QStringList{QStringLiteral("视频"), QStringLiteral("音频")}));
    QCOMPARE(qualityTierLabels(),
             (QStringList{QStringLiteral("原始"),
                          QStringLiteral("最高可用"),
                          QStringLiteral("4K"),
                          QStringLiteral("1080p"),
                          QStringLiteral("720p")}));
}

void TstEntryList::tierIndicesMapToCoreEnums()
{
    // 下拉的默认落点就是 TierSelection 的默认值。
    QVERIFY(tierSelection(0, 1).has_value());
    const TierSelection defaults{};
    QVERIFY(*tierSelection(0, 1) == defaults);

    // 「4K」对着 Resolution2160：显示名是叫法，枚举是翻译时要拿去比的高度上限。
    // 期望值一律先具名再比：QVERIFY 是宏，构造参数里的逗号会被当成宏分隔符。
    const TierSelection fourK{MediaType::Video, QualityTier::Resolution2160};
    QVERIFY(*tierSelection(0, 2) == fourK);
    const TierSelection audio720{MediaType::Audio, QualityTier::Resolution720};
    QVERIFY(*tierSelection(1, 4) == audio720);

    // 界面递回来的下标是唯一输入，越界不能拿它去索引枚举表。
    QVERIFY(!tierSelection(-1, 0).has_value());
    QVERIFY(!tierSelection(0, -1).has_value());
    QVERIFY(!tierSelection(2, 0).has_value());
    QVERIFY(!tierSelection(0, 5).has_value());
}

void TstEntryList::defaultIndicesPointAtTheCoreDefaults()
{
    const auto selection = tierSelection(defaultMediaTypeIndex(), defaultQualityTierIndex());
    QVERIFY(selection.has_value());
    const TierSelection defaults{};
    QVERIFY(*selection == defaults);
}

// 三个方向（下标 → 枚举、枚举 → 下标、枚举 → 显示名）必须出自同一张表：
// 加一档时漏掉一个方向，表现是"下拉里多了一项但选不中"或"存下来的偏好读回来指错档"。
void TstEntryList::tierEnumsIndicesAndLabelsAgreeWithOneAnother()
{
    const QStringList typeLabels = mediaTypeLabels();
    for (int index = 0; index < typeLabels.size(); ++index) {
        const auto mediaType = mediaTypeAt(index);
        QVERIFY(mediaType.has_value());
        QCOMPARE(mediaTypeIndexFor(*mediaType), index);
        QCOMPARE(mediaTypeLabel(*mediaType), typeLabels.at(index));
    }

    const QStringList qualityLabels = qualityTierLabels();
    for (int index = 0; index < qualityLabels.size(); ++index) {
        const auto quality = qualityTierAt(index);
        QVERIFY(quality.has_value());
        QCOMPARE(qualityTierIndexFor(*quality), index);
        QCOMPARE(qualityTierLabel(*quality), qualityLabels.at(index));
    }

    // 越界的下标一律不拿去索引枚举表：界面递上来的下标是唯一输入。
    QVERIFY(!mediaTypeAt(-1).has_value());
    QVERIFY(!mediaTypeAt(typeLabels.size()).has_value());
    QVERIFY(!qualityTierAt(-1).has_value());
    QVERIFY(!qualityTierAt(qualityLabels.size()).has_value());
}

void TstEntryList::tierNamesAreThePersistedFormatAndUnknownNamesAreRejected()
{
    // 这几个名字就是 QSettings 里 tier/quality 的值，与 sidecar 里的 mediaType 同一条规则：
    // 存名字不存枚举下标，下标一改顺序已存的偏好不会指错档。
    QCOMPARE(qualityTierName(QualityTier::Original), QStringLiteral("original"));
    QCOMPARE(qualityTierName(QualityTier::BestAvailable), QStringLiteral("best"));
    QCOMPARE(qualityTierName(QualityTier::Resolution2160), QStringLiteral("2160p"));
    QCOMPARE(qualityTierName(QualityTier::Resolution1080), QStringLiteral("1080p"));
    QCOMPARE(qualityTierName(QualityTier::Resolution720), QStringLiteral("720p"));

    for (const QualityTier quality : {QualityTier::Original,
                                      QualityTier::BestAvailable,
                                      QualityTier::Resolution2160,
                                      QualityTier::Resolution1080,
                                      QualityTier::Resolution720}) {
        const auto parsed = qualityTierForName(qualityTierName(quality));
        QVERIFY(parsed.has_value());
        QVERIFY(*parsed == quality);
    }

    // 认不出的名字（存过别的字符串、或压根没存过）一律不猜，调用方留在内置默认上。
    // 「4K」是显示名不是持久化名，也不认。
    QVERIFY(!qualityTierForName(QStringLiteral("4K")).has_value());
    QVERIFY(!qualityTierForName(QStringLiteral("1080")).has_value());
    QVERIFY(!qualityTierForName(QString()).has_value());
    QVERIFY(!mediaTypeForName(QStringLiteral("Video")).has_value());
}

void TstEntryList::restoredQueueShowsProgressAndKeepsUnsafeTasksOutOfRetry()
{
    EntryListModel model;
    const auto a = entry("a", "继续");
    auto b = entry("b", "重新粘贴");
    b.sourceUrl.clear();
    DownloadRequest interrupted{a, BackendId::YtDlp};
    interrupted.options.emplace();
    DownloadRequest blocked{b, BackendId::YtDlp};
    blocked.options.emplace();
    const QList<RoutedEntry> entries{{a, {{BackendId::YtDlp, true}}}, {b}};
    model.sync(entries, {});
    model.restoreTasks({{interrupted, QueueState::Running, 25, 100, {}, true},
                        {blocked, QueueState::Failed, 0, {}, "网络超时。"}});
    model.sync(entries, {ingested(a)}, true, {dedupeKey(a), dedupeKey(b)});
    QCOMPARE(roleAt(model, 0, EntryListModel::WatermarkFreeRole), true);
    QCOMPARE(model.queueCount(), 2);
    QCOMPARE(model.rowCount(), 3);
    QCOMPARE(roleAt(model, 0, EntryListModel::ProgressRole).toDouble(), 0.25);
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole), "paused");
    QCOMPARE(roleAt(model, 1, EntryListModel::FailureReasonRole), "请重新粘贴来源链接。网络超时。");
    QCOMPARE(model.queuePlan("resume").targets.size(), 1);
    QVERIFY(model.queuePlan("retry").targets.isEmpty());
    QCOMPARE(model.queuePlan("remove", dedupeKey(b)).targets.size(), 1);
    model.setCategory(EntryListModel::Category::Queue);
    QCOMPARE(model.queueCount(), 2);
    QCOMPARE(roleAt(model, 1, EntryListModel::ProgressRole).toDouble(), 0.25);
    EntryListModel paused;
    paused.sync({{b}}, {});
    paused.restoreTasks({{blocked, QueueState::Paused}});
    QCOMPARE(roleAt(paused, 0, EntryListModel::DownloadStateRole), "paused");
    QVERIFY(roleAt(paused, 0, EntryListModel::FailureReasonRole).toString().contains("重新粘贴"));
    QVERIFY(paused.queuePlan("resume").targets.isEmpty());
    QCOMPARE(paused.queuePlan("cancel", dedupeKey(b)).targets.size(), 1);
}

// 六个分类（spec 故事 19）。播放列表与频道曾被票 03 撤下（那时 sidecar 里没有合集信息，
// 做出来就是两个永远空的 tab）；票 05 让合集信息进了 sidecar，两个 tab 于是加回来。
void TstEntryList::queueFollowsAllAndCountsOnlyUnfinishedTasks()
{
    QCOMPARE(EntryListModel::categoryLabels(),
             (QStringList{QStringLiteral("全部"),
                          QStringLiteral("下载队列"),
                          QStringLiteral("视频"),
                          QStringLiteral("音频"),
                          QStringLiteral("播放列表"),
                          QStringLiteral("频道"),
                          QStringLiteral("已处理")}));

    QVERIFY(EntryListModel::categoryAt(0) == EntryListModel::Category::All);
    QVERIFY(EntryListModel::categoryAt(1) == EntryListModel::Category::Queue);
    QVERIFY(EntryListModel::categoryAt(2) == EntryListModel::Category::Video);
    QVERIFY(EntryListModel::categoryAt(3) == EntryListModel::Category::Audio);
    QVERIFY(EntryListModel::categoryAt(4) == EntryListModel::Category::Playlist);
    QVERIFY(EntryListModel::categoryAt(5) == EntryListModel::Category::Channel);
    QVERIFY(EntryListModel::categoryAt(6) == EntryListModel::Category::Processed);

    // tab 的下标是唯一输入，越界不能拿它去索引枚举表。
    QVERIFY(!EntryListModel::categoryAt(-1).has_value());
    QVERIFY(!EntryListModel::categoryAt(7).has_value());

    QVERIFY(EntryListModel::categoryAt(EntryListModel::defaultCategoryIndex())
            == EntryListModel::Category::All);

    EntryListModel model;
    model.setSelectionEnabled(false);
    const auto a = entry("a", "A");
    const auto b = entry("b", "B");
    model.sync({{a}, {b}}, {ingested(entry("c", "C"))});
    model.setCategory(EntryListModel::Category::Audio);
    model.markQueuedFor({{a}});
    QCOMPARE(model.rowCount(), 0);
    QCOMPARE(model.queueCount(), 1);
    model.setCategory(EntryListModel::Category::Queue);
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole), "等待中");
    QVERIFY(!model.entryAt(0));
    QCOMPARE(model.entryAt(1)->contentId, "a");
    model.applyFailure({kPlatform, "a", "保存失败"});
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole), "失败");
    QVERIFY(model.queueNeedsAttention());
    model.setCategory(EntryListModel::Category::All);
    QCOMPARE(model.rowCount(), 3);
    QCOMPARE(roleAt(model, 0, EntryListModel::FailureReasonRole), "保存失败");
    model.sync({{b}}, {ingested(a)});
    QCOMPARE(model.queueCount(), 0);
    QVERIFY(!model.queueNeedsAttention());
    model.setCategory(EntryListModel::Category::Queue);
    QCOMPARE(model.rowCount(), 0);
}

void TstEntryList::directQueueTitleOmitsCredentialsAndSignatures()
{
    EntryListModel model;
    const QUrl link("https://user:secret@www.douyin.com/user/example?sign=secret#token");
    auto direct = withTwoRoutes(entry("hash", link.toString()));
    direct.urlOnly = true;
    direct.entry.sourceUrl = link;
    model.sync({direct}, {});
    model.markQueuedFor({{direct.entry}});
    model.setCategory(EntryListModel::Category::Queue);
    const auto title = roleAt(model, 1, EntryListModel::TitleRole).toString();
    QVERIFY(!title.contains("secret"));
    QVERIFY(!title.contains("token"));
    QVERIFY(title.contains("example"));
}

void TstEntryList::taskFailureIsSafeForDisplayAndClipboard()
{
    EntryListModel model;
    const auto item = entry("a", "A");
    model.sync({{item}}, {});
    model.markQueuedFor({{item}});
    for (const auto &detail : QStringList{"Cookie: sid=secret; id=other",
                                        "Authorization: Bearer secret", "api_key=secret",
                                        "https://name:secret@cdn.test/video?sign=secret",
                                        "proxy=socks5://user:secret@host", "token=secret"}) {
        model.applyFailure({kPlatform, "a", "下载失败。网络超时。 " + detail});
        const QString error = roleAt(model, 0, EntryListModel::FailureReasonRole).toString();
        QVERIFY(error.contains("网络超时"));
        QVERIFY(!error.contains("secret"));
        QVERIFY(!error.contains("other"));
    }
}

void TstEntryList::taskFailureKeepsLoginGuidance()
{
    EntryListModel model;
    const auto item = entry("a", "A");
    model.sync({{item}}, {});
    model.markQueuedFor({{item}});
    for (const auto &text : QStringList{
             "dtk 服务不认这个 API key。到设置里核对 key 再试一次。",
             "这个 API key 权限不够。到 dtk 控制台给它补上权限。",
             "抖音登录信息缺失或已过期。请到设置里的抖音页面点「登录 / 刷新 cookie」后重试。"}) {
        model.applyFailure({kPlatform, "a", text});
        QCOMPARE(roleAt(model, 0, EntryListModel::FailureReasonRole).toString(), text);
    }
}

void TstEntryList::taskDetailsExcludeSessionAndSignedMedia()
{
    auto item = entry("video", "A");
    auto details = [&] {
        EntryListModel model;
        model.sync({{item}}, {});
        DownloadRequest task{item, BackendId::YtDlp};
        task.options.emplace();
        model.markQueuedFor({task});
        return roleAt(model, 0, EntryListModel::TaskDetailsRole).toMap();
    };
    for (const auto &source : QStringList{"https://name:secret@host.test/watch",
                                         "https://cdn.test/clip.mp4?sign=secret",
                                         "https://example.test/watch#token=secret",
                                         "https://example.test/token/secret/watch",
                                         "https://example.test/watch?X-Amz-Signature=secret"}) {
        item.sourceUrl = QUrl(source);
        QVERIFY(details().value("source").toString().isEmpty());
    }
    item.sourceUrl = QUrl("https://x.com/example/status/1234");
    QCOMPARE(details().value("source").toString(), item.sourceUrl.toString());
    item.web.emplace();
    item.web->url = QUrl("https://cdn.test/secret/stream.m3u8");
    item.web->page = QUrl("https://example.test/watch?session=secret");
    item.web->cookie = "sid=secret";
    item.sourceUrl = QUrl("https://example.test/watch");
    item.requestedSubtitles = {"en", "Cookie: sid=secret"};
    QCOMPARE(details().value("source").toString(), "https://example.test/watch");
    for (const QVariant &value : details())
        QVERIFY(!value.toString().contains("secret"));
    item.web->discovered = false;
    QVERIFY(details().value("source").toString().isEmpty());
}

void TstEntryList::discoveredTaskCopiesPublicPageIdentifierOnly()
{
    auto item = entry("video", "A");
    item.web.emplace();
    item.web->url = QUrl("https://cdn.test/secret.mp4");
    auto sourceFor = [&](const QString &source) {
        item.web->page = QUrl(source);
        item.sourceUrl = item.web->page.adjusted(QUrl::RemoveQuery | QUrl::RemoveFragment);
        EntryListModel model;
        model.sync({{item}}, {});
        DownloadRequest task{item};
        task.options.emplace();
        model.markQueuedFor({task});
        return roleAt(model, 0, EntryListModel::TaskDetailsRole).toMap().value("source").toString();
    };
    QCOMPARE(sourceFor("https://example.test/watch?v=abc"), "https://example.test/watch?v=abc");
    QVERIFY(sourceFor("https://cdn.test/secure/1799999999/0123456789abcdef0123456789abcdef/watch").isEmpty());
}

void TstEntryList::taskDetailsAndRetryFollowAcceptedRequestAcrossViews()
{
    EntryListModel model;
    const auto item = entry("video", "A");
    DownloadRequest accepted{item, BackendId::YtDlp};
    accepted.entry.requestedSubtitles = {"zh-CN", "en"};
    accepted.entry.pinTierFormats = true;
    accepted.options = TaskOptions{{MediaType::Video, QualityTier::Resolution720},
                                   {ContainerFormat::Mp4, VideoCodec::H264}, true,
                                   QDateTime(QDate(2026, 12, 17), QTime(10, 20)), 2};
    model.sync({withTwoRoutes(item)}, {});
    model.markQueuedFor({accepted});
    QVERIFY(!model.retryRequestAt(0));
    QVERIFY(!roleAt(model, 0, EntryListModel::DetailsExpandedRole).toBool());
    model.toggleTaskDetails(0);
    model.applyFailure({kPlatform, "video", "下载失败"});
    model.sync({withTwoRoutes(item)}, {});
    model.setCategory(EntryListModel::Category::Queue);
    QVERIFY(roleAt(model, 1, EntryListModel::DetailsExpandedRole).toBool());
    const auto details = roleAt(model, 1, EntryListModel::TaskDetailsRole).toMap();
    QCOMPARE(details.value("source").toString(), item.sourceUrl.toString());
    QCOMPARE(details.value("created").toString(), "2026-12-17 10:20:00");
    QCOMPARE(details.value("retries").toInt(), 2);
    for (const auto &text : QStringList{"视频", "720p", "MP4", "H.264", "zh-CN", "en", "嵌入"})
        QVERIFY2(details.value("parameters").toString().contains(text), qPrintable(text));
    const auto retry = model.retryRequestAt(1);
    QVERIFY(retry && retry->options);
    QCOMPARE(retry->backend, BackendId::YtDlp);
    QCOMPARE(retry->options->tier.quality, QualityTier::Resolution720);
    QCOMPARE(retry->entry.requestedSubtitles, accepted.entry.requestedSubtitles);
    QVERIFY(retry->entry.pinTierFormats);
    model.setBackendChoice(1, 0);
    QCOMPARE(model.retryRequestAt(1)->backend, BackendId::DouyinDownloader);
}

// v0.6 票 04：任务详情显示预计保存路径——相对库根的目录段 + 模板主名（扩展名入库时才定，
// 不预猜）。按作者规则时落在作者子目录。
void TstEntryList::taskDetailsShowPredictedSavePath()
{
    EntryListModel model;
    model.setNamingContext(defaultNamingPattern(), DirectoryRule::Author);
    auto item = entry("video", "A");
    item.author = QStringLiteral("Rick Astley");
    model.sync({{item}}, {});
    DownloadRequest task{item, BackendId::YtDlp};
    task.options.emplace();
    model.markQueuedFor({task});
    const auto details = roleAt(model, 0, EntryListModel::TaskDetailsRole).toMap();
    QCOMPARE(details.value("savePath").toString(),
             QDir::toNativeSeparators(QStringLiteral("Rick Astley/[youtube] Rick Astley - A [video]")));
}

// 预计路径随命名上下文（模板 + 目录规则）变：不分目录时只有主名，换模板与规则跟着换。
void TstEntryList::taskDetailsSavePathFollowsNamingContext()
{
    EntryListModel model;
    auto item = entry("video", "A");
    item.author = QStringLiteral("Rick Astley");
    model.sync({{item}}, {});
    DownloadRequest task{item, BackendId::YtDlp};
    task.options.emplace();
    model.markQueuedFor({task});
    const auto savePath = [&] {
        return roleAt(model, 0, EntryListModel::TaskDetailsRole).toMap().value("savePath").toString();
    };
    // 默认不分目录：相对路径就是主名。
    QCOMPARE(savePath(), QStringLiteral("[youtube] Rick Astley - A [video]"));
    model.setNamingContext(QStringLiteral("{title}"), DirectoryRule::None);
    QCOMPARE(savePath(), QStringLiteral("A"));
    model.setNamingContext(QStringLiteral("{title}"), DirectoryRule::Author);
    QCOMPARE(savePath(), QDir::toNativeSeparators(QStringLiteral("Rick Astley/A")));
}

// 直投载体行无法预知产出：预计路径为空，界面据此显示「入库时确定」，不虚报。
void TstEntryList::directTaskSavePathIsNotPredicted()
{
    EntryListModel model;
    model.setNamingContext(defaultNamingPattern(), DirectoryRule::Author);
    auto direct = withTwoRoutes(entry("hash", "A"));
    direct.urlOnly = true;
    model.sync({direct}, {});
    DownloadRequest task{direct.entry};
    task.options.emplace();
    model.markQueuedFor({task});
    const auto details = roleAt(model, 0, EntryListModel::TaskDetailsRole).toMap();
    QVERIFY(details.value("savePath").toString().isEmpty());
}

void TstEntryList::changingLibraryDoesNotFinishTaskWhenAnOlderVersionExists()
{
    EntryListModel model;
    const auto item = entry("video", "A");
    DownloadRequest accepted{item, BackendId::YtDlp};
    accepted.options.emplace();
    model.sync({{item}}, {});
    model.markQueuedFor({accepted});
    model.applyProgress(halfWay("video"));
    model.sync({{item}}, {ingested(item)}, true, {dedupeKey(item)});
    QCOMPARE(model.queueCount(), 1);
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(roleAt(model, 0, EntryListModel::ProgressRole), 0.5);
    model.applyFailure({kPlatform, "video", "网络超时"});
    model.sync({{item}}, {ingested(item)}, true, model.failedTaskKeys());
    QVERIFY(model.retryRequestAt(0));
    model.markQueuedFor({*model.retryRequestAt(0)});
    model.sync({}, {versionInLibrary(item, 2), ingested(item)}, true, model.failedTaskKeys());
    QCOMPARE(model.queueCount(), 0);
    QCOMPARE(model.rowCount(), 2);
}

void TstEntryList::failedTaskStaysInMainQueueUntilRetryOrIngest()
{
    EntryListModel model;
    model.setSelectionEnabled(false);
    const auto a = entry("a", "A");
    model.sync({withTwoRoutes(a)}, {});
    model.markQueuedFor({{a}});
    model.applyFailure({kPlatform, "a", "入库失败"});
    model.sync({}, {});
    QCOMPARE(model.queueCount(), 1);
    model.setBackendChoice(0, 1);
    QVERIFY(model.queueNeedsAttention());
    model.setCategory(EntryListModel::Category::Queue);
    QCOMPARE(roleAt(model, 1, EntryListModel::FailureReasonRole), "入库失败");
    model.markQueuedFor({{a, BackendId::YtDlp}});
    QVERIFY(!model.queueNeedsAttention());
    QCOMPARE(model.queueCount(), 1);
    model.sync({}, {ingested(a)});
    QCOMPARE(model.rowCount(), 0);
}

void TstEntryList::cancellingQueuedOverrideDiscardsPreviousProgress()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    YtDlpAdapter yt(QStringLiteral(OCTOGRAB_FAKEYTDLP_DIR "/fakeytdlp.exe"), {}, temp.path());
    FakeBackendAdapter dtk(BackendId::Dtk, "www.youtube.com", temp.path());
    dtk.holdDownload(true);
    ApplicationService service{MediaLibrary{temp.filePath("library")}};
    service.addAdapter(&yt);
    service.addAdapter(&dtk);
    service.setMaxConcurrentDownloads(1);
    qputenv("OCTOGRAB_FAKEYTDLP_MODE", "fail-after-progress");
    QSignalSpy failed(&service, &ApplicationService::downloadFailed);
    const auto a = entry("a", "A");
    auto requests = service.downloadBatch({{a, BackendId::YtDlp}}, {});
    QVERIFY(failed.wait(5000));
    qunsetenv("OCTOGRAB_FAKEYTDLP_MODE");
    QVERIFY(service.download(entry("b", "B"), {}, BackendId::Dtk));
    requests.first().backend = BackendId::Dtk;
    QCOMPARE(service.downloadBatch(requests, {}).size(), 1);
    QDirIterator files(temp.path(), {"a.mp4.part"}, QDir::Files, QDirIterator::Subdirectories);
    QVERIFY(files.hasNext());
    const QString part = files.next();
    QVERIFY(service.discardableBytes(a) > 0);
    QVERIFY(service.cancelDownload(kPlatform, "a"));
    QVERIFY(!QFileInfo::exists(part));
    QVERIFY(dtk.cancelCalls().isEmpty());
}

void TstEntryList::mixedQueueChecksTargetsAgainAfterConfirmation()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    FakeBackendAdapter yt(BackendId::YtDlp, "www.youtube.com", temp.path());
    FakeBackendAdapter dtk(BackendId::Dtk, "www.youtube.com", temp.path());
    yt.scriptPauseSupport(true);
    yt.holdDownload(true);
    dtk.holdDownload(true);
    ApplicationService service{MediaLibrary{temp.filePath("library")}};
    service.addAdapter(&yt);
    service.addAdapter(&dtk);
    service.setMaxConcurrentDownloads(2);
    EntryListModel model;
    connectQueueModel(service, model);
    QueueActions actions(model, service);
    QSignalSpy summary(&actions, &QueueActions::reported);
    const auto a = entry("a", "A");
    const auto b = entry("b", "B");
    const auto c = entry("c", "C");
    model.sync({{a}, {b}, {c}}, {});
    model.setCategory(EntryListModel::Category::Queue);
    QCOMPARE(service.downloadBatch({{a, BackendId::YtDlp}, {b, BackendId::Dtk}, {c, BackendId::YtDlp}},
                                   {MediaType::Video, QualityTier::Resolution720}).size(), 3);
    actions.request("pause", {});
    QCOMPARE(yt.startedDownloads(), 1);
    QCOMPARE(model.queueCounts().value("resume").toInt(), 2);
    QVERIFY(summary.last().first().toString().contains("已处理 2 项，跳过 1 项（后端不支持"));
    actions.request("resume", {});
    QCOMPARE(yt.startedDownloads(), 2);
    QCOMPARE(yt.lastRequestedTier()->quality, QualityTier::Resolution720);
    model.setAllVisibleSelected(true);
    actions.request("cancel", {});
    // 等待确认期间并发上限调大，等待任务已开始写文件。
    service.setMaxConcurrentDownloads(3);
    actions.confirm(true);
    QCOMPARE(service.activeDownloads().size(), 3);
    QCOMPARE(yt.cancelCalls().size(), 1);
    yt.scriptDownloadFailure("模拟失败");
    emit yt.downloadFailed({kPlatform, "a", "模拟失败"});
    model.setAllVisibleSelected(false);
    actions.request("retry", {});
    QCOMPARE(yt.lastRequestedTier()->quality, QualityTier::Resolution720);
    QCOMPARE(yt.startedDownloads(), 4);
    QCOMPARE(model.failedTaskKeys().size(), 1);
    actions.request("remove", dedupeKey(a));
    actions.confirm(true);
    QVERIFY(model.failedTaskKeys().isEmpty());
    QCOMPARE(model.queueCount(), 2);
}

void TstEntryList::cancelConfirmationProtectsTheTasksAndTheirFiles()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    YtDlpAdapter adapter(QStringLiteral(OCTOGRAB_FAKEYTDLP_DIR "/fakeytdlp.exe"), {}, temp.path());
    qputenv("OCTOGRAB_FAKEYTDLP_MODE", "hang");
    ApplicationService service{MediaLibrary{temp.filePath("library")}};
    service.setMaxConcurrentDownloads(1);
    service.addAdapter(&adapter);
    EntryListModel model;
    connectQueueModel(service, model);
    QueueActions actions(model, service);
    QSignalSpy confirmation(&actions, &QueueActions::confirmationRequested);
    QSignalSpy started(&service, &ApplicationService::downloadStarted);
    QSignalSpy progress(&service, &ApplicationService::downloadProgressed);
    const auto a = entry("abcdefghijk", "A");
    const auto b = entry("bcdefghijkl", "B");
    model.sync({{a}, {b}}, {});
    model.setCategory(EntryListModel::Category::Queue);
    QCOMPARE(service.downloadBatch({{a}, {b}}, {}).size(), 2);
    QVERIFY(progress.wait(5000));
    model.setAllVisibleSelected(true);
    QDirIterator files(temp.path(), {"abcdefghijk.mp4.part"}, QDir::Files, QDirIterator::Subdirectories);
    QVERIFY(files.hasNext());
    const auto part = files.next();
    const auto bytes = QFileInfo(part).size();
    QVERIFY(bytes > 0);
    actions.request("cancel", {});
    QCOMPARE(confirmation.size(), 1);
    QVERIFY(confirmation.first().last().toString().contains(formatBytes(bytes)));
    actions.confirm(false);
    QCOMPARE(service.activeDownloads().size(), 2);
    QCOMPARE(QFileInfo(part).size(), bytes);
    QCOMPARE(model.selectedCount(), 2);
    actions.request("cancel", {});
    actions.confirm(true);
    QCOMPARE(started.size(), 1);
    QCOMPARE(model.queueCount(), 0);
    QVERIFY(service.activeDownloads().isEmpty());
    QTRY_VERIFY(!QFileInfo::exists(part));
    qunsetenv("OCTOGRAB_FAKEYTDLP_MODE");
}

void TstEntryList::queueActionsCountApplicableTasksAndExplainSkips()
{
    EntryListModel model;
    model.setSelectionEnabled(false);
    model.setPauseCapableBackends({BackendId::YtDlp});
    const auto a = entry("a", "A");
    const auto b = entry("b", "B");
    const auto c = entry("c", "C");
    const auto d = entry("d", "D");
    model.sync({{a}, {b}, {c}, {d}}, {});
    model.markQueuedFor({{a}, {b}, {c}, {d}});
    model.applyStarted(kPlatform, "a", {BackendId::YtDlp});
    model.applyStarted(kPlatform, "b", {BackendId::Dtk});
    model.applyFailure({kPlatform, "c", "失败"});
    model.setCategory(EntryListModel::Category::Queue);
    QCOMPARE(model.queueCounts().value("pause").toInt(), 2);
    QCOMPARE(model.queueCounts().value("retry").toInt(), 1);
    model.setAllVisibleSelected(true);
    auto plan = model.queuePlan("cancel");
    QCOMPARE(plan.targets.size(), 2);
    // 先操作未派发的任务，避免取消在途任务腾出名额时抢跑。
    QCOMPARE(plan.targets.first().request.entry.contentId, "d");
    QCOMPARE(plan.skipped.size(), 2);
    QVERIFY(plan.skipped.keys().join(" ").contains("后端"));
    model.selectQueueRow(1, false, false);
    QCOMPARE(model.queuePlan("pause").targets.size(), 1);
    QCOMPARE(model.queuePlan("remove").targets.first().request.entry.contentId, "c");
    model.removeFailedTasks({dedupeKey(c), dedupeKey(a)});
    QCOMPARE(model.queueCount(), 3);
    QVERIFY(!model.queueNeedsAttention());
    model.setWaitingOrder({dedupeKey(d)});
    QCOMPARE(model.queuePlan("cancel").targets.size(), 1);
}

void TstEntryList::queueSelectionOnlyIncludesVisibleTasks()
{
    EntryListModel model;
    model.setSelectionEnabled(false);
    const auto a = entry("a", "A");
    const auto b = entry("b", "B");
    const auto c = entry("c", "C");
    model.sync({{a}, {b}, {c}}, {});
    model.markQueuedFor({{a}, {b}, {c}});
    model.applyPaused(kPlatform, "c");
    model.setCategory(EntryListModel::Category::Queue);
    QCOMPARE(model.selectedCount(), 0);
    QCOMPARE(model.rowCount(), 5);
    model.selectQueueRow(1, true, false);
    model.selectQueueRow(4, true, true);
    QCOMPARE(model.selectedCount(), 3);
    model.toggleGroup(0);
    QCOMPARE(model.selectedCount(), 1);
    model.setAllVisibleSelected(true);
    QCOMPARE(model.selectedCount(), 1);
    model.toggleGroup(0);
    model.setAllVisibleSelected(true);
    model.setSearchText("B");
    QCOMPARE(model.selectedCount(), 1);
    model.setSearchText({});
    QCOMPARE(model.selectedCount(), 1);
    model.setQueueFilter(3);
    QCOMPARE(model.selectedCount(), 0);
    model.setAllVisibleSelected(true);
    QCOMPARE(model.selectedCount(), 1);
    model.setCategory(EntryListModel::Category::All);
    QCOMPARE(model.selectedCount(), 0);
    model.applyCancelled(kPlatform, "a");
    QCOMPARE(model.queueCount(), 2);
}

void TstEntryList::queueSectionsFollowStateAcrossCollapseSearchAndSort()
{
    EntryListModel model;
    model.setSelectionEnabled(false);
    const auto a = entry("a", "Zulu");
    const auto b = entry("b", "Alpha");
    const auto c = entry("c", "Beta");
    model.sync({{a}, {b}, {c}}, {});
    model.markQueuedFor({{a}, {b}, {c}});
    model.setCategory(EntryListModel::Category::Queue);
    model.setSortOrder(EntryListModel::SortOrder::Title);
    QCOMPARE(model.entryAt(1)->title, "Zulu");
    model.toggleGroup(0);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::SectionCountRole), 3);
    model.applyProgress(halfWay("a"));
    QCOMPARE(model.rowCount(), 3);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole), "进行中");
    QCOMPARE(roleAt(model, 1, EntryListModel::RemainingTextRole), "0:01");
    model.applyPaused(kPlatform, "a");
    QCOMPARE(roleAt(model, 1, EntryListModel::TitleRole), "已暂停");
    QVERIFY(roleAt(model, 2, EntryListModel::RemainingTextRole).toString().isEmpty());
    model.applyConversionQueued(kPlatform, "b");
    model.applyConversionProgress(kPlatform, "b", 34);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole), "进行中");
    QCOMPARE(roleAt(model, 1, EntryListModel::ProgressRole), 0.34);
    model.setQueueFilter(3);
    QCOMPARE(model.rowCount(), 2);
    model.setSearchText("Beta");
    QCOMPARE(model.rowCount(), 0);
    QCOMPARE(model.queueCount(), 3);
    model.setSearchText({});
    model.applyResumed(kPlatform, "a");
    QCOMPARE(model.rowCount(), 0);
    model.setQueueFilter(0);
    model.toggleGroup(2);
    QCOMPARE(model.entryAt(3)->title, "Beta");
    QCOMPARE(model.entryAt(4)->title, "Zulu"); // 恢复后在等待队尾
    model.applyProgress({kPlatform, "a"});
    QVERIFY(roleAt(model, 1, EntryListModel::RemainingTextRole).toString().isEmpty());
    model.applyCancelled(kPlatform, "a");
    QCOMPARE(model.queueCount(), 2);
    QCOMPARE(model.rowCount(), 4);
}

void TstEntryList::dispatchedTaskShowsSourceAndRequestedFormatBeforeFirstProgress()
{
    EntryListModel model;
    const auto a = entry("a", "A");
    auto b = audio("b", "B");
    b.resolutionHeight = 1080;
    b.sizeBytes = 1048576;
    b.requestedAudioFormat = AudioFormat::Mp3;
    model.sync({withTwoRoutes(a), {b}}, {});
    model.markQueuedFor({{a}, {b}}, {ContainerFormat::Mp4});
    model.setCategory(EntryListModel::Category::Queue);
    model.applyStarted(kPlatform, "a", {BackendId::YtDlp, true});
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole), "进行中");
    QCOMPARE(roleAt(model, 1, EntryListModel::PlatformRole), "youtube");
    QCOMPARE(roleAt(model, 1, EntryListModel::FormatTextRole), "MP4");
    QCOMPARE(roleAt(model, 1, EntryListModel::ProgressRole), -1.0);
    QCOMPARE(roleAt(model, 1, EntryListModel::BackendNameRole), "yt-dlp");
    QCOMPARE(roleAt(model, 3, EntryListModel::FormatTextRole), "MP3");
    QVERIFY(roleAt(model, 3, EntryListModel::ResolutionTextRole).toString().isEmpty());
    QVERIFY(roleAt(model, 3, EntryListModel::SizeTextRole).toString().isEmpty());
    model.applyConversionQueued(kPlatform, "a");
    QCOMPARE(roleAt(model, 1, EntryListModel::BackendNameRole), "yt-dlp");
    model.applyConversionProgress(kPlatform, "a", 21);
    QCOMPARE(roleAt(model, 1, EntryListModel::BackendNameRole), "yt-dlp");
}

void TstEntryList::videoAndAudioCategoriesSplitTheList()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("v1"), QStringLiteral("一条视频")),
                audio(QStringLiteral("a1"), QStringLiteral("一条音频"))},
               {});
    QCOMPARE(model.rowCount(), 2);

    model.setCategory(EntryListModel::Category::Video);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(),
             QStringLiteral("一条视频"));

    model.setCategory(EntryListModel::Category::Audio);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(),
             QStringLiteral("一条音频"));

    model.setCategory(EntryListModel::Category::All);
    QCOMPARE(model.rowCount(), 2);
}

// 已处理 = 该内容已在媒体库里（GLOSSARY.md）。解析出来还没下载的不算。
void TstEntryList::processedCategoryShowsOnlyLibraryRows()
{
    EntryListModel model;
    const auto inLibrary = entry(QStringLiteral("abc"), QStringLiteral("已入库"));
    const auto pending = entry(QStringLiteral("def"), QStringLiteral("还没下"));
    model.sync({pending}, {ingested(inLibrary)});
    QCOMPARE(model.rowCount(), 2);

    model.setCategory(EntryListModel::Category::Processed);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(), inLibrary.title);
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateLibrary);
}

void TstEntryList::searchMatchesTitleAndAuthorIgnoringCase()
{
    EntryListModel model;
    auto rick = entry(QStringLiteral("abc"), QStringLiteral("Never Gonna Give You Up"));
    rick.author = QStringLiteral("Rick Astley");
    auto zoo = entry(QStringLiteral("def"), QStringLiteral("Me at the zoo"));
    zoo.author = QStringLiteral("jawed");
    model.sync({rick, zoo}, {});

    model.setSearchText(QStringLiteral("rick"));
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(), rick.title);

    model.setSearchText(QStringLiteral("NEVER"));
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(), rick.title);

    model.setSearchText(QStringLiteral("zoo"));
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(), zoo.title);

    model.setSearchText(QStringLiteral("查不到"));
    QCOMPARE(model.rowCount(), 0);

    // 清空搜索就全回来：搜索框里的退格要能一路退到完整列表。
    model.setSearchText(QString());
    QCOMPARE(model.rowCount(), 2);
}

// 分类与搜索是叠加的，不是二选一。
void TstEntryList::searchNarrowsWithinTheCurrentCategory()
{
    EntryListModel model;
    auto video = entry(QStringLiteral("v1"), QStringLiteral("同名词"));
    video.author = QStringLiteral("甲");
    auto sound = audio(QStringLiteral("a1"), QStringLiteral("同名词"));
    sound.author = QStringLiteral("乙");
    model.sync({video, sound}, {});

    model.setSearchText(QStringLiteral("同名词"));
    QCOMPARE(model.rowCount(), 2);

    model.setCategory(EntryListModel::Category::Audio);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::AuthorRole).toString(), QStringLiteral("乙"));
}

// 条件先设好、条目后到：启动时先恢复上次的 tab 与搜索词、再扫库，就是这个顺序。
void TstEntryList::filterAppliesToRowsSyncedLater()
{
    EntryListModel model;
    model.setSearchText(QStringLiteral("第二条"));

    model.sync({entry(QStringLiteral("a"), QStringLiteral("第一条")),
                entry(QStringLiteral("b"), QStringLiteral("第二条"))},
               {});

    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(),
             QStringLiteral("第二条"));
}

// 行被过滤掉时进度事件还在来：状态要记着（放开过滤时得是对的），
// 而且不能为看不见的行发 dataChanged——那个行号在界面上不存在。
void TstEntryList::hiddenRowStillRecordsProgress()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("keep"), QStringLiteral("留下的")),
                audio(QStringLiteral("hidden"), QStringLiteral("藏起来的"))},
               {});
    model.setCategory(EntryListModel::Category::Video);
    QCOMPARE(model.rowCount(), 1);

    const QSignalSpy changed{&model, &QAbstractItemModel::dataChanged};
    model.applyProgress(
        DownloadProgress{kPlatform, QStringLiteral("hidden"), 8, qint64{16}, 1024.0, 1});
    QCOMPARE(changed.size(), 0);

    model.setCategory(EntryListModel::Category::All);
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(roleAt(model, 1, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateDownloading);
    QCOMPARE(roleAt(model, 1, EntryListModel::ProgressRole).toReal(), 0.5);
}

// 删除之后服务层发 libraryChanged、模型重新同步：库条目没了就得从列表里下去。
void TstEntryList::deletedLibraryEntryDisappearsOnNextSync()
{
    EntryListModel model;
    const auto inLibrary = entry(QStringLiteral("abc"), QStringLiteral("已入库"));
    model.sync({}, {ingested(inLibrary)});
    QCOMPARE(model.rowCount(), 1);

    model.sync({}, {});
    QCOMPARE(model.rowCount(), 0);
}

// 票面验收「百条规模下即时响应」：500 条上过滤与搜索的结果要是对的，
// QBENCHMARK 顺便把实测耗时打进 ctest 输出里。
void TstEntryList::filterAndSearchStayCorrectAtLibraryScale()
{
    EntryListModel model;
    QList<MediaEntry> library;
    for (int index = 0; index < 500; ++index) {
        auto item = entry(QStringLiteral("id%1").arg(index),
                          QStringLiteral("标题 %1").arg(index));
        item.author = QStringLiteral("作者 %1").arg(index % 7);
        if (index % 3 == 0)
            item.mediaType = MediaType::Audio;
        library.append(ingested(item));
    }
    model.sync({}, library);
    QCOMPARE(model.rowCount(), 500);

    QBENCHMARK {
        model.setSearchText(QStringLiteral("标题 25"));
        model.setCategory(EntryListModel::Category::Audio);
        model.setCategory(EntryListModel::Category::All);
        model.setSearchText(QString());
    }

    // 500 条里 i%3==0 的有 167 条。
    model.setCategory(EntryListModel::Category::Audio);
    QCOMPARE(model.rowCount(), 167);
    // 「标题 25」命中 标题 25 与 标题 250–259，共 11 条。
    model.setCategory(EntryListModel::Category::All);
    model.setSearchText(QStringLiteral("标题 25"));
    QCOMPARE(model.rowCount(), 11);
    // 作者 3 = i%7==3，共 71 条。
    model.setSearchText(QStringLiteral("作者 3"));
    QCOMPARE(model.rowCount(), 71);
}

// 还没入库时，出处那一格显示的是「照当前选择将会由谁完成」——路由表选定的默认后端。
// 它不是既成事实，所以那一格可以点：候选列表与当前下标一起给界面画下拉。
void TstEntryList::pendingRowPromisesTheRoutedBackend()
{
    EntryListModel model;
    model.sync({withTwoRoutes(entry(QStringLiteral("abc"), QStringLiteral("抖音作品")))}, {});

    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::statePending);
    QCOMPARE(roleAt(model, 0, EntryListModel::BackendNameRole).toString(),
             QStringLiteral("douyin-downloader"));
    QCOMPARE(roleAt(model, 0, EntryListModel::WatermarkFreeRole).toBool(), true);
    QCOMPARE(roleAt(model, 0, EntryListModel::BackendChoicesRole).toStringList(),
             (QStringList{QStringLiteral("douyin-downloader"), QStringLiteral("yt-dlp")}));
    QCOMPARE(roleAt(model, 0, EntryListModel::BackendChoiceIndexRole).toInt(), 0);
    QVERIFY(roleAt(model, 0, EntryListModel::FailureReasonRole).toString().isEmpty());

    // 下载要的是后端本身而不是显示名：界面递行号，会话层从这里取 id。
    QVERIFY(model.backendChoiceAt(0) == BackendId::DouyinDownloader);
}

// 覆盖：换选之后那一格的承诺跟着换（后端名与水印标记一起），下载也照换过的那个走。
void TstEntryList::switchingTheBackendSwitchesWhatTheRowPromises()
{
    EntryListModel model;
    model.sync({withTwoRoutes(entry(QStringLiteral("abc"), QStringLiteral("抖音作品")))}, {});

    const QSignalSpy changed{&model, &QAbstractItemModel::dataChanged};
    model.setBackendChoice(0, 1);

    QCOMPARE(changed.size(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::BackendNameRole).toString(),
             QStringLiteral("yt-dlp"));
    QCOMPARE(roleAt(model, 0, EntryListModel::WatermarkFreeRole).toBool(), false);
    QCOMPARE(roleAt(model, 0, EntryListModel::BackendChoiceIndexRole).toInt(), 1);
    QVERIFY(model.backendChoiceAt(0) == BackendId::YtDlp);
}

// 下标是界面递回来的唯一输入，越界不能拿它去索引候选列表。
void TstEntryList::backendChoiceOutOfRangeIsIgnored()
{
    EntryListModel model;
    model.sync({withTwoRoutes(entry(QStringLiteral("abc"), QStringLiteral("抖音作品")))}, {});

    const QSignalSpy changed{&model, &QAbstractItemModel::dataChanged};
    model.setBackendChoice(0, 2);
    model.setBackendChoice(0, -1);
    model.setBackendChoice(5, 1);
    // 选回原来那一个不算改动，不该白发一次通知。
    model.setBackendChoice(0, 0);

    QCOMPARE(changed.size(), 0);
    QCOMPARE(roleAt(model, 0, EntryListModel::BackendChoiceIndexRole).toInt(), 0);
}

// 只有一个后端接这条链接时没有可选的：候选列表为空，界面就不出下拉。
// 名字照样显示——用户仍然该知道这一条会由谁完成。
void TstEntryList::singleCandidateShowsTheBadgeWithoutAChoice()
{
    EntryListModel model;
    model.sync({withOneRoute(entry(QStringLiteral("abc"), QStringLiteral("标题")))}, {});

    QCOMPARE(roleAt(model, 0, EntryListModel::BackendNameRole).toString(),
             QStringLiteral("yt-dlp"));
    QVERIFY(roleAt(model, 0, EntryListModel::BackendChoicesRole).toStringList().isEmpty());
    QVERIFY(model.backendChoiceAt(0) == BackendId::YtDlp);
}

// 入库之后出处是既成事实：显示实际完成的那个后端，且不再给候选。
void TstEntryList::libraryRowReportsTheFactAndOffersNoChoice()
{
    EntryListModel model;
    const auto candidate = entry(QStringLiteral("abc"), QStringLiteral("抖音作品"));
    // 解析时给的是两条候选，入库之后库那一份盖上来：routes 清空，出处从条目里读。
    model.sync({withTwoRoutes(candidate)}, {ingested(candidate)});

    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateLibrary);
    QCOMPARE(roleAt(model, 0, EntryListModel::BackendNameRole).toString(),
             QStringLiteral("yt-dlp"));
    QCOMPARE(roleAt(model, 0, EntryListModel::WatermarkFreeRole).toBool(), true);
    QVERIFY(roleAt(model, 0, EntryListModel::BackendChoicesRole).toStringList().isEmpty());
    QVERIFY(!model.backendChoiceAt(0).has_value());
}

// 覆盖记的是候选里的下标，而改路由默认表会把候选重排：选择要跟着后端走，不能跟着下标走，
// 否则一次改表会静默把用户选的后端换成另一个。
void TstEntryList::routeReorderKeepsTheUsersChoice()
{
    EntryListModel model;
    const auto candidate = entry(QStringLiteral("abc"), QStringLiteral("抖音作品"));
    model.sync({withTwoRoutes(candidate)}, {});
    model.setBackendChoice(0, 1);
    QVERIFY(model.backendChoiceAt(0) == BackendId::YtDlp);

    // 同一个键再同步一次，候选顺序反过来（路由表把通用后端排到了前面）。
    model.sync({RoutedEntry{candidate,
                            {Provenance{BackendId::YtDlp, false},
                             Provenance{BackendId::DouyinDownloader, true}}}},
               {});

    QCOMPARE(roleAt(model, 0, EntryListModel::BackendChoiceIndexRole).toInt(), 0);
    QCOMPARE(roleAt(model, 0, EntryListModel::BackendNameRole).toString(),
             QStringLiteral("yt-dlp"));
    QVERIFY(model.backendChoiceAt(0) == BackendId::YtDlp);
}

// 反过来：用户选的那个后端从候选里消失了（比如它的适配器没注册），回到路由默认，
// 出处那一格不许显示成空白。
void TstEntryList::shrunkRouteListFallsBackToTheDefaultWhenTheChoiceIsGone()
{
    EntryListModel model;
    const auto candidate = entry(QStringLiteral("abc"), QStringLiteral("抖音作品"));
    model.sync({withTwoRoutes(candidate)}, {});
    model.setBackendChoice(0, 1);

    model.sync({withOneRoute(candidate)}, {});

    QCOMPARE(roleAt(model, 0, EntryListModel::BackendChoiceIndexRole).toInt(), 0);
    QCOMPARE(roleAt(model, 0, EntryListModel::BackendNameRole).toString(),
             QStringLiteral("yt-dlp"));
}

// 回退穷尽之后的失败是一态，不是「停在下载中」（票 02 留下的那个坑）。
// 原因留在行上，用户能就地看懂并再试一次（ui.md 反馈三级：内联）。
void TstEntryList::failurePutsTheRowInAFailedStateWithAReason()
{
    EntryListModel model;
    model.sync({withTwoRoutes(entry(QStringLiteral("abc"), QStringLiteral("抖音作品")))}, {});
    model.applyProgress(halfWay(QStringLiteral("abc")));

    const QSignalSpy changed{&model, &QAbstractItemModel::dataChanged};
    model.applyFailure(DownloadFailure{kPlatform,
                                       QStringLiteral("abc"),
                                       QStringLiteral("抖音的风控挡住了这次下载。改用 yt-dlp。")});

    QCOMPARE(changed.size(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateFailed);
    QCOMPARE(roleAt(model, 0, EntryListModel::FailureReasonRole).toString(),
             QStringLiteral("抖音的风控挡住了这次下载。改用 yt-dlp。"));
    // 进度 overlay 与速度文字都得收掉：它们说的是一个已经不存在的下载。
    QCOMPARE(roleAt(model, 0, EntryListModel::ProgressRole).toReal(), -1.0);
    QVERIFY(roleAt(model, 0, EntryListModel::SpeedTextRole).toString().isEmpty());
    // 行还在：失败了条目不该从列表里消失，否则原因没地方显示。
    QCOMPARE(model.rowCount(), 1);
}

// 回退成功之后再迟到的失败不该把一条好端端的库条目标红。
void TstEntryList::failureOnALibraryRowIsIgnored()
{
    EntryListModel model;
    const auto candidate = entry(QStringLiteral("abc"), QStringLiteral("标题"));
    model.sync({}, {ingested(candidate)});

    model.applyFailure(DownloadFailure{kPlatform, QStringLiteral("abc"), QStringLiteral("迟到的失败。")});

    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateLibrary);
    QVERIFY(roleAt(model, 0, EntryListModel::FailureReasonRole).toString().isEmpty());
}

void TstEntryList::retryingClearsTheFailureReason()
{
    EntryListModel model;
    model.sync({withTwoRoutes(entry(QStringLiteral("abc"), QStringLiteral("标题")))}, {});
    model.applyFailure(DownloadFailure{kPlatform, QStringLiteral("abc"), QStringLiteral("旧原因。")});

    // 重试就是再点一次下载：条目重新进服务层的队列，行上先是排队态。
    model.markQueued(0);

    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateQueued);
    // 旧原因还挂着的话，行上会同时出现「排队中」与一句已经不成立的失败原因。
    QVERIFY(roleAt(model, 0, EntryListModel::FailureReasonRole).toString().isEmpty());
}

// 换后端就是换一句「将会拿到什么」：上一个选择的失败原因跟着清掉，行回到待下载态。
void TstEntryList::switchingTheBackendClearsTheFailure()
{
    EntryListModel model;
    model.sync({withTwoRoutes(entry(QStringLiteral("abc"), QStringLiteral("标题")))}, {});
    model.applyFailure(DownloadFailure{kPlatform, QStringLiteral("abc"), QStringLiteral("旧原因。")});

    model.setBackendChoice(0, 1);

    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::statePending);
    QVERIFY(roleAt(model, 0, EntryListModel::FailureReasonRole).toString().isEmpty());
    QCOMPARE(roleAt(model, 0, EntryListModel::BackendNameRole).toString(),
             QStringLiteral("yt-dlp"));
}

// 行被过滤掉时失败也要记着：状态进 m_rows，但不为看不见的行发 dataChanged。
void TstEntryList::hiddenRowStillRecordsFailure()
{
    EntryListModel model;
    model.sync({withTwoRoutes(entry(QStringLiteral("keep"), QStringLiteral("留下的"))),
                withTwoRoutes(audio(QStringLiteral("hidden"), QStringLiteral("藏起来的")))},
               {});
    model.setCategory(EntryListModel::Category::Video);
    QCOMPARE(model.rowCount(), 1);

    const QSignalSpy changed{&model, &QAbstractItemModel::dataChanged};
    model.applyFailure(
        DownloadFailure{kPlatform, QStringLiteral("hidden"), QStringLiteral("失败了。")});
    QCOMPARE(changed.size(), 0);

    model.setCategory(EntryListModel::Category::All);
    QCOMPARE(roleAt(model, 1, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateFailed);
    QCOMPARE(roleAt(model, 1, EntryListModel::FailureReasonRole).toString(),
             QStringLiteral("失败了。"));
}

// spec 故事 21：同一条内容的无水印与带水印两个版本共存，而且都要能被找到。
// 票 03 的行键是平台 + 内容 ID，两个版本会叠成一行、其中一条在界面上删不掉；
// 票 05 把库条目的身份换成库路径，于是各占一行。
void TstEntryList::twoVersionsOfTheSameContentOccupyTwoRows()
{
    EntryListModel model;
    const auto candidate = entry(QStringLiteral("abc"), QStringLiteral("同一条内容"));
    model.sync({}, {versionInLibrary(candidate, 2), versionInLibrary(candidate, 1)});

    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(roleAt(model, 0, EntryListModel::LibraryPathRole).toString(),
             versionInLibrary(candidate, 2).libraryPath);
    QCOMPARE(roleAt(model, 1, EntryListModel::LibraryPathRole).toString(),
             versionInLibrary(candidate, 1).libraryPath);
    // 两行都是库条目：都能被「已处理」分类与搜索找到。
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateLibrary);
    QCOMPARE(roleAt(model, 1, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateLibrary);

    model.setCategory(EntryListModel::Category::Processed);
    QCOMPARE(model.rowCount(), 2);

    model.setSearchText(QStringLiteral("同一条内容"));
    QCOMPARE(model.rowCount(), 2);
}

// 重跑同一个合集：解析出来的条目键已在库里，不再单独成行——否则同一条内容会在列表里
// 出现两次（一次是解析结果、一次是库条目），而用户看不出哪一行是哪一行。
void TstEntryList::rerunningACollectionDoesNotDuplicateItsRows()
{
    EntryListModel model;
    const auto first = entry(QStringLiteral("one"), QStringLiteral("第一条"));
    const auto second = entry(QStringLiteral("two"), QStringLiteral("第二条"));

    model.sync({RoutedEntry{first, {}, false}, RoutedEntry{second, {}, false}}, {});
    QCOMPARE(model.rowCount(), 2);
    QVERIFY(selectedAt(model, 0));
    QVERIFY(selectedAt(model, 1));

    // 第一条下完了；第二条用户没勾，还是解析结果。
    // 票 18 分区：非库行（待下载 / 在飞）排在库行前面，主列表顶部永远是能操作的那截。
    model.sync({RoutedEntry{second, {}, false}}, {ingested(first)});
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(), second.title);
    QCOMPARE(roleAt(model, 1, EntryListModel::TitleRole).toString(), first.title);
    QCOMPARE(roleAt(model, 1, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateLibrary);

    // 重跑同一个合集：两条都回来了，但第一条已在库里，于是仍然只有两行。
    model.sync({RoutedEntry{first, {}, true}, RoutedEntry{second, {}, false}},
               {ingested(first)});
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(), second.title);
    QCOMPARE(roleAt(model, 1, EntryListModel::TitleRole).toString(), first.title);
    QCOMPARE(roleAt(model, 1, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateLibrary);
}

// 行号会跳的列表点不准：一条解析结果入库之后身份从去重键换成库路径，
// 但它在列表里得留在原处，不能消失再作为新行接到末尾去。
void TstEntryList::ingestedRowStaysInPlaceInsteadOfJumpingToTheEnd()
{
    EntryListModel model;
    const auto first = entry(QStringLiteral("one"), QStringLiteral("第一条"));
    const auto second = entry(QStringLiteral("two"), QStringLiteral("第二条"));
    model.sync({first, second}, {});

    // 第二条先下完（用户勾的顺序与解析顺序不一定一致）。
    model.sync({first}, {ingested(second)});

    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(), first.title);
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::statePending);
    QCOMPARE(roleAt(model, 1, EntryListModel::TitleRole).toString(), second.title);
    QCOMPARE(roleAt(model, 1, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateLibrary);
    QCOMPARE(roleAt(model, 1, EntryListModel::LibraryPathRole).toString(),
             ingested(second).libraryPath);
}

// 删掉一个版本，另一个版本的那一行还在原地：两行的身份各自独立。
void TstEntryList::removingOneVersionLeavesTheOtherRow()
{
    EntryListModel model;
    const auto candidate = entry(QStringLiteral("abc"), QStringLiteral("同一条内容"));
    model.sync({}, {versionInLibrary(candidate, 2), versionInLibrary(candidate, 1)});
    QCOMPARE(model.rowCount(), 2);

    model.sync({}, {versionInLibrary(candidate, 1)});

    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::LibraryPathRole).toString(),
             versionInLibrary(candidate, 1).libraryPath);
}

// 库条目删掉之后，同一条内容的解析行要回来，而且是可勾的：
// 「已处理」跟着库走，库里没有了就不是已处理。
void TstEntryList::deletingTheLibraryEntryBringsTheRowBackAsSelectable()
{
    EntryListModel model;
    const auto candidate = entry(QStringLiteral("abc"), QStringLiteral("标题"));
    model.sync({RoutedEntry{candidate, {}, true}}, {ingested(candidate)});
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateLibrary);
    QVERIFY(!selectableAt(model, 0));

    model.sync({RoutedEntry{candidate, {}, false}}, {});

    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::statePending);
    QVERIFY(selectableAt(model, 0));
    QVERIFY(selectedAt(model, 0));
}

// spec 故事 9 在界面上的落法：新解析出来的行默认勾上；已处理的那条不会以「勾着的行」
// 出现——它在 sync 里被库行吸收，而库行不可勾也不勾。服务层不拦重复下载，
// 「重跑同一合集不重复下载」靠的就是界面上根本没有一个勾着的已处理行。
void TstEntryList::freshRowsAreCheckedByDefaultAndProcessedOnesAreAbsorbed()
{
    EntryListModel model;
    const auto done = entry(QStringLiteral("old1"), QStringLiteral("已处理的"));
    model.sync({RoutedEntry{entry(QStringLiteral("new1"), QStringLiteral("新的")), {}, false},
                RoutedEntry{done, {}, true}},
               {ingested(done)});

    // 两条输入、两行：已处理的那条是库行，不是「解析结果 + 库条目」两行。
    QCOMPARE(model.rowCount(), 2);

    QVERIFY(selectableAt(model, 0));
    QVERIFY(selectedAt(model, 0));

    QCOMPARE(roleAt(model, 1, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateLibrary);
    QVERIFY(!selectableAt(model, 1));
    QVERIFY(!selectedAt(model, 1));

    QCOMPARE(model.selectedCount(), 1);
    const QList<DownloadRequest> requests = model.selectedRequests();
    QCOMPARE(requests.size(), qsizetype{1});
    QCOMPARE(requests.first().entry.contentId, QStringLiteral("new1"));
}

// 库条目不可勾（用户 2026-10-30 的决定）：勾上再批量下载等于悄悄给同一条内容生出
// 第二个版本。要另一个版本走单条下载与档位，那是票 06 的事。
void TstEntryList::libraryRowsAreNotSelectable()
{
    EntryListModel model;
    const auto candidate = entry(QStringLiteral("abc"), QStringLiteral("标题"));
    model.sync({}, {ingested(candidate)});

    QVERIFY(!selectableAt(model, 0));
    QVERIFY(!selectedAt(model, 0));
    QCOMPARE(model.selectedCount(), 0);
    QVERIFY(model.selectedRequests().isEmpty());
    QCOMPARE(model.hasVisibleSelectableRows(), false);

    // 点不动：不可勾的行递上来的勾选一律忽略。
    model.setSelected(0, true);
    QVERIFY(!selectedAt(model, 0));
    QCOMPARE(model.selectedCount(), 0);
}

// 排队与下载中的行已经在这一批里了，再勾一次只会让服务层排两遍队。
void TstEntryList::queuedRowsAreNotSelectable()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("abc"), QStringLiteral("标题"))}, {});
    QVERIFY(selectableAt(model, 0));

    model.markQueued(0);
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateQueued);
    QVERIFY(!selectableAt(model, 0));

    model.applyProgress(halfWay(QStringLiteral("abc")));
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateDownloading);
    QVERIFY(!selectableAt(model, 0));

    // 已经是排队态的行再点一次下载不改状态：那会把已经在跑的进度抹掉。
    model.markQueued(0);
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateDownloading);
}

// 失败的行留着可勾：全选加「下载所选」就是批量重试。
void TstEntryList::failedRowsStaySelectableForABatchRetry()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("abc"), QStringLiteral("标题"))}, {});
    model.applyFailure(DownloadFailure{kPlatform, QStringLiteral("abc"), QStringLiteral("失败了。")});

    QVERIFY(selectableAt(model, 0));
    model.setSelected(0, true);
    QCOMPARE(model.selectedCount(), 1);

    model.markQueued(0);
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateQueued);
    QVERIFY(roleAt(model, 0, EntryListModel::FailureReasonRole).toString().isEmpty());
}

void TstEntryList::togglingOneRowDoesNotTouchTheOthers()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("a"), QStringLiteral("甲")),
                entry(QStringLiteral("b"), QStringLiteral("乙")),
                entry(QStringLiteral("c"), QStringLiteral("丙"))},
               {});
    QCOMPARE(model.selectedCount(), 3);

    model.setSelected(1, false);
    QCOMPARE(model.selectedCount(), 2);
    QVERIFY(selectedAt(model, 0));
    QVERIFY(!selectedAt(model, 1));
    QVERIFY(selectedAt(model, 2));

    // 越界的行号不改任何状态：界面递上来的行号是唯一输入。
    model.setSelected(-1, false);
    model.setSelected(3, false);
    QCOMPARE(model.selectedCount(), 2);

    // 重复设成同一个值不发通知：勾选框绑定的是这个角色，多发一次就多重画一次。
    const QSignalSpy changed{&model, &EntryListModel::selectionChanged};
    model.setSelected(1, false);
    QCOMPARE(changed.size(), 0);
}

// 全选管的是用户看得见的那一批：换到「音频」分类再全选，勾上的是音频那些行。
void TstEntryList::selectAllActsOnVisibleRowsOnly()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("v1"), QStringLiteral("一条视频")),
                audio(QStringLiteral("a1"), QStringLiteral("一条音频"))},
               {});
    QCOMPARE(model.selectedCount(), 2);

    model.setCategory(EntryListModel::Category::Audio);
    QCOMPARE(model.rowCount(), 1);
    model.setAllVisibleSelected(false);

    // 看得见的那一条取消了，被藏起来的那一条不动（选择跨过滤保留）。
    QCOMPARE(model.selectedCount(), 1);
    QVERIFY(!selectedAt(model, 0));

    model.setCategory(EntryListModel::Category::All);
    QVERIFY(selectedAt(model, 0));
    QVERIFY(!selectedAt(model, 1));

    model.setAllVisibleSelected(true);
    QCOMPARE(model.selectedCount(), 2);
}

// 搜索词过滤与分类过滤同一条规则：被词藏起来的行不出模型，勾选留在行上，
// 词清掉回来时还是走时那个勾法（票 18 解析窗搜索框的验收项）。
void TstEntryList::selectionSurvivesSearchFiltering()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("a"), QStringLiteral("甲合集")),
                entry(QStringLiteral("b"), QStringLiteral("乙合集"))},
               {});
    model.setSelected(0, false);
    QCOMPARE(model.selectedCount(), 1);

    model.setSearchText(QStringLiteral("乙"));
    QCOMPARE(model.rowCount(), 1);
    QVERIFY(selectedAt(model, 0));
    QVERIFY(model.allVisibleSelected());
    QCOMPARE(model.selectedCount(), 1);

    // 过滤期间全选只管看得见的那一条，被藏的那条的「没勾」不动。
    model.setAllVisibleSelected(false);
    QCOMPARE(model.selectedCount(), 0);
    model.setSearchText(QString());
    QCOMPARE(model.rowCount(), 2);
    QVERIFY(!selectedAt(model, 0));
    QVERIFY(!selectedAt(model, 1));
}

// 全选那颗勾选框是三态的：全勾、勾了一部分、一个没勾。
void TstEntryList::selectAllReportsItsTriState()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("a"), QStringLiteral("甲")),
                entry(QStringLiteral("b"), QStringLiteral("乙"))},
               {});
    QVERIFY(model.allVisibleSelected());
    QVERIFY(model.someVisibleSelected());

    model.setSelected(0, false);
    QCOMPARE(model.allVisibleSelected(), false);
    QVERIFY(model.someVisibleSelected());

    model.setSelected(1, false);
    QCOMPARE(model.allVisibleSelected(), false);
    QCOMPARE(model.someVisibleSelected(), false);

    // 一行可勾的都没有时（整个库都是已入库的条目）不算「全勾上了」。
    const auto candidate = entry(QStringLiteral("c"), QStringLiteral("丙"));
    model.sync({}, {ingested(candidate)});
    QCOMPARE(model.allVisibleSelected(), false);
    QCOMPARE(model.someVisibleSelected(), false);
}

// 换分类或搜索不会把勾好的那批悄悄丢掉：选择记在行上，不在可见性上。
// 「下载所选」下的是全部勾选行，所以计数也得是全部的——只显示看得见的那些，
// 用户点下去会发现下的比显示的多。
void TstEntryList::selectionSurvivesAFilterChange()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("v1"), QStringLiteral("视频甲")),
                audio(QStringLiteral("a1"), QStringLiteral("音频乙"))},
               {});
    model.setSelected(1, false);
    QCOMPARE(model.selectedCount(), 1);

    model.setCategory(EntryListModel::Category::Audio);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(model.selectedCount(), 1);
    const QList<DownloadRequest> hidden = model.selectedRequests();
    QCOMPARE(hidden.size(), qsizetype{1});
    QCOMPARE(hidden.first().entry.contentId, QStringLiteral("v1"));

    model.setSearchText(QStringLiteral("查不到"));
    QCOMPARE(model.rowCount(), 0);
    QCOMPARE(model.selectedCount(), 1);
}

// 批量下载要带上用户为**每一条**换选过的后端（覆盖）：批量不是「全部按默认后端下」。
void TstEntryList::selectedRequestsCarryThePerRowBackendOverride()
{
    EntryListModel model;
    model.sync({withTwoRoutes(entry(QStringLiteral("a"), QStringLiteral("甲"))),
                withTwoRoutes(entry(QStringLiteral("b"), QStringLiteral("乙"))),
                // 只有一个后端接这一条：那一格不可点，选中的就是唯一那个候选。
                withOneRoute(entry(QStringLiteral("c"), QStringLiteral("丙"))),
                // 一个候选都没有：覆盖是空的，交给服务层按路由表决定。
                RoutedEntry{entry(QStringLiteral("d"), QStringLiteral("丁")), {}}},
               {});

    model.setSelected(1, false);
    // 甲那一行从默认的专用后端换选成通用后端。
    model.setBackendChoice(0, 1);
    QVERIFY(model.backendChoiceAt(0) == BackendId::YtDlp);

    const QList<DownloadRequest> requests = model.selectedRequests();
    QCOMPARE(requests.size(), qsizetype{3});

    QCOMPARE(requests.at(0).entry.contentId, QStringLiteral("a"));
    QVERIFY(requests.at(0).backend.has_value());
    QVERIFY(*requests.at(0).backend == BackendId::YtDlp);

    QCOMPARE(requests.at(1).entry.contentId, QStringLiteral("c"));
    QVERIFY(requests.at(1).backend.has_value());
    QVERIFY(*requests.at(1).backend == BackendId::YtDlp);

    QCOMPARE(requests.at(2).entry.contentId, QStringLiteral("d"));
    QVERIFY(!requests.at(2).backend.has_value());
}

// 点了下载就退出勾选：留着勾，「下载所选」会把它再排一次队。
void TstEntryList::markingQueuedClearsTheSelection()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("a"), QStringLiteral("甲")),
                entry(QStringLiteral("b"), QStringLiteral("乙"))},
               {});
    QCOMPARE(model.selectedCount(), 2);

    const QSignalSpy changed{&model, &EntryListModel::selectionChanged};
    model.markQueued(0);

    QCOMPARE(model.selectedCount(), 1);
    QVERIFY(changed.size() >= 1);
    QVERIFY(!selectableAt(model, 0));

    // 库条目的行改不动：那会让一行同时出现播放 / 删除与「排队中」。
    const auto candidate = entry(QStringLiteral("c"), QStringLiteral("丙"));
    model.sync({entry(QStringLiteral("b"), QStringLiteral("乙"))}, {ingested(candidate)});
    const int libraryRow = model.rowCount() - 1;
    QCOMPARE(roleAt(model, libraryRow, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateLibrary);
    model.markQueued(libraryRow);
    QCOMPARE(roleAt(model, libraryRow, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateLibrary);
}

// 「下载所选」是一批一起上路，其中可能有被搜索藏起来的行：那些行也得转成排队态，
// 否则用户放开搜索会看见一条还挂着勾选的行，而它其实已经在下了。
// 而服务层没收下的行必须留在原态：标成排队中就成了永远等不到进度的僵尸行。
void TstEntryList::markQueuedForPutsTheAcceptedBatchOnItsWay()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("a"), QStringLiteral("视频甲")),
                entry(QStringLiteral("b"), QStringLiteral("视频乙")),
                audio(QStringLiteral("c"), QStringLiteral("音频丙"))},
               {});
    model.setSelected(1, false);
    model.setCategory(EntryListModel::Category::Video);
    QCOMPARE(model.rowCount(), 2);

    const QList<DownloadRequest> requests = model.selectedRequests();
    QCOMPARE(requests.size(), qsizetype{2});
    // 服务层只收下了第一条（第二条假设没有后端接）。
    const QList<DownloadRequest> accepted{requests.first()};

    model.markQueuedFor(accepted);

    QCOMPARE(model.selectedCount(), 1);
    // 看得见的那一条就在当前分类里，收下了就转排队态、退出勾选。
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateQueued);
    QVERIFY(!selectableAt(model, 0));
    // 没被收下的那一条原样留着：还是可勾的待下载态，勾没勾也照旧。
    QCOMPARE(roleAt(model, 1, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::statePending);
    QVERIFY(selectableAt(model, 1));
    QVERIFY(!selectedAt(model, 1));

    // 被藏起来的那一条在收下的名单之外：状态与勾选都不动。
    model.setCategory(EntryListModel::Category::All);
    QCOMPARE(roleAt(model, 2, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::statePending);
    QVERIFY(selectedAt(model, 2));
}

// 排队中的行也要熬过一次新解析：它的进度事件还没来，删了行就没地方显示。
void TstEntryList::queuedRowSurvivesANewResolve()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("abc"), QStringLiteral("标题"))}, {});
    model.markQueued(0);

    model.sync({}, {});

    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateQueued);
}

// 排队态在第一条进度到达时提成下载中：名额空出来、子进程真起来了。
void TstEntryList::queuedRowBecomesDownloadingOnFirstProgress()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("abc"), QStringLiteral("标题"))}, {});
    model.markQueued(0);

    model.applyProgress(halfWay(QStringLiteral("abc")));

    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateDownloading);
    QCOMPARE(roleAt(model, 0, EntryListModel::ProgressRole).toReal(), 0.5);
}

// 「播放列表」「频道」两个分类靠 sidecar 里的合集信息分：同一条内容从播放列表 URL 与
// 频道 URL 解析出来，去重键一样，但归的分类不一样。
void TstEntryList::playlistAndChannelCategoriesSplitByCollectionKind()
{
    EntryListModel model;
    model.sync({fromCollection(QStringLiteral("p1"),
                               QStringLiteral("播放列表里的一条"),
                               CollectionKind::Playlist,
                               QStringLiteral("我的播放列表")),
                fromCollection(QStringLiteral("c1"),
                               QStringLiteral("频道里的一条"),
                               CollectionKind::Channel,
                               QStringLiteral("某频道"))},
               {});
    QCOMPARE(model.rowCount(), 2);

    model.setCategory(EntryListModel::Category::Playlist);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(),
             QStringLiteral("播放列表里的一条"));

    model.setCategory(EntryListModel::Category::Channel);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(),
             QStringLiteral("频道里的一条"));

    // 合集条目同时属于「视频」：六个分类不是互斥的划分，是六个入口。
    model.setCategory(EntryListModel::Category::Video);
    QCOMPARE(model.rowCount(), 2);
}

// 单条链接下的、微信代理进来的条目都没有合集信息，两个分类都不该把它们收进去：
// 猜一个出来，「播放列表」这个 tab 就会列出根本不属于任何播放列表的东西。
void TstEntryList::entriesWithoutACollectionStayOutOfBothCollectionCategories()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("abc"), QStringLiteral("单条链接下的"))},
               {ingested(entry(QStringLiteral("def"), QStringLiteral("微信进来的")))});
    QCOMPARE(model.rowCount(), 2);

    model.setCategory(EntryListModel::Category::Playlist);
    QCOMPARE(model.rowCount(), 0);
    model.setCategory(EntryListModel::Category::Channel);
    QCOMPARE(model.rowCount(), 0);
    model.setCategory(EntryListModel::Category::All);
    QCOMPARE(model.rowCount(), 2);
}

// 「本次 N 条」的 N 与「已选 M 条」的 M 同域：全部可勾的行，不限可见（票 15）。
// N 只数可见行的话，过滤态下 M 就会大于 N——那正是本票否掉「N = 后端返回的原始条数」
// 时用的同一条理由。N 也不是原始条数：去重键已在库的解析条目不单独成行。
void TstEntryList::selectableRowCountSpansFiltersAndIgnoresLibraryRows()
{
    EntryListModel model;
    const auto done = entry(QStringLiteral("old1"), QStringLiteral("已处理的"));
    model.sync({entry(QStringLiteral("v1"), QStringLiteral("视频甲")),
                audio(QStringLiteral("a1"), QStringLiteral("音频乙")),
                RoutedEntry{done, {}, true}},
               {ingested(done)});

    // 三条输入两行成行：已处理的那条被库行吸收了，库行不可勾。
    QCOMPARE(model.rowCount(), 3);
    QCOMPARE(model.selectableRowCount(), 2);

    model.setCategory(EntryListModel::Category::Audio);
    QCOMPARE(model.rowCount(), 1);
    // 换分类不改 N：被藏起来的那一行还是这一批里的。
    QCOMPARE(model.selectableRowCount(), 2);
    // 过滤态下 M 可以小于 N，但永远不会大于。
    model.setAllVisibleSelected(false);
    QCOMPARE(model.selectedCount(), 1);
    QCOMPARE(model.selectableRowCount(), 2);

    // 上了路的行退出这一批：排队与下载中不可勾（isSelectable）。
    model.setCategory(EntryListModel::Category::All);
    model.markQueued(0);
    QCOMPARE(model.selectableRowCount(), 1);

    // 整个列表都是库条目时 N 是 0（那时批量操作条整条也不出现）。
    model.sync({}, {ingested(entry(QStringLiteral("z1"), QStringLiteral("丙")))});
    QCOMPARE(model.selectableRowCount(), 0);
}

// 票 18：解析窗的模型不收库行——批次只住窗口，库条目住主列表。但「已在库的解析条目
// 不单独成行」那条吸收规则照旧：N 是去重后的数，不是后端返回的原始条数。
void TstEntryList::batchSyncOmitsLibraryRowsButStillAbsorbsProcessedOnes()
{
    EntryListModel model;
    const auto fresh = entry(QStringLiteral("a"), QStringLiteral("新条目"));
    const auto processed = entry(QStringLiteral("b"), QStringLiteral("已在库"));

    model.sync({fresh, processed}, {ingested(processed)}, false);

    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(), QStringLiteral("新条目"));
    QCOMPARE(model.selectableRowCount(), 1);
}

// 被下载领走的行离开窗口：下一次 sync 的输入里没有它们，行就丢掉（窗口里只有待挑选的行，
// 没有「在飞还要留住」那回事——进度与失败全在主列表那一边）。勾选数与 N 跟着收。
void TstEntryList::batchSyncDropsRowsHandedToDownloads()
{
    EntryListModel model;
    const auto a = entry(QStringLiteral("a"), QStringLiteral("甲"));
    const auto b = entry(QStringLiteral("b"), QStringLiteral("乙"));
    const auto c = entry(QStringLiteral("c"), QStringLiteral("丙"));
    model.sync({a, b, c}, {}, false);
    QCOMPARE(model.selectableRowCount(), 3);
    QCOMPARE(model.selectedCount(), 3);

    // 甲、乙被「下载所选」领走（移进主列表），这一批只剩丙。
    model.sync({c}, {}, false);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(model.selectableRowCount(), 1);
    QCOMPARE(model.selectedCount(), 1);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(), QStringLiteral("丙"));
}

// 主列表模型关掉勾选（票 18：主列表不再有任何可勾的行——库不可勾、在飞不可勾、批次在窗口）。
// 状态机不受影响：被领走的行照样转排队，markQueuedFor 不依赖勾选。
void TstEntryList::selectionDisabledModelOffersNoSelectableRows()
{
    EntryListModel model;
    model.setSelectionEnabled(false);
    const auto pending = entry(QStringLiteral("a"), QStringLiteral("待下载"));
    model.sync({pending}, {ingested(entry(QStringLiteral("b"), QStringLiteral("库条目")))});

    QCOMPARE(model.rowCount(), 2);
    QVERIFY(!selectableAt(model, 0));
    QVERIFY(!selectedAt(model, 0));
    QCOMPARE(model.selectableRowCount(), 0);
    QVERIFY(!model.hasVisibleSelectableRows());
    QVERIFY(model.selectedRequests().isEmpty());
    QVERIFY(!model.allVisibleSelected());
    QVERIFY(!model.someVisibleSelected());

    model.markQueuedFor({DownloadRequest{pending}});
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateQueued);
}

// 入队的行移回主列表（票 18）：排队态进主模型，新解析换批也不丢（在飞留住），
// 进度把它提成下载中，入库后由库行接手——全程一条行，不新起一条下载路径。
void TstEntryList::takenRowLivesInTheMainModelUntilTheLibraryAbsorbsIt()
{
    EntryListModel model;
    model.setSelectionEnabled(false);
    const auto item = entry(QStringLiteral("a"), QStringLiteral("被领走的一条"));
    const auto inLibrary = entry(QStringLiteral("lib"), QStringLiteral("库里的"));

    // 领走的行排在库行前面：主列表没有别的滚动机制，接在库末尾就等于看不见进度。
    model.sync({item}, {ingested(inLibrary)});
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(), item.title);
    model.markQueuedFor({DownloadRequest{item}});
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateQueued);
    QVERIFY(!selectableAt(model, 0));

    // 用户中途粘了新链接：批次整个换掉，这条在飞的行留在主列表。
    model.sync({}, {ingested(inLibrary)});
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(), item.title);
    model.applyProgress(halfWay(QStringLiteral("a")));
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateDownloading);

    // 入库：库行接手（库段按入库新到旧，刚入库的在库段最前），仍是一条行。
    model.sync({}, {ingested(item), ingested(inLibrary)});
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(), item.title);
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateLibrary);
}

// 「本次 N 条」数的是可勾行，而可勾性会随状态迁移变（排队与下载中不可勾、失败又可勾）。
// 进度与失败事件原本只发 dataChanged：不补一发 selectionChanged，N 与操作条的出没
// 就会停在上一个数上，直到下一次 sync 才顺带修好。
void TstEntryList::selectableRowCountFollowsSelectabilityFlipsOnProgressAndFailure()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("a"), QStringLiteral("甲")),
                entry(QStringLiteral("b"), QStringLiteral("乙"))},
               {});
    QCOMPARE(model.selectableRowCount(), 2);

    const QSignalSpy changed{&model, &EntryListModel::selectionChanged};
    model.markQueued(0);
    QCOMPARE(model.selectableRowCount(), 1);
    QCOMPARE(changed.count(), 1);

    // 排队 → 下载中：可勾性没变（两种都不可勾），不该多发一发——进度事件很密。
    model.applyProgress(halfWay(QStringLiteral("a")));
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateDownloading);
    QCOMPARE(model.selectableRowCount(), 1);
    QCOMPARE(changed.count(), 1);

    // 下载中 → 失败：行重新可勾（批量重试），N 跟着回来。
    model.applyFailure(DownloadFailure{kPlatform, QStringLiteral("a"), QStringLiteral("失败了。")});
    QCOMPARE(model.selectableRowCount(), 2);
    QCOMPARE(changed.count(), 2);
}

// ---- 票 14：反选 ----

// 反选只翻**可见的可勾行**：库行、排队中、下载中本就不可勾，反选不许悄悄给它们勾上。
void TstEntryList::invertFlipsOnlyVisibleSelectableRows()
{
    EntryListModel model;
    const auto done = entry(QStringLiteral("lib1"), QStringLiteral("库里的"));
    model.sync({entry(QStringLiteral("a"), QStringLiteral("甲")),
                entry(QStringLiteral("b"), QStringLiteral("乙")),
                entry(QStringLiteral("c"), QStringLiteral("丙")),
                RoutedEntry{done, {}, true}},
               {ingested(done)});
    QCOMPARE(model.rowCount(), 4);

    // 甲排队、乙下载中：都退出可勾态（排队顺手清了勾选，下载中是从排队提成的）。
    model.markQueued(0);
    model.markQueued(1);
    model.applyProgress(halfWay(QStringLiteral("b")));
    // 丙是新行默认勾着，手动取消，制造一个「翻回来」的对象。
    model.setSelected(2, false);
    QCOMPARE(model.selectedCount(), 0);

    model.invertVisibleSelection();

    // 只有丙翻了面；在飞的与库行一条都没被勾上。
    QCOMPARE(model.selectedCount(), 1);
    QVERIFY(!selectedAt(model, 0));
    QVERIFY(!selectedAt(model, 1));
    QVERIFY(selectedAt(model, 2));
    QVERIFY(!selectedAt(model, 3));
    QVERIFY(model.allVisibleSelected());
}

// 反选两次回到原状（幂等），且跨过滤保留的勾选不被反选清掉：
// 在「视频」tab 反选只翻视频那部分，切回「全部」后音频的勾选与反选前一致。
void TstEntryList::invertTwiceRestoresAndSparesHiddenSelections()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("v1"), QStringLiteral("视频甲")),
                entry(QStringLiteral("v2"), QStringLiteral("视频乙")),
                audio(QStringLiteral("a1"), QStringLiteral("音频丙"))},
               {});
    // 新行默认全勾；手动取消视频乙，制造混合态。
    model.setSelected(1, false);
    QCOMPARE(model.selectedCount(), 2);

    model.setCategory(EntryListModel::Category::Video);
    QCOMPARE(model.rowCount(), 2);

    model.invertVisibleSelection();
    // 视频那部分翻了面：甲取消、乙勾上；音频丙没被碰到，勾选数不变。
    QVERIFY(!selectedAt(model, 0));
    QVERIFY(selectedAt(model, 1));
    QCOMPARE(model.selectedCount(), 2);
    // 过滤态下的三态照实报：可见的可勾行勾了一半。
    QCOMPARE(model.allVisibleSelected(), false);
    QVERIFY(model.someVisibleSelected());

    model.invertVisibleSelection();
    // 反选两次回到原状。
    QVERIFY(selectedAt(model, 0));
    QVERIFY(!selectedAt(model, 1));

    model.setCategory(EntryListModel::Category::All);
    QVERIFY(selectedAt(model, 0));
    QVERIFY(!selectedAt(model, 1));
    // 音频那部分与反选前一致。
    QVERIFY(selectedAt(model, 2));
    QCOMPARE(model.selectedCount(), 2);
}

// 反选照 setAllVisibleSelected 的形状发通知：一发 selectionChanged 加整段 dataChanged。
// 一行可勾的都没有时什么都不发——没有变动就没有通知。
void TstEntryList::invertAnnouncesItselfLikeSelectAllDoes()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("a"), QStringLiteral("甲")),
                entry(QStringLiteral("b"), QStringLiteral("乙"))},
               {});

    const QSignalSpy selection{&model, &EntryListModel::selectionChanged};
    const QSignalSpy data{&model, &QAbstractItemModel::dataChanged};

    model.invertVisibleSelection();
    QCOMPARE(model.selectedCount(), 0);
    QCOMPARE(selection.count(), 1);
    QCOMPARE(data.count(), 1);
    // 整段 dataChanged 盖住全部可见行（与全选同一发法）。
    QCOMPARE(data.first().at(0).value<QModelIndex>().row(), 0);
    QCOMPARE(data.first().at(1).value<QModelIndex>().row(), 1);

    // 整个列表都是库条目：没有可翻的行，一发都不发。
    EntryListModel libraryOnly;
    libraryOnly.sync({}, {ingested(entry(QStringLiteral("z1"), QStringLiteral("丙")))});
    const QSignalSpy quietSelection{&libraryOnly, &EntryListModel::selectionChanged};
    const QSignalSpy quietData{&libraryOnly, &QAbstractItemModel::dataChanged};
    libraryOnly.invertVisibleSelection();
    QCOMPARE(quietSelection.count(), 0);
    QCOMPARE(quietData.count(), 0);
    QCOMPARE(libraryOnly.selectedCount(), 0);
}

// ---- 票 21（ADR-0013）：thumbnailUrl 角色的本地优先、远端兜底 ----

// 本地 jpg 在就用本地（哪怕有远端）：下载封面的意义就是从此不依赖网络，离线翻库不瞎。
void TstEntryList::thumbnailPrefersLocalCoverOverRemote()
{
    MediaEntry library = ingested(entry(QStringLiteral("v1"), QStringLiteral("有封面")));
    library.thumbnailUrl = QUrl{QStringLiteral("https://cdn.example/cover.jpg")};
    library.localThumbnailPath = QStringLiteral("D:/Videos/OctoGrab/cover.jpg");

    EntryListModel model;
    model.sync({}, {library});
    QCOMPARE(roleAt(model, 0, EntryListModel::ThumbnailUrlRole).toUrl(),
             QUrl::fromLocalFile(library.localThumbnailPath));
}

// 本地没有 jpg 才回远端：封面还没抓到 / 抓失败的行照旧用平台地址。
void TstEntryList::thumbnailUsesRemoteWhenNoLocalCover()
{
    MediaEntry library = ingested(entry(QStringLiteral("v1b"), QStringLiteral("只有远端")));
    library.thumbnailUrl = QUrl{QStringLiteral("https://cdn.example/cover.jpg")};

    EntryListModel model;
    model.sync({}, {library});
    QCOMPARE(roleAt(model, 0, EntryListModel::ThumbnailUrlRole).toUrl(), library.thumbnailUrl);
}

// 后端没报缩略图（微信视频号、抖音直投）：本地首帧以 file URL 顶上。
void TstEntryList::thumbnailFallsBackToTheLocalFirstFrame()
{
    MediaEntry library = ingested(entry(QStringLiteral("v2"), QStringLiteral("没封面")));
    library.localThumbnailPath = QStringLiteral("D:/Videos/OctoGrab/first-frame.jpg");

    EntryListModel model;
    model.sync({}, {library});
    QCOMPARE(roleAt(model, 0, EntryListModel::ThumbnailUrlRole).toUrl(),
             QUrl::fromLocalFile(library.localThumbnailPath));
}

// 都没有就停骨架：角色给空 URL，不做二段兜底。未入库的行没有本地文件，同样为空。
void TstEntryList::thumbnailStaysEmptyWithoutRemoteOrLocal()
{
    EntryListModel model;
    model.sync({}, {ingested(entry(QStringLiteral("v3"), QStringLiteral("什么都没有")))});
    QVERIFY(roleAt(model, 0, EntryListModel::ThumbnailUrlRole).toUrl().isEmpty());

    EntryListModel pending;
    pending.sync({entry(QStringLiteral("v4"), QStringLiteral("未入库"))}, {});
    QVERIFY(roleAt(pending, 0, EntryListModel::ThumbnailUrlRole).toUrl().isEmpty());
}

// ---- 票 22：转换两态与格式显示名表 ----

void TstEntryList::conversionQueuedPutsRowInWaitingState()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("abc"), QStringLiteral("标题"))}, {});
    model.applyProgress(halfWay(QStringLiteral("abc")));

    model.applyConversionQueued(kPlatform, QStringLiteral("abc"));
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateWaitingConvert);
    QCOMPARE(roleAt(model, 0, EntryListModel::ProgressRole).toReal(), -1.0);
    QVERIFY(roleAt(model, 0, EntryListModel::SpeedTextRole).toString().isEmpty());
    // 转换中的行不可勾（与下载中同一条理由：已经在这一次批量里了）。
    QVERIFY(!selectableAt(model, 0));
}

void TstEntryList::conversionProgressShowsPercentWithoutSpeed()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("abc"), QStringLiteral("标题"))}, {});
    model.applyProgress(halfWay(QStringLiteral("abc")));

    model.applyConversionProgress(kPlatform, QStringLiteral("abc"), 42);
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateConverting);
    QCOMPARE(roleAt(model, 0, EntryListModel::ProgressRole).toReal(), 0.42);
    // 转码速度波动大，不显速度：这一格由界面拼「转换中 x%」。
    QVERIFY(roleAt(model, 0, EntryListModel::SpeedTextRole).toString().isEmpty());
}

void TstEntryList::conversionWithoutDurationStaysIndeterminate()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("abc"), QStringLiteral("标题"))}, {});

    // -1 = 刚开始或探不到时长：转换中态但没有百分比。
    model.applyConversionProgress(kPlatform, QStringLiteral("abc"), -1);
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateConverting);
    QCOMPARE(roleAt(model, 0, EntryListModel::ProgressRole).toReal(), -1.0);
}

void TstEntryList::convertingRowSurvivesANewResolve()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("abc"), QStringLiteral("标题"))}, {});
    model.applyConversionProgress(kPlatform, QStringLiteral("abc"), 42);

    // 用户中途粘了新链接：转换中的行照旧留着（进度事件还在来）。
    model.sync({entry(QStringLiteral("new"), QStringLiteral("新批次"))}, {});
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateConverting);
}

void TstEntryList::conversionOnALibraryRowIsIgnored()
{
    EntryListModel model;
    model.sync({}, {ingested(entry(QStringLiteral("abc"), QStringLiteral("标题")))});

    model.applyConversionQueued(kPlatform, QStringLiteral("abc"));
    model.applyConversionProgress(kPlatform, QStringLiteral("abc"), 42);
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateLibrary);
}

void TstEntryList::ingestClearsTheConvertingState()
{
    EntryListModel model;
    const auto candidate = entry(QStringLiteral("abc"), QStringLiteral("标题"));
    model.sync({candidate}, {});
    model.applyConversionProgress(kPlatform, QStringLiteral("abc"), 42);

    // 入库那一刻由库行接手（与下载中 → 库同一条吸收路）。
    model.sync({}, {ingested(candidate)});
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateLibrary);
    QCOMPARE(roleAt(model, 0, EntryListModel::ProgressRole).toReal(), -1.0);
}

void TstEntryList::formatLabelsIndicesAndSummaryAgree()
{
    // 表要能双向走（与档位表同一条理由）：下标 ↔ 枚举 ↔ 显示名出自同一张表。
    const QStringList containers = containerFormatLabels();
    QCOMPARE(containers.size(), 3);
    QCOMPARE(containers.at(0), QStringLiteral("保持原样"));
    for (int index = 0; index < containers.size(); ++index) {
        const auto container = containerFormatAt(index);
        QVERIFY(container.has_value());
        QCOMPARE(containerFormatIndexFor(*container), index);
        QCOMPARE(containerFormatLabel(*container), containers.at(index));
    }
    const QStringList codecs = videoCodecLabels();
    QCOMPARE(codecs.size(), 3);
    QCOMPARE(codecs.at(0), QStringLiteral("跟随源"));
    for (int index = 0; index < codecs.size(); ++index) {
        const auto codec = videoCodecAt(index);
        QVERIFY(codec.has_value());
        QCOMPARE(videoCodecIndexFor(*codec), index);
    }
    QVERIFY(!containerFormatAt(3).has_value());
    QVERIFY(!videoCodecAt(-1).has_value());

    // 盒面摘要只报封装，编码详情不上盒面、留在子菜单里（2026-11-30 用户反馈）。
    QCOMPARE(formatSummary(FormatSelection{}), QStringLiteral("保持原样"));
    QCOMPARE(formatSummary(FormatSelection{ContainerFormat::Mp4, VideoCodec::H265}),
             QStringLiteral("MP4"));
    QCOMPARE(formatSummary(FormatSelection{ContainerFormat::Mkv, VideoCodec::Source}),
             QStringLiteral("MKV"));
}

// v0.3 票 06：音频格式四项（保持原样 / MP3 / M4A / OGG），同一张表双向走。
void TstEntryList::audioFormatLabelsIndicesAndSummaryAgree()
{
    const QStringList labels = audioFormatLabels();
    QCOMPARE(labels.size(), 4);
    QCOMPARE(labels.at(0), QStringLiteral("保持原样"));
    QCOMPARE(labels.at(1), QStringLiteral("MP3"));
    QCOMPARE(labels.at(2), QStringLiteral("M4A"));
    QCOMPARE(labels.at(3), QStringLiteral("OGG"));
    for (int index = 0; index < labels.size(); ++index) {
        const auto format = audioFormatAt(index);
        QVERIFY(format.has_value());
        QCOMPARE(audioFormatIndexFor(*format), index);
        QCOMPARE(audioFormatLabel(*format), labels.at(index));
        QCOMPARE(audioFormatSummary(*format), labels.at(index));
    }
    QVERIFY(!audioFormatAt(4).has_value());
    QVERIFY(!audioFormatAt(-1).has_value());
    QCOMPARE(audioFormatIndexFor(AudioFormat::Keep), 0);
}

// ---- v0.3 票 01：帧率数值列与段内排序 ----

void TstEntryList::fpsTextRoleFormatsWholeFrames()
{
    EntryListModel model;
    auto withFps = entry(QStringLiteral("a"), QStringLiteral("A"));
    withFps.fps = 30;
    const auto withoutFps = entry(QStringLiteral("b"), QStringLiteral("B"));
    model.sync({withFps, withoutFps}, {});

    QCOMPARE(roleAt(model, 0, EntryListModel::FpsTextRole).toString(), QStringLiteral("30fps"));
    // 后端没报就是空串，界面按缺字段整段省略（数值列占位不缩）。
    QCOMPARE(roleAt(model, 1, EntryListModel::FpsTextRole).toString(), QString());
}

void TstEntryList::sortDefaultKeepsFirstSeenOrderWithinSegments()
{
    EntryListModel model;
    const auto pendingZ = entry(QStringLiteral("z"), QStringLiteral("Zulu"));
    const auto pendingA = entry(QStringLiteral("p"), QStringLiteral("Alpha Pending"));
    const auto libB = ingested(entry(QStringLiteral("b"), QStringLiteral("Beta")));
    const auto libA = ingested(entry(QStringLiteral("a"), QStringLiteral("Alpha")));
    model.sync({pendingZ, pendingA}, {libB, libA});

    // 默认 = 现状：非库行在前、库行在后，段内首次出现序。
    const QStringList expected{QStringLiteral("Zulu"), QStringLiteral("Alpha Pending"),
                               QStringLiteral("Beta"), QStringLiteral("Alpha")};
    for (int row = 0; row < expected.size(); ++row)
        QCOMPARE(roleAt(model, row, EntryListModel::TitleRole).toString(), expected.at(row));

    model.setSortOrder(EntryListModel::SortOrder::Default);
    for (int row = 0; row < expected.size(); ++row)
        QCOMPARE(roleAt(model, row, EntryListModel::TitleRole).toString(), expected.at(row));
}

void TstEntryList::sortByTitleKeepsInFlightSegmentFirst()
{
    EntryListModel model;
    const auto pendingZ = entry(QStringLiteral("z"), QStringLiteral("Zulu"));
    const auto pendingA = entry(QStringLiteral("p"), QStringLiteral("Alpha Pending"));
    const auto libB = ingested(entry(QStringLiteral("b"), QStringLiteral("Beta")));
    const auto libA = ingested(entry(QStringLiteral("a"), QStringLiteral("Alpha")));
    model.sync({pendingZ, pendingA}, {libB, libA});

    model.setSortOrder(EntryListModel::SortOrder::Title);

    // 排序只作用于库段：在飞段恒首次出现序（重排它会让进度行乱跳，票 18 的理由），
    // 且整体仍在库段之前。
    const QStringList expected{QStringLiteral("Zulu"), QStringLiteral("Alpha Pending"),
                               QStringLiteral("Alpha"), QStringLiteral("Beta")};
    for (int row = 0; row < expected.size(); ++row)
        QCOMPARE(roleAt(model, row, EntryListModel::TitleRole).toString(), expected.at(row));
}

void TstEntryList::sortByUploadDateNewestFirstMissingLast()
{
    EntryListModel model;
    auto older = ingested(entry(QStringLiteral("o"), QStringLiteral("Older")));
    older.uploadDate = QDate{2020, 1, 1};
    auto newer = ingested(entry(QStringLiteral("n"), QStringLiteral("Newer")));
    newer.uploadDate = QDate{2024, 1, 1};
    const auto undated = ingested(entry(QStringLiteral("u"), QStringLiteral("Undated")));
    const auto pending = entry(QStringLiteral("p"), QStringLiteral("Pending"));
    model.sync({pending}, {older, newer, undated});

    model.setSortOrder(EntryListModel::SortOrder::UploadDate);

    const QStringList expected{QStringLiteral("Pending"), QStringLiteral("Newer"),
                               QStringLiteral("Older"), QStringLiteral("Undated")};
    for (int row = 0; row < expected.size(); ++row)
        QCOMPARE(roleAt(model, row, EntryListModel::TitleRole).toString(), expected.at(row));
}

void TstEntryList::sortLabelsAndIndicesAgree()
{
    const QStringList labels = EntryListModel::sortLabels();
    QCOMPARE(labels.size(), 3);
    QCOMPARE(labels.at(0), QStringLiteral("默认"));
    QCOMPARE(EntryListModel::defaultSortOrderIndex(), 0);
    for (int index = 0; index < labels.size(); ++index) {
        const auto order = EntryListModel::sortOrderAt(index);
        QVERIFY(order.has_value());
    }
    QVERIFY(!EntryListModel::sortOrderAt(3).has_value());
    QVERIFY(!EntryListModel::sortOrderAt(-1).has_value());
}

void TstEntryList::sortSurvivesNewSyncAndFiltering()
{
    EntryListModel model;
    const auto libB = ingested(entry(QStringLiteral("b"), QStringLiteral("Beta")));
    const auto libA = ingested(entry(QStringLiteral("a"), QStringLiteral("Alpha")));
    model.sync({}, {libB, libA});
    model.setSortOrder(EntryListModel::SortOrder::Title);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(), QStringLiteral("Alpha"));

    // 新 sync（库多一条）不打乱已选排序；搜索过滤后相对序不变。
    const auto libC = ingested(entry(QStringLiteral("c"), QStringLiteral("Aardvark")));
    model.sync({}, {libB, libA, libC});
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(), QStringLiteral("Aardvark"));
    QCOMPARE(roleAt(model, 1, EntryListModel::TitleRole).toString(), QStringLiteral("Alpha"));

    model.setSearchText(QStringLiteral("a"));
    QCOMPARE(model.rowCount(), 3);
    QCOMPARE(roleAt(model, 0, EntryListModel::TitleRole).toString(), QStringLiteral("Aardvark"));
    QCOMPARE(roleAt(model, 1, EntryListModel::TitleRole).toString(), QStringLiteral("Alpha"));
    QCOMPARE(roleAt(model, 2, EntryListModel::TitleRole).toString(), QStringLiteral("Beta"));
}

void TstEntryList::tierFormatDetailAndCodecLabels()
{
    QCOMPARE(videoCodecLabel(QStringLiteral("av01.0.13M.10")), QStringLiteral("AV01"));
    QCOMPARE(videoCodecLabel(QStringLiteral("vp9.2")), QStringLiteral("VP9"));
    QCOMPARE(videoCodecLabel(QStringLiteral("vp09.02.51.10")), QStringLiteral("VP9"));
    QCOMPARE(videoCodecLabel(QStringLiteral("avc1.64002A")), QStringLiteral("H.264"));
    QCOMPARE(videoCodecLabel(QStringLiteral("hev1.1.6.L93.90")), QStringLiteral("H.265"));
    QCOMPARE(videoCodecLabel(QStringLiteral("hvc1.1.6.L93.90")), QStringLiteral("H.265"));
    // 认不出的取第一段原样，不猜；空进空出。
    QCOMPARE(videoCodecLabel(QStringLiteral("mp4v.20.8")), QStringLiteral("mp4v"));
    QVERIFY(videoCodecLabel(QString()).isEmpty());

    TierFormatCandidate candidate;
    candidate.height = 2160;
    candidate.fps = 60;
    candidate.vcodec = QStringLiteral("av01.0.13M.10");
    candidate.sizeBytes = 971332472;
    candidate.sizeEstimated = true;
    QCOMPARE(tierFormatDetail(candidate), QStringLiteral("2160p · AV01 · 60fps · 约926 MB"));
    candidate.sizeEstimated = false;
    QCOMPARE(tierFormatDetail(candidate), QStringLiteral("2160p · AV01 · 60fps · 926 MB"));

    // 缺字段整段省略：没帧率没大小只剩分辨率与编码；全缺就是空串。
    candidate.fps = 0;
    candidate.sizeBytes = 0;
    QCOMPARE(tierFormatDetail(candidate), QStringLiteral("2160p · AV01"));
    candidate.height = 0;
    candidate.vcodec.clear();
    QVERIFY(tierFormatDetail(candidate).isEmpty());
}

// v0.3 票 05：语言友好名（认不出原样显，照 videoCodecLabel 先例）、菜单项「友好名 (代码)」、
// 盒面摘要收缩（0→不下载、1→友好名、≥2→N 种语言）、Smart Mode 预设三档标签。
void TstEntryList::subtitleLabelsAndSummaryMatrix()
{
    QCOMPARE(subtitleLanguageLabel(QStringLiteral("zh-CN")), QStringLiteral("简体中文"));
    QCOMPARE(subtitleLanguageLabel(QStringLiteral("zh-TW")), QStringLiteral("繁体中文"));
    QCOMPARE(subtitleLanguageLabel(QStringLiteral("en")), QStringLiteral("英语"));
    QCOMPARE(subtitleLanguageLabel(QStringLiteral("ja")), QStringLiteral("日语"));
    QCOMPARE(subtitleLanguageLabel(QStringLiteral("xx-YY")), QStringLiteral("xx-YY"));

    QCOMPARE(subtitleLanguageMenuItem(QStringLiteral("en")), QStringLiteral("英语 (en)"));
    // 友好名就是代码本身时不重复括号。
    QCOMPARE(subtitleLanguageMenuItem(QStringLiteral("xx-YY")), QStringLiteral("xx-YY"));

    QCOMPARE(subtitleSelectionSummary({}), QStringLiteral("不下载"));
    QCOMPARE(subtitleSelectionSummary({QStringLiteral("en")}), QStringLiteral("英语"));
    QCOMPARE(subtitleSelectionSummary({QStringLiteral("en"), QStringLiteral("ja")}),
             QStringLiteral("2 种语言"));

    const QStringList presets = subtitlePresetLabels();
    QCOMPARE(presets.size(), 3);
    QCOMPARE(presets.at(0), QStringLiteral("不下载"));
    QCOMPARE(presets.at(1), QStringLiteral("中文+英文"));
    QCOMPARE(presets.at(2), QStringLiteral("全部可用语言"));
}

// ---- v0.3 票 09：已暂停态、取消回未下载、pauseSupported 角色 ----

void TstEntryList::pausedStateFreezesProgressAndClearsSpeed()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("abc"), QStringLiteral("标题"))}, {});
    model.applyProgress(halfWay(QStringLiteral("abc")));

    model.applyPaused(kPlatform, QStringLiteral("abc"));
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::statePaused);
    // 进度冻结在当前百分比（定案 4），速度文字让位给「已暂停」（界面拼）。
    QCOMPARE(roleAt(model, 0, EntryListModel::ProgressRole).toReal(), 0.5);
    QVERIFY(roleAt(model, 0, EntryListModel::SpeedTextRole).toString().isEmpty());
    QVERIFY(roleAt(model, 0, EntryListModel::FailureReasonRole).toString().isEmpty());
}

void TstEntryList::pausedRowIsNotSelectableAndSurvivesANewResolve()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("abc"), QStringLiteral("标题"))}, {});
    model.applyProgress(halfWay(QStringLiteral("abc")));
    model.applyPaused(kPlatform, QStringLiteral("abc"));
    // 已暂停的行还归服务层的暂停账管：不可勾（再勾一次下载会排两遍队）。
    QVERIFY(!selectableAt(model, 0));

    // 用户中途粘了新链接：暂停行照旧留着（恢复之后进度事件还会来）。
    model.sync({entry(QStringLiteral("new"), QStringLiteral("新批次"))}, {});
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::statePaused);
}

void TstEntryList::resumedRowGoesBackToQueued()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("abc"), QStringLiteral("标题"))}, {});
    model.applyProgress(halfWay(QStringLiteral("abc")));
    model.applyPaused(kPlatform, QStringLiteral("abc"));

    // 恢复 = 重新入队等名额（定案 7）：行回排队态，进度事件到了才提成下载中。
    model.applyResumed(kPlatform, QStringLiteral("abc"));
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateQueued);
    QCOMPARE(roleAt(model, 0, EntryListModel::ProgressRole).toReal(), -1.0);
    QVERIFY(!selectableAt(model, 0));
}

void TstEntryList::cancelledRowReturnsToPendingWithoutFailure()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("abc"), QStringLiteral("标题"))}, {});
    model.applyProgress(halfWay(QStringLiteral("abc")));
    model.applyPaused(kPlatform, QStringLiteral("abc"));

    // 取消不是失败（ui.md 状态与反馈 5）：回未下载态，不标红、不写失败原因。
    model.applyCancelled(kPlatform, QStringLiteral("abc"));
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::statePending);
    QCOMPARE(roleAt(model, 0, EntryListModel::ProgressRole).toReal(), -1.0);
    QVERIFY(roleAt(model, 0, EntryListModel::FailureReasonRole).toString().isEmpty());
    // 回未下载态即可再勾再下（主列表模型不提供勾选，这里验的是状态机本身）。
    QVERIFY(selectableAt(model, 0));

    // 下载中直接取消同一条路。
    model.applyProgress(halfWay(QStringLiteral("abc")));
    model.applyCancelled(kPlatform, QStringLiteral("abc"));
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::statePending);
}

void TstEntryList::pauseResumeCancelOnLibraryRowsAreIgnored()
{
    EntryListModel model;
    model.sync({}, {ingested(entry(QStringLiteral("abc"), QStringLiteral("标题")))});
    model.applyPaused(kPlatform, QStringLiteral("abc"));
    model.applyResumed(kPlatform, QStringLiteral("abc"));
    model.applyCancelled(kPlatform, QStringLiteral("abc"));
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::stateLibrary);
}

void TstEntryList::pauseOnlyAppliesToDownloadingRows()
{
    EntryListModel model;
    model.sync({entry(QStringLiteral("abc"), QStringLiteral("标题"))}, {});
    // 待下载 / 排队态没有进程可杀：暂停不适用（服务层也只暂停在飞的）。
    model.applyPaused(kPlatform, QStringLiteral("abc"));
    QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(),
             EntryListModel::statePending);
}

void TstEntryList::pauseSupportedFollowsDisplayedBackendAndOverride()
{
    EntryListModel model;
    model.setPauseCapableBackends({BackendId::YtDlp});
    const auto candidate = entry(QStringLiteral("abc"), QStringLiteral("标题"));
    model.sync({withTwoRoutes(candidate)}, {});
    // 路由默认是 douyin-downloader：不支持暂停（三路灰掉 + 原因 tooltip）。
    QVERIFY(!roleAt(model, 0, EntryListModel::PauseSupportedRole).toBool());
    // 用户覆盖到 yt-dlp：能力随出处那一格的选择走。
    model.setBackendChoice(0, 1);
    QVERIFY(roleAt(model, 0, EntryListModel::PauseSupportedRole).toBool());

    // 库行认既成事实的出处；没有出处的行（routes 空）不支持。
    EntryListModel libraryModel;
    libraryModel.setPauseCapableBackends({BackendId::YtDlp});
    libraryModel.sync({}, {ingested(candidate)});
    QVERIFY(libraryModel.data(libraryModel.index(0), EntryListModel::PauseSupportedRole).toBool());
    EntryListModel bareModel;
    bareModel.setPauseCapableBackends({BackendId::YtDlp});
    bareModel.sync({candidate}, {});
    QVERIFY(!roleAt(bareModel, 0, EntryListModel::PauseSupportedRole).toBool());
}

void TstEntryList::groupedPreviewSelectsEpisodesAndCountsDirectTasksSeparately()
{
    EntryListModel model;
    const QList<ResolveGroup> groups{{QUrl("https://example.com/list"), 3},
                                    {QUrl("https://www.douyin.com/user/a"), 1}};
    auto first = withTwoRoutes(entry("a", "First"));
    first.sourceGroup = 0;
    auto second = withOneRoute(entry("b", "Second"));
    second.sourceGroup = 0;
    auto known = withOneRoute(entry("c", "In library"));
    known.sourceGroup = 0;
    known.processed = true;
    auto direct = withTwoRoutes(entry("url-hash", "Profile"));
    direct.sourceGroup = 1;
    direct.urlOnly = true;
    model.syncGrouped(groups, {first, second, known, direct}, {});
    QCOMPARE(model.rowCount(), 6);
    QVERIFY(roleAt(model, 0, EntryListModel::GroupHeaderRole).toBool());
    QCOMPARE(model.selectedCount(), 3);
    QCOMPARE(model.selectedDirectCount(), 1);
    QVERIFY(!selectableAt(model, 3));
    QCOMPARE(roleAt(model, 3, EntryListModel::PreviewStatusRole).toString(), QStringLiteral("已入库"));
    model.setGroupSelected(0, false);
    QCOMPARE(model.selectedCount(), 1);
    model.setSelected(1, true);
    model.setBackendChoice(1, 1);
    model.toggleGroup(0);
    QCOMPARE(model.rowCount(), 3);
    QCOMPARE(model.selectedRequests().size(), 2);
    QCOMPARE(model.selectedRequests().first().backend, BackendId::YtDlp);
    model.syncGrouped(groups, {first, second, known}, {});
    QCOMPARE(model.selectedCount(), 1);
    QCOMPARE(model.selectedDirectCount(), 0);
    model.toggleGroup(0);
    QCOMPARE(model.rowCount(), 4);
    QVERIFY(!selectedAt(model, 2));
}

void TstEntryList::appendKeepsFilteredSelectionAndRetryTarget()
{
    EntryListModel model;
    auto first = withOneRoute(entry("a", "First"));
    auto second = withOneRoute(entry("b", "Second"));
    model.sync({first, second}, {}, false);
    model.setSelected(0, false);
    model.setSearchText("First");
    first.sourceGroup = second.sourceGroup = 0;
    auto third = withOneRoute(entry("c", "Third"));
    third.sourceGroup = 2;
    const QList<ResolveGroup> groups{{QUrl("https://example.org/list"), 2},
                                    {QUrl("https://example.org/broken"), -1, 0, "failed"},
                                    {QUrl("https://example.org/third"), 1}};
    model.syncGrouped(groups, {first, second, third}, {});
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(model.selectedCount(), 2);
    QVERIFY(!model.allVisibleSelected());
    model.toggleGroup(0);
    model.setAllVisibleSelected(true);
    QCOMPARE(model.selectedCount(), 3);
    model.setAllVisibleSelected(false);
    QCOMPARE(model.selectedCount(), 2);
    model.setSearchText({});
    QCOMPARE(roleAt(model, 1, EntryListModel::SourceGroupRole).toInt(), 1);
    model.toggleGroup(0);
    QCOMPARE(roleAt(model, 3, EntryListModel::SourceGroupRole).toInt(), 1);
    QVERIFY(!selectedAt(model, 1));
    QVERIFY(selectedAt(model, 2));
}

void TstEntryList::groupedPreviewDistinguishesSourcesAndExistingDownloads()
{
    EntryListModel model;
    const QList<ResolveGroup> groups{{QUrl("https://example.org/watch?v=1&token=secret"), 1},
                                    {QUrl("https://example.org/watch?v=2"), 1},
                                    {QUrl("https://example.org/empty"), 0},
                                    {QUrl("https://example.org/broken"), -1, 0, "failed"}};
    auto first = withOneRoute(entry("a", "One"));
    auto second = withOneRoute(entry("b", "Two"));
    first.sourceGroup = 0;
    second.sourceGroup = 1;
    model.syncGrouped(groups, {first, second}, {{dedupeKey(first.entry), ActiveDownload::Paused},
                                                {dedupeKey(second.entry), ActiveDownload::Downloading}});
    const auto source = roleAt(model, 0, EntryListModel::TitleRole).toString();
    QVERIFY(!source.contains("secret"));
    QVERIFY(source != roleAt(model, 2, EntryListModel::TitleRole).toString());
    QCOMPARE(model.selectedCount(), 0);
    QCOMPARE(roleAt(model, 1, EntryListModel::PreviewStatusRole).toString(), QStringLiteral("已暂停"));
    QCOMPARE(roleAt(model, 3, EntryListModel::PreviewStatusRole).toString(), QStringLiteral("下载中"));
    QCOMPARE(roleAt(model, 4, EntryListModel::PreviewStatusRole).toString(), QStringLiteral("解析出 0 条"));
    QVERIFY(roleAt(model, 5, EntryListModel::PreviewStatusRole).toString().contains("failed"));
}

void TstEntryList::groupedBackendChoiceControlsTiersAndFollowsAcceptedRow()
{
    QTemporaryDir dir;
    ApplicationService service(MediaLibrary{dir.path()});
    DouyinAdapter direct({}, {}, dir.path());
    service.addAdapter(&direct);
    QVERIFY(service.resolveUrls({QUrl("https://www.douyin.com/video/111"),
                                 QUrl("https://www.douyin.com/video/222")}));
    EntryListModel preview;
    auto one = withTwoRoutes(entry("a", "One"));
    one.sourceGroup = 0;
    auto two = withOneRoute(entry("b", "Two"));
    two.sourceGroup = 1;
    preview.syncGrouped(service.resolveGroups(), {one, two}, {});
    service.setPreviewBackends(preview.selectedBackends());
    QVERIFY(!service.mediaTypeSupport(MediaType::Audio).supported);
    preview.setGroupSelected(0, false);
    service.setPreviewBackends(preview.selectedBackends());
    QVERIFY(service.mediaTypeSupport(MediaType::Audio).supported);
    preview.setGroupSelected(0, true);
    preview.setBackendChoice(1, 1);
    QCOMPARE(preview.selectedBackends(), QList<BackendId>{BackendId::YtDlp});
    EntryListModel main;
    main.sync({one, two}, {});
    main.markQueuedFor(preview.selectedRequests());
    QCOMPARE(main.backendChoiceAt(0), BackendId::YtDlp);
    preview.syncGrouped(service.resolveGroups(), {one, two}, {}, true);
    QCOMPARE(preview.selectedRequests().first().backend, BackendId::DouyinDownloader);
}

void TstEntryList::synchronousFailureRemainsVisible()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    DouyinAdapter adapter({}, {}, temp.path());
    ApplicationService service{MediaLibrary{temp.path()}};
    service.addAdapter(&adapter);
    EntryListModel model;
    model.setSelectionEnabled(false);
    connect(&service, &ApplicationService::downloadsAccepted, &model,
            [&](const auto &requests) { model.markQueuedFor(requests); });
    connect(&service, &ApplicationService::downloadStarted, &model, &EntryListModel::applyStarted);
    connect(&service, &ApplicationService::downloadFailed, &model, &EntryListModel::applyFailure);
    QVERIFY(service.resolveUrl(QUrl("https://www.douyin.com/video/123")));
    model.sync(service.resolvedEntries(), {});
    for (int attempt = 0; attempt < 2; ++attempt) {
        QCOMPARE(service.downloadBatch(smartModeRequests(service.resolvedEntries()), {}).size(), 1);
        QCOMPARE(roleAt(model, 0, EntryListModel::DownloadStateRole).toString(), QStringLiteral("failed"));
        QVERIFY(!roleAt(model, 0, EntryListModel::FailureReasonRole).toString().isEmpty());
    }
}

QTEST_GUILESS_MAIN(TstEntryList)

#include "tst_entrylist.moc"
