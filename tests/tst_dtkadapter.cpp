#include <memory>

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrlQuery>

#include <QtTest>

#include <core/backendid.h>
#include <core/dtkadapter.h>
#include <core/dtkoutput.h>
#include <core/platform.h>

#include "fakedtkserver.h"

using namespace octograb;

namespace {

const QUrl kVideoUrl{QStringLiteral("https://www.douyin.com/video/7412345678901234567")};
const QUrl kShortUrl{QStringLiteral("https://v.douyin.com/uzkhDqAAhg8/")};
const QUrl kProfileUrl{QStringLiteral("https://www.douyin.com/user/MS4wLjABAAAAsec")};
const QString kContentId = QStringLiteral("7412345678901234567");

// ---- 造 dtk 归一化 JSON 的小工具 ----

QJsonObject videoContent(const QString &id = kContentId,
                         const QString &title = QStringLiteral("抖音作品"),
                         const QString &kind = QStringLiteral("video"))
{
    QJsonObject author;
    author.insert(QStringLiteral("nickname"), QStringLiteral("抖音作者"));
    author.insert(QStringLiteral("sec_uid"), QStringLiteral("sec-") + id);
    QJsonObject video;
    video.insert(QStringLiteral("url"), QStringLiteral("https://cdn.example/") + id + QStringLiteral(".mp4"));
    video.insert(QStringLiteral("height"), 1080);
    video.insert(QStringLiteral("size_bytes"), 19156365);
    video.insert(QStringLiteral("watermark"), false);
    QJsonObject cover;
    cover.insert(QStringLiteral("url"), QStringLiteral("https://cdn.example/") + id + QStringLiteral(".jpeg"));
    QJsonObject media;
    media.insert(QStringLiteral("video"), video);
    media.insert(QStringLiteral("covers"), QJsonArray{cover});
    QJsonObject content;
    content.insert(QStringLiteral("kind"), kind);
    content.insert(QStringLiteral("content_id"), id);
    content.insert(QStringLiteral("title"), title);
    content.insert(QStringLiteral("author"), author);
    content.insert(QStringLiteral("platform"), QStringLiteral("douyin"));
    content.insert(QStringLiteral("web_url"), QStringLiteral("https://www.douyin.com/video/") + id);
    content.insert(QStringLiteral("created_at"), 1700000000);
    content.insert(QStringLiteral("duration_ms"), 15000);
    content.insert(QStringLiteral("media"), media);
    return content;
}

QJsonObject parseUrlVideo(const QString &id = kContentId)
{
    QJsonObject data;
    data.insert(QStringLiteral("allowed"), true);
    data.insert(QStringLiteral("resource"), QStringLiteral("video"));
    data.insert(QStringLiteral("resource_id"), id);
    data.insert(QStringLiteral("needs_expansion"), false);
    return data;
}

QJsonObject parseUrlUser(const QString &secUid = QStringLiteral("MS4wLjABAAAAsec"))
{
    QJsonObject data;
    data.insert(QStringLiteral("allowed"), true);
    data.insert(QStringLiteral("resource"), QStringLiteral("user"));
    data.insert(QStringLiteral("resource_id"), secUid);
    data.insert(QStringLiteral("needs_expansion"), false);
    return data;
}

QJsonObject parseUrlShort()
{
    QJsonObject data;
    data.insert(QStringLiteral("allowed"), true);
    data.insert(QStringLiteral("needs_expansion"), true);
    return data;
}

QJsonObject postsPage(const QJsonArray &items, bool hasMore, const QString &cursor = QString())
{
    QJsonObject page;
    page.insert(QStringLiteral("items"), items);
    page.insert(QStringLiteral("has_more"), hasMore);
    page.insert(QStringLiteral("cursor"), cursor);
    return page;
}

QJsonObject userResult(const QString &uid = QStringLiteral("MS4wLjABAAAAsec"))
{
    QJsonObject user;
    user.insert(QStringLiteral("uid"), uid);
    user.insert(QStringLiteral("nickname"), QStringLiteral("抖音作者"));
    user.insert(QStringLiteral("platform"), QStringLiteral("douyin"));
    return user;
}

QJsonObject videoFile(const QString &sha256, const QString &name = QStringLiteral("video.mp4"))
{
    QJsonObject file;
    file.insert(QStringLiteral("kind"), QStringLiteral("video"));
    file.insert(QStringLiteral("name"), name);
    file.insert(QStringLiteral("state"), QStringLiteral("done"));
    file.insert(QStringLiteral("sha256"), sha256);
    file.insert(QStringLiteral("bytes"), 4);
    return file;
}

QJsonObject downloadRecord(const QString &state,
                           const QJsonObject &progress = QJsonObject(),
                           const QJsonArray &files = QJsonArray(),
                           bool onDisk = true)
{
    QJsonObject record;
    record.insert(QStringLiteral("id"), QStringLiteral("dl-1"));
    record.insert(QStringLiteral("state"), state);
    record.insert(QStringLiteral("on_disk"), onDisk);
    if (!progress.isEmpty())
        record.insert(QStringLiteral("progress"), progress);
    else
        record.insert(QStringLiteral("progress"), QJsonValue::Null);
    record.insert(QStringLiteral("files"), files);
    return record;
}

QString sha256Hex(const QByteArray &bytes)
{
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

// 夹具：起假服务，适配器指它，轮询间隔注 5ms、两个超时注短值（默认 2s，超时测试另注）。
struct DtkFixture {
    FakeDtkServer server;
    QTemporaryDir staging;
    std::unique_ptr<DtkAdapter> adapter;
    // resolved 信号里的条目用 lambda 接（QList<MediaEntry> 不必进 QVariant），spy 只管等与计数。
    QList<MediaEntry> resolvedEntries;

    explicit DtkFixture(int taskTimeoutMs = 2000, int downloadTimeoutMs = 2000)
    {
        QVERIFY(server.listen());
        adapter = std::make_unique<DtkAdapter>(server.baseUrl().toString(),
                                               QStringLiteral("test-key"),
                                               staging.path(),
                                               nullptr,
                                               5,
                                               taskTimeoutMs,
                                               downloadTimeoutMs);
        QObject::connect(adapter.get(), &BackendAdapter::resolved, adapter.get(),
                         [this](const QUrl &, const QList<MediaEntry> &entries) {
                             resolvedEntries = entries;
                         });
    }
};

} // namespace

class TstDtkAdapter : public QObject
{
    Q_OBJECT

private slots:
    // ---- 纯函数：链接识别 ----
    void identifyLinkRecognizesVideo();
    void identifyLinkRecognizesProfile();
    void identifyLinkShortNeedsExpansion();
    void identifyLinkUnsupported();
    void classifyParseResultKinds();

