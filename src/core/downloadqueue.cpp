#include <core/downloadqueue.h>
#include <core/douyinoutput.h>
#include <core/platform.h>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QUrlQuery>
#include <QUuid>

namespace octograb {

// 后端通常只给出面向用户的原因。附带请求、凭据或原始日志时，整段丢弃，
// 防止多值 Cookie 和后续行从复制操作流出。
QString safeFailureReason(const QString &reason)
{
    static const QRegularExpression sensitive(
        QStringLiteral(R"([a-z][a-z0-9+.-]*://|[\r\n@=]|authorization|bearer|basic\s|token|password|passwd|)"
                       R"(secret|signature|credential|sessionid|x-auth|密钥|令牌|)"
                       R"([a-z][a-z0-9_-]*["']?\s*[:：]\s*\S|)"
                       R"((?:cookie|api[-_ ]?key)(?=["'\s]*[:：]|[ \t]+[a-z0-9_]))"),
        QRegularExpression::CaseInsensitiveOption);
    const auto match = sensitive.match(reason);
    if (!match.hasMatch())
        return reason;
    const QString prefix = reason.left(match.capturedStart());
    return prefix.left(prefix.lastIndexOf(QChar(u'。')) + 1) + QStringLiteral("敏感信息已隐藏。");
}

static QString webDigest(const QByteArray &data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex().left(24));
}

QString webAddressId(const QUrl &url)
{
    return "web-" + webDigest(url.toEncoded());
}

MediaEntry webMediaEntry(const WebMedia &media, const QString &title, int number,
                         const QString &show, const QString &seasonId, const QString &episodeId)
{
    MediaEntry entry;
    entry.web = media;
    entry.platform = media.page.host();
    entry.author = entry.platform;
    entry.sourceUrl = media.requestSource();
    entry.mediaType = media.tier.mediaType;
    entry.contentId = webAddressId(media.url);
    entry.title = title.isEmpty() || title.contains("://") ? entry.platform : title;
    if (number <= 0 || number > 9999) {
        // 换源候选已经由本函数核对过标识，查重时复用同一份身份。
        if (!media.episode.episodeKey.isEmpty()) {
            entry.webAddressKey = entry.contentId;
            entry.contentId = media.episode.episodeKey;
        }
        return entry;
    }

    // 只采信显式公开标识。标题、地址和筛选后的下标都不参与剧集键。
    static const QRegularExpression identifier(QStringLiteral(R"(\A[A-Za-z0-9_-]{1,64}\z)"));
    const auto valid = [](const QString &id) {
        return identifier.match(id).hasMatch() && safeFailureReason(id) == id;
    };
    const bool season = valid(seasonId);
    const bool named = !show.isEmpty() && safeFailureReason(show) == show;
    if (title.isEmpty() || safeFailureReason(title) != title)
        entry.title = (named ? show + " " : QString()) + QStringLiteral("第 %1 集").arg(number);
    const auto scope = entry.platform.toUtf8() + '/' + (season ? seasonId.toUtf8() : QByteArray());
    // 剧季内唯一原集号在页面增删单集 ID 时仍然稳定。
    if (season || valid(episodeId))
        entry.webAddressKey = entry.contentId;
    if (season)
        entry.contentId = "web-episode-" + webDigest(scope + "/number/" + QByteArray::number(number));
    else if (!entry.webAddressKey.isEmpty())
        entry.contentId = "web-episode-" + webDigest(scope + "/id/" + episodeId.toUtf8());
    if (season && named)
        entry.collection = Collection{CollectionKind::Playlist, show, "web-season-" + webDigest(scope), number};
    entry.web->episode = {number, named ? show : QString(),
                          season ? webDigest(scope) : QString(),
                          entry.webAddressKey.isEmpty() ? QString() : entry.contentId};
    return entry;
}

QString safeTaskSource(const MediaEntry &entry)
{
    // 嗅探只提供来源页，直贴清单没有独立的来源页。来源与媒体同路径时也不复制。
    const auto pathOnly = QUrl::RemoveQuery | QUrl::RemoveFragment;
    QUrl url = entry.web && !entry.web->page.isEmpty() ? entry.web->page : entry.sourceUrl;
    if (entry.web && (!entry.web->discovered
                      || url.adjusted(pathOnly) == entry.web->url.adjusted(pathOnly)))
        return {};
    if (!url.isValid() || url.host().isEmpty()
        || (url.scheme() != "http" && url.scheme() != "https")
        || !url.userInfo().isEmpty() || url.hasFragment())
        return {};
    // 授权信息也可能藏在路径中。仅放行能辨认的作品页、用户页和短链接。
    static const QRegularExpression publicPath(
        QStringLiteral(R"(^/(?:(?:watch|play|page|video|shorts|user|channel|playlist|reel|p|note|explore))"
                       R"((?:/[a-z0-9_-]{1,64})?|@[a-z0-9_.-]+/video/[0-9]+|[a-z0-9_]+/status/[0-9]+|)"
                       R"([0-9]{4}/[0-9]{2}/[0-9]{2}/[a-z0-9_-]+\.s?html)/?$)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QSet<QString> shortHosts{"youtu.be", "v.douyin.com", "b23.tv", "xhslink.com"};
    static const QRegularExpression shortPath(QStringLiteral("^/[a-zA-Z0-9_-]{1,32}/?$"));
    if (!publicPath.match(url.path()).hasMatch()
        && !(shortHosts.contains(url.host()) && shortPath.match(url.path()).hasMatch()))
        return {};
    // 仅允许定位公开作品的参数，未知的查询不猜测是否为授权凭据。
    static const QSet<QString> publicKeys{"v", "list", "id", "p", "bvid", "aid", "t"};
    static const QRegularExpression identifier(QStringLiteral("^[a-zA-Z0-9_-]{1,64}$"));
    QUrlQuery query;
    const auto items = QUrlQuery(url).queryItems(QUrl::FullyDecoded);
    for (const auto &[key, value] : items) {
        if (publicKeys.contains(key) && identifier.match(value).hasMatch())
            query.addQueryItem(key, value);
        else if (!entry.web)
            return {};
    }
    url.setQuery(query);
    return url.toString(QUrl::FullyEncoded);
}

void QueueRecord::markLocalProcessing()
{
    request.options->localProcessing = true;
    request.options->confirmDirect = false;
    request.options->submissionUncertain = false;
    // 列表和批量操作用 web 标记提示从头下载。产物到达后不再需要原会话或远端任务。
    if (request.entry.web) {
        request.entry.sourceUrl = QUrl(safeTaskSource(request.entry));
        request.entry.web.reset();
    }
    request.entry.provenance = products.first().provenance;
    remote.reset();
    stagingToken.clear();
}

namespace {

const QMap<QString, QueueState> states{
    {"running", QueueState::Running}, {"queued", QueueState::Queued},
    {"paused", QueueState::Paused}, {"failed", QueueState::Failed}
};

bool validIdentity(const MediaEntry &entry)
{
    static const QRegularExpression platform(QStringLiteral(R"(\A[a-zA-Z0-9_.:-]{1,100}\z)"));
    static const QRegularExpression id(QStringLiteral(R"(\A[\p{L}\p{N}_-][\p{L}\p{N}\p{M} _.-]*\z)"));
    return platform.match(entry.platform).hasMatch() && id.match(entry.contentId).hasMatch();
}

QString recoverableSource(const MediaEntry &entry, BackendId backend)
{
    // 主页批次和短链也按已解析出的作品 ID 下载，不需要保留临时地址。
    if (backend == BackendId::Dtk && entry.platform == platforms::kDouyin) {
        static const QRegularExpression id(QStringLiteral(R"(\A[0-9]{1,24}\z)"));
        if (id.match(entry.contentId).hasMatch())
            return "https://www.douyin.com/video/" + entry.contentId;
    }
    if (entry.web && !entry.web->discovered) {
        // 不能通过删掉签名来猜测另一个可下载地址。只保留常见的公开清单路径。
        const auto &url = entry.web->url;
        static const QRegularExpression playlist(
            QStringLiteral(R"(\A/(?:hls/|vod/|media/|public/|videos?/)*(?:master|index|playlist|stream|video|main|[0-9]{1,9})\.m3u8\z)"),
            QRegularExpression::CaseInsensitiveOption);
        if (!entry.web->validSource()
            || url.hasQuery() || url.hasFragment() || !playlist.match(url.path(QUrl::FullyEncoded)).hasMatch())
            return {};
        return url.toString(QUrl::FullyEncoded);
    }
    const QString source = safeTaskSource(entry);
    if (entry.web || source.isEmpty())
        return source;
    const QUrl url(source);
    // 详情允许复制公开页面，跨会话重投还须能定位本条作品，不能把合集或无关标识照搬回来。
    const auto platform = platformForUrl(url);
    if (!platform.isEmpty() && platform != entry.platform)
        return {};
    if (backend == BackendId::DouyinDownloader && platform == platforms::kDouyin
        && douyin::urlOnlyEntry(url).contentId == entry.contentId)
        return source;
    const auto query = QUrlQuery(url).queryItems(QUrl::FullyDecoded);
    if (platform == platforms::kYouTube && url.path() == "/watch") {
        if (QUrlQuery(url).allQueryItemValues("v") != QStringList{entry.contentId})
            return {};
        return url.adjusted(QUrl::RemoveQuery).toString(QUrl::FullyEncoded) + "?v=" + entry.contentId;
    }
    if (!query.isEmpty()) {
        static const QSet<QString> keys{"id", "v", "bvid", "aid"};
        static const QSet<QString> paths{"/watch", "/video", "/play", "/page"};
        return query.size() == 1 && paths.contains(url.path()) && keys.contains(query.first().first)
                && query.first().second == entry.contentId ? source : QString();
    }
    const auto path = url.adjusted(QUrl::StripTrailingSlash).path();
    if (path.startsWith("/playlist/") || path.startsWith("/channel/") || path.startsWith("/user/"))
        return {};
    return path.section('/', -1) == entry.contentId ? source : QString();
}

const QRegularExpression subtitleCode(QStringLiteral(R"(\A(?:[a-zA-Z0-9_-]{1,35}|zh\.\*|en\.\*)\z)"));
const QRegularExpression audioLanguage(QStringLiteral(R"(\A[a-zA-Z0-9_-]{1,35}\z)"));

// 每行独立校验，截断或仍是合法 JSON 的误改不应导致误派发。
QString checksum(const QJsonObject &row)
{
    return QString::fromLatin1(QCryptographicHash::hash(
        QJsonDocument(row).toJson(QJsonDocument::Compact), QCryptographicHash::Sha256).toHex());
}

// 临时区文件名可能含作品标题。敏感片段只存摘要，按父目录逐级匹配。
// '?' 不能出现在 Windows 文件名里，找不到原件时仍能保留扩展名用于核对已移动的文件。
QString encodedName(const QString &name)
{
    if (safeFailureReason(name) == name)
        return name;
    const auto digest = QCryptographicHash::hash(name.toUtf8(), QCryptographicHash::Sha256);
    QString result = "?" + QString::fromLatin1(digest.toHex());
    const auto language = subtitleLanguageFromFileName(name);
    if (audioLanguage.match(language).hasMatch() && safeFailureReason(language) == language)
        result += "." + language;
    const auto suffix = QFileInfo(name).suffix();
    if (!suffix.isEmpty() && suffix.size() <= 8 && safeFailureReason(suffix) == suffix)
        result += "." + suffix;
    return result;
}

QJsonObject encodeFile(const IngestFile &file)
{
    const auto path = QDir(QDir::tempPath()).relativeFilePath(file.path);
    if (path.startsWith("../") || QDir::isAbsolutePath(path))
        return {};
    auto parts = path.split('/');
    for (auto &part : parts)
        part = encodedName(part);
    return {{"file", parts.join('/')}, {"digest", QString::fromLatin1(file.sha256.toHex())}};
}

IngestFile decodeFile(const QJsonValue &value, const QDir &staging)
{
    const auto obj = value.toObject();
    const auto path = obj["file"].toString();
    if (path.isEmpty() || QDir::isAbsolutePath(path) || path.contains(':') || path.contains('\\')
        || path.split('/').contains("..") || QDir::cleanPath(path) != path)
        return {};
    const QString absolute = QDir(QDir::tempPath()).filePath(path);
    const auto relative = staging.relativeFilePath(absolute);
    if (relative.startsWith("../") || QDir::isAbsolutePath(relative))
        return {};
    QString parent = staging.absolutePath();
    if (QFileInfo(parent).isJunction() || QFileInfo(parent).isSymLink())
        return {};
    for (const auto &part : relative.split('/')) {
        QString name = part;
        if (part.startsWith('?')) {
            const auto names = QDir(parent).entryList(QDir::AllEntries | QDir::NoDotAndDotDot);
            const auto found = std::ranges::find_if(names, [&](const auto &n) { return encodedName(n) == part; });
            if (found != names.end())
                name = *found;
        }
        parent = QDir(parent).filePath(name);
        const QFileInfo info(parent);
        if (part.endsWith('.') || part.endsWith(' ') || info.isSymLink() || info.isJunction())
            return {};
    }
    const auto digest = QByteArray::fromHex(obj["digest"].toString().toLatin1());
    return {parent, digest.size() == 32 ? digest : QByteArray{}};
}

QJsonArray encodeProducts(const QList<IngestProduct> &products)
{
    QJsonArray result;
    for (const auto &product : products) {
        auto entry = product.entry;
        // 直投缺少作品号时可能退回整段文件名。标明这一件待核对，保留同批其他产物。
        if (!validIdentity(entry)) {
            result.append(QJsonObject{{"unverified", true}});
            continue;
        }
        entry.sourceUrl = QUrl(safeTaskSource(entry));
        entry.thumbnailUrl.clear();
        entry.title = safeFailureReason(entry.title);
        entry.author = safeFailureReason(entry.author);
        if (entry.collection)
            entry.collection->title = safeFailureReason(entry.collection->title);
        QJsonArray subtitles;
        for (const auto &subtitle : product.subtitles)
            subtitles.append(encodeFile(subtitle));
        QJsonObject item{{"original", encodeFile(product.original)}, {"subtitles", subtitles}};
        if (product.ready)
            item.insert("ready", encodeFile(*product.ready));
        if (!product.destinationHash.isEmpty()) {
            item.insert("destination", QString::fromLatin1(product.destinationHash.toHex()));
            item.insert("copy", product.copyNumber);
        }
        item.insert("metadata", sidecarObjectFor(entry, product.provenance, "staged"));
        if (entry.requestedAudioFormat)
            item.insert("audio", audioFormatName(*entry.requestedAudioFormat));
        result.append(item);
    }
    return result;
}

QJsonObject encode(const QueueRecord &task)
{
    const auto &entry = task.request.entry;
    const auto &options = *task.request.options;
    QJsonObject row{
        {"version", 1}, {"state", states.key(task.state)}, {"platform", entry.platform},
        {"id", entry.contentId}, {"title", safeFailureReason(entry.title)},
        {"author", safeFailureReason(entry.author)}, {"source", recoverableSource(entry, options.backend)},
        {"media", mediaTypeName(entry.mediaType)}, {"type", mediaTypeName(options.tier.mediaType)},
        {"quality", qualityTierName(options.tier.quality)},
        {"container", containerFormatName(options.format.container)},
        {"codec", videoCodecName(options.format.codec)},
        {"subtitles", QJsonArray::fromStringList(entry.requestedSubtitles.filter(subtitleCode))},
        {"embed", options.embedSubtitles}, {"backend", backendName(options.backend)},
        {"created", options.created.toString(Qt::ISODateWithMs)}, {"retries", options.retries},
        {"automaticRetries", options.automaticRetries}, {"retryAtMs", options.retryAtMs},
        {"bytes", task.downloadedBytes}, {"started", task.started},
        {"staging", task.stagingToken},
        {"failure", safeFailureReason(task.failure)}
    };
    if (task.loginRequired)
        row.insert("loginRequired", true);
    if (options.separateStreams)
        row.insert("separateStreams", true);
    if (!entry.webAddressKey.isEmpty())
        row.insert("webAddressKey", entry.webAddressKey);
    if (entry.web) {
        row.insert("web", entry.web->discovered ? "discovered" : "playlist");
        const auto &episode = entry.web->episode;
        if (episode.number) {
            row.insert("episodeNumber", episode.number);
            row.insert("episodeShow", safeFailureReason(episode.show));
            row.insert("seasonDigest", episode.seasonKey);
        }
        if (audioLanguage.match(entry.web->audioLanguage).hasMatch())
            row.insert("language", entry.web->audioLanguage);
    }
    if (entry.requestedAudioFormat)
        row.insert("audio", audioFormatName(*entry.requestedAudioFormat));
    if (!task.products.isEmpty())
        row.insert("products", encodeProducts(task.products));
    if (task.remote) {
        row.insert("downloadId", task.remote->id);
        row.insert("endpointHash", task.remote->endpointHash);
    }
    if (task.totalBytes)
        row.insert("total", *task.totalBytes);
    if (entry.durationSeconds)
        row.insert("duration", *entry.durationSeconds);
    if (entry.sizeBytes)
        row.insert("size", *entry.sizeBytes);
    if (entry.resolutionHeight)
        row.insert("height", *entry.resolutionHeight);
    if (entry.fps)
        row.insert("fps", *entry.fps);
    if (entry.uploadDate)
        row.insert("date", entry.uploadDate->toString(Qt::ISODate));
    if (entry.collection) {
        row.insert("collection", collectionKindName(entry.collection->kind));
        row.insert("collectionTitle", safeFailureReason(entry.collection->title));
        // ID 与序号（v0.6 票 02）跟着持久化：跨重启恢复后入库，sidecar 才有得写。
        if (entry.collection->id)
            row.insert("collectionId", safeFailureReason(*entry.collection->id));
        if (entry.collection->index)
            row.insert("collectionIndex", *entry.collection->index);
    }
    // 标识也可能来自不可信元数据。保留可见的占位任务，不保存原标识或认领其目录。
    if (!validIdentity(entry)) {
        const auto hash = QCryptographicHash::hash(dedupeKey(entry).toUtf8(), QCryptographicHash::Sha256);
        row.insert("platform", "generic");
        row.insert("id", "unverified-" + QString::fromLatin1(hash.toHex()));
        row.insert("source", "");
        row.insert("staging", "");
    }
    row.insert("sha256", checksum(row));
    return row;
}

std::optional<QueueRecord> decode(const QJsonObject &row, const QDir &staging)
{
    const auto media = mediaTypeForName(row["media"].toString());
    const auto type = mediaTypeForName(row["type"].toString());
    const auto quality = qualityTierForName(row["quality"].toString());
    const auto container = containerFormatForName(row["container"].toString());
    const auto codec = videoCodecForName(row["codec"].toString());
    const auto audio = audioFormatForName(row["audio"].toString());
    const auto created = QDateTime::fromString(row["created"].toString(), Qt::ISODateWithMs);
    const int retries = row["retries"].toInt(-1);
    const int automatic = row.contains("automaticRetries") ? row["automaticRetries"].toInt(-1) : 0;
    const qint64 retryAt = row.contains("retryAtMs") ? row["retryAtMs"].toInteger(-1) : 0;
    const auto state = states.constFind(row["state"].toString());
    MediaEntry entry;
    entry.platform = row["platform"].toString();
    entry.contentId = row["id"].toString();
    entry.readWebAddressKey(row["webAddressKey"].toString());
    entry.sourceUrl = QUrl(row["source"].toString(), QUrl::StrictMode);
    if (row.contains("web")) {
        if (row["web"] != "discovered" && row["web"] != "playlist")
            return std::nullopt;
        auto &media = entry.web.emplace();
        media.discovered = row["web"] == "discovered";
        if (media.discovered) {
            media.page = entry.sourceUrl;
            if (row.contains("episodeNumber")) {
                auto &episode = media.episode;
                episode.number = row["episodeNumber"].toInt();
                episode.show = safeFailureReason(row["episodeShow"].toString());
                episode.seasonKey = row["seasonDigest"].toString();
                if (!entry.webAddressKey.isEmpty() && entry.contentId.startsWith("web-episode-"))
                    episode.episodeKey = entry.contentId;
                static const QRegularExpression digest(QStringLiteral(R"(\A(?:[0-9a-f]{24})?\z)"));
                if (episode.number < 1 || episode.number > 9999
                    || !digest.match(episode.seasonKey).hasMatch())
                    return std::nullopt;
            }
        } else {
            media.url = entry.sourceUrl;
            entry.sourceUrl = media.requestSource();
        }
        media.audioLanguage = row["language"].toString();
        if (!media.audioLanguage.isEmpty() && !audioLanguage.match(media.audioLanguage).hasMatch())
            return std::nullopt;
    }
    const auto backend = backendIdForName(row["backend"].toString());
    const bool direct = backend == BackendId::DouyinDownloader;
    const bool wechat = backend == BackendId::WxChannelsDownload;
    if (row["version"].toInt() != 1 || (backend != BackendId::YtDlp && !direct && backend != BackendId::Dtk && !wechat)
        || (backend != BackendId::YtDlp && entry.web)
        || ((direct || backend == BackendId::Dtk) && entry.platform != platforms::kDouyin)
        || (wechat && (entry.platform != platforms::kWeChatChannels || !entry.sourceUrl.isEmpty()))
        || ((wechat || row.contains("products")) && row["products"].toArray().isEmpty())
        || !media || !type || !quality || !container || !codec || !created.isValid()
        || retries < 0 || automatic < 0 || automatic > retries || automatic > std::ssize(retryDelaysSeconds)
        || retryAt < 0 || (retryAt && (automatic == std::ssize(retryDelaysSeconds)
                                       || row.contains("products") || direct))
        || !row["embed"].isBool() || !row["subtitles"].isArray()
        || (row.contains("audio") && !audio) || !validIdentity(entry)
        || state == states.cend()
        || !row["source"].isString() || recoverableSource(entry, *backend) != row["source"].toString())
        return std::nullopt;
    entry.title = row["title"].toString();
    entry.author = row["author"].toString();
    entry.mediaType = *media;
    entry.requestedAudioFormat = audio;
    entry.requestedSubtitles = row["subtitles"].toVariant().toStringList().filter(subtitleCode);
    if (row.contains("duration"))
        entry.durationSeconds = row["duration"].toInteger();
    if (row.contains("size"))
        entry.sizeBytes = row["size"].toInteger();
    if (row.contains("height"))
        entry.resolutionHeight = row["height"].toInt();
    if (row.contains("fps"))
        entry.fps = row["fps"].toInt();
    if (row.contains("date"))
        entry.uploadDate = QDate::fromString(row["date"].toString(), Qt::ISODate);
    if (auto kind = collectionKindForName(row["collection"].toString())) {
        Collection collection{*kind, row["collectionTitle"].toString()};
        // 新键（v0.6 票 02）读不懂只丢该键，与 sidecar 同一条政策；老队列行无新键。
        const QString collectionId = row["collectionId"].toString();
        if (!collectionId.isEmpty())
            collection.id = collectionId;
        const QJsonValue indexValue = row["collectionIndex"];
        if (indexValue.isDouble() && indexValue.toInt() > 0)
            collection.index = indexValue.toInt();
        entry.collection = collection;
    }
    if (direct && !entry.missingSource() && douyin::urlOnlyEntry(entry.sourceUrl).contentId == entry.contentId)
        entry.title = entry.sourceUrl.toString();
    DownloadRequest request{entry, *backend};
    request.options = TaskOptions{{*type, *quality}, {*container, *codec}, row["embed"].toBool(),
                                  created, retries, *backend, direct};
    request.options->separateStreams = row["separateStreams"].toBool();
    if (request.entry.web) {
        request.entry.web->tier = request.options->tier;
        request.entry.web->format = request.options->format;
    }
    QueueRecord task{request, state.value(), row["bytes"].toInteger()};
    task.failure = safeFailureReason(row["failure"].toString());
    task.loginRequired = direct && row["loginRequired"].toBool();
    for (const auto &value : row["products"].toArray()) {
        const auto item = value.toObject();
        if (item["unverified"].toBool()) {
            task.products.append(IngestProduct{{}, {*backend}, {}});
            continue;
        }
        auto product = entryFromSidecarObject(item["metadata"].toObject());
        if (!product || !validIdentity(*product))
            return std::nullopt;
        product->requestedAudioFormat = audioFormatForName(item["audio"].toString());
        IngestProduct local{*product, *product->provenance, decodeFile(item["original"], staging)};
        if (item.contains("ready"))
            local.ready = decodeFile(item["ready"], staging);
        if (item.contains("destination")) {
            local.destinationHash = QByteArray::fromHex(item["destination"].toString().toLatin1());
            local.copyNumber = item["copy"].toInt();
            if (!local.ready || local.copyNumber < 1 || local.destinationHash.size() != 32)
                return std::nullopt;
        }
        for (const auto &file : item["subtitles"].toArray())
            local.subtitles.append(decodeFile(file, staging));
        task.products.append(local);
    }
    if (task.products.isEmpty() && entry.missingSource() && task.state != QueueState::Paused)
        task.state = QueueState::Failed;
    task.started = row["started"].toBool();
    if (row.contains("downloadId") || row.contains("endpointHash")) {
        task.remote = dtk::RemoteDownload{row["downloadId"].toString(), row["endpointHash"].toString()};
        if (backend != BackendId::Dtk || !task.remote->valid())
            return std::nullopt;
    }
    if (backend == BackendId::Dtk && task.started && !task.remote && task.products.isEmpty()) {
        task.state = QueueState::Failed;
        task.request.options->submissionUncertain = true;
        task.failure = dtk::uncertainSubmissionReason();
    }
    task.stagingToken = row["staging"].toString();
    if (!task.products.isEmpty())
        task.markLocalProcessing();
    task.request.options->automaticRetries = automatic;
    if (task.state != QueueState::Failed && !request.missingSource())
        task.request.options->retryAtMs = retryAt;
    if (row.contains("total"))
        task.totalBytes = row["total"].toInteger();
    return task;
}

} // namespace

QueueLoad readQueue(const QString &path, const QString &stagingRoot)
{
    const QDir staging(stagingRoot.isEmpty() ? QDir::tempPath() : stagingRoot);
    QFile file(path);
    QueueLoad result;
    if (!file.exists())
        return result;
    if (!file.open(QIODevice::ReadOnly))
        return {{}, true, false};
    QSet<QString> seen;
    while (!file.atEnd()) {
        const auto line = file.readLine();
        if (file.error() != QFile::NoError)
            return {result.tasks, true, false};
        auto row = QJsonDocument::fromJson(line).object();
        const auto expected = row.take("sha256").toString();
        auto task = expected == checksum(row) ? decode(row, staging) : std::nullopt;
        if (!task || seen.contains(dedupeKey(task->request.entry))) {
            result.damaged = true;
            continue;
        }
        seen.insert(dedupeKey(task->request.entry));
        result.tasks.append(*task);
    }
    file.close();
    if (result.damaged)
        result.writable = file.copy(path + ".corrupt-" + QUuid::createUuid().toString(QUuid::Id128));
    return result;
}

bool writeQueue(const QString &path, const QList<QueueRecord> &tasks)
{
    QSaveFile file(path);
    if (!QDir().mkpath(QFileInfo(path).absolutePath()) || !file.open(QIODevice::WriteOnly))
        return false;
    for (const auto &task : tasks) {
        const QByteArray line = QJsonDocument(encode(task)).toJson(QJsonDocument::Compact) + '\n';
        if (file.write(line) != line.size())
            return false;
    }
    return file.commit();
}

} // namespace octograb
