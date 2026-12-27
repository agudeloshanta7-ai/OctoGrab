#include <QDate>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>

#include <QtTest>

#include <core/applicationservice.h>
#include <core/backendadapter.h>
#include <core/mediaentry.h>
#include <core/tier.h>
#include <core/ytdlpadapter.h>
#include <core/ytdlpoutput.h>

using namespace octograb;

namespace {

const QUrl kYouTubeUrl{QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ")};
const QString kPlatform = QStringLiteral("youtube");
const QString kContentId = QStringLiteral("dQw4w9WgXcQ");

// 合集两份 fixture 的请求 URL 与合集名。录制时截了前三条（见 fixtures/ytdlp/record.py）。
const QUrl kPlaylistUrl{
    QStringLiteral("https://www.youtube.com/playlist?list=PLlaN88a7y2_qHDbY9eQbuNTAuEJUSEeuu")};
const QUrl kChannelUrl{QStringLiteral("https://www.youtube.com/@RickAstleyYT/videos")};
const QString kPlaylistTitle = QStringLiteral("Rick Astley Live at The O2");
const QString kChannelTitle = QStringLiteral("Rick Astley - Videos");

// 录制 fixture 的目录由 CMake 以 OCTOGRAB_FIXTURE_DIR 传进来，测试不联网、不复制文件。
QByteArray readFixture(const char *relativePath)
{
    QFile file{QDir{QStringLiteral(OCTOGRAB_FIXTURE_DIR)}.filePath(QString::fromUtf8(relativePath))};
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

QByteArray firstLineStartingWith(const QByteArray &log, const char *prefix)
{
    for (const QByteArray &line : log.split('\n')) {
        if (line.startsWith(prefix))
            return line.trimmed();
    }
    return {};
}

// -f 后面那一个参数就是档位翻译的结果。
QString formatSelectorFor(const TierSelection &tier)
{
    const QStringList arguments = ytdlp::downloadArguments(tier,
                                                           QDir::tempPath(),
                                                           QStringLiteral("result.txt"),
                                                           kYouTubeUrl,
                                                           QString());
    return arguments.value(arguments.indexOf(QStringLiteral("-f")) + 1);
}

} // namespace

class TstYtDlpAdapter : public QObject
{
    Q_OBJECT

private slots:
    void webDownloadUsesOwnKeyAndPrivateOptions();
    void cctvPlayerPlaylistUsesMatchingPage();
    void missingFragmentReportsIncompleteVideo();
    void onlyTemporaryDownloadFailuresAllowAutomaticRetry();
    void renewedPlaylistStartsCleanAndRejectsSkippedFragments();
    void directPlaylistUsesStrictPrivateDownload();
    void dumpJsonFixtureProducesEntryWithRealMetadata();
    void fpsRoundsToWholeFramesAndZeroOrAbsentStaysEmpty();
    void dumpJsonSkipsLinesThatAreNotInfoObjects();
    void playlistDumpJsonYieldsEveryEntryWithItsCollection();
    void channelDumpJsonReportsTheCollectionAsAChannel();
    void singleLinkCarriesNoCollection();
    void collectionIdAndIndexStayEmptyWhenNotReported();
    void progressFixtureProducesProgressEvents();
    void progressFixtureNonProgressLinesAreIgnored();
    void tierSelectionTranslatesToFormatArguments();
    void downloadArgumentsCarryStagingAndResultFile();
    void downloadArgumentsCarryFfmpegLocationOnlyWhenSet();
    void missingProductBlamesFfmpegOnlyWhenTheMergeWarningIsThere();
    void resolveArgumentsAskForTheWholeCollection();
    void tierFormatsPickBestVideoPerCapWithCodecAndProtocolPreference();
    void tierFormatsFallBackToLowerHeightWhenCapUnreachable();
    void tierFormatsEstimateSizeFromTbrWhenNotReported();
    void tierFormatsPreferStandardAudioOverDrcAndExcludeStoryboards();
    void tierFormatsEmptyWhenNoFormatsAndCombinedOnlySitePinsSingleId();
    void pinnedDownloadArgumentsCarryIdsWithCapFallback();
    void pinnedFormatOnlyWhenEntryOptsInAndTierIsVideo();
    void subtitleCandidatesComeFromManualSubtitlesOnly();
    void subtitleArgumentsWriteSrtOnlyWhenLanguagesRequested();
    void downloadArgumentsCarrySubtitlesBeforeTheUrl();
    void stagedSubtitleFilesPicksOnlyThisContentSrts();
    // v0.3 票 09：取消下载要删净这条内容的半截产物（.part / .ytdl / 分流 / 字幕 / 结果文件）。
    void stagedFilesForContentPicksEverythingBelongingToThisId();
    void subtitlePresetExpandsToGlobsOrTheEntryCandidates();
    // v0.3 票 08：下载代理与限速（设置窗「连接」类）。参数构造是纯函数，照钉死/字幕先例。
    void proxyTypeNamesRoundTripAndUnknownIsRejected();
    void proxyUrlCarriesSchemeCredentialsAndPort();
    void proxyUrlRejectsEmptyHostAndBadPort();
    void limitRateNormalizesNumbersAndSuffixes();
    void limitRateRejectsWhatYtdlpCannotParse();
    void resolveAndDownloadArgumentsCarryProxyBeforeTheUrl();
    void downloadArgumentsCarryLimitRateButResolveDoesNot();
    void loginRequirementIsNotReportedAsInvisibleContent();
    void unsupportedPrivateAndNetworkFailuresGetTheirOwnReasons();
    void reasonsStayWithinTwoSentencesAndNeverQuoteTheBackend();
    // v0.3 票 09：暂停/恢复/取消的杀进程接缝（起假 yt-dlp 真进程，照 fakeffmpeg 先例）。
    void cleanup();
    void pauseKillsTheProcessSilentlyAndKeepsThePartFile();
    void cancelDiscardsEveryStagedFileOfTheContent();
    void restartReusesOnlyTheOriginalTaskDirectory();
    void savingExitStopsTheWriterAndResumesOnConsent_data()
    {
        QTest::addColumn<QByteArray>("mode");
        QTest::newRow("direct") << QByteArray("run");
#ifdef Q_OS_WIN
        QTest::newRow("helper") << QByteArray("helper");
#endif
    }
    void savingExitStopsTheWriterAndResumesOnConsent();
    void resumeRerunsTheSameCommandAndCompletes();
    void pauseDuringMergeSelfHealsOnResume();
    void cancellationWithoutOwnershipPreservesFiles();
    void cleanupEstimateExcludesUnrelatedAndCompleteFiles();
    void cleanupDoesNotClaimAnotherTasksStreamName();
    void cleanupIsolatesSameIdAcrossPlatforms();
    void redownloadRightAfterCancelKeepsItsOwnFiles();
};

// 适配器接缝：给定录制的真实后端输出，产出的条目是什么。
// 断言的是视频固有的元数据（ID、标题、作者、时长、上传日期、分辨率）——它们在重录后不变。
// 大小只断言存在且为正：filesize_approx 是上游的估算，会随 YouTube 重新转码漂移。
void TstYtDlpAdapter::dumpJsonFixtureProducesEntryWithRealMetadata()
{
    const QByteArray output = readFixture("ytdlp/youtube-watch-dump-json.json");
    QVERIFY(!output.isEmpty());

    const QList<MediaEntry> entries = ytdlp::parseDumpJson(output, kYouTubeUrl);
    QCOMPARE(entries.size(), qsizetype{1});

    const MediaEntry &entry = entries.first();
    QCOMPARE(entry.platform, kPlatform);
    QCOMPARE(entry.contentId, kContentId);
    QCOMPARE(entry.title,
             QStringLiteral("Rick Astley - Never Gonna Give You Up (Official Video) (4K Remaster)"));
    QCOMPARE(entry.author, QStringLiteral("Rick Astley"));
    QCOMPARE(entry.sourceUrl, kYouTubeUrl);
    QVERIFY(entry.mediaType == MediaType::Video);

    QVERIFY(entry.durationSeconds.has_value());
    QCOMPARE(*entry.durationSeconds, qint64{213});
    QVERIFY(entry.resolutionHeight.has_value());
    QCOMPARE(*entry.resolutionHeight, 2160);
    QVERIFY(entry.fps.has_value());
    QCOMPARE(*entry.fps, 25);
    QVERIFY(entry.uploadDate.has_value());
    // 具名变量而不是就地 QDate{2009, 10, 25}：QCOMPARE 是宏，构造参数里的逗号会被当成宏分隔符。
    const QDate expectedUploadDate{2009, 10, 25};
    QCOMPARE(*entry.uploadDate, expectedUploadDate);
    QVERIFY(entry.sizeBytes.has_value());
    QVERIFY(*entry.sizeBytes > 0);

    // 缩略图断言两件事：是这条内容的远端地址（地址里带内容 ID），且是本机能解的格式——
    // 上游首选的 maxresdefault.webp 在 Qt 6.8 的 msvc 构建上解不了（没有 WebP 插件），
    // 解析器得从 thumbnails[] 里挑一个 jpeg 变体，否则条目行永远停在占位骨架上。
    QVERIFY(entry.thumbnailUrl.isValid());
    QCOMPARE(entry.thumbnailUrl.scheme(), QStringLiteral("https"));
    QVERIFY(entry.thumbnailUrl.toString().contains(kContentId));
    QVERIFY(entry.thumbnailUrl.path().endsWith(QStringLiteral(".jpg")));

    // 解析出来还没入库。
    QVERIFY(!entry.provenance.has_value());
    QVERIFY(entry.libraryPath.isEmpty());
}

// 帧率上游报浮点（29.97 / 59.94 常见），界面数值列只收整数帧（4KVD+ 同样显 30fps / 60fps）。
// 0 与缺失都按「没报」处理：0 fps 的视频不存在，写 0fps 是编造值。
void TstYtDlpAdapter::fpsRoundsToWholeFramesAndZeroOrAbsentStaysEmpty()
{
    const QByteArray output =
        "{\"extractor\":\"youtube\",\"id\":\"a\",\"title\":\"A\",\"fps\":29.97}\n"
        "{\"extractor\":\"youtube\",\"id\":\"b\",\"title\":\"B\",\"fps\":60}\n"
        "{\"extractor\":\"youtube\",\"id\":\"c\",\"title\":\"C\",\"fps\":0}\n"
        "{\"extractor\":\"youtube\",\"id\":\"d\",\"title\":\"D\"}\n"
        "{\"extractor\":\"youtube\",\"id\":\"e\",\"title\":\"E\",\"fps\":0.4}\n";
    const QList<MediaEntry> entries = ytdlp::parseDumpJson(output, kYouTubeUrl);
    QCOMPARE(entries.size(), qsizetype{5});
    QVERIFY(entries[0].fps.has_value());
    QCOMPARE(*entries[0].fps, 30);
    QVERIFY(entries[1].fps.has_value());
    QCOMPARE(*entries[1].fps, 60);
    QVERIFY(!entries[2].fps.has_value());
    QVERIFY(!entries[3].fps.has_value());
    // 取整后是 0 也按没报：门在取整之后，不在取整之前。
    QVERIFY(!entries[4].fps.has_value());
}

// 同一份解析器喂另一种真实输出（进度日志）：一行都不该被当成条目，也不该崩。
void TstYtDlpAdapter::dumpJsonSkipsLinesThatAreNotInfoObjects()
{
    const QByteArray log = readFixture("ytdlp/download-progress.log");
    QVERIFY(!log.isEmpty());
    QVERIFY(ytdlp::parseDumpJson(log, kYouTubeUrl).isEmpty());
}

// 合集解析（票 05 验收项 1）：一条播放列表 URL 出多条条目，每条元数据完整、各带自己的
// sourceUrl，并且都知道自己属于哪个合集。完整模式（不加 --flat-playlist）录制，所以
// 大小、分辨率与上传日期都该在——「元数据完整」这条验收项说的就是这些字段不是空的。
void TstYtDlpAdapter::playlistDumpJsonYieldsEveryEntryWithItsCollection()
{
    const QByteArray output = readFixture("ytdlp/youtube-playlist-dump-json.jsonl");
    QVERIFY(!output.isEmpty());

    const QList<MediaEntry> entries = ytdlp::parseDumpJson(output, kPlaylistUrl);
    QCOMPARE(entries.size(), qsizetype{3});

    QStringList contentIds;
    int position = 0;
    for (const MediaEntry &entry : entries) {
        QCOMPARE(entry.platform, kPlatform);
        QVERIFY(!entry.contentId.isEmpty());
        QVERIFY(!entry.title.isEmpty());
        QCOMPARE(entry.author, QStringLiteral("Rick Astley"));
        // 每条指向它自己那条视频，不是请求 URL：下载与重新路由都靠它。
        QVERIFY(entry.sourceUrl.isValid());
        QVERIFY(entry.sourceUrl.toString().contains(entry.contentId));

        QVERIFY(entry.durationSeconds.has_value());
        QVERIFY(*entry.durationSeconds > 0);
        QVERIFY(entry.sizeBytes.has_value());
        QVERIFY(*entry.sizeBytes > 0);
        QVERIFY(entry.resolutionHeight.has_value());
        QCOMPARE(*entry.resolutionHeight, 1080);
        QVERIFY(entry.uploadDate.has_value());
        QVERIFY(entry.thumbnailUrl.isValid());

        QVERIFY(entry.collection.has_value());
        QVERIFY(entry.collection->kind == CollectionKind::Playlist);
        QCOMPARE(entry.collection->title, kPlaylistTitle);
        // 合集 ID 与合集内序号（v0.6 票 02）：fixture 三条的 playlist_index 依次 1/2/3。
        QCOMPARE(entry.collection->id,
                 std::optional{QStringLiteral("PLlaN88a7y2_qHDbY9eQbuNTAuEJUSEeuu")});
        QCOMPARE(entry.collection->index, std::optional{++position});

        contentIds << entry.contentId;
    }

    // 三条是不同的内容，不是同一条被解析了三遍。
    QCOMPARE(contentIds.size(), 3);
    QCOMPARE(contentIds.at(0), QStringLiteral("PXC_PYeB6F8"));
    QCOMPARE(contentIds.at(1), QStringLiteral("LaOUkDBDjW8"));
    QCOMPARE(contentIds.at(2), QStringLiteral("wvr7-pDJUOA"));
}

// 频道与播放列表在 yt-dlp 的输出里形状一样，区别只在 playlist_id 等不等于 channel_id
//（录制时实测：频道 URL 两者相等，播放列表 URL 不等）。「频道」这个分类全靠这一条判据，
// 判错了两个 tab 就会互相串。
void TstYtDlpAdapter::channelDumpJsonReportsTheCollectionAsAChannel()
{
    const QByteArray output = readFixture("ytdlp/youtube-channel-dump-json.jsonl");
    QVERIFY(!output.isEmpty());

    const QList<MediaEntry> entries = ytdlp::parseDumpJson(output, kChannelUrl);
    QCOMPARE(entries.size(), qsizetype{3});

    int position = 0;
    for (const MediaEntry &entry : entries) {
        QVERIFY(entry.collection.has_value());
        QVERIFY(entry.collection->kind == CollectionKind::Channel);
        QCOMPARE(entry.collection->title, kChannelTitle);
        // 频道判据成立时 ID 就是 channel_id；序号与播放列表同形状（fixture 依次 1/2/3）。
        QCOMPARE(entry.collection->id,
                 std::optional{QStringLiteral("UCuAXFkgsw1L7xaCfnd5JJOw")});
        QCOMPARE(entry.collection->index, std::optional{++position});
    }

    // 同一条内容从频道 URL 与播放列表 URL 解析出来，去重键是同一个：
    // 键是平台 + 内容 ID，不含合集，所以重跑另一个合集不会把它当成新的。
    const QList<MediaEntry> fromPlaylist =
        ytdlp::parseDumpJson(readFixture("ytdlp/youtube-playlist-dump-json.jsonl"), kPlaylistUrl);
    QCOMPARE(fromPlaylist.size(), entries.size());
    for (int index = 0; index < entries.size(); ++index) {
        QCOMPARE(entries.at(index).platform, fromPlaylist.at(index).platform);
        QCOMPARE(entries.at(index).contentId, fromPlaylist.at(index).contentId);
    }
}

// 单条链接解析出来的条目没有合集：字段缺失就是「后端没报」，不猜一个出来。
// 猜出来的合集会让这条内容出现在「播放列表」分类下，而库里并没有那个播放列表。
void TstYtDlpAdapter::singleLinkCarriesNoCollection()
{
    const QList<MediaEntry> entries =
        ytdlp::parseDumpJson(readFixture("ytdlp/youtube-watch-dump-json.json"), kYouTubeUrl);
    QCOMPARE(entries.size(), qsizetype{1});
    QVERIFY(!entries.first().collection.has_value());
}

// ID 与序号的缺值门（v0.6 票 02）：后端没报就留空，不猜。playlist_id 缺失时频道判据
// 无从判起，照旧回落播放列表；playlist_index 缺失、0 或非数字都按「没报」（与 fps 同一条门）。
void TstYtDlpAdapter::collectionIdAndIndexStayEmptyWhenNotReported()
{
    const QByteArray output =
        "{\"extractor\":\"youtube\",\"id\":\"a\",\"title\":\"A\",\"playlist_title\":\"P\",\"playlist_index\":2}\n"
        "{\"extractor\":\"youtube\",\"id\":\"b\",\"title\":\"B\",\"playlist_title\":\"P\",\"playlist_id\":\"PL1\"}\n"
        "{\"extractor\":\"youtube\",\"id\":\"c\",\"title\":\"C\",\"playlist_title\":\"P\",\"playlist_id\":\"PL1\",\"playlist_index\":0}\n"
        "{\"extractor\":\"youtube\",\"id\":\"d\",\"title\":\"D\",\"playlist_title\":\"P\",\"playlist_id\":\"PL1\",\"playlist_index\":\"2\"}\n";
    const QList<MediaEntry> entries = ytdlp::parseDumpJson(output, kPlaylistUrl);
    QCOMPARE(entries.size(), qsizetype{4});

    QVERIFY(entries[0].collection->kind == CollectionKind::Playlist);
    QVERIFY(!entries[0].collection->id.has_value());
    QCOMPARE(entries[0].collection->index, std::optional{2});

    QCOMPARE(entries[1].collection->id, std::optional{QStringLiteral("PL1")});
    QVERIFY(!entries[1].collection->index.has_value());
    QVERIFY(!entries[2].collection->index.has_value());
    QVERIFY(!entries[3].collection->index.has_value());
}

void TstYtDlpAdapter::progressFixtureProducesProgressEvents()
{
    const QByteArray log = readFixture("ytdlp/download-progress.log");
    QVERIFY(!log.isEmpty());

    QList<DownloadProgress> events;
    for (const QByteArray &line : log.split('\n')) {
        if (auto progress = ytdlp::parseProgressLine(QString::fromUtf8(line)))
            events.append(*progress);
    }

    // 至少两段（视频 + 音频）各有进度；具体行数每次重录都会变，不断言。
    QVERIFY(events.size() >= 2);

    for (const DownloadProgress &progress : events) {
        QCOMPARE(progress.platform, kPlatform);
        QCOMPARE(progress.contentId, kContentId);
        QVERIFY(progress.downloadedBytes >= 0);
        if (progress.totalBytes.has_value())
            QVERIFY(*progress.totalBytes >= progress.downloadedBytes);
    }

    // 第一条进度行：字段顺序错了（比如把估算值当成总大小）这里就会露出来。
    const DownloadProgress first = events.first();
    QVERIFY(first.totalBytes.has_value());
    QVERIFY(*first.totalBytes > 0);
    QVERIFY(first.bytesPerSecond.has_value());
    QVERIFY(*first.bytesPerSecond > 0.0);

    const QByteArray firstLine = firstLineStartingWith(log, "downloading|");
    QVERIFY(!firstLine.isEmpty());
    const QList<QByteArray> fields = firstLine.split('|');
    QCOMPARE(first.downloadedBytes, fields.at(1).toLongLong());
    QCOMPARE(*first.totalBytes, fields.at(2).toLongLong());
}

// yt-dlp 自己打的行与 finished 行都不产事件：前者是噪音，后者在多格式合并时会在中途出现，
// 当成完成会让进度条提前跳到 100%。
void TstYtDlpAdapter::progressFixtureNonProgressLinesAreIgnored()
{
    const QByteArray log = readFixture("ytdlp/download-progress.log");
    QVERIFY(!log.isEmpty());

    bool sawNoise = false;
    bool sawFinished = false;
    for (const QByteArray &line : log.split('\n')) {
        const QByteArray trimmed = line.trimmed();
        if (trimmed.startsWith("downloading|"))
            continue;

        QVERIFY2(!ytdlp::parseProgressLine(QString::fromUtf8(trimmed)).has_value(),
                 trimmed.constData());
        sawFinished = sawFinished || trimmed.startsWith("finished|");
        sawNoise = sawNoise || trimmed.startsWith('[');
    }

    // 上面这个循环真扫到了它该扫的两种行，而不是碰巧一份空日志全过。
    QVERIFY(sawNoise);
    QVERIFY(sawFinished);
}

void TstYtDlpAdapter::tierSelectionTranslatesToFormatArguments()
{
    // 1080p 档必须是 1080p 上限，视频与音频两侧都封顶，否则 bestaudio 会把整体拉回最高。
    QCOMPARE(formatSelectorFor(TierSelection{MediaType::Video, QualityTier::Resolution1080}),
             QStringLiteral("bestvideo[height<=1080]+bestaudio/best[height<=1080]"));
    QCOMPARE(formatSelectorFor(TierSelection{MediaType::Video, QualityTier::Resolution2160}),
             QStringLiteral("bestvideo[height<=2160]+bestaudio/best[height<=2160]"));
    QCOMPARE(formatSelectorFor(TierSelection{MediaType::Video, QualityTier::Resolution720}),
             QStringLiteral("bestvideo[height<=720]+bestaudio/best[height<=720]"));

    // yt-dlp 的默认选择器就是「最高可用」，所以原始档与最高可用档在它这里同值。
    const QString best = QStringLiteral("bestvideo*+bestaudio/best");
    QCOMPARE(formatSelectorFor(TierSelection{MediaType::Video, QualityTier::BestAvailable}), best);
    QCOMPARE(formatSelectorFor(TierSelection{MediaType::Video, QualityTier::Original}), best);

    // 音频档不看画质档：分辨率对纯音频没有意义。
    const QString audio = QStringLiteral("bestaudio/best");
    QCOMPARE(formatSelectorFor(TierSelection{MediaType::Audio, QualityTier::BestAvailable}), audio);
    QCOMPARE(formatSelectorFor(TierSelection{MediaType::Audio, QualityTier::Resolution720}), audio);

    // 翻译结果确实落在 -f 上，且只有一个 -f。
    const QStringList arguments = ytdlp::downloadArguments(
        TierSelection{MediaType::Video, QualityTier::Resolution1080},
        QDir::tempPath(),
        QStringLiteral("result.txt"),
        kYouTubeUrl,
        QString());
    QCOMPARE(arguments.count(QStringLiteral("-f")), 1);
}

void TstYtDlpAdapter::downloadArgumentsCarryStagingAndResultFile()
{
    const QString staging = QDir::tempPath();
    const QString resultFile = QDir{staging}.filePath(QStringLiteral("dQw4w9WgXcQ.result"));

    const QStringList arguments = ytdlp::downloadArguments(
        TierSelection{MediaType::Video, QualityTier::Resolution1080}, staging, resultFile,
        kYouTubeUrl, QString());

    // 一行一条进度，不然读到的是被回车覆写的同一行。
    QVERIFY(arguments.contains(QStringLiteral("--newline")));
    // --print 会吞掉进度，只能走 --print-to-file 把最终产物路径单独落一个文件。
    const int printIndex = arguments.indexOf(QStringLiteral("--print-to-file"));
    QVERIFY(printIndex >= 0);
    QCOMPARE(arguments.value(printIndex + 1), QStringLiteral("after_move:filepath"));
    QCOMPARE(arguments.value(printIndex + 2), resultFile);
    QVERIFY(!arguments.contains(QStringLiteral("--print")));

    // 临时区里的输出名由内容 ID 决定，扩展名交给 yt-dlp。
    const int outputIndex = arguments.indexOf(QStringLiteral("-o"));
    QVERIFY(outputIndex >= 0);
    QCOMPARE(arguments.value(outputIndex + 1),
             QDir{staging}.filePath(QStringLiteral("%(id)s.%(ext)s")));

    // URL 必须是最后一个：混在中间会被 yt-dlp 当成第二个位置参数。
    QCOMPARE(arguments.last(), kYouTubeUrl.toString());
}

// 合并依赖按目录递：yt-dlp 找不到 ffmpeg 时多流视频「下完了但合不起来」、还以 0 退出
// （2026-11-04 实机）。空串 = 没有托管副本，那时不传，让 yt-dlp 照旧在 PATH 上找。
void TstYtDlpAdapter::downloadArgumentsCarryFfmpegLocationOnlyWhenSet()
{
    const TierSelection tier{MediaType::Video, QualityTier::Resolution1080};
    const QStringList without = ytdlp::downloadArguments(tier, QDir::tempPath(),
                                                         QStringLiteral("result.txt"),
                                                         kYouTubeUrl, QString());
    QVERIFY(!without.contains(QStringLiteral("--ffmpeg-location")));

    const QStringList with = ytdlp::downloadArguments(tier, QDir::tempPath(),
                                                      QStringLiteral("result.txt"), kYouTubeUrl,
                                                      QStringLiteral("C:/managed/ffmpeg/ffmpeg.exe"));
    const int index = with.indexOf(QStringLiteral("--ffmpeg-location"));
    QVERIFY(index >= 0);
    QCOMPARE(with.value(index + 1), QStringLiteral("C:/managed/ffmpeg/ffmpeg.exe"));
    // URL 仍然在最后：--ffmpeg-location 不该把它挤出末位。
    QCOMPARE(with.last(), kYouTubeUrl.toString());
}

void TstYtDlpAdapter::missingProductBlamesFfmpegOnlyWhenTheMergeWarningIsThere()
{
    const QString reason = ytdlp::productMissingReason(
        QStringLiteral("WARNING: You have requested merging of multiple formats but ffmpeg is not "
                       "installed. The formats won't be merged"));
    QVERIFY(reason.contains(QStringLiteral("ffmpeg")));
    QVERIFY(reason.contains(QStringLiteral("设置里")));
    // 两句封顶：<出了什么>。<你可以怎么办>。（ui.md）
    QCOMPARE(reason.count(u'。'), 2);

    // 没有这个锚点就只能如实说没取到产物：怪到 ffmpeg 头上是一条假指引。
    const QString generic = ytdlp::productMissingReason(QStringLiteral("[download] 100% of 75.9MiB"));
    QVERIFY(generic.contains(QStringLiteral("临时区")));
    QVERIFY(!generic.contains(QStringLiteral("ffmpeg")));
    QCOMPARE(generic.count(u'。'), 2);
}

// 票 05 起解析不再限定单条：合集类 URL 要展开成条目列表，所以 --no-playlist 从解析参数里
// 下去（它正是「只吃单链接」那一半）。代价是 watch?v=X&list=PL 这种链接也会展开成整个
// 播放列表——那是 yt-dlp 自己的默认读法，2026-10-30 在本机实测确认（三条全出）。
// 下载那一边仍然带 --no-playlist：下载永远按条目走，一条条目的 sourceUrl 万一带着
// list= 参数，也不该一次拉下整个合集。
void TstYtDlpAdapter::resolveArgumentsAskForTheWholeCollection()
{
    const QStringList arguments = ytdlp::resolveArguments(kPlaylistUrl);

    QVERIFY(arguments.contains(QStringLiteral("--dump-json")));
    QVERIFY(!arguments.contains(QStringLiteral("--no-playlist")));
    // flat 模式快，但报不出大小、分辨率与上传日期，验收项「元数据完整」就不成立。
    QVERIFY(!arguments.contains(QStringLiteral("--flat-playlist")));
    QCOMPARE(arguments.last(), kPlaylistUrl.toString());

    QVERIFY(ytdlp::downloadArguments(TierSelection{}, QDir::tempPath(),
                                     QStringLiteral("result.txt"), kYouTubeUrl, QString())
                .contains(QStringLiteral("--no-playlist")));
}

// 票 04 留到票 07 的那个坑：解析失败一律说"检查它是否指向一条公开的内容"，
// 而"要登录态"与"内容真的不可见"的出路完全不同。抖音那一条特征串是 2026-10-27
// 在本机实测到的 yt-dlp 原文，不是拼出来的。
//
// 抖音那一句的出路在票 17 改过：直投之后抖音链接默认不再经过 yt-dlp，走到这里说明用户
// 手动把行上出处覆盖成了 yt-dlp、或在设置窗把路由默认表改了过去。所以指引不是「去设置里
// 登录」（那份登录态在抖音那侧，yt-dlp 拿不到），而是「把出处换回 douyin-downloader」。
void TstYtDlpAdapter::loginRequirementIsNotReportedAsInvisibleContent()
{
    const QString reason = ytdlp::resolveFailureReason(
        QStringLiteral("ERROR: [Douyin] 7412345678901234567: Fresh cookies (not necessarily "
                       "logged in) are needed to extract information for this URL"),
        QStringLiteral("douyin"));

    QVERIFY(ytdlp::classifyFailure(QStringLiteral("Fresh cookies are needed"))
            == ytdlp::FailureKind::LoginRequired);
    QVERIFY(reason.contains(QStringLiteral("登录态")));
    // 修复入口要点到具体位置，不然"要有登录态"这句话对用户没有任何可操作性。
    QVERIFY(reason.contains(QStringLiteral("出处")));
    QVERIFY(reason.contains(QStringLiteral("douyin-downloader")));
    // 不许把它说成内容不可见——那是另一条出路。
    QVERIFY(!reason.contains(QStringLiteral("私密")));

    // 别的平台没有这个后端可换，所以那一句仍然是「换一条不登录也能打开的链接」。
    const QString other = ytdlp::resolveFailureReason(
        QStringLiteral("ERROR: Fresh cookies are needed"), QStringLiteral("youtube"));
    QVERIFY(other.contains(QStringLiteral("登录态")));
    QVERIFY(!other.contains(QStringLiteral("douyin-downloader")));
}

void TstYtDlpAdapter::unsupportedPrivateAndNetworkFailuresGetTheirOwnReasons()
{
    QVERIFY(ytdlp::classifyFailure(QStringLiteral("ERROR: Unsupported URL: https://x.test/1"))
            == ytdlp::FailureKind::Unsupported);
    // "Private video. Sign in if you've been granted access" 是内容不可见，不是登录态问题：
    // 登录只在被授权过时才有用。把它分成 LoginRequired 会给一条走不通的指引。
    QVERIFY(ytdlp::classifyFailure(QStringLiteral("ERROR: Private video. Sign in if you've"))
            == ytdlp::FailureKind::Unavailable);
    QVERIFY(ytdlp::classifyFailure(QStringLiteral("Sign in to confirm you're not a bot"))
            == ytdlp::FailureKind::LoginRequired);
    QVERIFY(ytdlp::classifyFailure(QStringLiteral("ERROR: This video is not available"))
            == ytdlp::FailureKind::Unavailable);
    QVERIFY(ytdlp::classifyFailure(
                QStringLiteral("ERROR: Unable to download webpage: [Errno 11001] getaddrinfo"))
            == ytdlp::FailureKind::Network);
    QVERIFY(ytdlp::classifyFailure(QStringLiteral("Traceback: KeyError"))
            == ytdlp::FailureKind::Unknown);

    // 非抖音平台的登录态问题不给抖音那个入口：指错地方比不指更糟。
    const QString youtube =
        ytdlp::resolveFailureReason(QStringLiteral("Sign in to confirm you're not a bot"),
                                    QStringLiteral("youtube"));
    QVERIFY(youtube.contains(QStringLiteral("登录态")));
    QVERIFY(!youtube.contains(QStringLiteral("douyin-downloader")));
    const auto denied = ytdlp::downloadFailureReason(u"HTTP Error 403: Forbidden", "douyin");
    QVERIFY(denied.contains("douyin-downloader"));
}

// ui.md 把文案格式定死了：两句封顶、不贴后端原文、不给错误代码。
void TstYtDlpAdapter::reasonsStayWithinTwoSentencesAndNeverQuoteTheBackend()
{
    const QStringList outputs{
        QStringLiteral("ERROR: [youtube] xyz: Video unavailable. This video is private"),
        QStringLiteral("ERROR: Unable to download webpage: timed out"),
        QStringLiteral("ERROR: Unsupported URL: https://x.test/1"),
        QStringLiteral("Fresh cookies are needed"),
        QStringLiteral("Something went sideways: errno 11001"),
    };
    for (const QString &output : outputs) {
        for (const QString &platform : {QStringLiteral("youtube"), QStringLiteral("douyin")}) {
            const QStringList reasons{ytdlp::resolveFailureReason(output, platform),
                                      ytdlp::downloadFailureReason(output, platform)};
            for (const QString &reason : reasons) {
                const QByteArray why = reason.toUtf8();
                QVERIFY2(reason.count(u'。') == 2, why.constData());
                QVERIFY2(!reason.contains(QStringLiteral("ERROR:")), why.constData());
                QVERIFY2(!reason.contains(QStringLiteral("errno")), why.constData());
            }
        }
    }
}

// ---- v0.3 票 04：format 级候选与钉死 ----

namespace {

QJsonObject formatCandidatesFixture()
{
    return QJsonDocument::fromJson(readFixture("ytdlp/youtube-watch-format-candidates.json"))
        .object();
}

// 只留指定 format_id 的 formats，其余字段不动：排序偏好的对照实验用。
QJsonObject fixtureWithOnly(const QStringList &ids)
{
    QJsonObject info = formatCandidatesFixture();
    QJsonArray kept;
    for (const QJsonValue &value : info.value(QStringLiteral("formats")).toArray()) {
        if (ids.contains(value.toObject().value(QStringLiteral("format_id")).toString()))
            kept.append(value);
    }
    info.insert(QStringLiteral("formats"), kept);
    return info;
}

QString pinnedSelectorFor(const TierSelection &tier, const TierFormatCandidate &pinned)
{
    const QStringList arguments = ytdlp::downloadArguments(tier,
                                                           QDir::tempPath(),
                                                           QStringLiteral("result.txt"),
                                                           kYouTubeUrl,
                                                           QString(),
                                                           pinned);
    return arguments.value(arguments.indexOf(QStringLiteral("-f")) + 1);
}

} // namespace

void TstYtDlpAdapter::tierFormatsPickBestVideoPerCapWithCodecAndProtocolPreference()
{
    const auto candidates = ytdlp::tierFormatsFromInfo(formatCandidatesFixture());
    QCOMPARE(candidates.size(), 5);

    // 编码偏好 av01 > VP9：337 的 tbr 比 701 高也不选它（yt-dlp 真跑实选 701，探针 2026-12-10）。
    const TierFormatCandidate &best = candidates[QualityTier::BestAvailable];
    QCOMPARE(best.videoFormatId, QStringLiteral("701"));
    QCOMPARE(best.audioFormatId, QStringLiteral("251"));
    QCOMPARE(best.height, 2160);
    QCOMPARE(best.fps, 60);
    QVERIFY(best.vcodec.startsWith(QStringLiteral("av01")));
    QCOMPARE(best.sizeBytes, qint64(966132483) + 5199989);
    QVERIFY(!best.sizeEstimated);

    // 原始与最高可用在 yt-dlp 路同值（既有语义），候选也同值。
    QCOMPARE(candidates[QualityTier::Original].videoFormatId, QStringLiteral("701"));
    QCOMPARE(candidates[QualityTier::Resolution2160].videoFormatId, QStringLiteral("701"));
    QCOMPARE(candidates[QualityTier::Resolution1080].videoFormatId, QStringLiteral("699"));
    QCOMPARE(candidates[QualityTier::Resolution1080].sizeBytes, qint64(200100703) + 5199989);
    QCOMPARE(candidates[QualityTier::Resolution720].videoFormatId, QStringLiteral("698"));

    // 同编码族里 https 优先于 m3u8：去掉 av01 后选 vp9.2 的 337，不是 vp09 的 642。
    const auto vp9Only = ytdlp::tierFormatsFromInfo(fixtureWithOnly({"642", "337", "251"}));
    QCOMPARE(vp9Only[QualityTier::BestAvailable].videoFormatId, QStringLiteral("337"));

    // 解析入口就把候选带在条目上（记忆only，sidecar 不写）。
    const QList<MediaEntry> entries = ytdlp::parseDumpJson(
        readFixture("ytdlp/youtube-watch-format-candidates.json"), kYouTubeUrl);
    QCOMPARE(entries.size(), 1);
    QCOMPARE(entries.first().tierFormats.size(), 5);
}

void TstYtDlpAdapter::tierFormatsFallBackToLowerHeightWhenCapUnreachable()
{
    // 档是上限不是精确匹配：只有 ≤1080 的格式时，4K 档的候选如实是 1080p 那条。
    QJsonObject info = formatCandidatesFixture();
    QJsonArray kept;
    for (const QJsonValue &value : info.value(QStringLiteral("formats")).toArray()) {
        const QJsonObject format = value.toObject();
        const double height = format.value(QStringLiteral("height")).toDouble();
        if (height <= 1080 || format.value(QStringLiteral("acodec")).toString() != QLatin1StringView{"none"})
            kept.append(value);
    }
    info.insert(QStringLiteral("formats"), kept);
    const auto candidates = ytdlp::tierFormatsFromInfo(info);
    QCOMPARE(candidates[QualityTier::Resolution2160].videoFormatId, QStringLiteral("699"));
    QCOMPARE(candidates[QualityTier::Resolution2160].height, 1080);
}

void TstYtDlpAdapter::tierFormatsEstimateSizeFromTbrWhenNotReported()
{
    QJsonObject info = fixtureWithOnly({"701", "251"});
    QJsonArray stripped;
    for (const QJsonValue &value : info.value(QStringLiteral("formats")).toArray()) {
        QJsonObject format = value.toObject();
        format.remove(QStringLiteral("filesize"));
        format.remove(QStringLiteral("filesize_approx"));
        stripped.append(format);
    }
    info.insert(QStringLiteral("formats"), stripped);
    const auto candidates = ytdlp::tierFormatsFromInfo(info);
    const TierFormatCandidate &best = candidates[QualityTier::BestAvailable];
    const double duration = info.value(QStringLiteral("duration")).toDouble();
    const qint64 videoEst = qRound64(24632.098 * 1000.0 / 8.0 * duration);
    const qint64 audioEst = qRound64(132.567 * 1000.0 / 8.0 * duration);
    QCOMPARE(best.sizeBytes, videoEst + audioEst);
    QVERIFY(best.sizeEstimated);

    // 连 tbr 都没有：大小报 0（界面整段省略），不拿别的数顶替。
    QJsonArray noBr;
    for (const QJsonValue &value : stripped) {
        QJsonObject format = value.toObject();
        format.remove(QStringLiteral("tbr"));
        format.remove(QStringLiteral("vbr"));
        format.remove(QStringLiteral("abr"));
        noBr.append(format);
    }
    info.insert(QStringLiteral("formats"), noBr);
    QCOMPARE(ytdlp::tierFormatsFromInfo(info)[QualityTier::BestAvailable].sizeBytes, qint64(0));
}

void TstYtDlpAdapter::tierFormatsPreferStandardAudioOverDrcAndExcludeStoryboards()
{
    // drc 是压缩动态范围的替代混音，不是原声：abr 略高也不选（yt-dlp 真跑实选 251）。
    const auto candidates = ytdlp::tierFormatsFromInfo(formatCandidatesFixture());
    QCOMPARE(candidates[QualityTier::BestAvailable].audioFormatId, QStringLiteral("251"));
    const auto noStandard = ytdlp::tierFormatsFromInfo(fixtureWithOnly({"251-drc", "140", "701"}));
    QCOMPARE(noStandard[QualityTier::BestAvailable].audioFormatId, QStringLiteral("140"));

    // storyboard 假格式（mhtml / 无编码）不成其为候选。
    QVERIFY(ytdlp::tierFormatsFromInfo(fixtureWithOnly({"sb3"})).isEmpty());
}

void TstYtDlpAdapter::tierFormatsEmptyWhenNoFormatsAndCombinedOnlySitePinsSingleId()
{
    QJsonObject info = formatCandidatesFixture();
    info.remove(QStringLiteral("formats"));
    QVERIFY(ytdlp::tierFormatsFromInfo(info).isEmpty());

    // 只有合流格式（音视频同流）的站点：候选就是那一条，不拼 +audio。
    QJsonObject combined;
    combined.insert(QStringLiteral("duration"), 100);
    QJsonArray formats;
    QJsonObject format;
    format.insert(QStringLiteral("format_id"), QStringLiteral("18"));
    format.insert(QStringLiteral("vcodec"), QStringLiteral("avc1.4D401E"));
    format.insert(QStringLiteral("acodec"), QStringLiteral("mp4a.40.2"));
    format.insert(QStringLiteral("height"), 360);
    format.insert(QStringLiteral("fps"), 30);
    format.insert(QStringLiteral("filesize"), 1000);
    formats.append(format);
    combined.insert(QStringLiteral("formats"), formats);
    const auto candidates = ytdlp::tierFormatsFromInfo(combined);
    QCOMPARE(candidates[QualityTier::BestAvailable].videoFormatId, QStringLiteral("18"));
    QVERIFY(candidates[QualityTier::BestAvailable].audioFormatId.isEmpty());
    QCOMPARE(candidates[QualityTier::BestAvailable].sizeBytes, qint64(1000));

    // 有 video-only 却没有纯音频流：钉死会下成无声视频，不报候选（合流也没有时）。
    QJsonObject silent;
    silent.insert(QStringLiteral("duration"), 100);
    QJsonArray videoOnlyFormats;
    QJsonObject videoOnly;
    videoOnly.insert(QStringLiteral("format_id"), QStringLiteral("137"));
    videoOnly.insert(QStringLiteral("vcodec"), QStringLiteral("avc1.640028"));
    videoOnly.insert(QStringLiteral("acodec"), QStringLiteral("none"));
    videoOnly.insert(QStringLiteral("height"), 1080);
    videoOnlyFormats.append(videoOnly);
    silent.insert(QStringLiteral("formats"), videoOnlyFormats);
    QVERIFY(ytdlp::tierFormatsFromInfo(silent).isEmpty());
}

void TstYtDlpAdapter::pinnedDownloadArgumentsCarryIdsWithCapFallback()
{
    const auto candidates = ytdlp::tierFormatsFromInfo(formatCandidatesFixture());
    QCOMPARE(pinnedSelectorFor(TierSelection{MediaType::Video, QualityTier::Resolution1080},
                               candidates[QualityTier::Resolution1080]),
             QStringLiteral("699+251/bestvideo[height<=1080]+bestaudio/best[height<=1080]"));
    QCOMPARE(pinnedSelectorFor(TierSelection{MediaType::Video, QualityTier::BestAvailable},
                               candidates[QualityTier::BestAvailable]),
             QStringLiteral("701+251/bestvideo*+bestaudio/best"));

    // 合流候选不拼 +audio；音频档无视钉死（音频路不动，决策 5）。
    TierFormatCandidate combined;
    combined.videoFormatId = QStringLiteral("18");
    QCOMPARE(pinnedSelectorFor(TierSelection{MediaType::Video, QualityTier::BestAvailable}, combined),
             QStringLiteral("18/bestvideo*+bestaudio/best"));
    QCOMPARE(pinnedSelectorFor(TierSelection{MediaType::Audio, QualityTier::BestAvailable},
                               candidates[QualityTier::BestAvailable]),
             QStringLiteral("bestaudio/best"));
}

void TstYtDlpAdapter::pinnedFormatOnlyWhenEntryOptsInAndTierIsVideo()
{
    MediaEntry entry;
    entry.tierFormats = ytdlp::tierFormatsFromInfo(formatCandidatesFixture());
    const TierSelection video{MediaType::Video, QualityTier::Resolution1080};

    QVERIFY(!ytdlp::pinnedFormatFor(entry, video).has_value());
    entry.pinTierFormats = true;
    QCOMPARE(ytdlp::pinnedFormatFor(entry, video)->videoFormatId, QStringLiteral("699"));
    QVERIFY(!ytdlp::pinnedFormatFor(entry, TierSelection{MediaType::Audio, QualityTier::BestAvailable})
                 .has_value());
    entry.tierFormats.clear();
    QVERIFY(!ytdlp::pinnedFormatFor(entry, video).has_value());
}

// v0.3 票 05：字幕候选只认人工字幕（subtitles 键），automatic_captions 整段无视。
// 夹具裁自真实 TED 输出（probe-05）：人工 en/ja/zh-CN/zh-TW，自动只留 fr——
// 误收自动字幕的实现会多出一个 fr。
void TstYtDlpAdapter::subtitleCandidatesComeFromManualSubtitlesOnly()
{
    const QByteArray output = readFixture("ytdlp/youtube-watch-subtitles.json");
    QVERIFY(!output.isEmpty());
    const QList<MediaEntry> entries = ytdlp::parseDumpJson(output, kYouTubeUrl);
    QCOMPARE(entries.size(), qsizetype{1});
    QCOMPARE(entries.first().subtitleCandidates,
             QStringList({QStringLiteral("en"), QStringLiteral("ja"), QStringLiteral("zh-CN"),
                          QStringLiteral("zh-TW")}));

    // 老夹具没有 subtitles 键：无字幕即无候选，入口整体缺席。
    const QList<MediaEntry> bare =
        ytdlp::parseDumpJson(readFixture("ytdlp/youtube-watch-dump-json.json"), kYouTubeUrl);
    QVERIFY(bare.first().subtitleCandidates.isEmpty());
}

void TstYtDlpAdapter::subtitleArgumentsWriteSrtOnlyWhenLanguagesRequested()
{
    QVERIFY(ytdlp::subtitleArguments({}).isEmpty());
    QCOMPARE(ytdlp::subtitleArguments({QStringLiteral("zh-CN"), QStringLiteral("en")}),
             QStringList({QStringLiteral("--write-subs"), QStringLiteral("--sub-langs"),
                          QStringLiteral("zh-CN,en"), QStringLiteral("--convert-subs"),
                          QStringLiteral("srt")}));
}

void TstYtDlpAdapter::downloadArgumentsCarrySubtitlesBeforeTheUrl()
{
    const TierSelection tier{MediaType::Video, QualityTier::Resolution1080};
    const QStringList without = ytdlp::downloadArguments(tier,
                                                         QDir::tempPath(),
                                                         QStringLiteral("result.txt"),
                                                         kYouTubeUrl,
                                                         QString());
    QVERIFY(!without.contains(QStringLiteral("--write-subs")));

    const QStringList with = ytdlp::downloadArguments(tier,
                                                      QDir::tempPath(),
                                                      QStringLiteral("result.txt"),
                                                      kYouTubeUrl,
                                                      QString(),
                                                      std::nullopt,
                                                      {QStringLiteral("en")});
    QVERIFY(with.contains(QStringLiteral("--write-subs")));
    QCOMPARE(with.value(with.indexOf(QStringLiteral("--sub-langs")) + 1), QStringLiteral("en"));
    QCOMPARE(with.last(), kYouTubeUrl.toString());
}

// v0.3 票 05：字幕附件靠命名约定从临时区文件名里认出（%(id)s.<lang>.srt，probe-05 实测）。
// 别的条目的 srt、同主名的媒体与结果文件都不是附件。纯函数收文件名列表，扫描是适配器胶水。
void TstYtDlpAdapter::stagedSubtitleFilesPicksOnlyThisContentSrts()
{
    const QStringList names{QStringLiteral("vid1.zh-CN.srt"),
                            QStringLiteral("vid1.mp4"),
                            QStringLiteral("vid2.en.srt"),
                            QStringLiteral("vid1.en.srt"),
                            QStringLiteral("vid1.result.txt"),
                            QStringLiteral("vid1.en.srt.tmp")};
    QCOMPARE(ytdlp::stagedSubtitleFiles(names, QStringLiteral("vid1")),
             QStringList({QStringLiteral("vid1.en.srt"), QStringLiteral("vid1.zh-CN.srt")}));
    QVERIFY(ytdlp::stagedSubtitleFiles(names, QStringLiteral("vid3")).isEmpty());
}

// v0.3 票 09：取消 = 杀进程 + 删净这条内容在临时区的全部文件。命名约定与字幕附件
// 同一条（%(id)s 开头）：.part 半截媒体、.ytdl 续传账、分流中间态、字幕、结果文件都认
// 「contentId.」前缀；相邻 ID（vid10 对 vid1）不许被误删。
void TstYtDlpAdapter::stagedFilesForContentPicksEverythingBelongingToThisId()
{
    const QStringList names{QStringLiteral("vid1.mp4.part"),
                            QStringLiteral("vid1.mp4.part.ytdl"),
                            QStringLiteral("vid1.f160.mp4.part"),
                            QStringLiteral("vid1.f139.m4a"),
                            QStringLiteral("vid1.en.srt"),
                            QStringLiteral("vid1.octograb-result"),
                            QStringLiteral("vid1.mp4"),
                            QStringLiteral("vid10.mp4.part"),
                            QStringLiteral("vid2.mp4.part")};
    QCOMPARE(ytdlp::stagedFilesForContent(names, QStringLiteral("vid1")),
             QStringList({QStringLiteral("vid1.en.srt"),
                          QStringLiteral("vid1.f139.m4a"),
                          QStringLiteral("vid1.f160.mp4.part"),
                          QStringLiteral("vid1.mp4"),
                          QStringLiteral("vid1.mp4.part"),
                          QStringLiteral("vid1.mp4.part.ytdl"),
                          QStringLiteral("vid1.octograb-result")}));
    QVERIFY(ytdlp::stagedFilesForContent(names, QStringLiteral("vid3")).isEmpty());
    QVERIFY(ytdlp::stagedFilesForContent(names, QString()).isEmpty());
}

// v0.3 票 05：Smart Mode 字幕预设展开。中文+英文用 glob（匹配交给 yt-dlp，probe-05
// 实测 zh.*,en.* 命中 zh-CN/zh-TW/en）；全部可用语言 = 该条的人工字幕候选。
void TstYtDlpAdapter::subtitlePresetExpandsToGlobsOrTheEntryCandidates()
{
    MediaEntry entry;
    entry.subtitleCandidates = {QStringLiteral("en"), QStringLiteral("zh-CN")};
    QVERIFY(ytdlp::subtitleRequestForPreset(ytdlp::SubtitlePreset::None, entry).isEmpty());
    QCOMPARE(ytdlp::subtitleRequestForPreset(ytdlp::SubtitlePreset::ChineseEnglish, entry),
             QStringList({QStringLiteral("zh.*"), QStringLiteral("en.*")}));
    QCOMPARE(ytdlp::subtitleRequestForPreset(ytdlp::SubtitlePreset::All, entry),
             entry.subtitleCandidates);

    // 名字持久化往返（QSettings 存名字不存下标，照 containerFormatName 先例）。
    for (const auto preset : {ytdlp::SubtitlePreset::None,
                              ytdlp::SubtitlePreset::ChineseEnglish,
                              ytdlp::SubtitlePreset::All})
        QVERIFY(ytdlp::subtitlePresetForName(ytdlp::subtitlePresetName(preset)) == preset);
    QVERIFY(!ytdlp::subtitlePresetForName(QStringLiteral("nonsense")).has_value());
}

// 名字持久化往返（QSettings 存名字不存下标）。默认类型是 SOCKS5（本地 Clash 类混合端口
// 最常见形态），但那是一个默认值不是翻译规则——这里只锁名字与枚举的双向。
void TstYtDlpAdapter::proxyTypeNamesRoundTripAndUnknownIsRejected()
{
    for (const auto type : {ytdlp::ProxyType::Http, ytdlp::ProxyType::Https, ytdlp::ProxyType::Socks5})
        QVERIFY(ytdlp::proxyTypeForName(ytdlp::proxyTypeName(type)) == type);
    QVERIFY(!ytdlp::proxyTypeForName(QStringLiteral("ftp")).has_value());
    QVERIFY(!ytdlp::proxyTypeForName(QString()).has_value());
}

// 字段 → --proxy 的 URL：scheme 跟类型走，账密 percent-encode 进 userinfo（@ : 这类
// 字符不编码会把 URL 的 host 段切错），账密都空 = 无鉴权段。
void TstYtDlpAdapter::proxyUrlCarriesSchemeCredentialsAndPort()
{
    const QString host = QStringLiteral("127.0.0.1");
    const QString port = QStringLiteral("7890");
    QCOMPARE(ytdlp::proxyUrlFor(ytdlp::ProxyType::Socks5, host, port, QString(), QString()),
             QStringLiteral("socks5://127.0.0.1:7890"));
    QCOMPARE(ytdlp::proxyUrlFor(ytdlp::ProxyType::Http, host, port, QString(), QString()),
             QStringLiteral("http://127.0.0.1:7890"));
    QCOMPARE(ytdlp::proxyUrlFor(ytdlp::ProxyType::Https, host, port, QString(), QString()),
             QStringLiteral("https://127.0.0.1:7890"));
    QCOMPARE(ytdlp::proxyUrlFor(ytdlp::ProxyType::Socks5, host, port,
                                QStringLiteral("user"), QStringLiteral("pass")),
             QStringLiteral("socks5://user:pass@127.0.0.1:7890"));
    QCOMPARE(ytdlp::proxyUrlFor(ytdlp::ProxyType::Socks5, host, port,
                                QStringLiteral("u@x"), QStringLiteral("p:w")),
             QStringLiteral("socks5://u%40x:p%3Aw@127.0.0.1:7890"));
    // 只有账号没有密码：userinfo 只有账号段。只有密码没有账号：无鉴权（密码无从附着）。
    QCOMPARE(ytdlp::proxyUrlFor(ytdlp::ProxyType::Socks5, host, port,
                                QStringLiteral("user"), QString()),
             QStringLiteral("socks5://user@127.0.0.1:7890"));
    QCOMPARE(ytdlp::proxyUrlFor(ytdlp::ProxyType::Socks5, host, port,
                                QString(), QStringLiteral("pass")),
             QStringLiteral("socks5://127.0.0.1:7890"));
}

// A 案（定案 5）：地址空 / 端口非 1–65535 → nullopt，调用方红字不提交不持久化。
void TstYtDlpAdapter::proxyUrlRejectsEmptyHostAndBadPort()
{
    const QString host = QStringLiteral("127.0.0.1");
    QVERIFY(!ytdlp::proxyUrlFor(ytdlp::ProxyType::Socks5, QString(), QStringLiteral("7890"),
                                QString(), QString()));
    QVERIFY(!ytdlp::proxyUrlFor(ytdlp::ProxyType::Socks5, QStringLiteral("   "),
                                QStringLiteral("7890"), QString(), QString()));
    for (const QString &badPort : {QString(), QStringLiteral("0"), QStringLiteral("65536"),
                                   QStringLiteral("-1"), QStringLiteral("abc"),
                                   QStringLiteral("80.5"), QStringLiteral("8 0")})
        QVERIFY(!ytdlp::proxyUrlFor(ytdlp::ProxyType::Socks5, host, badPort, QString(), QString()));
    QVERIFY(ytdlp::proxyUrlFor(ytdlp::ProxyType::Socks5, host, QStringLiteral("1"),
                               QString(), QString()));
    QVERIFY(ytdlp::proxyUrlFor(ytdlp::ProxyType::Socks5, host, QStringLiteral("65535"),
                               QString(), QString()));
}

// 限速语法（定案 4）：纯数字或 K/M 后缀，大小写不敏感、允许小数。空 = 不限速（合法，
// 规范化为空串）；后缀统一成大写存盘。
void TstYtDlpAdapter::limitRateNormalizesNumbersAndSuffixes()
{
    QCOMPARE(ytdlp::normalizeLimitRate(QString()), QStringLiteral(""));
    QCOMPARE(ytdlp::normalizeLimitRate(QStringLiteral("   ")), QStringLiteral(""));
    QCOMPARE(ytdlp::normalizeLimitRate(QStringLiteral("500K")), QStringLiteral("500K"));
    QCOMPARE(ytdlp::normalizeLimitRate(QStringLiteral("500k")), QStringLiteral("500K"));
    QCOMPARE(ytdlp::normalizeLimitRate(QStringLiteral("2m")), QStringLiteral("2M"));
    QCOMPARE(ytdlp::normalizeLimitRate(QStringLiteral("1.5M")), QStringLiteral("1.5M"));
    QCOMPARE(ytdlp::normalizeLimitRate(QStringLiteral("1048576")), QStringLiteral("1048576"));
    QCOMPARE(ytdlp::normalizeLimitRate(QStringLiteral(" 2M ")), QStringLiteral("2M"));
}

void TstYtDlpAdapter::limitRateRejectsWhatYtdlpCannotParse()
{
    for (const QString &bad : {QStringLiteral("abc"), QStringLiteral("5G"),
                               QStringLiteral("2MB"), QStringLiteral("1.2.3"),
                               QStringLiteral("-5"), QStringLiteral("K"),
                               QStringLiteral("2 M"), QStringLiteral("1e3")})
        QVERIFY(!ytdlp::normalizeLimitRate(bad).has_value());
}

// 代理作用域 = 解析 + 下载都走（定案 1）：两个参数构造都在 URL 之前带 --proxy；
// 不配代理时两份参数一字不动（既有测试锁着，这里只锁新增段的位置与成对）。
void TstYtDlpAdapter::resolveAndDownloadArgumentsCarryProxyBeforeTheUrl()
{
    const QString proxy = QStringLiteral("socks5://127.0.0.1:7890");
    const QStringList resolve = ytdlp::resolveArguments(kYouTubeUrl, proxy);
    const int resolveAt = resolve.indexOf(QStringLiteral("--proxy"));
    QVERIFY(resolveAt >= 0);
    QCOMPARE(resolve.value(resolveAt + 1), proxy);
    QVERIFY(resolveAt < resolve.indexOf(kYouTubeUrl.toString()));

    const QStringList download = ytdlp::downloadArguments(TierSelection{},
                                                          QDir::tempPath(),
                                                          QStringLiteral("result.txt"),
                                                          kYouTubeUrl,
                                                          QString(),
                                                          std::nullopt,
                                                          QStringList{},
                                                          proxy);
    const int downloadAt = download.indexOf(QStringLiteral("--proxy"));
    QVERIFY(downloadAt >= 0);
    QCOMPARE(download.value(downloadAt + 1), proxy);
    QCOMPARE(download.last(), kYouTubeUrl.toString());
}

// 限速只作用于下载进程（定案 4：解析元数据量小，不加）。空限速一个字都不加。
void TstYtDlpAdapter::downloadArgumentsCarryLimitRateButResolveDoesNot()
{
    const QStringList download = ytdlp::downloadArguments(TierSelection{},
                                                          QDir::tempPath(),
                                                          QStringLiteral("result.txt"),
                                                          kYouTubeUrl,
                                                          QString(),
                                                          std::nullopt,
                                                          QStringList{},
                                                          QString(),
                                                          QStringLiteral("2M"));
    const int at = download.indexOf(QStringLiteral("--limit-rate"));
    QVERIFY(at >= 0);
    QCOMPARE(download.value(at + 1), QStringLiteral("2M"));
    QCOMPARE(download.last(), kYouTubeUrl.toString());

    const QStringList unlimited = ytdlp::downloadArguments(TierSelection{},
                                                           QDir::tempPath(),
                                                           QStringLiteral("result.txt"),
                                                           kYouTubeUrl,
                                                           QString());
    QVERIFY(!unlimited.contains(QStringLiteral("--limit-rate")));
    QVERIFY(!unlimited.contains(QStringLiteral("--proxy")));
    QVERIFY(!ytdlp::resolveArguments(kYouTubeUrl).contains(QStringLiteral("--limit-rate")));
}

// ---- v0.3 票 09：暂停/恢复/取消的杀进程接缝 ----
//
// 起假 yt-dlp 真进程（tests/fakeytdlp，照 fakeffmpeg 先例）：慢速下载、挂死等杀、
// 合并中途挂死三种演法。断言的是接缝行为——杀了之后事件全吞、.part 留盘 / 删净、
// 同参重启能走完——不断言真 yt-dlp 的续传字节数（那是探针 09 实测过的上游行为）。

namespace {

MediaEntry pauseCandidate(const QString &contentId)
{
    MediaEntry entry;
    entry.platform = kPlatform;
    entry.contentId = contentId;
    entry.title = QStringLiteral("暂停测试条目");
    entry.sourceUrl = QUrl{QStringLiteral("https://www.youtube.com/watch?v=%1").arg(contentId)};
    return entry;
}

QString stagedPath(const QTemporaryDir &root, const QString &fileName)
{
    QDirIterator files(root.path(), {fileName}, QDir::Files, QDirIterator::Subdirectories);
    return files.hasNext() ? files.next() : QString();
}

QString fakeYtdlpPath()
{
    return QDir{QStringLiteral(OCTOGRAB_FAKEYTDLP_DIR)}.filePath(QStringLiteral("fakeytdlp.exe"));
}

} // namespace

void TstYtDlpAdapter::directPlaylistUsesStrictPrivateDownload()
{
    QTemporaryDir staging;
    QVERIFY(staging.isValid());
    const QString log = staging.filePath(QStringLiteral("arguments"));
    qputenv("OCTOGRAB_FAKEYTDLP_LOG", log.toUtf8());
    YtDlpAdapter adapter(fakeYtdlpPath(), QString(), staging.path());
    MediaEntry entry = pauseCandidate(QStringLiteral("direct"));
    entry.sourceUrl = QUrl(QStringLiteral("https://cdn.test/private/master.m3u8?signature=secret"));
    QSignalSpy completed(&adapter, &BackendAdapter::downloadCompleted);
    adapter.download(entry, TierSelection{});
    QVERIFY(completed.wait(5000));
    QFile file(log);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray args = file.readAll();
    QVERIFY(!args.contains("secret"));
    QVERIFY(args.contains("--abort-on-unavailable-fragments"));
    QVERIFY(args.contains("--fragment-retries 5"));
    QVERIFY(args.contains("--retries 5"));
    QVERIFY(args.contains("--concurrent-fragments 4"));
}

void TstYtDlpAdapter::onlyTemporaryDownloadFailuresAllowAutomaticRetry()
{
    QTemporaryDir staging;
    YtDlpAdapter adapter(fakeYtdlpPath(), {}, staging.path());
    auto item = pauseCandidate("web-retry");
    item.web.emplace();
    item.web->url = QUrl("https://cdn.test/video.mp4");
    QSignalSpy failed(&adapter, &BackendAdapter::downloadFailed);
    struct Example { QByteArray output; bool transient; QString hint; };
    const QList<Example> examples{
        {"ERROR: The read operation timed out", true, "网络"},
        {"ERROR: [Errno 11001] getaddrinfo failed", true, "网络"},
        {"ERROR: HTTP Error 503: Service Unavailable", true, "服务"},
        {"ERROR: HTTP Error 502: Bad Gateway", true, "服务"},
        {"ERROR: Connection reset by peer", true, "网络"},
        {"ERROR: HTTP Error 403: Forbidden", false, "重新获取"},
        {"ERROR: HTTP Error 410: Gone", false, "重新获取"},
        {"ERROR: HTTP Error 401: Unauthorized", false, "登录"},
        {"ERROR: HTTP Error 404: Not Found", false, "删除"},
        {"ERROR: [Errno 13] Permission denied", false, "权限"},
        {"ERROR: [Errno 28] No space left on device", false, "空间"},
        {"ERROR: unable to download fragment 2: timed out", false, "分片"},
        {"ERROR: timed out\nERROR: login required", false, "登录"},
        {"ERROR: timed out\nERROR: invalid metadata", false, {}},
        {"WARNING: timed out\nTraceback: KeyError", false, {}},
        {"ERROR: unknown connection option", false, {}},
    };
    for (const auto &example : examples) {
        qputenv("OCTOGRAB_FAKEYTDLP_MODE", example.output);
        adapter.download(item, {});
        const bool received = failed.wait(5000);
        qunsetenv("OCTOGRAB_FAKEYTDLP_MODE");
        QVERIFY(received);
        const auto failure = failed.takeFirst().first().value<DownloadFailure>();
        QVERIFY2(failure.transient == example.transient, example.output.constData());
        QVERIFY2(failure.reason.contains(example.hint), qPrintable(failure.reason));
    }
}

void TstYtDlpAdapter::missingFragmentReportsIncompleteVideo()
{
    QTemporaryDir staging;
    YtDlpAdapter adapter(fakeYtdlpPath(), QString(), staging.path());
    auto item = pauseCandidate(QStringLiteral("web-404"));
    item.web.emplace();
    item.web->url = QUrl(QStringLiteral("https://cdn.test/video.m3u8"));
    QSignalSpy failed(&adapter, &BackendAdapter::downloadFailed);
    qputenv("OCTOGRAB_FAKEYTDLP_MODE", "missing-fragment");
    adapter.download(item, {});
    const bool received = failed.wait(5000);
    qunsetenv("OCTOGRAB_FAKEYTDLP_MODE");
    QVERIFY(received);
    QVERIFY(failed.first().first().value<DownloadFailure>().reason.contains(QStringLiteral("分片")));
}

void TstYtDlpAdapter::webDownloadUsesOwnKeyAndPrivateOptions()
{
    QTemporaryDir staging;
    const QString log = staging.filePath(QStringLiteral("log"));
    qputenv("OCTOGRAB_FAKEYTDLP_LOG", log.toUtf8());
    YtDlpAdapter adapter(fakeYtdlpPath(), QString(), staging.path());
    auto item = pauseCandidate(QStringLiteral("web-123"));
    item.platform = QStringLiteral("page.test");
    item.sourceUrl = QUrl(QStringLiteral("https://page.test/watch"));
    item.web.emplace();
    item.web->url = QUrl(QStringLiteral("https://cdn.test/secret"));
    item.web->audioLanguage = QStringLiteral("zh");
    item.web->cookie = QStringLiteral("session=secret");
    // 同一 URL 的内容可能已变化，不能把之前的片段拼到新文件中。
    QFile stale(staging.filePath(QStringLiteral("web-123.mp4.part")));
    QVERIFY(stale.open(QIODevice::WriteOnly));
    stale.write("old-video");
    stale.close();
    QSignalSpy completed(&adapter, &BackendAdapter::downloadCompleted);
    QSignalSpy progress(&adapter, &BackendAdapter::downloadProgressed);
    adapter.download(item, {});
    QVERIFY(completed.wait(5000));
    QVERIFY(!progress.isEmpty());
    QCOMPARE(progress.first().first().value<DownloadProgress>().platform, item.platform);
    QVERIFY(stale.open(QIODevice::ReadOnly));
    QCOMPARE(stale.readAll(), "old-video");
    QFile product(stagedPath(staging, "web-123.mp4"));
    QVERIFY(product.open(QIODevice::ReadOnly));
    QVERIFY(!product.readAll().contains("old-video"));
    QFile file(log);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray args = file.readAll();
    QVERIFY(!args.contains("secret"));
    QVERIFY(args.contains("web-123.%(ext)s"));
    QVERIFY(args.contains("language=zh"));
    QVERIFY(args.contains("--cookies"));
    QVERIFY(args.contains("--config-locations -"));
}

void TstYtDlpAdapter::cctvPlayerPlaylistUsesMatchingPage()
{
    QTemporaryDir staging;
    const QString log = staging.filePath(QStringLiteral("log"));
    qputenv("OCTOGRAB_FAKEYTDLP_LOG", log.toUtf8());
    YtDlpAdapter adapter(fakeYtdlpPath(), QString(), staging.path());
    auto item = pauseCandidate(QStringLiteral("web-cctv"));
    item.platform = QStringLiteral("v.cctv.com");
    item.sourceUrl = QUrl(QStringLiteral("https://v.cctv.com/2026/08/12/VIDEexample.shtml"));
    item.web.emplace();
    item.web->url = QUrl(QStringLiteral("https://dh5wx.cntv.kfcbest.com/asp/h5e/hls/main/"
                                       "0303000a/3/default/a92a4984c14c4c32bc9c885b938f92fe/main.m3u8?secret"));
    item.web->cookie = QStringLiteral("session=secret");
    qputenv("OCTOGRAB_FAKEYTDLP_EXPECT_URL", item.sourceUrl.toEncoded());
    QSignalSpy completed(&adapter, &BackendAdapter::downloadCompleted);
    adapter.download(item, {});
    QVERIFY(completed.wait(5000));
    QFile file(log);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto args = file.readAll();
    QVERIFY(!args.contains("--force-generic-extractor"));
    QVERIFY(!args.contains("--cookies"));
    QVERIFY(!args.contains("secret"));
    QVERIFY(args.contains("!is_live & id = a92a4984c14c4c32bc9c885b938f92fe"));
}

void TstYtDlpAdapter::cleanup()
{
    qunsetenv("OCTOGRAB_FAKEYTDLP_EXPECT_URL");
    qunsetenv("OCTOGRAB_FAKEYTDLP_MODE");
    qunsetenv("OCTOGRAB_FAKEYTDLP_LOG");
}

// 暂停 = 杀进程，但被杀的进程不许再发任何事件（失败 / 完成 / 迟到进度都不许）：
// 状态迁移由服务层驱动，适配器若把 CrashExit 翻译成失败，行上就会标红一个用户主动的暂停。
// .part 留在临时区（恢复靠它续传）。
void TstYtDlpAdapter::pauseKillsTheProcessSilentlyAndKeepsThePartFile()
{
    QTemporaryDir staging;
    QVERIFY(staging.isValid());
    qputenv("OCTOGRAB_FAKEYTDLP_MODE", "hang");
    YtDlpAdapter adapter(fakeYtdlpPath(), QString(), staging.path());
    QVERIFY(adapter.canPauseDownloads());

    const MediaEntry entry = pauseCandidate(QStringLiteral("pausevid0001"));
    QSignalSpy progressed(&adapter, &BackendAdapter::downloadProgressed);
    QSignalSpy failed(&adapter, &BackendAdapter::downloadFailed);
    QSignalSpy completed(&adapter, &BackendAdapter::downloadCompleted);
    adapter.download(entry, TierSelection{});
    QVERIFY(progressed.wait(5000));

    adapter.cancelDownload(entry.platform, entry.contentId, false);
    QTest::qWait(300);
    QCOMPARE(failed.count(), 0);
    QCOMPARE(completed.count(), 0);
    const int progressAtPause = progressed.count();
    QTest::qWait(200);
    QCOMPARE(progressed.count(), progressAtPause);

    QVERIFY(!stagedPath(staging, entry.contentId + ".mp4.part").isEmpty());
}

// 取消 = 杀进程 + 删净这条内容在临时区的全部文件（.part / 续传账 / 字幕 / 结果文件），
// 相邻 ID 的文件不许被误删。事件同样全吞。
void TstYtDlpAdapter::cancelDiscardsEveryStagedFileOfTheContent()
{
    QTemporaryDir staging;
    QVERIFY(staging.isValid());
    qputenv("OCTOGRAB_FAKEYTDLP_MODE", "hang");
    YtDlpAdapter adapter(fakeYtdlpPath(), QString(), staging.path());

    const MediaEntry entry = pauseCandidate(QStringLiteral("cancelvid01"));
    QSignalSpy progressed(&adapter, &BackendAdapter::downloadProgressed);
    QSignalSpy failed(&adapter, &BackendAdapter::downloadFailed);
    QSignalSpy completed(&adapter, &BackendAdapter::downloadCompleted);
    adapter.download(entry, TierSelection{});
    QVERIFY(progressed.wait(5000));

    // 续传账与字幕附件也在这条内容的名下（命名约定 %(id)s 开头）。
    const QString id = entry.contentId;
    const auto part = stagedPath(staging, id + ".mp4.part");
    QVERIFY(!part.isEmpty());
    const QDir task = QFileInfo(part).dir();
    for (const QString &name : {id + QStringLiteral(".mp4.part.ytdl"),
                                id + QStringLiteral(".en.srt"),
                                QStringLiteral("neighbor01.mp4.part")}) {
        QFile file(task.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("x");
    }

    adapter.cancelDownload(entry.platform, entry.contentId, true);
    QTest::qWait(300);
    QCOMPARE(failed.count(), 0);
    QCOMPARE(completed.count(), 0);
    QVERIFY(!QFileInfo::exists(part));
    QVERIFY(!QFileInfo::exists(task.filePath(id + ".mp4.part.ytdl")));
    QVERIFY(!QFileInfo::exists(task.filePath(id + ".en.srt")));
    QVERIFY(QFileInfo::exists(task.filePath("neighbor01.mp4.part")));
}

void TstYtDlpAdapter::renewedPlaylistStartsCleanAndRejectsSkippedFragments()
{
    QTemporaryDir data;
    const auto path = data.filePath("queue.jsonl");
    const auto library = data.filePath("library");
    auto item = pauseCandidate("hls-renew");
    item.sourceUrl = QUrl("https://cdn.test");
    item.web.emplace();
    item.web->discovered = false;
    item.web->url = QUrl("https://cdn.test/index.m3u8?sig=expired");
    QString part;
    {
        YtDlpAdapter adapter(fakeYtdlpPath(), {}, data.path());
        ApplicationService service{MediaLibrary{library}};
        service.addAdapter(&adapter);
        service.restoreQueue(path);
        qputenv("OCTOGRAB_FAKEYTDLP_MODE", "expired");
        qputenv("OCTOGRAB_FAKEYTDLP_EXPECT_URL", item.web->url.toEncoded());
        QSignalSpy failed(&service, &ApplicationService::downloadFailed);
        QVERIFY(service.download(item, {}));
        QVERIFY(failed.wait(5000));
        part = stagedPath(data, item.contentId + ".mp4.part");
        QCOMPARE(QFileInfo(part).size(), 8192);
    }
    YtDlpAdapter adapter(fakeYtdlpPath(), {}, data.path());
    ApplicationService service{MediaLibrary{library}};
    service.addAdapter(&adapter);
    const auto tasks = service.restoreQueue(path);
    QCOMPARE(tasks.size(), 1);
    QVERIFY(!tasks.first().failure.contains("expired"));
    QVERIFY(tasks.first().request.entry.missingSource());
    service.continueRestoredDownloads();
    QVERIFY(service.activeDownloads().isEmpty());
    WebMedia fresh;
    fresh.discovered = false;
    fresh.url = QUrl("https://cdn.test/index.m3u8?sig=renewed");
    qputenv("OCTOGRAB_FAKEYTDLP_EXPECT_URL", fresh.url.toEncoded());
    qputenv("OCTOGRAB_FAKEYTDLP_MODE", "skipped-fragment");
    QSignalSpy failed(&service, &ApplicationService::downloadFailed);
    QVERIFY(service.replaceWebSource(dedupeKey(item), fresh));
    QTRY_VERIFY_WITH_TIMEOUT(!failed.isEmpty() || !service.library().entries().isEmpty(), 5000);
    QVERIFY(service.library().entries().isEmpty());
    QVERIFY(failed.first().first().value<DownloadFailure>().reason.contains("分片"));
    QTRY_VERIFY(!QFileInfo::exists(part));
    qunsetenv("OCTOGRAB_FAKEYTDLP_MODE");
    QSignalSpy completed(&service, &ApplicationService::libraryChanged);
    QVERIFY(service.replaceWebSource(dedupeKey(item), fresh));
    QVERIFY(completed.wait(5000));
    QCOMPARE(service.library().entries().size(), 1);
    const auto product = service.library().entries().first();
    QCOMPARE(dedupeKey(product), dedupeKey(item));
    QCOMPARE(product.sourceUrl, item.sourceUrl);
    QFile file(product.libraryPath);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray(65536, 'x'));
    QVERIFY(readQueue(path).tasks.isEmpty());
}

void TstYtDlpAdapter::savingExitStopsTheWriterAndResumesOnConsent()
{
    QTemporaryDir data;
    const auto path = data.filePath("queue.jsonl");
    const auto library = data.filePath("library");
    const auto item = pauseCandidate("save-exit");
    YtDlpAdapter first(fakeYtdlpPath(), {}, data.path());
    ApplicationService service{MediaLibrary{library}};
    service.addAdapter(&first);
    service.restoreQueue(path);
    QSignalSpy progress(&service, &ApplicationService::downloadProgressed);
    QFETCH(QByteArray, mode);
    qputenv("OCTOGRAB_FAKEYTDLP_MODE", mode);
    QVERIFY(service.download(item, {}));
    qunsetenv("OCTOGRAB_FAKEYTDLP_MODE");
    QVERIFY(progress.wait(5000));
    QVERIFY(service.saveAndShutdown());
    const auto part = stagedPath(data, item.contentId + ".mp4.part");
    const auto bytes = QFileInfo(part).size();
    QVERIFY(bytes > 0);
    QTest::qWait(350);
    QCOMPARE(QFileInfo(part).size(), bytes);

    YtDlpAdapter second(fakeYtdlpPath(), {}, data.path());
    ApplicationService next{MediaLibrary{library}};
    next.addAdapter(&second);
    QCOMPARE(next.restoreQueue(path).size(), 1);
    QCOMPARE(next.discardableBytes(item), bytes);
    QSignalSpy completed(&next, &ApplicationService::libraryChanged);
    next.continueRestoredDownloads();
    QVERIFY(completed.wait(5000));
    QCOMPARE(QFileInfo(next.library().entries().first().libraryPath).size(), 65536);
}

void TstYtDlpAdapter::restartReusesOnlyTheOriginalTaskDirectory()
{
    QTemporaryDir data;
    const auto path = data.filePath("queue.jsonl");
    const auto library = data.filePath("library");
    const auto item = pauseCandidate("restart01");
    QString part;
    {
        YtDlpAdapter adapter(fakeYtdlpPath(), {}, data.path());
        ApplicationService service{MediaLibrary{library}};
        service.addAdapter(&adapter);
        service.restoreQueue(path);
        qputenv("OCTOGRAB_FAKEYTDLP_MODE", "hang");
        QSignalSpy progressed(&service, &ApplicationService::downloadProgressed);
        QVERIFY(service.download(item, {}));
        QVERIFY(progressed.wait(5000));
        part = stagedPath(data, item.contentId + ".mp4.part");
        QVERIFY(QFileInfo(part).size() > 0);
        QVERIFY(service.pauseDownload(item.platform, item.contentId));
        QTest::qWait(200);
    }
    qunsetenv("OCTOGRAB_FAKEYTDLP_MODE");
    YtDlpAdapter adapter(fakeYtdlpPath(), {}, data.path());
    ApplicationService service{MediaLibrary{library}};
    service.addAdapter(&adapter);
    QCOMPARE(service.restoreQueue(path).size(), 1);
    QCOMPARE(service.discardableBytes(item), QFileInfo(part).size());
    QSignalSpy completed(&service, &ApplicationService::libraryChanged);
    QVERIFY(service.resumeDownload(item.platform, item.contentId));
    QVERIFY(completed.wait(5000));
    QVERIFY(!QFileInfo::exists(part));
    QCOMPARE(service.library().entries().size(), 1);
    QCOMPARE(QFileInfo(service.library().entries().first().libraryPath).size(), 65536);
}

// 恢复 = 同参重新起进程（服务层重新入队后走的就是 download()）：命令逐字相同，
// 盘上的 .part 被续上、下满转正、完成事件照常报。
void TstYtDlpAdapter::resumeRerunsTheSameCommandAndCompletes()
{
    QTemporaryDir staging;
    QVERIFY(staging.isValid());
    const QString logPath = staging.filePath(QStringLiteral("runs.log"));
    qputenv("OCTOGRAB_FAKEYTDLP_LOG", logPath.toUtf8());
    YtDlpAdapter adapter(fakeYtdlpPath(), QString(), staging.path());

    const MediaEntry entry = pauseCandidate(QStringLiteral("resumevid01"));
    QSignalSpy progressed(&adapter, &BackendAdapter::downloadProgressed);
    QSignalSpy completed(&adapter, &BackendAdapter::downloadCompleted);
    adapter.download(entry, TierSelection{});
    QVERIFY(progressed.wait(5000));
    adapter.cancelDownload(entry.platform, entry.contentId, false);
    QTest::qWait(200);
    const QString partPath = stagedPath(staging, entry.contentId + ".mp4.part");
    QVERIFY(QFileInfo::exists(partPath));
    QVERIFY(QFileInfo(partPath).size() > 0);

    adapter.download(entry, TierSelection{});
    QVERIFY(completed.wait(5000));
    QCOMPARE(completed.count(), 1);
    const DownloadOutcome outcome = completed.first().first().value<DownloadOutcome>();
    QCOMPARE(outcome.artifacts.size(), qsizetype{1});
    const QString product = outcome.artifacts.first().stagedFilePath;
    QCOMPARE(product, QFileInfo(partPath).dir().filePath(entry.contentId + ".mp4"));
    QCOMPARE(QFileInfo(product).size(), qint64(65536));
    QVERIFY(!QFileInfo::exists(partPath));

    // 同参重启：两次启动的命令逐字相同（续传是 yt-dlp 默认 --continue，无需额外参数）。
    QFile log(logPath);
    QVERIFY(log.open(QIODevice::ReadOnly));
    const QList<QByteArray> lines = log.readAll().split('\n');
    QList<QByteArray> runs;
    for (const QByteArray &line : lines) {
        if (!line.trimmed().isEmpty())
            runs.append(line.trimmed());
    }
    QCOMPARE(runs.size(), qsizetype{2});
    QCOMPARE(runs.at(0), runs.at(1));
}

// 探针 09 的窄窗口边界：恰好杀在 ffmpeg 合并中途会留分流中间态。恢复重跑整条命令
// 自愈——中间态被消费、最终产物完整，不把半截合并结果当产物报上去。
void TstYtDlpAdapter::pauseDuringMergeSelfHealsOnResume()
{
    QTemporaryDir staging;
    QVERIFY(staging.isValid());
    qputenv("OCTOGRAB_FAKEYTDLP_MODE", "merge-hang");
    YtDlpAdapter adapter(fakeYtdlpPath(), QString(), staging.path());

    const MediaEntry entry = pauseCandidate(QStringLiteral("mergevid001"));
    QSignalSpy completed(&adapter, &BackendAdapter::downloadCompleted);
    QSignalSpy failed(&adapter, &BackendAdapter::downloadFailed);
    adapter.download(entry, TierSelection{});
    QTRY_VERIFY_WITH_TIMEOUT(!stagedPath(staging, entry.contentId + ".f160.mp4").isEmpty(), 5000);
    const QString videoStream = stagedPath(staging, entry.contentId + ".f160.mp4");

    adapter.cancelDownload(entry.platform, entry.contentId, false);
    QTest::qWait(200);
    QCOMPARE(failed.count(), 0);
    QVERIFY(QFileInfo::exists(videoStream)); // 暂停留中间态，恢复负责自愈。

    qputenv("OCTOGRAB_FAKEYTDLP_MODE", "run");
    adapter.download(entry, TierSelection{});
    QVERIFY(completed.wait(5000));
    QCOMPARE(failed.count(), 0);
    const DownloadOutcome outcome = completed.first().first().value<DownloadOutcome>();
    QCOMPARE(outcome.artifacts.first().stagedFilePath,
             QFileInfo(videoStream).dir().filePath(entry.contentId + ".mp4"));
    QVERIFY(!QFileInfo::exists(videoStream));
    QVERIFY(stagedPath(staging, entry.contentId + ".f139.m4a").isEmpty());
}

// 已暂停的任务可以清理，完整文件与不属于本任务的文件原样保留。
void TstYtDlpAdapter::cleanupEstimateExcludesUnrelatedAndCompleteFiles()
{
    QTemporaryDir staging;
    QVERIFY(staging.isValid());
    YtDlpAdapter adapter(fakeYtdlpPath(), {}, staging.path());
    const auto item = pauseCandidate("cleanup1234");
    const auto id = item.contentId;
    const QStringList keep{id + ".mp4", id + ".notes", id + ".other.mp4.part",
                           id + "0.mp4.part", id + ".bak.srt"};
    for (const QString &name : keep) {
        QFile file(staging.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("keep");
    }
    qputenv("OCTOGRAB_FAKEYTDLP_MODE", "hang");
    QSignalSpy progress(&adapter, &BackendAdapter::downloadProgressed);
    adapter.download(item, {});
    QVERIFY(progress.wait(5000));
    adapter.cancelDownload(item.platform, id, false);
    QTest::qWait(200);
    const QFileInfo part(stagedPath(staging, id + ".mp4.part"));
    QVERIFY(part.size() > 0);
    QCOMPARE(adapter.discardableBytes(item.platform, id), part.size());
    QCOMPARE(adapter.discardableBytes("Other", id), 0);
    adapter.cancelDownload(item.platform, id, true);
    QTRY_VERIFY(!QFileInfo::exists(part.filePath()));
    for (const QString &name : keep)
        QVERIFY2(QFileInfo::exists(staging.filePath(name)), qPrintable(name));
}

void TstYtDlpAdapter::cleanupDoesNotClaimAnotherTasksStreamName()
{
    QTemporaryDir staging;
    QVERIFY(staging.isValid());
    YtDlpAdapter adapter(fakeYtdlpPath(), {}, staging.path());
    const auto a = pauseCandidate("clip");
    const auto b = pauseCandidate("clip.f137");
    qputenv("OCTOGRAB_FAKEYTDLP_MODE", "hang");
    QSignalSpy progress(&adapter, &BackendAdapter::downloadProgressed);
    for (const auto &item : {a, b}) {
        adapter.download(item, {});
        QVERIFY(progress.wait(5000));
        adapter.cancelDownload(item.platform, item.contentId, false);
    }
    QTest::qWait(200);
    const QString other = stagedPath(staging, "clip.f137.mp4.part");
    const auto size = QFileInfo(other).size();
    QVERIFY(size > 0);
    adapter.cancelDownload(a.platform, a.contentId, true);
    QCOMPARE(QFileInfo(other).size(), size);
    QCOMPARE(adapter.discardableBytes(a.platform, a.contentId), 0);
}

void TstYtDlpAdapter::cleanupIsolatesSameIdAcrossPlatforms()
{
    QTemporaryDir staging;
    QVERIFY(staging.isValid());
    YtDlpAdapter adapter(fakeYtdlpPath(), {}, staging.path());
    const auto a = pauseCandidate("same");
    auto b = a;
    b.platform = "other";
    qputenv("OCTOGRAB_FAKEYTDLP_MODE", "hang");
    QSignalSpy progress(&adapter, &BackendAdapter::downloadProgressed);
    for (const auto &item : {a, b}) {
        adapter.download(item, {});
        QVERIFY(progress.wait(5000));
        adapter.cancelDownload(item.platform, item.contentId, false);
    }
    QTest::qWait(200);
    const auto size = adapter.discardableBytes(a.platform, a.contentId);
    QVERIFY(size > 0);
    QCOMPARE(adapter.discardableBytes(b.platform, b.contentId), size);
    adapter.cancelDownload(a.platform, a.contentId, true);
    QCOMPARE(adapter.discardableBytes(b.platform, b.contentId), size);
    adapter.cancelDownload(b.platform, b.contentId, true);
    QVERIFY(stagedPath(staging, "same.mp4.part").isEmpty());
}

void TstYtDlpAdapter::cancellationWithoutOwnershipPreservesFiles()
{
    QTemporaryDir staging;
    QVERIFY(staging.isValid());
    YtDlpAdapter adapter(fakeYtdlpPath(), QString(), staging.path());

    const QString id = QStringLiteral("pausedvid01");
    QFile part(staging.filePath(id + QStringLiteral(".mp4.part")));
    QVERIFY(part.open(QIODevice::WriteOnly));
    part.write("half");
    part.close();

    QSignalSpy failed(&adapter, &BackendAdapter::downloadFailed);
    QSignalSpy completed(&adapter, &BackendAdapter::downloadCompleted);
    adapter.cancelDownload(kPlatform, id, true);
    QTest::qWait(100);
    QCOMPARE(failed.count(), 0);
    QCOMPARE(completed.count(), 0);
    QVERIFY(QFileInfo::exists(part.fileName()));
}

// 取消后立刻重下：退避删旧文件的定时器不许误删新下载的文件（代际守卫）。
// 真竞态在新下载**走完关句柄**之后：残留的 discard 重试会把新产物当旧文件删掉
//（在飞时 Windows 句柄锁着反而删不掉）。第二条用 run 模式快速走完复现这条时序。
void TstYtDlpAdapter::redownloadRightAfterCancelKeepsItsOwnFiles()
{
    QTemporaryDir staging;
    QVERIFY(staging.isValid());
    YtDlpAdapter adapter(fakeYtdlpPath(), QString(), staging.path());

    const MediaEntry entry = pauseCandidate(QStringLiteral("redlvid0001"));
    QSignalSpy progressed(&adapter, &BackendAdapter::downloadProgressed);
    QSignalSpy completed(&adapter, &BackendAdapter::downloadCompleted);
    adapter.download(entry, TierSelection{});
    QVERIFY(progressed.wait(5000));
    adapter.cancelDownload(entry.platform, entry.contentId, true);
    // 不等旧进程收尾就重下：行回未下载态后用户立刻点「下载」就是这条时序。
    adapter.download(entry, TierSelection{});
    QVERIFY(completed.wait(5000));
    const QString product = stagedPath(staging, entry.contentId + ".mp4");
    QVERIFY(QFileInfo::exists(product));

    // 退避重试跨约 8 秒：等过前几轮，新产物必须还在。
    QTest::qWait(3000);
    QVERIFY(QFileInfo::exists(product));
}

QTEST_GUILESS_MAIN(TstYtDlpAdapter)
#include "tst_ytdlpadapter.moc"