    // ---- 纯函数：条目映射 ----
    void entryFromContentMapsFields();
    void entryFromContentFallsBackToRequestUrl();
    void videoEntriesFromPageFiltersNonVideo();
    void nextPageCursorStopsCorrectly();

    // ---- 纯函数：下载 ----
    void videoFileNamePicksDoneVideo();
    void progressFromJsonMapsNumbers();

    // ---- 纯函数：档位 ----
    void tierSupportGraysQualityAndAudio();

    // ---- 纯函数：话术 ----
    void failureReasonTranslatesCodes();
    void failureReasonFallsBackByStatus();
    void failureReasonTransport();

    // ---- 适配器：accepts / 出处 ----
    void acceptsOnlyDouyin();
    void provenanceIsDtkWatermarkFree();

    // ---- 适配器：解析 ----
    void resolveSingleVideo();
    void resolveShortLinkVideo();
    void resolveShortLinkProfile();
    void resolveProfilePagesThrough();
    void resolveMidPageFailureFailsWhole();
    void resolveImageAlbumFailsReadably();
    void resolvePollsTaskOn202();
    void resolveNotConfiguredFails();
    void resolveAuthFailureTranslated();
    void resolveConnectionRefused();
    void resolveWaitNeverExceedsCap();

    // ---- 适配器：下载 ----
    void downloadFetchesVideoFile();
    void downloadReportsProgress();
    void downloadChecksumMismatchFails();
    void downloadFailedStateFails();
    void downloadNotConfiguredFails();
    void downloadTimeoutFails();
    void downloadSendsSkipExisting();

    // ---- 适配器：测试连接 ----
    void testConnectionReportsVersion();
    void testConnectionAuthFailure();

    // ---- 纯函数：信封与 sha ----
    void envelopeParsesSuccessAndError();
    void videoFileSha256ReadsByName();

