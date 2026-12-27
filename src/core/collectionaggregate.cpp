#include <core/collectionaggregate.h>

namespace octograb {

QList<CollectionAggregate> aggregateCollections(const QList<MediaEntry> &libraryEntries,
                                                CollectionKind kind)
{
    const auto idKeyFor = [kind](const QString &platform, const QString &id) {
        CollectionScope scope;
        scope.platform = platform;
        scope.kind = kind;
        scope.id = id;
        return collectionScopeKey(scope);
    };

    // 预扫：每个 ID 组的规范标题 = 首条带 ID 条目的标题（库序最近在前，改名取最近名）；
    // 再按规范标题反查 ID 组，供无 ID 老条目判断「并入唯一同标题 ID 组」还是「自成标题组」。
    QHash<QString, QString> idOfKey;
    QHash<QString, QStringList> titleToIdKeys;
    QList<const MediaEntry *> matching;
    matching.reserve(libraryEntries.size());
    for (const MediaEntry &entry : libraryEntries) {
        if (!entry.collection || entry.collection->kind != kind)
            continue;
        matching.append(&entry);
        if (const auto id = collectionId(*entry.collection)) {
            const QString key = idKeyFor(entry.platform, *id);
            if (!idOfKey.contains(key)) {
                idOfKey.insert(key, *id);
                titleToIdKeys[entry.collection->title].append(key);
            }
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
        QString key;
        if (const auto id = collectionId(collection)) {
            scope.id = id;
            key = idKeyFor(entry->platform, *id);
        } else {
            const QStringList candidates = titleToIdKeys.value(collection.title);
            // 恰有一个同标题 ID 组：无 ID 老条目并入（新老合并）；0 个或多个：标题兜底组，不猜归属。
            if (candidates.size() == 1) {
                key = candidates.first();
                scope.id = idOfKey.value(key);
            } else {
                key = collectionScopeKey(scope);
            }
        }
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