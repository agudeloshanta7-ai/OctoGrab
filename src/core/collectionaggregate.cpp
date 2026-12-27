#include <core/collectionaggregate.h>

namespace octograb {

QList<CollectionAggregate> aggregateCollections(const QList<MediaEntry> &libraryEntries,
                                                CollectionKind kind)
{
    // 标题桶 = 平台 + 种类 + 标题。先扫一遍记下每个桶里出现过的不同 ID（首次出现序），
    // 供无 ID 条目判断「并入唯一 ID 组」还是「自成一标题组」。
    const auto bucketKey = [kind](const MediaEntry &entry) {
        return entry.platform + QLatin1Char('\n') + collectionKindName(kind) + QLatin1Char('\n')
               + entry.collection->title;
    };
    QHash<QString, QStringList> bucketIds;
    QList<const MediaEntry *> matching;
    matching.reserve(libraryEntries.size());
    for (const MediaEntry &entry : libraryEntries) {
        if (!entry.collection || entry.collection->kind != kind)
            continue;
        matching.append(&entry);
        if (const auto id = collectionId(*entry.collection)) {
            QStringList &ids = bucketIds[bucketKey(entry)];
            if (!ids.contains(*id))
                ids.append(*id);
        }
    }

    // 主扫按输入序（库序最近入库在前）：行序 = 各组首次出现序，封面取组内第一条。
    QHash<QString, int> indexByKey;
    QList<CollectionAggregate> result;
    for (const MediaEntry *entry : matching) {
        const Collection &collection = *entry->collection;
        CollectionScope scope;
        scope.platform = entry->platform;
        scope.kind = kind;
        scope.title = collection.title;
        if (const auto id = collectionId(collection)) {
            scope.id = id;
        } else {
            const QStringList ids = bucketIds.value(bucketKey(*entry));
            // 恰有一个 ID 组：无 ID 老条目并入（新老合并）；0 个或多个：标题兜底组，不猜归属。
            if (ids.size() == 1)
                scope.id = ids.first();
        }
        const QString key = collectionScopeKey(scope);
        const auto it = indexByKey.constFind(key);
        if (it == indexByKey.constEnd()) {
            CollectionAggregate aggregate;
            aggregate.scope = scope;
            aggregate.count = 1;
            aggregate.coverLocalPath = entry->localThumbnailPath;
            aggregate.coverRemoteUrl = entry->thumbnailUrl;
            indexByKey.insert(key, result.size());
            result.append(aggregate);
        } else {
            result[it.value()].count += 1;
        }
    }
    return result;
}

} // namespace octograb