    // ---- 适配器：partial / 缺 id / 认不出 ----
    void downloadPartialWithVideoDoneFetches();
    void downloadPartialWithoutVideoFails();
    void downloadMissingIdFails();
    void resolveUnsupportedLinkReason();
};

// ---- 纯函数：链接识别 ----

void TstDtkAdapter::identifyLinkRecognizesVideo()
{
    const dtk::LinkTarget target = dtk::identifyLink(parseUrlVideo());
    QCOMPARE(target.kind, dtk::LinkTarget::Kind::Video);
    QCOMPARE(target.resourceId, kContentId);
}

void TstDtkAdapter::identifyLinkRecognizesProfile()
{
    const dtk::LinkTarget target = dtk::identifyLink(parseUrlUser());
    QCOMPARE(target.kind, dtk::LinkTarget::Kind::Profile);
    QCOMPARE(target.resourceId, QStringLiteral("MS4wLjABAAAAsec"));
}

void TstDtkAdapter::identifyLinkShortNeedsExpansion()
{
    QCOMPARE(dtk::identifyLink(parseUrlShort()).kind, dtk::LinkTarget::Kind::NeedsExpansion);
}

void TstDtkAdapter::identifyLinkUnsupported()
{
    QJsonObject notAllowed = parseUrlVideo();
    notAllowed.insert(QStringLiteral("allowed"), false);
    QCOMPARE(dtk::identifyLink(notAllowed).kind, dtk::LinkTarget::Kind::Unsupported);

    QJsonObject noId = parseUrlVideo();
    noId.insert(QStringLiteral("resource_id"), QString());
    QCOMPARE(dtk::identifyLink(noId).kind, dtk::LinkTarget::Kind::Unsupported);

    QJsonObject otherResource = parseUrlVideo();
    otherResource.insert(QStringLiteral("resource"), QStringLiteral("hashtag"));
    QCOMPARE(dtk::identifyLink(otherResource).kind, dtk::LinkTarget::Kind::Unsupported);
}

void TstDtkAdapter::classifyParseResultKinds()
{
    QCOMPARE(dtk::classifyParseResult(videoContent()), dtk::ParseResultKind::Post);
    QCOMPARE(dtk::classifyParseResult(userResult()), dtk::ParseResultKind::Profile);
    QCOMPARE(dtk::classifyParseResult(QJsonObject{}), dtk::ParseResultKind::Unknown);
}

// ---- 纯函数：条目映射 ----

void TstDtkAdapter::entryFromContentMapsFields()
{
    const MediaEntry entry = dtk::entryFromContent(videoContent(), kShortUrl);
    QCOMPARE(entry.platform, QStringLiteral("douyin"));
    QCOMPARE(entry.contentId, kContentId);
    QCOMPARE(entry.title, QStringLiteral("抖音作品"));
    QCOMPARE(entry.author, QStringLiteral("抖音作者"));
    // 作品自带 web_url，用它而不是请求链接（每条产物自己的规范链接）。
    QCOMPARE(entry.sourceUrl, QUrl(QStringLiteral("https://www.douyin.com/video/") + kContentId));
    QCOMPARE(entry.thumbnailUrl, QUrl(QStringLiteral("https://cdn.example/") + kContentId + QStringLiteral(".jpeg")));
    QCOMPARE(entry.mediaType, MediaType::Video);
    QCOMPARE(entry.durationSeconds.value(), 15);
    QCOMPARE(entry.sizeBytes.value(), 19156365);
    QCOMPARE(entry.resolutionHeight.value(), 1080);
    QVERIFY(entry.uploadDate.has_value());
    // 单条不带合集段（单条自动下载的判定靠它）。
    QVERIFY(!entry.collection.has_value());
}

void TstDtkAdapter::entryFromContentFallsBackToRequestUrl()
{
    QJsonObject content = videoContent();
    content.remove(QStringLiteral("web_url"));
    const MediaEntry entry = dtk::entryFromContent(content, kShortUrl);
    QCOMPARE(entry.sourceUrl, kShortUrl);
}

void TstDtkAdapter::videoEntriesFromPageFiltersNonVideo()
{
    const QJsonArray items{videoContent(QStringLiteral("1"), QStringLiteral("视频一")),
                           videoContent(QStringLiteral("2"), QStringLiteral("图文"), QStringLiteral("image_album")),
                           videoContent(QStringLiteral("3"), QStringLiteral("直播"), QStringLiteral("live")),
                           videoContent(QStringLiteral("4"), QStringLiteral("视频二"))};
    const QList<MediaEntry> entries = dtk::videoEntriesFromPage(postsPage(items, false), kProfileUrl);
    QCOMPARE(entries.size(), 2);
    QCOMPARE(entries.at(0).contentId, QStringLiteral("1"));
    QCOMPARE(entries.at(1).contentId, QStringLiteral("4"));
    // 主页批次每条带合集段（Channel + 作者），哪怕只剩一条也不走单条自动下载。
    QVERIFY(entries.at(0).collection.has_value());
    QCOMPARE(entries.at(0).collection->kind, CollectionKind::Channel);
    QCOMPARE(entries.at(0).collection->title, QStringLiteral("抖音作者"));
}

void TstDtkAdapter::nextPageCursorStopsCorrectly()
{
    QCOMPARE(dtk::nextPageCursor(postsPage(QJsonArray{}, true, QStringLiteral("c2"))), QStringLiteral("c2"));
    QCOMPARE(dtk::nextPageCursor(postsPage(QJsonArray{}, false, QStringLiteral("c2"))), QString());
    QCOMPARE(dtk::nextPageCursor(postsPage(QJsonArray{}, true, QString())), QString());
    // has_more 缺省时看 cursor（与 dtk 控制台同款判据）。
    QJsonObject noFlag;
    noFlag.insert(QStringLiteral("items"), QJsonArray{});
    noFlag.insert(QStringLiteral("cursor"), QStringLiteral("c3"));
    QCOMPARE(dtk::nextPageCursor(noFlag), QStringLiteral("c3"));
}

// ---- 纯函数：下载 ----

void TstDtkAdapter::videoFileNamePicksDoneVideo()
{
    QJsonObject cover;
    cover.insert(QStringLiteral("kind"), QStringLiteral("cover"));
    cover.insert(QStringLiteral("name"), QStringLiteral("cover.jpeg"));
    cover.insert(QStringLiteral("state"), QStringLiteral("done"));
    QJsonObject runningVideo;
    runningVideo.insert(QStringLiteral("kind"), QStringLiteral("video"));
    runningVideo.insert(QStringLiteral("name"), QStringLiteral("video.mp4"));
    runningVideo.insert(QStringLiteral("state"), QStringLiteral("running"));

    // 只有 cover done、video 还在跑 → 没有可取回的视频。
    QCOMPARE(dtk::videoFileName(downloadRecord(QStringLiteral("running"), QJsonObject(),
                                               QJsonArray{cover, runningVideo})), QString());
    // video done → 取它。
    const QJsonArray files{cover, videoFile(QStringLiteral("abc"))};
    QCOMPARE(dtk::videoFileName(downloadRecord(QStringLiteral("done"), QJsonObject(), files)),
             QStringLiteral("video.mp4"));
}

void TstDtkAdapter::progressFromJsonMapsNumbers()
{
    QJsonObject progress;
    progress.insert(QStringLiteral("bytes"), 1000);
    progress.insert(QStringLiteral("bytes_expected"), 5000);
    progress.insert(QStringLiteral("bytes_per_second"), 250.5);
    const DownloadProgress event = dtk::progressFromJson(progress, QStringLiteral("douyin"), kContentId);
    QCOMPARE(event.platform, QStringLiteral("douyin"));
    QCOMPARE(event.contentId, kContentId);
    QCOMPARE(event.downloadedBytes, 1000);
    QCOMPARE(event.totalBytes.value(), 5000);
    QCOMPARE(event.bytesPerSecond.value(), 250.5);

    // 缺字段不补零值：expected/rate 缺就是没有。
    const DownloadProgress bare = dtk::progressFromJson(QJsonObject{}, QStringLiteral("douyin"), kContentId);
    QCOMPARE(bare.downloadedBytes, 0);
    QVERIFY(!bare.totalBytes.has_value());
    QVERIFY(!bare.bytesPerSecond.has_value());
}

// ---- 纯函数：档位 ----

void TstDtkAdapter::tierSupportGraysQualityAndAudio()
{
    QVERIFY(dtk::mediaTypeSupport(MediaType::Video).supported);
    const TierSupport audio = dtk::mediaTypeSupport(MediaType::Audio);
    QVERIFY(!audio.supported);
    QVERIFY(!audio.reason.isEmpty());
    for (const QualityTier quality : {QualityTier::Original, QualityTier::BestAvailable,
                                      QualityTier::Resolution2160, QualityTier::Resolution1080,
                                      QualityTier::Resolution720}) {
        const TierSupport support = dtk::qualitySupport(quality);
        QVERIFY(!support.supported);
        QVERIFY(!support.reason.isEmpty());
    }
}

// ---- 纯函数：话术 ----

void TstDtkAdapter::failureReasonTranslatesCodes()
{
    // 每个码翻成两句封顶的话，且不贴原始码。
    const QStringList codes{QStringLiteral("UNAUTHENTICATED"), QStringLiteral("FORBIDDEN"),
                            QStringLiteral("NOT_FOUND"), QStringLiteral("RATE_LIMITED"),
                            QStringLiteral("IDENTITY_POOL_EXHAUSTED"), QStringLiteral("RISK_CONTROL"),
                            QStringLiteral("BUSINESS_ERROR"), QStringLiteral("UNSUPPORTED_CONTENT"),
                            QStringLiteral("TASK_NOT_FOUND"), QStringLiteral("INVALID_PARAM")};
    for (const QString &code : codes) {
        const QString reason = dtk::failureReason(code, 400);
        QVERIFY(!reason.isEmpty());
        QVERIFY(!reason.contains(code)); // 不贴原始错误码（ui.md 状态与反馈 6）。
    }
    QVERIFY(dtk::failureReason(QStringLiteral("UNAUTHENTICATED"), 401).contains(QStringLiteral("API key")));
}

void TstDtkAdapter::failureReasonFallsBackByStatus()
{
    // 认不出的码按状态退到通用句，仍然不贴码。
    const QString unknown = dtk::failureReason(QStringLiteral("SOMETHING_NEW"), 503);
    QVERIFY(!unknown.isEmpty());
    QVERIFY(!unknown.contains(QStringLiteral("SOMETHING_NEW")));
    QVERIFY(!dtk::failureReason(QString(), 500).isEmpty());
    QVERIFY(!dtk::failureReason(QString(), 404).isEmpty());
}

void TstDtkAdapter::failureReasonTransport()
{
    const QString reason = dtk::failureReason(QString(), 0);
    QVERIFY(reason.contains(QStringLiteral("连不上")));
}

// ---- 适配器：accepts / 出处 ----

void TstDtkAdapter::acceptsOnlyDouyin()
{
    DtkFixture fixture;
    QVERIFY(fixture.adapter->accepts(kVideoUrl));
    QVERIFY(fixture.adapter->accepts(kShortUrl));
    QVERIFY(fixture.adapter->accepts(kProfileUrl));
    QVERIFY(!fixture.adapter->accepts(QUrl(QStringLiteral("https://www.tiktok.com/@user/video/1"))));
    QVERIFY(!fixture.adapter->accepts(QUrl(QStringLiteral("https://www.bilibili.com/video/BV1"))));
    QVERIFY(!fixture.adapter->accepts(QUrl(QStringLiteral("https://www.youtube.com/watch?v=x"))));
    QCOMPARE(fixture.adapter->id(), BackendId::Dtk);
    QVERIFY(!fixture.adapter->fallsBackToGeneric());
    QVERIFY(!fixture.adapter->resolvesToUrlOnly());
    QVERIFY(fixture.adapter->canResolve());
}

void TstDtkAdapter::provenanceIsDtkWatermarkFree()
{
    DtkFixture fixture;
    const Provenance provenance = fixture.adapter->provenanceFor(QStringLiteral("douyin"));
    QCOMPARE(provenance.backend, BackendId::Dtk);
    QVERIFY(provenance.watermarkFree);
    QCOMPARE(backendName(BackendId::Dtk), QStringLiteral("dtk"));
    QCOMPARE(backendIdForName(QStringLiteral("dtk")).value(), BackendId::Dtk);
}

// ---- 适配器：解析 ----

void TstDtkAdapter::resolveSingleVideo()
{
    DtkFixture fixture;
    fixture.server.setHandler([](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/tools/parse-url"))
            return {200, dtkSuccessEnvelope(parseUrlVideo())};
        if (request.path == QStringLiteral("/api/v1/douyin/video"))
            return {200, dtkSuccessEnvelope(videoContent())};
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });

    QSignalSpy resolved(fixture.adapter.get(), &BackendAdapter::resolved);
    QSignalSpy failed(fixture.adapter.get(), &BackendAdapter::resolveFailed);
    fixture.adapter->resolve(kVideoUrl);
    QVERIFY(resolved.wait(5000));
    QCOMPARE(failed.count(), 0);

    const QList<MediaEntry> entries = fixture.resolvedEntries;
    QCOMPARE(entries.size(), 1);
    QCOMPARE(entries.first().contentId, kContentId);
    QCOMPARE(entries.first().title, QStringLiteral("抖音作品"));
    QCOMPARE(resolved.first().at(0).toUrl(), kVideoUrl);

    // 请求形状：带 X-API-Key，数据端点 wait=30。
    bool sawKey = false;
    bool sawWait = false;
    for (const FakeDtkServer::Request &request : fixture.server.requests()) {
        if (request.headers.value(QByteArrayLiteral("x-api-key")) == QByteArrayLiteral("test-key"))
            sawKey = true;
        if (request.query.queryItemValue(QStringLiteral("wait")) == QStringLiteral("30"))
            sawWait = true;
    }
    QVERIFY(sawKey);
    QVERIFY(sawWait);
}

void TstDtkAdapter::resolveShortLinkVideo()
{
    DtkFixture fixture;
    fixture.server.setHandler([](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/tools/parse-url"))
            return {200, dtkSuccessEnvelope(parseUrlShort())};
        if (request.path == QStringLiteral("/api/v1/parse") && request.method == QByteArrayLiteral("POST"))
            return {200, dtkSuccessEnvelope(videoContent())};
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });

    QSignalSpy resolved(fixture.adapter.get(), &BackendAdapter::resolved);
    fixture.adapter->resolve(kShortUrl);
    QVERIFY(resolved.wait(5000));
    QCOMPARE(fixture.resolvedEntries.size(), 1);

    // POST /parse 的 body 带着原始短链。
    bool sawParseBody = false;
    for (const FakeDtkServer::Request &request : fixture.server.requests()) {
        if (request.path == QStringLiteral("/api/v1/parse")) {
            const QJsonObject body = QJsonDocument::fromJson(request.body).object();
            if (body.value(QStringLiteral("url")).toString() == kShortUrl.toString())
                sawParseBody = true;
        }
    }
    QVERIFY(sawParseBody);
}

void TstDtkAdapter::resolveShortLinkProfile()
{
    DtkFixture fixture;
    fixture.server.setHandler([](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/tools/parse-url"))
            return {200, dtkSuccessEnvelope(parseUrlShort())};
        if (request.path == QStringLiteral("/api/v1/parse"))
            return {200, dtkSuccessEnvelope(userResult())};
        if (request.path == QStringLiteral("/api/v1/douyin/user/posts"))
            return {200, dtkSuccessEnvelope(postsPage(QJsonArray{videoContent()}, false))};
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });

    QSignalSpy resolved(fixture.adapter.get(), &BackendAdapter::resolved);
    fixture.adapter->resolve(kShortUrl);
    QVERIFY(resolved.wait(5000));
    const QList<MediaEntry> entries = fixture.resolvedEntries;
    QCOMPARE(entries.size(), 1);
    QVERIFY(entries.first().collection.has_value());
}

void TstDtkAdapter::resolveProfilePagesThrough()
{
    DtkFixture fixture;
    fixture.server.setHandler([](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/tools/parse-url"))
            return {200, dtkSuccessEnvelope(parseUrlUser())};
        if (request.path == QStringLiteral("/api/v1/douyin/user/posts")) {
            const QString cursor = request.query.queryItemValue(QStringLiteral("cursor"));
            if (cursor.isEmpty()) {
                // 第一页：一条视频 + 一条图文（过滤），还有下一页。
                const QJsonArray items{videoContent(QStringLiteral("1")),
                                       videoContent(QStringLiteral("2"), QStringLiteral("图文"), QStringLiteral("image_album"))};
                return {200, dtkSuccessEnvelope(postsPage(items, true, QStringLiteral("cursor-2")))};
            }
            if (cursor == QStringLiteral("cursor-2")) {
                const QJsonArray items{videoContent(QStringLiteral("3"))};
                return {200, dtkSuccessEnvelope(postsPage(items, false))};
            }
        }
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });

    QSignalSpy resolved(fixture.adapter.get(), &BackendAdapter::resolved);
    fixture.adapter->resolve(kProfileUrl);
    QVERIFY(resolved.wait(5000));
    const QList<MediaEntry> entries = fixture.resolvedEntries;
    QCOMPARE(entries.size(), 2); // 图文被过滤，两页视频合起来
    QCOMPARE(entries.at(0).contentId, QStringLiteral("1"));
    QCOMPARE(entries.at(1).contentId, QStringLiteral("3"));

    // 第二页真带着第一页给的 cursor。
    bool sawCursor = false;
    for (const FakeDtkServer::Request &request : fixture.server.requests()) {
        if (request.query.queryItemValue(QStringLiteral("cursor")) == QStringLiteral("cursor-2"))
            sawCursor = true;
    }
    QVERIFY(sawCursor);
}

void TstDtkAdapter::resolveMidPageFailureFailsWhole()
{
    DtkFixture fixture;
    fixture.server.setHandler([](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/tools/parse-url"))
            return {200, dtkSuccessEnvelope(parseUrlUser())};
        if (request.path == QStringLiteral("/api/v1/douyin/user/posts")) {
            const QString cursor = request.query.queryItemValue(QStringLiteral("cursor"));
            if (cursor.isEmpty())
                return {200, dtkSuccessEnvelope(postsPage(QJsonArray{videoContent(QStringLiteral("1"))}, true, QStringLiteral("c2")))};
            return {502, dtkErrorEnvelope(QStringLiteral("RISK_CONTROL"))};
        }
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });

    QSignalSpy resolved(fixture.adapter.get(), &BackendAdapter::resolved);
    QSignalSpy failed(fixture.adapter.get(), &BackendAdapter::resolveFailed);
    fixture.adapter->resolve(kProfileUrl);
    QVERIFY(failed.wait(5000));
    QCOMPARE(resolved.count(), 0); // 不交付部分批次（票 23 定案⑧）
    QVERIFY(!failed.first().at(0).value<ResolveFailure>().reason.isEmpty());
}

void TstDtkAdapter::resolveImageAlbumFailsReadably()
{
    DtkFixture fixture;
    fixture.server.setHandler([](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/tools/parse-url"))
            return {200, dtkSuccessEnvelope(parseUrlVideo())};
        if (request.path == QStringLiteral("/api/v1/douyin/video"))
            return {200, dtkSuccessEnvelope(videoContent(kContentId, QStringLiteral("图文"), QStringLiteral("image_album")))};
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });

    QSignalSpy failed(fixture.adapter.get(), &BackendAdapter::resolveFailed);
    fixture.adapter->resolve(kVideoUrl);
    QVERIFY(failed.wait(5000));
    QCOMPARE(failed.first().at(0).value<ResolveFailure>().reason, dtk::imageAlbumReason());
}

void TstDtkAdapter::resolvePollsTaskOn202()
{
    DtkFixture fixture;
    int taskCalls = 0;
    fixture.server.setHandler([&taskCalls](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/tools/parse-url"))
            return {200, dtkSuccessEnvelope(parseUrlVideo())};
        if (request.path == QStringLiteral("/api/v1/douyin/video")) {
            QJsonObject data;
            data.insert(QStringLiteral("task_id"), QStringLiteral("task-1"));
            data.insert(QStringLiteral("state"), QStringLiteral("running"));
            return {202, dtkSuccessEnvelope(data)};
        }
        if (request.path == QStringLiteral("/api/v1/tasks/task-1")) {
            taskCalls += 1;
            QJsonObject data;
            data.insert(QStringLiteral("task_id"), QStringLiteral("task-1"));
            if (taskCalls < 2) {
                data.insert(QStringLiteral("state"), QStringLiteral("running"));
                return {200, dtkSuccessEnvelope(data)};
            }
            data.insert(QStringLiteral("state"), QStringLiteral("done"));
            data.insert(QStringLiteral("data"), videoContent());
            return {200, dtkSuccessEnvelope(data)};
        }
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });

    QSignalSpy resolved(fixture.adapter.get(), &BackendAdapter::resolved);
    fixture.adapter->resolve(kVideoUrl);
    QVERIFY(resolved.wait(5000));
    QCOMPARE(fixture.resolvedEntries.size(), 1);
    QVERIFY(taskCalls >= 2); // 真轮询了任务，不是只问一次
}

void TstDtkAdapter::resolveNotConfiguredFails()
{
    QTemporaryDir staging;
    DtkAdapter adapter(QString(), QStringLiteral("key"), staging.path());
    QSignalSpy failed(&adapter, &BackendAdapter::resolveFailed);
    adapter.resolve(kVideoUrl);
    QCOMPARE(failed.count(), 1); // 同步失败，不发请求
    QCOMPARE(failed.first().at(0).value<ResolveFailure>().reason, dtk::notConfiguredReason());
}

void TstDtkAdapter::resolveAuthFailureTranslated()
{
    DtkFixture fixture;
    fixture.server.setHandler([](const FakeDtkServer::Request &) -> FakeDtkServer::Response {
        return {401, dtkErrorEnvelope(QStringLiteral("UNAUTHENTICATED"))};
    });
    QSignalSpy failed(fixture.adapter.get(), &BackendAdapter::resolveFailed);
    fixture.adapter->resolve(kVideoUrl);
    QVERIFY(failed.wait(5000));
    const QString reason = failed.first().at(0).value<ResolveFailure>().reason;
    QVERIFY(reason.contains(QStringLiteral("API key")));
    QVERIFY(!reason.contains(QStringLiteral("UNAUTHENTICATED")));
}

void TstDtkAdapter::resolveConnectionRefused()
{
    // 指一个没人听的端口：传输层失败，话术说连不上。
    QTemporaryDir staging;
    DtkAdapter adapter(QStringLiteral("http://127.0.0.1:1"), QStringLiteral("key"), staging.path());
    QSignalSpy failed(&adapter, &BackendAdapter::resolveFailed);
    adapter.resolve(kVideoUrl);
    QVERIFY(failed.wait(5000));
    QVERIFY(failed.first().at(0).value<ResolveFailure>().reason.contains(QStringLiteral("连不上")));
}

void TstDtkAdapter::resolveWaitNeverExceedsCap()
{
    DtkFixture fixture;
    fixture.server.setHandler([](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/tools/parse-url"))
            return {200, dtkSuccessEnvelope(parseUrlUser())};
        if (request.path == QStringLiteral("/api/v1/douyin/user/posts"))
            return {200, dtkSuccessEnvelope(postsPage(QJsonArray{videoContent()}, false))};
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });
    QSignalSpy resolved(fixture.adapter.get(), &BackendAdapter::resolved);
    fixture.adapter->resolve(kProfileUrl);
    QVERIFY(resolved.wait(5000));
    for (const FakeDtkServer::Request &request : fixture.server.requests()) {
        const QString wait = request.query.queryItemValue(QStringLiteral("wait"));
        if (!wait.isEmpty())
            QVERIFY(wait.toInt() <= 30); // wait 上限 30（实测 50 → 400）
    }
}

// ---- 适配器：下载 ----

void TstDtkAdapter::downloadFetchesVideoFile()
{
    DtkFixture fixture;
    const QByteArray videoBytes = QByteArrayLiteral("video-bytes");
    const QString sha = sha256Hex(videoBytes);
    fixture.server.setHandler([&videoBytes, &sha](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/downloads") && request.method == QByteArrayLiteral("POST")) {
            QJsonObject data;
            data.insert(QStringLiteral("download_id"), QStringLiteral("dl-1"));
            data.insert(QStringLiteral("task_id"), QStringLiteral("task-1"));
            return {202, dtkSuccessEnvelope(data)};
        }
        if (request.path == QStringLiteral("/api/v1/downloads/dl-1"))
            return {200, dtkSuccessEnvelope(downloadRecord(QStringLiteral("done"), QJsonObject(), QJsonArray{videoFile(sha)}))};
        if (request.path == QStringLiteral("/api/v1/downloads/dl-1/files/video.mp4"))
            return {200, videoBytes, QByteArrayLiteral("video/mp4")};
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });

