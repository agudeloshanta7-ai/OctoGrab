#include <core/dtkoutput.h>

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonValue>
#include <QRegularExpression>

#include <core/platform.h>

namespace octograb::dtk {

bool RemoteDownload::valid() const
{
    static const QRegularExpression identifier(QStringLiteral(R"(\A[A-Za-z0-9_-]{1,128}\z)"));
    static const QRegularExpression digest(QStringLiteral(R"(\A[a-f0-9]{64}\z)"));
    return identifier.match(id).hasMatch() && digest.match(endpointHash).hasMatch();
}

namespace {

// created_at 两种形状都认：epoch 秒（数字）或 ISO 8601（字符串）。认不出就没有日期
//（缺字段整段省略，不填一个猜出来的值）。
std::optional<QDate> createdAtDate(const QJsonValue &value)
{
    if (value.isDouble()) {
        const qint64 seconds = static_cast<qint64>(value.toDouble());
        if (seconds > 0)
            return QDateTime::fromSecsSinceEpoch(seconds).date();
    }
    if (value.isString()) {
        const QDateTime parsed = QDateTime::fromString(value.toString(), Qt::ISODate);
        if (parsed.isValid())
            return parsed.date();
    }
    return std::nullopt;
}

QString authorNickname(const QJsonObject &content)
{
    return content.value(QStringLiteral("author")).toObject()
        .value(QStringLiteral("nickname")).toString();
}

} // namespace

QJsonObject envelopeData(const QByteArray &body)
{
    return QJsonDocument::fromJson(body).object().value(QStringLiteral("data")).toObject();
}

QString envelopeErrorCode(const QByteArray &body)
{
    return QJsonDocument::fromJson(body).object()
        .value(QStringLiteral("error")).toObject()
        .value(QStringLiteral("code")).toString();
}

bool envelopeOk(int httpStatus, const QByteArray &body)
{
    if (httpStatus < 200 || httpStatus >= 300)
        return false;
    return QJsonDocument::fromJson(body).object().value(QStringLiteral("success")).toBool();
}

LinkTarget identifyLink(const QJsonObject &parseUrlData)
{
    if (!parseUrlData.value(QStringLiteral("allowed")).toBool())
        return {};
    if (parseUrlData.value(QStringLiteral("needs_expansion")).toBool())
        return {LinkTarget::Kind::NeedsExpansion, QString()};

    const QString resource = parseUrlData.value(QStringLiteral("resource")).toString();
    const QString resourceId = parseUrlData.value(QStringLiteral("resource_id")).toString();
    if (resourceId.isEmpty())
        return {};
    if (resource == QLatin1StringView{"video"})
        return {LinkTarget::Kind::Video, resourceId};
    if (resource == QLatin1StringView{"user"})
        return {LinkTarget::Kind::Profile, resourceId};
    return {};
}

ParseResultKind classifyParseResult(const QJsonObject &data)
{
    if (!data.value(QStringLiteral("content_id")).toString().isEmpty())
        return ParseResultKind::Post;
    if (!data.value(QStringLiteral("uid")).toString().isEmpty())
        return ParseResultKind::Profile;
    return ParseResultKind::Unknown;
}

bool isVideoContent(const QJsonObject &content)
{
    return content.value(QStringLiteral("kind")).toString() == QLatin1StringView{"video"};
}

MediaEntry entryFromContent(const QJsonObject &content, const QUrl &sourceUrl)
{
    MediaEntry entry;
    entry.platform = platforms::kDouyin;
    entry.contentId = content.value(QStringLiteral("content_id")).toString();
    entry.title = content.value(QStringLiteral("title")).toString();
    entry.author = authorNickname(content);

    const QUrl webUrl{content.value(QStringLiteral("web_url")).toString()};
    entry.sourceUrl = webUrl.isValid() ? webUrl : sourceUrl;

    const QJsonObject media = content.value(QStringLiteral("media")).toObject();
    const QJsonArray covers = media.value(QStringLiteral("covers")).toArray();
    if (!covers.isEmpty())
        entry.thumbnailUrl = QUrl{covers.first().toObject().value(QStringLiteral("url")).toString()};

    const QJsonObject video = media.value(QStringLiteral("video")).toObject();
    entry.mediaType = MediaType::Video;
    const double durationMs = content.value(QStringLiteral("duration_ms")).toDouble();
    if (durationMs > 0)
        entry.durationSeconds = static_cast<qint64>(durationMs / 1000.0);
    const QJsonValue sizeBytes = video.value(QStringLiteral("size_bytes"));
    if (sizeBytes.isDouble() && sizeBytes.toDouble() > 0)
        entry.sizeBytes = static_cast<qint64>(sizeBytes.toDouble());
    const QJsonValue height = video.value(QStringLiteral("height"));
    if (height.isDouble() && height.toDouble() > 0)
        entry.resolutionHeight = static_cast<int>(height.toDouble());
    entry.uploadDate = createdAtDate(content.value(QStringLiteral("created_at")));
    return entry;
}

QList<MediaEntry> videoEntriesFromPage(const QJsonObject &page, const QUrl &sourceUrl)
{
    QList<MediaEntry> entries;
    const QJsonArray items = page.value(QStringLiteral("items")).toArray();
    for (const QJsonValue &item : items) {
        const QJsonObject content = item.toObject();
        if (!isVideoContent(content))
            continue;
        MediaEntry entry = entryFromContent(content, sourceUrl);
        // 主页 = 整批（票 23 定案④）：合集段让窗口标题显示作者、也让只剩一条视频的主页
        // 不走单条自动下载。作者昵称空时合集标题空，窗口标题退到链接原文（既有行为）。
        entry.collection = Collection{CollectionKind::Channel, authorNickname(content)};
        entries.append(std::move(entry));
    }
    return entries;
}

QString nextPageCursor(const QJsonObject &page)
{
    // 与 dtk 控制台同款判据：只有 has_more 显式为 false 才停；其余看 cursor 是不是非空串。
    const QJsonValue hasMore = page.value(QStringLiteral("has_more"));
    if (hasMore.isBool() && !hasMore.toBool())
        return {};
    return page.value(QStringLiteral("cursor")).toString();
}

QString videoFileName(const QJsonObject &downloadRecord)
{
    const QJsonArray files = downloadRecord.value(QStringLiteral("files")).toArray();
    for (const QJsonValue &file : files) {
        const QJsonObject object = file.toObject();
        if (object.value(QStringLiteral("kind")).toString() == QLatin1StringView{"video"}
            && object.value(QStringLiteral("state")).toString() == QLatin1StringView{"done"})
            return object.value(QStringLiteral("name")).toString();
    }
    return {};
}

QString videoFileSha256(const QJsonObject &downloadRecord, const QString &name)
{
    const QJsonArray files = downloadRecord.value(QStringLiteral("files")).toArray();
    for (const QJsonValue &file : files) {
        const QJsonObject object = file.toObject();
        if (object.value(QStringLiteral("name")).toString() == name)
            return object.value(QStringLiteral("sha256")).toString();
    }
    return {};
}

DownloadProgress progressFromJson(const QJsonObject &progress,
                                  const QString &platform,
                                  const QString &contentId)
{
    DownloadProgress event;
    event.platform = platform;
    event.contentId = contentId;
    event.downloadedBytes = static_cast<qint64>(progress.value(QStringLiteral("bytes")).toDouble());
    const QJsonValue expected = progress.value(QStringLiteral("bytes_expected"));
    if (expected.isDouble() && expected.toDouble() > 0)
        event.totalBytes = static_cast<qint64>(expected.toDouble());
    const QJsonValue rate = progress.value(QStringLiteral("bytes_per_second"));
    if (rate.isDouble() && rate.toDouble() > 0)
        event.bytesPerSecond = rate.toDouble();
    return event;
}

TierSupport mediaTypeSupport(MediaType mediaType)
{
    if (mediaType == MediaType::Audio)
        return TierSupport::unsupported(QStringLiteral("dtk 只下视频作品"));
    return {};
}

TierSupport qualitySupport(QualityTier quality)
{
    Q_UNUSED(quality);
    return TierSupport::unsupported(QStringLiteral("dtk 下载没有质量参数"));
}

QString failureReason(const QString &errorCode, int httpStatus)
{
    if (httpStatus == 0)
        return QStringLiteral("连不上 dtk 服务。确认它在运行，设置里的地址正确。");

    if (errorCode == QLatin1StringView{"UNAUTHENTICATED"})
        return QStringLiteral("dtk 服务不认这个 API key。到设置里核对 key 再试一次。");
    if (errorCode == QLatin1StringView{"FORBIDDEN"})
        return QStringLiteral("这个 API key 权限不够。到 dtk 控制台给它补上权限。");
    if (errorCode == QLatin1StringView{"NOT_FOUND"})
        return QStringLiteral("dtk 找不到这条内容。链接可能已失效或被删除。");
    if (errorCode == QLatin1StringView{"INVALID_PARAM"})
        return QStringLiteral("dtk 拒绝了这次请求。检查链接是否完整，再试一次。");
    if (errorCode == QLatin1StringView{"RATE_LIMITED"})
        return QStringLiteral("dtk 被平台限流了。过一会儿再试一次。");
    if (errorCode == QLatin1StringView{"IDENTITY_POOL_EXHAUSTED"})
        return QStringLiteral("dtk 的身份池暂时用尽了。过一会儿再试一次。");
    if (errorCode == QLatin1StringView{"RISK_CONTROL"})
        return QStringLiteral("抖音平台拦截了这次请求。过一会儿再试一次，或换作者主页链接。");
    if (errorCode == QLatin1StringView{"BUSINESS_ERROR"})
        return QStringLiteral("抖音平台说这条内容不可用。它可能已被删除或设为私密。");
    if (errorCode == QLatin1StringView{"UNSUPPORTED_CONTENT"})
        return QStringLiteral("dtk 不支持这条链接指向的内容。换一条视频或作者主页链接。");
    if (errorCode == QLatin1StringView{"TASK_NOT_FOUND"})
        return QStringLiteral("dtk 上的任务已过期。再解析一次。");

    if (httpStatus == 401)
        return QStringLiteral("dtk 服务不认这个 API key。到设置里核对 key 再试一次。");
    if (httpStatus == 403)
        return QStringLiteral("这个 API key 权限不够。到 dtk 控制台给它补上权限。");
    if (httpStatus == 404)
        return QStringLiteral("dtk 找不到这条内容。链接可能已失效或被删除。");
    if (httpStatus == 429)
        return QStringLiteral("dtk 被平台限流了。过一会儿再试一次。");
    if (httpStatus >= 500)
        return QStringLiteral("dtk 服务暂时不可用。过一会儿再试一次。");
    return QStringLiteral("dtk 请求失败。过一会儿再试一次。");
}

QString downloadStateFailureReason(const QString &state)
{
    if (state == QLatin1StringView{"cancelled"})
        return QStringLiteral("dtk 已取消原任务。请核对后移除此项，重新添加链接。");
    return QStringLiteral("dtk 原任务已失败。请核对后移除此项，重新添加链接。");
}

QString notConfiguredReason()
{
    return QStringLiteral("还没配置 dtk 服务地址。到设置里填上地址再试一次。");
}

QString imageAlbumReason()
{
    return QStringLiteral("这条链接是图文帖。dtk 只下视频作品，换一条视频链接。");
}

QString liveReason()
{
    return QStringLiteral("这条链接是直播。dtk 只下视频作品，换一条视频链接。");
}

QString resolveTimeoutReason()
{
    return QStringLiteral("dtk 解析超时了。再解析一次。");
}

QString downloadTimeoutReason()
{
    return QStringLiteral("dtk 下载超时了。再试一次。");
}

QString noVideoFileReason()
{
    return QStringLiteral("dtk 下完了但没有视频文件。再试一次。");
}

QString unsupportedLinkReason()
{
    return QStringLiteral("dtk 认不出这条链接指向的内容。换一条视频或作者主页链接。");
}

QString uncertainSubmissionReason()
{
    return QStringLiteral("无法确认 dtk 是否已受理。请核对服务端任务，确认未受理后移除本项并重新添加。");
}

QString fileFetchFailureReason()
{
    return QStringLiteral("没能从 dtk 取回文件。再试一次。");
}

QString stagingFailureReason()
{
    return QStringLiteral("临时区建不出来。清一清磁盘再试一次。");
}

QString connectionOkDetail(const QString &version)
{
    if (version.isEmpty())
        return QStringLiteral("已连通。");
    return QStringLiteral("已连通 · v%1").arg(version);
}

} // namespace octograb::dtk
