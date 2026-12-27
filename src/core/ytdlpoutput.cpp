#include <core/ytdlpoutput.h>

#include <algorithm>
#include <limits>

#include <QtMath>

#include <QDate>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QRegularExpression>

#include <core/platform.h>

namespace octograb::ytdlp {

namespace {

// 必须与 tests/fixtures/ytdlp/record.py 的 PROGRESS_TEMPLATE 逐字段同序。
// 两边真跑偏了，用录制 fixture 的解析测试会立刻红——那份保证在测试里，不在这行注释里。
const QLatin1StringView kProgressTemplate{
    "download:%(progress.status)s|%(progress.downloaded_bytes)s|%(progress.total_bytes)s"
    "|%(progress.total_bytes_estimate)s|%(progress.speed)s|%(progress.eta)s"
    "|%(info.extractor)s|%(info.id)s"};

enum ProgressField {
    StatusField = 0,
    DownloadedBytesField,
    TotalBytesField,
    TotalBytesEstimateField,
    SpeedField,
    EtaField,
    PlatformField,
    ContentIdField,
    ProgressFieldCount,
};

// yt-dlp 用字面 "NA" 表示「这个值没有」。
bool isNotAvailable(QStringView text)
{
    return text.isEmpty() || text == u"NA";
}

std::optional<qint64> parseInteger(QStringView text)
{
    if (isNotAvailable(text))
        return std::nullopt;
    bool ok = false;
    const qint64 value = text.toLongLong(&ok);
    return ok ? std::optional{value} : std::nullopt;
}

std::optional<double> parseReal(QStringView text)
{
    if (isNotAvailable(text))
        return std::nullopt;
    bool ok = false;
    const double value = text.toDouble(&ok);
    return ok ? std::optional{value} : std::nullopt;
}

// JSON 里缺失、null 与非目标类型一律当作「后端没报」，不填零值。
std::optional<QString> optionalString(const QJsonObject &info, const QString &key)
{
    const QJsonValue value = info.value(key);
    if (!value.isString())
        return std::nullopt;
    const QString text = value.toString();
    return text.isEmpty() ? std::nullopt : std::optional{text};
}

// 不是运行时查询——服务层只链 QtCore，问不了 QImageReader——而是一份格式白名单：
// jpeg 与 png 是 QtGui 保证在的格式。带 WebP 插件的构建也会被挑到 jpeg，那不算降级：
// jpeg 变体在任何机器上都解得开，地址存进 sidecar 之后换一台机器也不会瞎。
bool isDecodableHere(const QUrl &url)
{
    const QString path = url.path().toLower();
    return path.endsWith(QLatin1StringView{".jpg"}) || path.endsWith(QLatin1StringView{".jpeg"})
           || path.endsWith(QLatin1StringView{".png"});
}

// 上游首选的 thumbnail 在 YouTube 上是 .webp，而 Qt 6.8 的 msvc 构建不带 WebP 图像插件
// （plugins/imageformats 里只有 gif / ico / jpeg / svg）：照原样上报，缩略图就永远停在占位骨架上。
// 所以从 thumbnails[] 里按上游自己的 preference 从高往低挑一个白名单内的变体。
std::optional<QUrl> pickThumbnail(const QJsonObject &info)
{
    if (const QJsonValue thumbnails = info.value(QStringLiteral("thumbnails"));
        thumbnails.isArray()) {
        std::optional<QUrl> best;
        double bestPreference = std::numeric_limits<double>::lowest();
        for (const QJsonValue &value : thumbnails.toArray()) {
            const QJsonObject thumbnail = value.toObject();
            const QUrl url{optionalString(thumbnail, QStringLiteral("url")).value_or(QString())};
            if (!url.isValid() || !isDecodableHere(url))
                continue;
            const double preference = thumbnail.value(QStringLiteral("preference")).toDouble(
                std::numeric_limits<double>::lowest());
            if (!best || preference > bestPreference) {
                best = url;
                bestPreference = preference;
            }
        }
        if (best)
            return best;
    }

    // 没有可解的变体就照原样上报首选图：换一台带 WebP 插件的 Qt，它就能用。
    if (const auto thumbnail = optionalString(info, QStringLiteral("thumbnail"))) {
        const QUrl url{*thumbnail};
        if (url.isValid())
            return url;
    }
    return std::nullopt;
}

std::optional<qint64> optionalInteger(const QJsonObject &info, const QString &key)
{
    const QJsonValue value = info.value(key);
    if (!value.isDouble())
        return std::nullopt;
    return static_cast<qint64>(value.toDouble());
}

// 合集信息。yt-dlp 把合集自己的字段重复在每一条条目上（playlist_* 一组），
// 于是「这条内容属于哪个合集」不用另起一次请求就能读到。
//
// 播放列表与频道的输出形状完全一样，唯一的判据是 playlist_id 等不等于 channel_id
//（2026-10-30 用真输出核实并录进 fixtures/ytdlp/ 的两份合集 fixture：频道 URL 两者相等，
// 播放列表 URL 不等）。判不出来就当播放列表——那是两者里更弱的一种断言。
//
// 标题缺失就整段不报：合集在界面上只显示标题，一个没标题的合集既进不了分类也说不出来。
// ID 与合集内序号（v0.6 票 02）跟着一起读：playlist_id 判完频道不再丢弃，
// playlist_index 与 fps 同一条门——0 按没报（合集内第 0 条不存在）。
std::optional<Collection> collectionFromInfo(const QJsonObject &info)
{
    auto title = optionalString(info, QStringLiteral("playlist_title"));
    if (!title)
        title = optionalString(info, QStringLiteral("playlist"));
    if (!title)
        return std::nullopt;

    const auto playlistId = optionalString(info, QStringLiteral("playlist_id"));
    const auto channelId = optionalString(info, QStringLiteral("channel_id"));
    const bool isChannel = playlistId && channelId && *playlistId == *channelId;

    Collection collection{isChannel ? CollectionKind::Channel : CollectionKind::Playlist, *title};
    collection.id = playlistId;
    if (const auto index = optionalInteger(info, QStringLiteral("playlist_index"));
        index && *index > 0)
        collection.index = static_cast<int>(*index);
    return collection;
}

std::optional<MediaEntry> entryFromInfo(const QJsonObject &info, const QUrl &requestUrl)
{
    const auto platform = optionalString(info, QStringLiteral("extractor"));
    const auto contentId = optionalString(info, QStringLiteral("id"));
    const auto title = optionalString(info, QStringLiteral("title"));
    // 认不出是哪条内容的对象不成其为条目：既没法算去重键，也没法命名。
    if (!platform || !contentId || !title)
        return std::nullopt;

    MediaEntry entry;
    entry.platform = *platform;
    entry.contentId = *contentId;
    entry.title = *title;
    entry.author = optionalString(info, QStringLiteral("uploader")).value_or(QString());

    const QUrl webpageUrl{optionalString(info, QStringLiteral("webpage_url")).value_or(QString())};
    entry.sourceUrl = webpageUrl.isValid() ? webpageUrl : requestUrl;

    // thumbnail 是上游挑好的那一张，但它的格式本机未必解得了，所以走 pickThumbnail。
    entry.thumbnailUrl = pickThumbnail(info).value_or(QUrl());

    // vcodec 缺失或为 "none" 即纯音频格式。
    const auto videoCodec = optionalString(info, QStringLiteral("vcodec"));
    entry.mediaType = (!videoCodec || *videoCodec == QLatin1StringView{"none"}) ? MediaType::Audio
                                                                               : MediaType::Video;

    entry.durationSeconds = optionalInteger(info, QStringLiteral("duration"));
    entry.resolutionHeight = [&] {
        const auto height = optionalInteger(info, QStringLiteral("height"));
        return height ? std::optional{static_cast<int>(*height)} : std::nullopt;
    }();

    // 帧率上游报浮点（29.97 / 59.94），界面只收整数帧；门在取整之后——
    // 0.4 取整成 0 也按没报（0 fps 的视频不存在）。
    if (const QJsonValue fps = info.value(QStringLiteral("fps")); fps.isDouble()) {
        const int rounded = qRound(fps.toDouble());
        if (rounded > 0)
            entry.fps = rounded;
    }

    auto sizeBytes = optionalInteger(info, QStringLiteral("filesize"));
    if (!sizeBytes)
        sizeBytes = optionalInteger(info, QStringLiteral("filesize_approx"));
    entry.sizeBytes = sizeBytes;

    if (const auto uploadDate = optionalString(info, QStringLiteral("upload_date"))) {
        const QDate date = QDate::fromString(*uploadDate, QStringLiteral("yyyyMMdd"));
        if (date.isValid())
            entry.uploadDate = date;
    }

    entry.collection = collectionFromInfo(info);

    // format 级候选（票 04）：--dump-json 本就带 formats，顺手算出，不二次起进程。
    entry.tierFormats = tierFormatsFromInfo(info);

    // 人工字幕候选（票 05）：同一个 JSON 里的 subtitles 键，同样不二次起进程。
    entry.subtitleCandidates = subtitleLanguagesFromInfo(info);

    return entry;
}

// 要登录态那一句按平台分岔：抖音的门禁与登录态都在抖音那侧，yt-dlp 拿不到、也补不上，
// 所以指引不是「去登录」而是「换回那个后端」。
//
// 直投之后这一条分支仍然可达（票 17，ADR-0010）：抖音链接默认不再经过 yt-dlp，
// 但用户可以把行上「出处」那一格覆盖成 yt-dlp、或在设置窗把路由默认表改过去——
// 那是逃生门，也是平台门禁松动时的恢复口。走到这里就说明那条门当时没走通。
QString loginRequiredReason(const QString &platform)
{
    if (platform == platforms::kDouyin)
        return QStringLiteral("yt-dlp 过不了抖音（门禁与登录态都在抖音那侧）。"
                              "把行上出处换回 douyin-downloader 再试。");
    return QStringLiteral("这条内容要平台登录态，yt-dlp 手上没有。"
                          "换一条不登录也能打开的链接。");
}

QString heightCappedSelector(int maxHeight)
{
    const QString cap = QStringLiteral("[height<=%1]").arg(maxHeight);
    return QStringLiteral("bestvideo%1+bestaudio/best%1").arg(cap);
}

int capFor(QualityTier quality)
{
    switch (quality) {
    case QualityTier::Resolution2160:
        return 2160;
    case QualityTier::Resolution1080:
        return 1080;
    case QualityTier::Resolution720:
        return 720;
    case QualityTier::Original:
    case QualityTier::BestAvailable:
        return 0;
    }
    return 0;
}

QString formatSelector(const TierSelection &tier)
{
    // 音频档不看画质档：分辨率对纯音频没有意义。哪一档该灰掉是票 06 的事。
    if (tier.mediaType == MediaType::Audio)
        return QStringLiteral("bestaudio/best");

    // 档→上限的知识只此一份（票 04 的候选选择共用 capFor）。
    const int cap = capFor(tier.quality);
    if (cap > 0)
        return heightCappedSelector(cap);
    // yt-dlp 自己的默认选择器就是「最高可用」，原始与最高可用在它这里同值。
    // 区别只在别的后端上成立：douyin 的「原始」是上游一个独立选项（票 06）。
    return QStringLiteral("bestvideo*+bestaudio/best");
}

// ---- v0.3 票 04：format 级候选 ----

struct FormatFacts {
    QString id;
    QString vcodec;
    QString acodec;
    QString protocol;
    int height = 0;
    int fps = 0;
    double tbr = 0;
    double abr = 0;
    std::optional<qint64> reportedSize;
};

FormatFacts factsOf(const QJsonObject &format)
{
    FormatFacts facts;
    facts.id = format.value(QStringLiteral("format_id")).toString();
    facts.vcodec = format.value(QStringLiteral("vcodec")).toString();
    facts.acodec = format.value(QStringLiteral("acodec")).toString();
    facts.protocol = format.value(QStringLiteral("protocol")).toString();
    facts.height = format.value(QStringLiteral("height")).toInt();
    if (const QJsonValue fps = format.value(QStringLiteral("fps")); fps.isDouble())
        facts.fps = qRound(fps.toDouble());
    facts.tbr = format.value(QStringLiteral("tbr")).toDouble();
    facts.abr = format.value(QStringLiteral("abr")).toDouble();
    for (const char *key : {"filesize", "filesize_approx"}) {
        if (const QJsonValue size = format.value(QLatin1StringView{key}); size.isDouble()) {
            facts.reportedSize = qRound64(size.toDouble());
            break;
        }
    }
    return facts;
}

bool hasVideo(const FormatFacts &facts)
{
    return !facts.vcodec.isEmpty() && facts.vcodec != QLatin1StringView{"none"}
           && facts.vcodec != QLatin1StringView{"images"};
}

bool hasAudio(const FormatFacts &facts)
{
    return !facts.acodec.isEmpty() && facts.acodec != QLatin1StringView{"none"};
}

// storyboard 假格式（mhtml）不成其为候选；真视频格式也不会走 mhtml。
bool isUsable(const FormatFacts &facts)
{
    return facts.protocol != QLatin1StringView{"mhtml"};
}

int codecRank(const QString &vcodec)
{
    if (vcodec.startsWith(QLatin1StringView{"av01"}))
        return 0;
    if (vcodec.startsWith(QLatin1StringView{"vp9"}) || vcodec.startsWith(QLatin1StringView{"vp09"}))
        return 1;
    if (vcodec.startsWith(QLatin1StringView{"avc1"}))
        return 2;
    return 3;
}

int protocolRank(const QString &protocol)
{
    return (protocol == QLatin1StringView{"https"} || protocol == QLatin1StringView{"http"}) ? 0 : 1;
}

bool betterVideo(const FormatFacts &a, const FormatFacts &b)
{
    if (a.height != b.height)
        return a.height > b.height;
    if (a.fps != b.fps)
        return a.fps > b.fps;
    if (codecRank(a.vcodec) != codecRank(b.vcodec))
        return codecRank(a.vcodec) < codecRank(b.vcodec);
    if (protocolRank(a.protocol) != protocolRank(b.protocol))
        return protocolRank(a.protocol) < protocolRank(b.protocol);
    if (a.tbr != b.tbr)
        return a.tbr > b.tbr;
    return a.id < b.id;
}

bool betterAudio(const FormatFacts &a, const FormatFacts &b)
{
    // drc 是压缩动态范围的替代混音，不是原声：abr 略高也不选（yt-dlp 真跑同口径）。
    const bool aDrc = a.id.endsWith(QLatin1StringView{"-drc"});
    const bool bDrc = b.id.endsWith(QLatin1StringView{"-drc"});
    if (aDrc != bDrc)
        return !aDrc;
    if (a.abr != b.abr)
        return a.abr > b.abr;
    if (a.tbr != b.tbr)
        return a.tbr > b.tbr;
    return a.id < b.id;
}

// 实报优先；缺实报用 tbr×时长 估算；连 tbr 都没有就是 nullopt（大小整段省略）。
std::optional<qint64> sizeOf(const FormatFacts &facts, double durationSeconds, bool &estimated)
{
    if (facts.reportedSize)
        return facts.reportedSize;
    const double bitrate = facts.tbr > 0 ? facts.tbr : facts.abr;
    if (bitrate <= 0 || durationSeconds <= 0)
        return std::nullopt;
    estimated = true;
    return qRound64(bitrate * 1000.0 / 8.0 * durationSeconds);
}

const FormatFacts *pickBest(const QList<FormatFacts> &pool, int maxHeight,
                            bool (*better)(const FormatFacts &, const FormatFacts &))
{
    const FormatFacts *best = nullptr;
    for (const FormatFacts &facts : pool) {
        if (maxHeight > 0 && facts.height > maxHeight)
            continue;
        if (!best || better(facts, *best))
            best = &facts;
    }
    return best;
}

} // namespace

QHash<QualityTier, TierFormatCandidate> tierFormatsFromInfo(const QJsonObject &info)
{
    const QJsonArray formats = info.value(QStringLiteral("formats")).toArray();
    if (formats.isEmpty())
        return {};
    const double duration = info.value(QStringLiteral("duration")).toDouble();

    QList<FormatFacts> videoOnly;
    QList<FormatFacts> combined;
    QList<FormatFacts> audioOnly;
    for (const QJsonValue &value : formats) {
        const FormatFacts facts = factsOf(value.toObject());
        if (!isUsable(facts))
            continue;
        if (hasVideo(facts) && !hasAudio(facts))
            videoOnly.append(facts);
        else if (hasVideo(facts) && hasAudio(facts))
            combined.append(facts);
        else if (!hasVideo(facts) && hasAudio(facts))
            audioOnly.append(facts);
    }
    if (videoOnly.isEmpty() && combined.isEmpty())
        return {};

    const FormatFacts *bestAudio = pickBest(audioOnly, 0, betterAudio);

    QHash<QualityTier, TierFormatCandidate> candidates;
    for (const QualityTier quality : {QualityTier::Original,
                                      QualityTier::BestAvailable,
                                      QualityTier::Resolution2160,
                                      QualityTier::Resolution1080,
                                      QualityTier::Resolution720}) {
        const int cap = capFor(quality);
        // 没有纯音频流时 video-only 候选钉死会下成无声视频（id 有效不触发兜底）：
        // 那种站点只认合流格式，合流也没有就不报候选。
        const FormatFacts *video = bestAudio ? pickBest(videoOnly, cap, betterVideo) : nullptr;
        // 只有合流格式的站点：候选就是那一条，不拼 +audio。
        const bool isCombined = !video;
        if (!video)
            video = pickBest(combined, cap, betterVideo);
        if (!video)
            continue;

        TierFormatCandidate candidate;
        candidate.videoFormatId = video->id;
        candidate.height = video->height;
        candidate.fps = video->fps;
        candidate.vcodec = video->vcodec;

        bool estimated = false;
        const auto videoSize = sizeOf(*video, duration, estimated);
        if (isCombined) {
            candidate.sizeBytes = videoSize.value_or(0);
            candidate.sizeEstimated = estimated;
        } else {
            const FormatFacts *audio = bestAudio;
            if (audio)
                candidate.audioFormatId = audio->id;
            const auto audioSize = audio ? sizeOf(*audio, duration, estimated) : std::optional<qint64>{0};
            // 任一侧凑不出大小就不报总数：半截总数比没有更误导。
            if (videoSize && audioSize) {
                candidate.sizeBytes = *videoSize + *audioSize;
                candidate.sizeEstimated = estimated;
            }
        }
        candidates.insert(quality, candidate);
    }
    return candidates;
}

std::optional<TierFormatCandidate> pinnedFormatFor(const MediaEntry &entry, const TierSelection &tier)
{
    if (!entry.pinTierFormats || tier.mediaType != MediaType::Video)
        return std::nullopt;
    const auto it = entry.tierFormats.constFind(tier.quality);
    if (it == entry.tierFormats.constEnd() || it->videoFormatId.isEmpty())
        return std::nullopt;
    return *it;
}

QStringList subtitleLanguagesFromInfo(const QJsonObject &info)
{
    QStringList languages = info.value(QStringLiteral("subtitles")).toObject().keys();
    languages.sort();
    return languages;
}

QStringList subtitleArguments(const QStringList &languages)
{
    if (languages.isEmpty())
        return {};
    return {
        QStringLiteral("--write-subs"),
        QStringLiteral("--sub-langs"),
        languages.join(QLatin1Char(',')),
        QStringLiteral("--convert-subs"),
        QStringLiteral("srt"),
    };
}

QStringList stagedSubtitleFiles(const QStringList &stagedFileNames, const QString &contentId)
{
    const QString prefix = contentId + QLatin1Char('.');
    QStringList matches;
    for (const QString &name : stagedFilesForContent(stagedFileNames, contentId)) {
        if (name.endsWith(QStringLiteral(".srt")) && name.size() > prefix.size() + 4)
            matches.append(name);
    }
    return matches;
}

QStringList stagedFilesForContent(const QStringList &stagedFileNames, const QString &contentId)
{
    if (contentId.isEmpty())
        return {};
    const QString prefix = contentId + QLatin1Char('.');
    QStringList matches;
    for (const QString &name : stagedFileNames) {
        if (name.startsWith(prefix))
            matches.append(name);
    }
    matches.sort();
    return matches;
}

QString subtitlePresetName(SubtitlePreset preset)
{
    switch (preset) {
    case SubtitlePreset::None:
        return QStringLiteral("none");
    case SubtitlePreset::ChineseEnglish:
        return QStringLiteral("zh-en");
    case SubtitlePreset::All:
        return QStringLiteral("all");
    }
    return {};
}

std::optional<SubtitlePreset> subtitlePresetForName(const QString &name)
{
    for (const auto preset :
         {SubtitlePreset::None, SubtitlePreset::ChineseEnglish, SubtitlePreset::All}) {
        if (subtitlePresetName(preset) == name)
            return preset;
    }
    return std::nullopt;
}

QStringList subtitleRequestForPreset(SubtitlePreset preset, const MediaEntry &entry)
{
    switch (preset) {
    case SubtitlePreset::None:
        return {};
    case SubtitlePreset::ChineseEnglish:
        return {QStringLiteral("zh.*"), QStringLiteral("en.*")};
    case SubtitlePreset::All:
        return entry.subtitleCandidates;
    }
    return {};
}

QList<MediaEntry> parseDumpJson(const QByteArray &output, const QUrl &requestUrl)
{
    QList<MediaEntry> entries;
    const QList<QByteArray> lines = output.split('\n');
    for (const QByteArray &line : lines) {
        const QByteArray trimmed = line.trimmed();
        if (trimmed.isEmpty())
            continue;

        QJsonParseError error{};
        const QJsonDocument document = QJsonDocument::fromJson(trimmed, &error);
        if (error.error != QJsonParseError::NoError || !document.isObject())
            continue;

        if (auto entry = entryFromInfo(document.object(), requestUrl))
            entries.append(std::move(*entry));
    }
    return entries;
}

std::optional<DownloadProgress> parseProgressLine(QStringView line)
{
    const QList<QStringView> fields = line.trimmed().split(u'|');
    if (fields.size() != ProgressFieldCount)
        return std::nullopt;
    if (fields[StatusField] != u"downloading")
        return std::nullopt;

    const auto downloadedBytes = parseInteger(fields[DownloadedBytesField]);
    const QString platform = fields[PlatformField].toString();
    const QString contentId = fields[ContentIdField].toString();
    if (!downloadedBytes || platform.isEmpty() || contentId.isEmpty())
        return std::nullopt;

    DownloadProgress progress;
    progress.platform = platform;
    progress.contentId = contentId;
    progress.downloadedBytes = *downloadedBytes;

    // 分片与流式格式的 total_bytes 是 NA，那时才有估算值。
    auto totalBytes = parseInteger(fields[TotalBytesField]);
    if (!totalBytes)
        totalBytes = parseInteger(fields[TotalBytesEstimateField]);
    progress.totalBytes = totalBytes;

    progress.bytesPerSecond = parseReal(fields[SpeedField]);
    if (const auto eta = parseInteger(fields[EtaField]))
        progress.secondsRemaining = static_cast<int>(*eta);

    return progress;
}

FailureKind classifyFailure(QStringView backendOutput)
{
    // 特征串摘自 yt-dlp 实际打印的文字。抖音那一条是 2026-10-27 在本机实测到的
    // （"Fresh cookies (not necessarily logged in) are needed"），其余是各 extractor 的常见输出。
    // 匹配一律不分大小写：上游把这些串当用户文案在改，大小写不稳。
    static const QStringList kLoginAnchors{
        QStringLiteral("fresh cookies"),
        QStringLiteral("sign in to confirm"),
        QStringLiteral("login required"),
        QStringLiteral("log in to"),
        QStringLiteral("please log in"),
        QStringLiteral("only available for registered users"),
        QStringLiteral("authentication"),
        QStringLiteral("http error 401"),
    };
    static const QStringList kUnsupportedAnchors{
        QStringLiteral("unsupported url"),
        QStringLiteral("no supported javascript"),
        QStringLiteral("is not a valid url"),
    };
    static const QStringList kUnavailableAnchors{
        QStringLiteral("private video"),
        QStringLiteral("video unavailable"),
        QStringLiteral("not available"),
        QStringLiteral("has been removed"),
        QStringLiteral("not accessible"),
        QStringLiteral("http error 404"),
    };
    static const QStringList kNetworkAnchors{
        QStringLiteral("getaddrinfo"),
        QStringLiteral("timed out"),
        QStringLiteral("connection reset"),
        QStringLiteral("connection refused"),
        QStringLiteral("connection aborted"),
        QStringLiteral("network is unreachable"),
        QStringLiteral("network is down"),
        QStringLiteral("remote end closed connection"),
        QStringLiteral("temporary failure in name resolution"),
    };

    const QString text = backendOutput.toString().toLower();
    const auto containsAny = [&text](const QStringList &anchors) {
        for (const QString &anchor : anchors) {
            if (text.contains(anchor))
                return true;
        }
        return false;
    };

    // 顺序是有意的：要登录态是最 actionable 的一种，而它的输出里常常同时含
    // "not available" 这类字样，先判后者就会把它错分成"内容不可见"、给一条假指引。
    if (containsAny(kLoginAnchors))
        return FailureKind::LoginRequired;
    if (containsAny(kUnsupportedAnchors))
        return FailureKind::Unsupported;
    if (containsAny(kUnavailableAnchors))
        return FailureKind::Unavailable;
    if (reportsDiskFull(text))
        return FailureKind::DiskFull;
    if (text.contains("permission denied") || text.contains("access is denied") || text.contains("拒绝访问"))
        return FailureKind::PermissionDenied;
    if (text.contains("http error 403") || text.contains("http error 410") || text.contains("url expired"))
        return FailureKind::AccessDenied;
    static const QRegularExpression temporaryHttp(QStringLiteral(R"(\bhttp error (408|429|500|502|503|504)\b)"));
    if (temporaryHttp.match(text).hasMatch())
        return FailureKind::TemporaryService;
    if (text.contains("http error") || text.contains("certificate verify failed"))
        return FailureKind::Unknown;
    if (containsAny(kNetworkAnchors))
        return FailureKind::Network;
    return FailureKind::Unknown;
}

// 两个动作共用的翻译表：除 Unknown 的兜底句之外，同一种失败在解析与下载上是同一句话。
// 分成两个入口只是为了让兜底句各自说得通（"没能解析"与"没能下完"不是一回事）。
QString reasonForKind(FailureKind kind, const QString &platform)
{
    switch (kind) {
    case FailureKind::LoginRequired:
        return loginRequiredReason(platform);
    case FailureKind::Unsupported:
        return QStringLiteral("yt-dlp 不接这条链接。检查它指向的平台是否受支持。");
    case FailureKind::Unavailable:
        return QStringLiteral("这条内容取不到：可能是私密的、已删除的，或有地区限制。"
                              "换一条公开可见的链接。");
    case FailureKind::Network:
        return QStringLiteral("连不上这个平台。检查网络之后再试一次。");
    case FailureKind::TemporaryService:
        return QStringLiteral("平台服务暂时不可用。请稍后重试。");
    case FailureKind::AccessDenied:
        if (platform == platforms::kDouyin)
            return loginRequiredReason(platform);
        return QStringLiteral("链接已失效或没有访问权限。请确认权限并重新获取链接。");
    case FailureKind::PermissionDenied:
        return QStringLiteral("没有文件写入权限。请检查临时目录的访问权限。");
    case FailureKind::DiskFull:
        return QStringLiteral("磁盘空间不足。请腾出空间后重试。");
    case FailureKind::Unknown:
        break;
    }
    return {};
}

QString resolveFailureReason(QStringView backendOutput, const QString &platform)
{
    const QString reason = reasonForKind(classifyFailure(backendOutput), platform);
    if (!reason.isEmpty())
        return reason;
    return QStringLiteral("yt-dlp 没能解析这条链接。检查它是否指向一条公开的内容。");
}

static QString downloadReason(FailureKind kind, const QString &platform)
{
    const QString reason = reasonForKind(kind, platform);
    if (!reason.isEmpty())
        return reason;
    return QStringLiteral("yt-dlp 没能下完这条内容。稍后再试一次，或换一个后端。");
}

QString downloadFailureReason(QStringView backendOutput, const QString &platform)
{
    return downloadReason(classifyFailure(backendOutput), platform);
}

DownloadFailure downloadFailure(QStringView backendOutput, const MediaEntry &entry)
{
    // 只看进程最终报错。先前请求或分片的重试告警不决定整项是否重投。
    const auto start = backendOutput.lastIndexOf(u"ERROR:");
    const auto error = start < 0 ? QStringView{} : backendOutput.sliced(start).split(u'\n').first();
    const auto kind = classifyFailure(error);
    auto reason = downloadReason(kind, entry.platform);
    if (entry.web && (kind == FailureKind::AccessDenied || kind == FailureKind::LoginRequired)) {
        reason = entry.web->discovered
            ? QStringLiteral("网页登录或视频地址已失效。请在来源页登录并重新获取视频。")
            : QStringLiteral("登录或清单地址已失效。请重新获取并提供 M3U8 地址。");
    }
    const bool transient = kind == FailureKind::Network || kind == FailureKind::TemporaryService;
    DownloadFailure failure{entry.platform, entry.contentId, reason};
    failure.transient = transient && !error.contains(u"fragment", Qt::CaseInsensitive);
    failure.diskFull = kind == FailureKind::DiskFull;
    return failure;
}

QString productMissingReason(QStringView backendOutput)
{
    if (backendOutput.toString().toLower().contains(
            QLatin1StringView{"merging of multiple formats but ffmpeg is not installed"}))
        return QStringLiteral("这台机器上没有 ffmpeg，多流视频合不起来。"
                              "到设置里看 ffmpeg 的供给状态，供给完成后再试一次。");
    return QStringLiteral("没能从临时区取到 yt-dlp 的产物。再试一次。");
}

QString parseVersionOutput(const QByteArray &output)
{
    // 包管理器装的 shim 会在版本号前面多打几行告警，所以逐行找，不取第一行。
    for (const QByteArray &raw : output.split('\n')) {
        const QString line = QString::fromUtf8(raw).trimmed();
        if (line.isEmpty())
            continue;
        // 只认"数字与点"组成的那一个词：yt-dlp 的版本号是 YYYY.MM.DD 形态。
        // 认不出来宁可返回空——猜一个字符串显示成版本，比省掉这一段更糟。
        const QString candidate = line.section(QLatin1Char(' '), 0, 0);
        if (candidate.size() < 5)
            continue;
        const bool looksLikeVersion =
            std::all_of(candidate.begin(), candidate.end(), [](QChar character) {
                return character.isDigit() || character == QLatin1Char('.');
            });
        if (looksLikeVersion)
            return candidate;
    }
    return {};
}

QStringList resolveArguments(const QUrl &url, const QString &proxyUrl)
{
    QStringList arguments{
        // 不带 --no-playlist：合集类 URL（播放列表、频道、主页）就是要展开成条目列表，
        // 那正是解析的用途。代价是 watch?v=X&list=PL 这种链接也会展开成整个播放列表——
        // 这是 yt-dlp 自己的默认读法（2026-10-30 本机实测三条全出），不按平台去嗅 URL 形状。
        //
        // 也不用 --flat-playlist：flat 模式快得多，但报不出大小、分辨率与上传日期，
        // 「勾选前能判断值不值得下」（spec 故事 10）就少了三样，票面的「元数据完整」也不成立。
        // 代价是逐条完整解析，大合集期间界面停在骨架屏上（不做增量流式：那会反复重排列表）。
        QStringLiteral("--no-warnings"),
        QStringLiteral("--dump-json"),
    };
    // 代理（v0.3 票 08 定案 1）：解析也走——直连不通的网络环境里，解析不走代理第一步就失败。
    if (!proxyUrl.isEmpty())
        arguments << QStringLiteral("--proxy") << proxyUrl;
    arguments << url.toString();
    return arguments;
}

QStringList downloadArguments(const TierSelection &tier,
                              const QString &stagingDirectory,
                              const QString &resultFilePath,
                              const QUrl &url,
                              const QString &ffmpegLocation,
                              std::optional<TierFormatCandidate> pinned,
                              const QStringList &subtitleLanguages,
                              const QString &proxyUrl,
                              const QString &limitRate)
{
    // 钉死（票 04）：显示的那个格式排最前，既有档位表达式作兜底链——候选失效时
    // yt-dlp 沿链静默回退，不新造失败态。音频档无视钉死（音频路不动）。
    QString selector = formatSelector(tier);
    if (pinned && tier.mediaType == MediaType::Video && !pinned->videoFormatId.isEmpty()) {
        const QString ids = pinned->audioFormatId.isEmpty()
                                ? pinned->videoFormatId
                                : pinned->videoFormatId + QLatin1Char('+') + pinned->audioFormatId;
        selector = ids + QLatin1Char('/') + selector;
    }
    QStringList arguments{
        QStringLiteral("--no-playlist"),
        // 这里不像解析那样带 --no-warnings：缺 ffmpeg 时「合不起来」只以警告出现、
        // 进程仍以 0 退出，那条警告是缺产物时唯一的线索，吞了它行上那句就会指错方向。
        // --newline：一行一条进度，不然 QProcess 读到的是被回车覆写的同一行。
        QStringLiteral("--newline"),
        // --print 会把进度整个吞掉，所以走 --print-to-file：进度留在 stdout，
        // 合并后的最终产物路径单独落一个文件。
        QStringLiteral("--no-simulate"),
        QStringLiteral("--progress-template"),
        QString{kProgressTemplate},
        QStringLiteral("--print-to-file"),
        QStringLiteral("after_move:filepath"),
        resultFilePath,
        QStringLiteral("-o"),
        QDir(stagingDirectory).filePath(QStringLiteral("%(id)s.%(ext)s")),
        QStringLiteral("-f"),
        selector,
    };
    // 合并依赖：不传时 yt-dlp 自己在 PATH 上找 ffmpeg，找不到的机器上多流视频
    // 「下完了但合不起来」还以 0 退出（2026-11-04 实机）。空串 = 没有托管副本，
    // 那就让它照旧找 PATH（用户自备的 yt-dlp 配自己的 ffmpeg 是它自己的事）。
    if (!ffmpegLocation.isEmpty())
        arguments << QStringLiteral("--ffmpeg-location") << ffmpegLocation;
    // 字幕（票 05）：空清单时一个字都不加，既有下载参数零回归。
    arguments << subtitleArguments(subtitleLanguages);
    // 代理与限速（v0.3 票 08）：空串时一个字都不加。限速只住下载参数（解析不加）。
    if (!proxyUrl.isEmpty())
        arguments << QStringLiteral("--proxy") << proxyUrl;
    if (!limitRate.isEmpty())
        arguments << QStringLiteral("--limit-rate") << limitRate;
    // URL 必须是最后一个：混在中间会被 yt-dlp 当成第二个位置参数。
    arguments << url.toString();
    return arguments;
}

QString proxyTypeName(ProxyType type)
{
    switch (type) {
    case ProxyType::Http:
        return QStringLiteral("http");
    case ProxyType::Https:
        return QStringLiteral("https");
    case ProxyType::Socks5:
        return QStringLiteral("socks5");
    }
    return {};
}

std::optional<ProxyType> proxyTypeForName(const QString &name)
{
    for (const auto type : {ProxyType::Http, ProxyType::Https, ProxyType::Socks5}) {
        if (proxyTypeName(type) == name)
            return type;
    }
    return std::nullopt;
}

std::optional<QString> proxyUrlFor(ProxyType type,
                                   const QString &host,
                                   const QString &port,
                                   const QString &user,
                                   const QString &password)
{
    const QString trimmedHost = host.trimmed();
    if (trimmedHost.isEmpty() || trimmedHost.contains(QRegularExpression(QStringLiteral("\\s"))))
        return std::nullopt;
    const QString trimmedPort = port.trimmed();
    if (trimmedPort.isEmpty()
        || !std::all_of(trimmedPort.begin(), trimmedPort.end(), [](QChar character) {
               return character.isDigit();
           }))
        return std::nullopt;
    bool portOk = false;
    const int portNumber = trimmedPort.toInt(&portOk);
    if (!portOk || portNumber < 1 || portNumber > 65535)
        return std::nullopt;

    QString userInfo;
    if (!user.isEmpty()) {
        userInfo = QString::fromUtf8(QUrl::toPercentEncoding(user));
        if (!password.isEmpty())
            userInfo += QLatin1Char(':') + QString::fromUtf8(QUrl::toPercentEncoding(password));
        userInfo += QLatin1Char('@');
    }
    return QStringLiteral("%1://%2%3:%4")
        .arg(proxyTypeName(type), userInfo, trimmedHost, trimmedPort);
}

std::optional<QString> normalizeLimitRate(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty())
        return QString();
    static const QRegularExpression pattern(QStringLiteral("^(\\d+(?:\\.\\d+)?)([kKmM]?)$"));
    const QRegularExpressionMatch match = pattern.match(trimmed);
    if (!match.hasMatch())
        return std::nullopt;
    return match.captured(1) + match.captured(2).toUpper();
}

} // namespace octograb::ytdlp