    MediaEntry entry;
    entry.platform = QStringLiteral("douyin");
    entry.contentId = kContentId;
    entry.title = QStringLiteral("抖音作品");
    entry.sourceUrl = kVideoUrl;

    QSignalSpy completed(fixture.adapter.get(), &BackendAdapter::downloadCompleted);
    QSignalSpy failed(fixture.adapter.get(), &BackendAdapter::downloadFailed);
    fixture.adapter->download(entry, {});
    QVERIFY(completed.wait(5000));
    QCOMPARE(failed.count(), 0);

    const DownloadOutcome outcome = completed.first().at(0).value<DownloadOutcome>();
    QCOMPARE(outcome.platform, QStringLiteral("douyin"));
    QCOMPARE(outcome.contentId, kContentId);
    QCOMPARE(outcome.artifacts.size(), 1);
    QCOMPARE(outcome.artifacts.first().entry.title, QStringLiteral("抖音作品"));
    QCOMPARE(outcome.provenance.backend, BackendId::Dtk);
    QVERIFY(outcome.artifactsIncludeTheRequest());
    // 产物真落临时区，字节与取回的一致。
    QFile staged(outcome.artifacts.first().stagedFilePath);
    QVERIFY(staged.open(QIODevice::ReadOnly));
    QCOMPARE(staged.readAll(), videoBytes);
}

