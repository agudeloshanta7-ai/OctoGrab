#pragma once

#include <optional>

#include <QDate>
#include <QHash>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <core/backendid.h>
#include <core/format.h>
#include <core/tier.h>

namespace octograb {

// 出处：实际完成下载的后端，以及是否无水印。回退发生时与路由选定的默认后端不同。
struct Provenance {
    BackendId backend;
    bool watermarkFree = false;

    friend bool operator==(const Provenance &, const Provenance &) = default;
};

// 合集的种类。媒体库的「播放列表」「频道」两个分类按它分（spec 故事 19）。
enum class CollectionKind {
    Playlist,
    Channel,
};

// sidecar 里持久化的是名字而不是枚举下标：与 mediaTypeName / backendName 同一个理由。
inline QString collectionKindName(CollectionKind kind)
{
    switch (kind) {
    case CollectionKind::Playlist:
        return QStringLiteral("playlist");
    case CollectionKind::Channel:
        return QStringLiteral("channel");
    }
    return {};
}

inline std::optional<CollectionKind> collectionKindForName(const QString &name)
{
    if (name == collectionKindName(CollectionKind::Playlist))
        return CollectionKind::Playlist;
    if (name == collectionKindName(CollectionKind::Channel))
        return CollectionKind::Channel;
    return std::nullopt;
}

// 这条内容是从哪个合集解析出来的。单条链接解析出来的条目没有它——后端没报就不猜。
//
// 种类与标题是分类 tab 与界面上那一行「来自 <合集>」需要的；ID 与合集内序号
//（v0.6 票 02）供合集聚合与命名模板消费。无 ID 的来源（老 sidecar、dtk 主页批）
// 只有标题，不猜一个 ID 出来。
struct Collection {
    CollectionKind kind = CollectionKind::Playlist;
    QString title;
    std::optional<QString> id;
    // 合集内第几条（yt-dlp playlist_index，1 起）；0 与缺失都按「没报」处理。
    std::optional<int> index;

    friend bool operator==(const Collection &, const Collection &) = default;
};

// 条目：媒体库中的一条记录，一个可下载或已下载的媒体对象。
// 解析出来时尚未入库，provenance 与 libraryPath 为空；入库后两者才有值。
//
// 元数据字段一律 optional：后端没报就是没有，界面按「缺字段整段省略」处理，
// 不填零值、不显示「未知」。
struct WebMedia {
    QUrl url;
    QUrl page;
    QString cookie;
    QString userAgent;
    QString audioLanguage;
    TierSelection tier;
    FormatSelection format;
    bool discovered = true;
    // 仅用于原任务换源核对。无可靠合集时也要记住原集号。
    struct Episode {
        int number = 0;
        QString show;
        QString seasonKey;
        QString episodeKey;
    } episode;

    bool validSource() const
    {
        const auto http = [](const QUrl &address) {
            return address.isValid() && !address.host().isEmpty() && address.userInfo().isEmpty()
                   && (address.scheme() == "http" || address.scheme() == "https");
        };
        return http(url) && (discovered ? http(page) : url.path().endsWith(".m3u8", Qt::CaseInsensitive));
    }

    // 只用于本次派发。Referer 可能必须包含页面路径，持久化与复制另走 safeTaskSource。
    QUrl requestSource() const
    {
        const auto pathOnly = QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment;
        if (discovered && page.adjusted(pathOnly) != url.adjusted(pathOnly))
            return page.adjusted(pathOnly);
        return url.adjusted(pathOnly | QUrl::RemovePath);
    }
};

struct MediaEntry {
    QString platform;
    QString contentId;
    QString title;
    QString author;
    QUrl sourceUrl;
    // 缩略图是平台上的远端地址，不是本地文件：条目行异步加载，取不到就停在骨架占位上。
    // 无效即「后端没报」，与下面那些 optional 字段同一个意思（QUrl 自己就有空态，不套 optional）。
    QUrl thumbnailUrl;

    MediaType mediaType = MediaType::Video;
    std::optional<qint64> durationSeconds;
    std::optional<qint64> sizeBytes;
    std::optional<int> resolutionHeight;
    // 整数帧（上游浮点四舍五入，29.97→30）；0 与缺失都按「没报」处理。
    std::optional<int> fps;
    std::optional<QDate> uploadDate;

