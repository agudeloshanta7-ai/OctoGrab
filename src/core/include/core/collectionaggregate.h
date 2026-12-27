#pragma once

#include <optional>

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <core/mediaentry.h>

namespace octograb {

// 合集 ID 的规范化取值：optional 缺失或空串都按「没报」处理（照 Collection.index 先例）。
inline std::optional<QString> collectionId(const Collection &collection)
{
    if (collection.id && !collection.id->isEmpty())
        return collection.id;
    return std::nullopt;
}

// 一个合集实体行的身份，也是详情视图的过滤谓词（v0.6 票 06）。
// 分组合键 = 平台 + 种类 + 合集 ID；无 ID（老 sidecar、dtk 主页批）退化为平台 + 种类 + 标题。
// 平台在键里：跨平台同名合集不合并。
struct CollectionScope {
    QString platform;
    CollectionKind kind = CollectionKind::Playlist;
    QString title;
    // 规范化后的合集 ID；nullopt = 标题兜底组（无 ID，或同名标题桶里有多个 ID 无法归并）。
    std::optional<QString> id;

    // 这一条库条目属不属于这个合集。ID 组认 ID（同合集改名仍同一行）；无 ID 老条目
    // 按标题并入（新老合并），排除同标题不同 ID。标题组只收无 ID 的同标题条目。
    bool matches(const MediaEntry &entry) const
    {
        if (!entry.collection)
            return false;
        const Collection &collection = *entry.collection;
        if (entry.platform != platform || collection.kind != kind)
            return false;
        const auto entryId = collectionId(collection);
        if (id)
            return entryId ? *entryId == *id : collection.title == title;
        return !entryId && collection.title == title;
    }

    friend bool operator==(const CollectionScope &, const CollectionScope &) = default;
};

// 稳定的行身份键：ID 组 = 平台 + 种类 + ID（认 ID 不认标题，改名仍同一行）；标题兜底组
// = 平台 + 种类 + 标题。各段以换行分隔（照 dedupeKey 先例），ID 组与标题组不会撞键。
inline QString collectionScopeKey(const CollectionScope &scope)
{
    const QString prefix = scope.platform + QLatin1Char('\n') + collectionKindName(scope.kind)
                           + QLatin1Char('\n');
    return scope.id ? prefix + QStringLiteral("id:") + *scope.id
                    : prefix + QStringLiteral("title:") + scope.title;
}

// 一个合集实体行聚合出来的内容（v0.6 票 06）。封面取组内最近入库条目：本地封面优先，
// 无则远端缩略图，再无则界面停骨架（Thumbnail 组件认递进来的 source）。
struct CollectionAggregate {
    CollectionScope scope;
    int count = 0;
    QString coverLocalPath;
    QUrl coverRemoteUrl;

    friend bool operator==(const CollectionAggregate &, const CollectionAggregate &) = default;
};

// 聚合库条目成合集实体行。只收有合集且种类匹配的条目；输入按库序（最近入库在前），
// 行序 = 各组首次出现序，每组封面取组内第一条（最近入库）。无 ID 条目按标题兜底分组；
// 同名标题桶里恰有一个 ID 组时并入该组（新老合并），有多个 ID 时各自成行、无 ID 条目
// 自成一标题组（不猜它属于哪一个）。
QList<CollectionAggregate> aggregateCollections(const QList<MediaEntry> &libraryEntries,
                                                CollectionKind kind);

} // namespace octograb