void TstDtkAdapter::downloadReportsProgress()
{
    DtkFixture fixture;
    const QByteArray videoBytes = QByteArrayLiteral("abcd");
    const QString sha = sha256Hex(videoBytes);
    int polls = 0;
    fixture.server.setHandler([&](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/downloads") && request.method == QByteArrayLiteral("POST")) {
            QJsonObject data;
            data.insert(QStringLiteral("download_id"), QStringLiteral("dl-1"));
            return {202, dtkSuccessEnvelope(data)};
        }
        if (request.path == QStringLiteral("/api/v1/downloads/dl-1")) {
            polls += 1;
            if (polls < 2) {
                QJsonObject progress;
                progress.insert(QStringLiteral("bytes"), 1000);
                progress.insert(QStringLiteral("bytes_expected"), 5000);
                progress.insert(QStringLiteral("bytes_per_second"), 250.0);
                return {200, dtkSuccessEnvelope(downloadRecord(QStringLiteral("running"), progress))};
            }
            return {200, dtkSuccessEnvelope(downloadRecord(QStringLiteral("done"), QJsonObject(), QJsonArray{videoFile(sha)}))};
        }
        if (request.path == QStringLiteral("/api/v1/downloads/dl-1/files/video.mp4"))
            return {200, videoBytes, QByteArrayLiteral("video/mp4")};
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });

    MediaEntry entry;
    entry.platform = QStringLiteral("douyin");
    entry.contentId = kContentId;
    entry.sourceUrl = kVideoUrl;

    QSignalSpy progressed(fixture.adapter.get(), &BackendAdapter::downloadProgressed);
    QSignalSpy completed(fixture.adapter.get(), &BackendAdapter::downloadCompleted);
    fixture.adapter->download(entry, {});
    QVERIFY(completed.wait(5000));
    QVERIFY(progressed.count() >= 1);
    const DownloadProgress progress = progressed.first().at(0).value<DownloadProgress>();
    QCOMPARE(progress.downloadedBytes, 1000);
    QCOMPARE(progress.totalBytes.value(), 5000);
    QCOMPARE(progress.bytesPerSecond.value(), 250.0);
}