    // 从合集（播放列表 / 频道 / 主页）解析出来时才有值。单条链接解析出来的是空的。
    std::optional<Collection> collection;

    std::optional<Provenance> provenance;
    QString libraryPath;
    // 本地预览图路径（票 20/21，ADR-0012/0013）：库行是与媒体文件同主名的 .jpg（封面转正
    // 或首帧抽帧），靠命名约定在入库 / 重建时发现；未入库行是临时区里解析时抓下的封面。
    // 只活在内存里、不写进 sidecar——机器特定的绝对路径不进 sidecar，库拷到另一台机器
    // 重建时会按同一个约定重新发现。显示本地优先（票 21）。
    QString localThumbnailPath;

    // 五档的真实格式候选（v0.3 票 04）：yt-dlp 路解析时从 formats 数组算出，别的后端空。
    // 记忆only：format_id 与 URL 一样是会话时效的，不进 sidecar（照 localThumbnailPath 先例）。
    QHash<QualityTier, TierFormatCandidate> tierFormats;
    // 派发点（AppSession）认下「这一条按显示的候选钉死下载」时才置真：单条批的下载与
    // 该条的失败重试。批量与音频路不置——适配器见真才钉，签名零改动。
    bool pinTierFormats = false;

    // 人工字幕语言候选（v0.3 票 05）：yt-dlp 路解析时从 subtitles 键取语言代码（排序），
    // automatic_captions 整段无视（只收人工字幕）。别的后端空。记忆only：语言清单与
    // URL 一样是会话时效的，不进 sidecar（照 tierFormats 先例）。
    QStringList subtitleCandidates;
    // 派发时点名的字幕语言（v0.3 票 05）：AppSession 领走条目时记下（照 pinTierFormats
    // 先例），重试继承、不事后反推。可含 glob（Smart Mode 预设 zh.*,en.*）。记忆only。
    QStringList requestedSubtitles;
    // 派发时认下的音频输出格式（v0.3 票 06）：engaged = 这一次下载是音频（类型=音频，
    // 或条目本身就是音频），值即当时工具条的音频格式选择；重试继承（照 requestedSubtitles
    // 先例）。nullopt = 视频路，走视频格式选择。记忆only，不进 sidecar。
    std::optional<AudioFormat> requestedAudioFormat;
    // 库里实际有的外挂字幕语言（v0.3 票 05）：入库时从附件落定，写进 sidecar、重建读回。
    // 与 subtitleCandidates 的区别：那是平台上有什么（会话时效），这是库里有什么（持久）。
    QStringList subtitleLanguages;
    // 仅排队、暂停、失败重试使用。入库前移除。
    std::optional<WebMedia> web;
    // 稳定单集键和换源前的地址键都不随换源改变。另存最新地址摘要供手选查重。
    QString webAddressKey;

    void readWebAddressKey(const QString &key)
    {
        static const QRegularExpression digest(QStringLiteral(R"(\Aweb-[0-9a-f]{24}\z)"));
        if ((contentId.startsWith("web-episode-") || digest.match(contentId).hasMatch())
            && digest.match(key).hasMatch())
            webAddressKey = key;
    }

    // 嗅探的来源页只能用来重新播放，不能替代用户确认的媒体地址。
    bool missingSource() const { return web ? web->url.isEmpty() : sourceUrl.isEmpty(); }
};

// 去重键：平台 + 内容 ID（GLOSSARY.md）。分隔符取换行：两者都不含它，拼起来才不会被
// ("a", "bc") 与 ("ab", "c") 撞成同一个键。全项目拼键只此一处（库吸收、模型行身份、
// 导入吸收、适配器进程账都走它），改分隔符不用散着改几文件。
inline QString dedupeKey(const QString &platform, const QString &contentId)
{
    return platform + QLatin1Char('\n') + contentId;
}

inline QString dedupeKey(const MediaEntry &entry)
{
    return dedupeKey(entry.platform, entry.contentId);
}

} // namespace octograb
