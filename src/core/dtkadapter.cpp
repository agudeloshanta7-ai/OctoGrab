#include <core/dtkadapter.h>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QTimer>
#include <QUrlQuery>

#include "stagingdirectory.h"

#include <core/dtkoutput.h>
#include <core/platform.h>

namespace octograb {

namespace {

// wait 上限 30 秒（票 23 实测：wait=50 → 400 INVALID_PARAM，details.max=30）。
constexpr int kMaxWaitSeconds = 30;
// 主页翻页每页条数：douyin 上限 50（openapi），取满减少翻页次数。count 是约数，实回可能多一条。
constexpr int kPostsPageSize = 50;
// 各类请求的传输超时。wait=30 的长轮询要留够 30 秒再加余量；取回大文件单独给宽。
constexpr int kWaitRequestTimeoutMs = 40 * 1000;
constexpr int kPollRequestTimeoutMs = 15 * 1000;
constexpr int kFileRequestTimeoutMs = 120 * 1000;
constexpr int kStatusRequestTimeoutMs = 10 * 1000;

} // namespace

// 一次解析的全部状态。QObject 当连接的生命周期锚：删掉它，整条链的连接自动断开。
struct DtkAdapter::ResolveJob : QObject {
    using QObject::QObject;
    Config config;
    quint64 requestId;
    QUrl requestUrl;
    QList<MediaEntry> batch;
    QString secUid;
    QTimer *deadline = nullptr;
};

// 一次下载的全部状态。每条下载各一份，一条败不连坐其他条（票 23 定案⑪）。
struct DtkAdapter::DownloadJob : QObject {
    using QObject::QObject;
    Config config;
    MediaEntry entry;
    QString downloadId;
    bool awaitingId = false;
    bool recovering = false;
    QString stagedPath;
    QTimer *deadline = nullptr;
    bool finished = false;
};

DtkAdapter::DtkAdapter(QString baseUrl,
                       QString apiKey,
                       QString stagingDirectory,
                       QObject *parent,
                       int pollIntervalMs,
                       int taskTimeoutMs,
                       int downloadTimeoutMs)
    : BackendAdapter(parent),
      m_config{std::move(baseUrl), std::move(apiKey)},
      m_stagingDirectory(std::move(stagingDirectory)),
      m_manager(new QNetworkAccessManager(this)),
      m_pollIntervalMs(pollIntervalMs),
      m_taskTimeoutMs(taskTimeoutMs),
      m_downloadTimeoutMs(downloadTimeoutMs)
{
}

DtkAdapter::~DtkAdapter() = default;

BackendId DtkAdapter::id() const
{
    return BackendId::Dtk;
}

bool DtkAdapter::accepts(const QUrl &url) const
{
    // 只接抖音（含 v.douyin.com 短链，platformForUrl 认 iesdouyin/douyin 域名）。
    // tiktok/bilibili 本票不接（票 23 定案⑩）。
    return platformForUrl(url) == platforms::kDouyin;
}

bool DtkAdapter::fallsBackToGeneric() const
{
    // 不自动回退（票 23 定案⑦）：yt-dlp 对抖音必败账没变；跨语义回退 douyin-downloader
    // 会把元数据行突然变载体行。手动覆盖与路由表仍是逃生门。
    return false;
}

Provenance DtkAdapter::provenanceFor(const QString &platform) const
{
    Q_UNUSED(platform);
    // dtk 服务端下的是无水印主视频（票 23 实测 media.video.watermark:false）。与 yt-dlp
    // 同一个乐观默认：下载端点究竟挑了哪条流我们不看，哪天核实出带水印产物再按平台判。
    return Provenance{BackendId::Dtk, true};
}

TierSupport DtkAdapter::supportsMediaType(MediaType mediaType) const
{
    return dtk::mediaTypeSupport(mediaType);
}

TierSupport DtkAdapter::supportsQuality(QualityTier quality) const
{
    return dtk::qualitySupport(quality);
}

void DtkAdapter::setConfiguration(const QString &baseUrl, const QString &apiKey)
{
    m_config.baseUrl = baseUrl.trimmed();
    m_config.apiKey = apiKey.trimmed();
}

QUrl DtkAdapter::apiUrl(const Config &config, const QString &path) const
{
    QUrl url(config.baseUrl);
    // 保留 base 自带的路径前缀（反代把 dtk 挂在子路径下时仍对）；根部署时前缀为空。
    QString base = url.path();
    while (base.endsWith(QLatin1Char('/')))
        base.chop(1);
    url.setPath(base + QStringLiteral("/api/v1/") + path);
    return url;
}

void DtkAdapter::send(const Config &config,
                      const QByteArray &method,
                      const QUrl &url,
                      const QByteArray &body,
                      int timeoutMs,
                      QObject *context,
                      std::function<void(const HttpResponse &)> callback)
{
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    request.setTransferTimeout(timeoutMs);
    if (!config.apiKey.isEmpty())
        request.setRawHeader(QByteArrayLiteral("X-API-Key"), config.apiKey.toUtf8());

    QNetworkReply *reply = nullptr;
    if (method == QByteArrayLiteral("POST")) {
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        reply = m_manager->post(request, body);
    } else {
        reply = m_manager->get(request);
    }

    // 解析窗清空时 job 可能早于网络响应销毁，届时 finished 的接收者也已消失。
    connect(context, &QObject::destroyed, reply, &QObject::deleteLater);
    connect(reply, &QNetworkReply::finished, context, [reply, callback] {
        HttpResponse response;
        response.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        // 有 HTTP 状态码就是服务端答了（哪怕是 4xx/5xx，信封里有错误码）；
        // 状态码 0 才是传输层失败（连不上、超时），那时没有信封可读。
        if (reply->error() != QNetworkReply::NoError && response.status == 0)
            response.transportError = reply->errorString();
        response.body = reply->readAll();
        // 文件传输可能在收到 200 后中断。残片不能作为成功响应进入校验或入库。
        if (reply->error() != QNetworkReply::NoError && response.status < 400) {
            response.status = 0;
            response.body.clear();
            const auto error = reply->error();
            response.transient = error == QNetworkReply::TimeoutError
                || error == QNetworkReply::TemporaryNetworkFailureError
                || error == QNetworkReply::HostNotFoundError
                || error == QNetworkReply::RemoteHostClosedError
                || error == QNetworkReply::ConnectionRefusedError;
        } else if (response.status == 408 || response.status == 429 || response.status == 500
                   || response.status == 502 || response.status == 503 || response.status == 504) {
            const auto code = dtk::envelopeErrorCode(response.body);
            response.transient = code.isEmpty() || code == "RATE_LIMITED" || code == "IDENTITY_POOL_EXHAUSTED";
        }
        reply->deleteLater();
        callback(response);
    });
}

// ---- 解析 ----

void DtkAdapter::cancelResolve(quint64 requestId)
{
    if (m_resolveJob && m_resolveJob->requestId == requestId) {
        m_resolveJob->deleteLater();
        m_resolveJob = nullptr;
    }
}

void DtkAdapter::resolve(const QUrl &url, quint64 requestId)
{
    if (m_resolveJob)
        cancelResolve(m_resolveJob->requestId);
    if (m_config.baseUrl.isEmpty()) {
        emit resolveFailed(ResolveFailure{url, dtk::notConfiguredReason()}, requestId);
        return;
    }
    auto *job = new ResolveJob(this);
    job->config = m_config; // 快照：中途改配置不混进这一次
    job->requestId = requestId;
    job->requestUrl = url;
    m_resolveJob = job;
    identifyLink(job);
}

void DtkAdapter::identifyLink(ResolveJob *job)
{
    QUrl url = apiUrl(job->config, QStringLiteral("tools/parse-url"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("url"), job->requestUrl.toString());
    url.setQuery(query);

    send(job->config, "GET", url, {}, kPollRequestTimeoutMs, job, [this, job](const HttpResponse &response) {
        if (m_resolveJob != job)
            return;
        if (!dtk::envelopeOk(response.status, response.body)) {
            failResolve(job, dtk::failureReason(dtk::envelopeErrorCode(response.body), response.status));
            return;
        }
        const dtk::LinkTarget target = dtk::identifyLink(dtk::envelopeData(response.body));
        switch (target.kind) {
        case dtk::LinkTarget::Kind::Video:
            fetchVideo(job, target.resourceId);
            break;
        case dtk::LinkTarget::Kind::Profile:
            job->secUid = target.resourceId;
            fetchPostsPage(job, QString());
            break;
        case dtk::LinkTarget::Kind::NeedsExpansion:
            expandShortLink(job);
            break;
        case dtk::LinkTarget::Kind::Unsupported:
            failResolve(job, dtk::unsupportedLinkReason());
            break;
        }
    });
}

void DtkAdapter::requestData(ResolveJob *job, const QUrl &url, const QByteArray &postBody,
                             std::function<void(const QJsonObject &)> onDone)
{
    const QByteArray method = postBody.isEmpty() ? QByteArrayLiteral("GET") : QByteArrayLiteral("POST");
    send(job->config, method, url, postBody, kWaitRequestTimeoutMs, job,
         [this, job, onDone](const HttpResponse &response) {
        if (m_resolveJob != job)
            return;
        if (response.status == 202) {
            const QString taskId = dtk::envelopeData(response.body).value(QStringLiteral("task_id")).toString();
            pollTask(job, taskId, onDone);
            return;
        }
        if (!dtk::envelopeOk(response.status, response.body)) {
            failResolve(job, dtk::failureReason(dtk::envelopeErrorCode(response.body), response.status));
            return;
        }
        onDone(dtk::envelopeData(response.body));
    });
}

void DtkAdapter::expandShortLink(ResolveJob *job)
{
    QUrl url = apiUrl(job->config, QStringLiteral("parse"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("wait"), QString::number(kMaxWaitSeconds));
    url.setQuery(query);
    QJsonObject body;
    body.insert(QStringLiteral("url"), job->requestUrl.toString());

    requestData(job, url, QJsonDocument(body).toJson(QJsonDocument::Compact),
                [this, job](const QJsonObject &result) { handleParseResult(job, result); });
}

void DtkAdapter::handleParseResult(ResolveJob *job, const QJsonObject &result)
{
    switch (dtk::classifyParseResult(result)) {
    case dtk::ParseResultKind::Post:
        handlePostContent(job, result);
        break;
    case dtk::ParseResultKind::Profile:
        job->secUid = result.value(QStringLiteral("uid")).toString();
        fetchPostsPage(job, QString());
        break;
    case dtk::ParseResultKind::Unknown:
        failResolve(job, dtk::unsupportedLinkReason());
        break;
    }
}

void DtkAdapter::fetchVideo(ResolveJob *job, const QString &awemeId)
{
    QUrl url = apiUrl(job->config, QStringLiteral("douyin/video"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("aweme_id"), awemeId);
    query.addQueryItem(QStringLiteral("wait"), QString::number(kMaxWaitSeconds));
    url.setQuery(query);

    requestData(job, url, {}, [this, job](const QJsonObject &result) { handlePostContent(job, result); });
}

void DtkAdapter::handlePostContent(ResolveJob *job, const QJsonObject &content)
{
    if (!dtk::isVideoContent(content)) {
        const QString kind = content.value(QStringLiteral("kind")).toString();
        failResolve(job, kind == QLatin1StringView{"live"} ? dtk::liveReason() : dtk::imageAlbumReason());
        return;
    }
    job->batch.append(dtk::entryFromContent(content, job->requestUrl));
    finishResolve(job);
}

void DtkAdapter::fetchPostsPage(ResolveJob *job, const QString &cursor)
{
    QUrl url = apiUrl(job->config, QStringLiteral("douyin/user/posts"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("sec_user_id"), job->secUid);
    query.addQueryItem(QStringLiteral("count"), QString::number(kPostsPageSize));
    query.addQueryItem(QStringLiteral("wait"), QString::number(kMaxWaitSeconds));
    if (!cursor.isEmpty())
        query.addQueryItem(QStringLiteral("cursor"), cursor);
    url.setQuery(query);

    requestData(job, url, {}, [this, job](const QJsonObject &result) { handlePostsPage(job, result); });
}

void DtkAdapter::handlePostsPage(ResolveJob *job, const QJsonObject &page)
{
    job->batch.append(dtk::videoEntriesFromPage(page, job->requestUrl));
    const QString cursor = dtk::nextPageCursor(page);
    if (cursor.isEmpty()) {
        finishResolve(job);
        return;
    }
    fetchPostsPage(job, cursor);
}

void DtkAdapter::pollTask(ResolveJob *job, const QString &taskId,
                          std::function<void(const QJsonObject &)> onDone)
{
    if (!job->deadline) {
        job->deadline = new QTimer(job);
        job->deadline->setSingleShot(true);
        connect(job->deadline, &QTimer::timeout, job, [this, job] {
            failResolve(job, dtk::resolveTimeoutReason());
        });
    }
    // 绝对超时：只在任务开始（表没在跑）时立起来，轮询递归不重置它，否则永远超不了时。
    if (!job->deadline->isActive())
        job->deadline->start(m_taskTimeoutMs);

    QUrl url = apiUrl(job->config, QStringLiteral("tasks/") + taskId);
    send(job->config, "GET", url, {}, kPollRequestTimeoutMs, job,
         [this, job, taskId, onDone](const HttpResponse &response) {
        if (m_resolveJob != job)
            return;
        if (!dtk::envelopeOk(response.status, response.body)) {
            failResolve(job, dtk::failureReason(dtk::envelopeErrorCode(response.body), response.status));
            return;
        }
        const QJsonObject data = dtk::envelopeData(response.body);
        const QString state = data.value(QStringLiteral("state")).toString();
        if (state == QLatin1StringView{"done"}) {
            job->deadline->stop();
            onDone(data.value(QStringLiteral("data")).toObject());
        } else if (state == QLatin1StringView{"failed"}) {
            job->deadline->stop();
            const QString code = data.value(QStringLiteral("error")).toObject()
                                     .value(QStringLiteral("code")).toString();
            failResolve(job, dtk::failureReason(code, 200));
        } else {
            // queued / running：隔一个间隔再问。
            QTimer::singleShot(m_pollIntervalMs, job, [this, job, taskId, onDone] {
                pollTask(job, taskId, onDone);
            });
        }
    });
}

void DtkAdapter::failResolve(ResolveJob *job, const QString &reason)
{
    if (m_resolveJob != job)
        return;
    const QUrl requestUrl = job->requestUrl;
    m_resolveJob = nullptr;
    job->deleteLater();
    emit resolveFailed(ResolveFailure{requestUrl, reason}, job->requestId);
}

void DtkAdapter::finishResolve(ResolveJob *job)
{
    if (m_resolveJob != job)
        return;
    const QUrl requestUrl = job->requestUrl;
    const QList<MediaEntry> batch = job->batch;
    m_resolveJob = nullptr;
    job->deleteLater();
    emit resolved(requestUrl, batch, job->requestId);
}

// ---- 下载 ----

void DtkAdapter::download(const MediaEntry &entry, const TierSelection &tier)
{
    Q_UNUSED(tier); // dtk 下载端点无质量参数，档位全灰（dtkoutput），这里没有可翻译的。
    beginDownload(entry, std::nullopt);
}

void DtkAdapter::resumeRemote(const MediaEntry &entry, const dtk::RemoteDownload &remote)
{
    beginDownload(entry, remote);
}

QString DtkAdapter::endpointHash(const Config &config) const
{
    const auto endpoint = apiUrl(config, "downloads").toEncoded();
    return QString::fromLatin1(QCryptographicHash::hash(endpoint, QCryptographicHash::Sha256).toHex());
}

void DtkAdapter::beginDownload(const MediaEntry &entry, const std::optional<dtk::RemoteDownload> &remote)
{
    if (m_config.baseUrl.isEmpty()) {
        emit downloadFailed(DownloadFailure{entry.platform, entry.contentId, dtk::notConfiguredReason()});
        return;
    }
    auto *job = new DownloadJob(this);
    job->config = m_config;
    job->entry = entry;
    job->deadline = new QTimer(job);
    job->deadline->setSingleShot(true);
    connect(job->deadline, &QTimer::timeout, job, [this, job] {
        failDownload(job, dtk::downloadTimeoutReason(), !job->downloadId.isEmpty());
    });
    job->deadline->start(m_downloadTimeoutMs);
    if (!remote) {
        startDownload(job);
    } else if (!remote->valid() || remote->endpointHash != endpointHash(job->config)) {
        failDownload(job, tr("dtk 服务地址已变化。请核对原服务地址后重试。"));
    } else {
        job->downloadId = remote->id;
        job->recovering = true;
        pollDownload(job);
    }
}

void DtkAdapter::startDownload(DownloadJob *job)
{
    job->awaitingId = true;
    QUrl url = apiUrl(job->config, QStringLiteral("downloads"));
    QJsonObject body;
    body.insert(QStringLiteral("platform"), job->entry.platform);
    body.insert(QStringLiteral("content_id"), job->entry.contentId);
    body.insert(QStringLiteral("skip_existing"), true);

    send(job->config, "POST", url, QJsonDocument(body).toJson(QJsonDocument::Compact),
         kPollRequestTimeoutMs, job, [this, job](const HttpResponse &response) {
        if (job->finished)
            return;
        if (!dtk::envelopeOk(response.status, response.body)) {
            if (response.status >= 400 && response.status < 500 && response.status != 408)
                job->awaitingId = false;
            failDownload(job, dtk::failureReason(dtk::envelopeErrorCode(response.body), response.status));
            return;
        }
        const QJsonObject data = dtk::envelopeData(response.body);
        job->downloadId = data.value(QStringLiteral("download_id")).toString();
        if (job->downloadId.isEmpty())
            job->downloadId = data.value(QStringLiteral("id")).toString();
        const dtk::RemoteDownload remote{job->downloadId, endpointHash(job->config)};
        if (!remote.valid() || remote.id == job->config.apiKey) {
            failDownload(job, dtk::uncertainSubmissionReason());
            return;
        }
        job->awaitingId = false;
        emit submitted(job->entry, remote);
        pollDownload(job);
    });
}

void DtkAdapter::pollDownload(DownloadJob *job)
{
    QUrl url = apiUrl(job->config, QStringLiteral("downloads/") + job->downloadId);
    send(job->config, "GET", url, {}, kPollRequestTimeoutMs, job, [this, job](const HttpResponse &response) {
        if (job->finished)
            return;
        if (!dtk::envelopeOk(response.status, response.body)) {
            failDownload(job, dtk::failureReason(dtk::envelopeErrorCode(response.body), response.status),
                         response.transient);
            return;
        }
        const QJsonObject record = dtk::envelopeData(response.body);
        const auto matches = [&](const QString &field, const QString &value) {
            return !record.contains(field) || record.value(field).toString() == value;
        };
        if (!matches("download_id", job->downloadId) || !matches("id", job->downloadId)
            || !matches("platform", job->entry.platform) || !matches("content_id", job->entry.contentId)) {
            failDownload(job, tr("dtk 返回的任务与原任务不符。请核对服务端记录。"));
            return;
        }
        const QString state = record.value(QStringLiteral("state")).toString();
        if (state == QLatin1StringView{"done"} || state == QLatin1StringView{"partial"}) {
            // partial = 有的文件落了有的丢了；视频那件 done 就仍可取回（封面丢了不影响）。
            fetchVideoFile(job, record);
        } else if (state == QLatin1StringView{"failed"} || state == QLatin1StringView{"cancelled"}) {
            failDownload(job, dtk::downloadStateFailureReason(state));
        } else if (state != "queued" && state != "running") {
            failDownload(job, tr("无法确认 dtk 任务状态。请核对服务端记录后重试。"));
        } else {
            // queued / running：进度照报不补间，隔一个间隔再问。
            const QJsonObject progress = record.value(QStringLiteral("progress")).toObject();
            if (!progress.isEmpty()) {
                emit downloadProgressed(
                    dtk::progressFromJson(progress, job->entry.platform, job->entry.contentId));
            }
            QTimer::singleShot(m_pollIntervalMs, job, [this, job] { pollDownload(job); });
        }
    });
}

void DtkAdapter::fetchVideoFile(DownloadJob *job, const QJsonObject &record)
{
    if (!record.value(QStringLiteral("on_disk")).toBool()) {
        failDownload(job, dtk::noVideoFileReason());
        return;
    }
    const QString name = dtk::videoFileName(record);
    if (name.isEmpty() || name.contains('/') || name.contains('\\') || name.contains(':')
        || name == "." || name == "..") {
        failDownload(job, dtk::noVideoFileReason());
        return;
    }
    // 期望的 sha256（记录自报）：取回后核对，对不上按失败处理，不入库一份坏文件。
    const QString expectedSha = dtk::videoFileSha256(record, name).toLower();
    if (job->recovering && expectedSha.size() != 64) {
        failDownload(job, tr("dtk 未提供完整的视频校验值。请核对原任务的文件。"));
        return;
    }

    const auto runDirectory = createRunDirectory(m_stagingDirectory, "dtk-", job->entry.contentId);
    if (runDirectory.isEmpty()) {
        failDownload(job, dtk::stagingFailureReason());
        return;
    }
    // 本地文件名剥掉路径成分（name 来自服务端自己的文件清单，仍防一手 "../"）。
    job->stagedPath = QDir(runDirectory).filePath(QFileInfo(name).fileName());

    QUrl url = apiUrl(job->config,
                      QStringLiteral("downloads/") + job->downloadId + QStringLiteral("/files/") + name);
    send(job->config, "GET", url, {}, kFileRequestTimeoutMs, job,
         [this, job, expectedSha](const HttpResponse &response) {
        if (job->finished)
            return;
        if (response.status != 200 || response.body.isEmpty()) {
            failDownload(job, response.status == 401 || response.status == 403
                              ? dtk::failureReason({}, response.status) : dtk::fileFetchFailureReason(),
                         response.transient);
            return;
        }
        if (!expectedSha.isEmpty()) {
            const QString actual = QString::fromLatin1(
                QCryptographicHash::hash(response.body, QCryptographicHash::Sha256).toHex());
            if (actual != expectedSha) {
                failDownload(job, dtk::fileFetchFailureReason());
                return;
            }
        }
        QSaveFile file(job->stagedPath);
        // 写不全（磁盘满等）按失败处理：sha256 核对的是取回的字节，落盘截断不能入库。
        if (!file.open(QIODevice::WriteOnly)
            || file.write(response.body) != response.body.size() || !file.commit()) {
            const bool diskFull = file.error() == QFileDevice::ResourceError;
            failDownload(job, diskFull ? tr("磁盘空间不足。请腾出空间后重试。")
                                       : dtk::stagingFailureReason(), false, diskFull);
            return;
        }

        DownloadOutcome outcome;
        outcome.platform = job->entry.platform;
        outcome.contentId = job->entry.contentId;
        outcome.artifacts = {DownloadArtifact{job->entry, job->stagedPath}};
        outcome.provenance = provenanceFor(job->entry.platform);
        finishDownload(job);
        emit downloadCompleted(outcome);
    });
}

void DtkAdapter::failDownload(DownloadJob *job, const QString &reason, bool transient, bool diskFull)
{
    if (job->finished)
        return;
    const QString platform = job->entry.platform;
    const QString contentId = job->entry.contentId;
    finishDownload(job);
    DownloadFailure failure{platform, contentId, job->awaitingId ? dtk::uncertainSubmissionReason() : reason};
    failure.submissionUncertain = job->awaitingId;
    failure.transient = transient;
    failure.diskFull = diskFull;
    emit downloadFailed(failure);
}

void DtkAdapter::finishDownload(DownloadJob *job)
{
    job->finished = true;
    if (job->deadline)
        job->deadline->stop();
    job->deleteLater();
}

// ---- 测试连接 ----

void DtkAdapter::testConnection()
{
    if (m_config.baseUrl.isEmpty()) {
        emit connectionTested(false, dtk::notConfiguredReason(), QString());
        return;
    }
    const Config config = m_config;
    QUrl url = apiUrl(config, QStringLiteral("system/status"));
    // context 用 this：测试连接不属于任何解析/下载 job，适配器活着就收得到结果。
    send(config, "GET", url, {}, kStatusRequestTimeoutMs, this, [this](const HttpResponse &response) {
        if (!dtk::envelopeOk(response.status, response.body)) {
            emit connectionTested(false,
                                  dtk::failureReason(dtk::envelopeErrorCode(response.body), response.status),
                                  QString());
            return;
        }
        const QString version = dtk::envelopeData(response.body).value(QStringLiteral("version")).toString();
        emit connectionTested(true, dtk::connectionOkDetail(version), version);
    });
}

} // namespace octograb