void TstDtkAdapter::downloadChecksumMismatchFails()
{
    DtkFixture fixture;
    fixture.server.setHandler([](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/downloads") && request.method == QByteArrayLiteral("POST")) {
            QJsonObject data;
            data.insert(QStringLiteral("download_id"), QStringLiteral("dl-1"));
            return {202, dtkSuccessEnvelope(data)};
        }
        if (request.path == QStringLiteral("/api/v1/downloads/dl-1"))
            return {200, dtkSuccessEnvelope(downloadRecord(QStringLiteral("done"), QJsonObject(),
                                                         QJsonArray{videoFile(QStringLiteral("deadbeef"))}))};
        if (request.path == QStringLiteral("/api/v1/downloads/dl-1/files/video.mp4"))
            return {200, QByteArrayLiteral("video-bytes"), QByteArrayLiteral("video/mp4")};
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });

    MediaEntry entry;
    entry.platform = QStringLiteral("douyin");
    entry.contentId = kContentId;
    QSignalSpy failed(fixture.adapter.get(), &BackendAdapter::downloadFailed);
    QSignalSpy completed(fixture.adapter.get(), &BackendAdapter::downloadCompleted);
    fixture.adapter->download(entry, {});
    QVERIFY(failed.wait(5000));
    QCOMPARE(completed.count(), 0);
    QCOMPARE(failed.first().at(0).value<DownloadFailure>().reason, dtk::fileFetchFailureReason());
}

void TstDtkAdapter::downloadFailedStateFails()
{
    DtkFixture fixture;
    fixture.server.setHandler([](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/downloads") && request.method == QByteArrayLiteral("POST")) {
            QJsonObject data;
            data.insert(QStringLiteral("download_id"), QStringLiteral("dl-1"));
            return {202, dtkSuccessEnvelope(data)};
        }
        if (request.path == QStringLiteral("/api/v1/downloads/dl-1"))
            return {200, dtkSuccessEnvelope(downloadRecord(QStringLiteral("failed")))};
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });
    MediaEntry entry;
    entry.platform = QStringLiteral("douyin");
    entry.contentId = kContentId;
    QSignalSpy failed(fixture.adapter.get(), &BackendAdapter::downloadFailed);
    fixture.adapter->download(entry, {});
    QVERIFY(failed.wait(5000));
    QCOMPARE(failed.first().at(0).value<DownloadFailure>().reason,
             dtk::downloadStateFailureReason(QStringLiteral("failed")));
    QVERIFY(failed.first().at(0).value<DownloadFailure>().reason.contains("移除"));
}

void TstDtkAdapter::downloadNotConfiguredFails()
{
    QTemporaryDir staging;
    DtkAdapter adapter(QString(), QStringLiteral("key"), staging.path());
    MediaEntry entry;
    entry.platform = QStringLiteral("douyin");
    entry.contentId = kContentId;
    QSignalSpy failed(&adapter, &BackendAdapter::downloadFailed);
    adapter.download(entry, {});
    QCOMPARE(failed.count(), 1);
    QCOMPARE(failed.first().at(0).value<DownloadFailure>().reason, dtk::notConfiguredReason());
}

void TstDtkAdapter::downloadTimeoutFails()
{
    DtkFixture fixture(2000, 150); // 下载超时注 150ms
    fixture.server.setHandler([](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/downloads") && request.method == QByteArrayLiteral("POST")) {
            QJsonObject data;
            data.insert(QStringLiteral("download_id"), QStringLiteral("dl-1"));
            return {202, dtkSuccessEnvelope(data)};
        }
        if (request.path == QStringLiteral("/api/v1/downloads/dl-1"))
            return {200, dtkSuccessEnvelope(downloadRecord(QStringLiteral("running")))}; // 永不 settled
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });
    MediaEntry entry;
    entry.platform = QStringLiteral("douyin");
    entry.contentId = kContentId;
    QSignalSpy failed(fixture.adapter.get(), &BackendAdapter::downloadFailed);
    fixture.adapter->download(entry, {});
    QVERIFY(failed.wait(5000));
    QCOMPARE(failed.first().at(0).value<DownloadFailure>().reason, dtk::downloadTimeoutReason());
}

void TstDtkAdapter::downloadSendsSkipExisting()
{
    DtkFixture fixture;
    const QByteArray videoBytes = QByteArrayLiteral("abcd");
    const QString sha = sha256Hex(videoBytes);
    fixture.server.setHandler([&](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/downloads") && request.method == QByteArrayLiteral("POST")) {
            QJsonObject data;
            data.insert(QStringLiteral("download_id"), QStringLiteral("dl-1"));
            return {202, dtkSuccessEnvelope(data)};
        }
        if (request.path == QStringLiteral("/api/v1/downloads/dl-1"))
            return {200, dtkSuccessEnvelope(downloadRecord(QStringLiteral("done"), QJsonObject(), QJsonArray{videoFile(sha)}))};
        if (request.path == QStringLiteral("/api/v1/downloads/dl-1/files/video.mp4"))
            return {200, videoBytes, QByteArrayLiteral("video/mp4")};
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });
    MediaEntry entry;
    entry.platform = QStringLiteral("douyin");
    entry.contentId = kContentId;
    QSignalSpy completed(fixture.adapter.get(), &BackendAdapter::downloadCompleted);
    fixture.adapter->download(entry, {});
    QVERIFY(completed.wait(5000));

    bool sawSkip = false;
    for (const FakeDtkServer::Request &request : fixture.server.requests()) {
        if (request.path == QStringLiteral("/api/v1/downloads") && request.method == QByteArrayLiteral("POST")) {
            const QJsonObject body = QJsonDocument::fromJson(request.body).object();
            if (body.value(QStringLiteral("skip_existing")).toBool()
                && body.value(QStringLiteral("platform")).toString() == QStringLiteral("douyin")
                && body.value(QStringLiteral("content_id")).toString() == kContentId)
                sawSkip = true;
        }
    }
    QVERIFY(sawSkip);
}

// ---- 适配器：测试连接 ----

void TstDtkAdapter::testConnectionReportsVersion()
{
    DtkFixture fixture;
    fixture.server.setHandler([](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/system/status")) {
            QJsonObject data;
            data.insert(QStringLiteral("version"), QStringLiteral("5.1.11"));
            return {200, dtkSuccessEnvelope(data)};
        }
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });
    QSignalSpy tested(fixture.adapter.get(), &DtkAdapter::connectionTested);
    fixture.adapter->testConnection();
    QVERIFY(tested.wait(5000));
    QCOMPARE(tested.first().at(0).toBool(), true);
    QVERIFY(tested.first().at(1).toString().contains(QStringLiteral("5.1.11")));
}

void TstDtkAdapter::testConnectionAuthFailure()
{
    DtkFixture fixture;
    fixture.server.setHandler([](const FakeDtkServer::Request &) -> FakeDtkServer::Response {
        return {401, dtkErrorEnvelope(QStringLiteral("UNAUTHENTICATED"))};
    });
    QSignalSpy tested(fixture.adapter.get(), &DtkAdapter::connectionTested);
    fixture.adapter->testConnection();
    QVERIFY(tested.wait(5000));
    QCOMPARE(tested.first().at(0).toBool(), false);
    QVERIFY(tested.first().at(1).toString().contains(QStringLiteral("API key")));
}

// ---- 纯函数：信封与 sha ----

void TstDtkAdapter::envelopeParsesSuccessAndError()
{
    QJsonObject data;
    data.insert(QStringLiteral("version"), QStringLiteral("5.1.11"));
    const QByteArray ok = dtkSuccessEnvelope(data);
    QVERIFY(dtk::envelopeOk(200, ok));
    QVERIFY(dtk::envelopeOk(202, ok)); // 202 长轮询回落也是 success
    QCOMPARE(dtk::envelopeData(ok).value(QStringLiteral("version")).toString(), QStringLiteral("5.1.11"));
    QVERIFY(dtk::envelopeErrorCode(ok).isEmpty());

    const QByteArray err = dtkErrorEnvelope(QStringLiteral("UNAUTHENTICATED"));
    QVERIFY(!dtk::envelopeOk(401, err));
    QCOMPARE(dtk::envelopeErrorCode(err), QStringLiteral("UNAUTHENTICATED"));
    // 传输层失败（status 0）不算 ok，也没有信封。
    QVERIFY(!dtk::envelopeOk(0, QByteArray()));
}

void TstDtkAdapter::videoFileSha256ReadsByName()
{
    const QJsonArray files{videoFile(QStringLiteral("abc123"))};
    const QJsonObject record = downloadRecord(QStringLiteral("done"), QJsonObject(), files);
    QCOMPARE(dtk::videoFileSha256(record, QStringLiteral("video.mp4")), QStringLiteral("abc123"));
    QCOMPARE(dtk::videoFileSha256(record, QStringLiteral("cover.jpeg")), QString());
}

// ---- 适配器：partial / 缺 id / 认不出 ----

void TstDtkAdapter::downloadPartialWithVideoDoneFetches()
{
    DtkFixture fixture;
    const QByteArray videoBytes = QByteArrayLiteral("abcd");
    const QString sha = sha256Hex(videoBytes);
    fixture.server.setHandler([&](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/downloads") && request.method == QByteArrayLiteral("POST")) {
            QJsonObject data;
            data.insert(QStringLiteral("download_id"), QStringLiteral("dl-1"));
            return {202, dtkSuccessEnvelope(data)};
        }
        if (request.path == QStringLiteral("/api/v1/downloads/dl-1")) {
            // partial：封面丢了，视频那件 done → 仍可取回。
            QJsonObject cover;
            cover.insert(QStringLiteral("kind"), QStringLiteral("cover"));
            cover.insert(QStringLiteral("name"), QStringLiteral("cover.jpeg"));
            cover.insert(QStringLiteral("state"), QStringLiteral("failed"));
            return {200, dtkSuccessEnvelope(downloadRecord(QStringLiteral("partial"), QJsonObject(),
                                                           QJsonArray{cover, videoFile(sha)}))};
        }
        if (request.path == QStringLiteral("/api/v1/downloads/dl-1/files/video.mp4"))
            return {200, videoBytes, QByteArrayLiteral("video/mp4")};
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });
    MediaEntry entry;
    entry.platform = QStringLiteral("douyin");
    entry.contentId = kContentId;
    QSignalSpy completed(fixture.adapter.get(), &BackendAdapter::downloadCompleted);
    fixture.adapter->download(entry, {});
    QVERIFY(completed.wait(5000));
    QCOMPARE(completed.first().at(0).value<DownloadOutcome>().artifacts.size(), 1);
}

void TstDtkAdapter::downloadPartialWithoutVideoFails()
{
    DtkFixture fixture;
    fixture.server.setHandler([](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/downloads") && request.method == QByteArrayLiteral("POST")) {
            QJsonObject data;
            data.insert(QStringLiteral("download_id"), QStringLiteral("dl-1"));
            return {202, dtkSuccessEnvelope(data)};
        }
        if (request.path == QStringLiteral("/api/v1/downloads/dl-1")) {
            // partial 但视频那件没 done → 没有可取回的视频。
            QJsonObject video;
            video.insert(QStringLiteral("kind"), QStringLiteral("video"));
            video.insert(QStringLiteral("name"), QStringLiteral("video.mp4"));
            video.insert(QStringLiteral("state"), QStringLiteral("failed"));
            return {200, dtkSuccessEnvelope(downloadRecord(QStringLiteral("partial"), QJsonObject(),
                                                           QJsonArray{video}))};
        }
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });
    MediaEntry entry;
    entry.platform = QStringLiteral("douyin");
    entry.contentId = kContentId;
    QSignalSpy failed(fixture.adapter.get(), &BackendAdapter::downloadFailed);
    fixture.adapter->download(entry, {});
    QVERIFY(failed.wait(5000));
    QCOMPARE(failed.first().at(0).value<DownloadFailure>().reason, dtk::noVideoFileReason());
}

void TstDtkAdapter::downloadMissingIdFails()
{
    DtkFixture fixture;
    fixture.server.setHandler([](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/downloads") && request.method == QByteArrayLiteral("POST"))
            return {202, dtkSuccessEnvelope(QJsonObject{})}; // success 但没 download_id
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });
    MediaEntry entry;
    entry.platform = QStringLiteral("douyin");
    entry.contentId = kContentId;
    QSignalSpy failed(fixture.adapter.get(), &BackendAdapter::downloadFailed);
    fixture.adapter->download(entry, {});
    QVERIFY(failed.wait(5000));
    QCOMPARE(failed.first().at(0).value<DownloadFailure>().reason, dtk::uncertainSubmissionReason());
}

void TstDtkAdapter::resolveUnsupportedLinkReason()
{
    DtkFixture fixture;
    fixture.server.setHandler([](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/tools/parse-url")) {
            QJsonObject data;
            data.insert(QStringLiteral("allowed"), false);
            return {200, dtkSuccessEnvelope(data)};
        }
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });
    QSignalSpy failed(fixture.adapter.get(), &BackendAdapter::resolveFailed);
    fixture.adapter->resolve(kVideoUrl);
    QVERIFY(failed.wait(5000));
    QCOMPARE(failed.first().at(0).value<ResolveFailure>().reason, dtk::unsupportedLinkReason());
}

QTEST_MAIN(TstDtkAdapter)
#include "tst_dtkadapter.moc"
