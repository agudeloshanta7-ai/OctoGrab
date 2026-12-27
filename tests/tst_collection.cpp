#include <QUrl>
#include <QtTest>

#include <core/collectionaggregate.h>
#include <core/mediaentry.h>

#include "collectionlistmodel.h"
#include "entrylistmodel.h"

using namespace octograb;

namespace {

const QString kPlatform = QStringLiteral("youtube");

// 一条已入库的合集条目：库路径在库里唯一，封面/远端缩略图按需带上。
MediaEntry libEntry(const QString &contentId, const QString &title, CollectionKind kind,
                    const QString &collectionTitle, const std::optional<QString> &collectionId = std::nullopt,
                    const QString &platform = kPlatform)
{
    MediaEntry entry;
    entry.platform = platform;
    entry.contentId = contentId;
    entry.title = title;
    entry.libraryPath = QStringLiteral("D:/Lib/%1.webm").arg(contentId);
    Collection collection;
    collection.kind = kind;
    collection.title = collectionTitle;
    collection.id = collectionId;
    entry.collection = collection;
    return entry;
}

int indexOfKey(const QList<CollectionAggregate> &aggregates, const QString &platform,
               CollectionKind kind, const QString &title, const std::optional<QString> &id)
{
    CollectionScope scope;
    scope.platform = platform;
    scope.kind = kind;
    scope.title = title;
    scope.id = id;
    const QString key = collectionScopeKey(scope);
    for (int i = 0; i < aggregates.size(); ++i)
        if (collectionScopeKey(aggregates.at(i).scope) == key)
            return i;
    return -1;
}

} // namespace

class TstCollection : public QObject
{
    Q_OBJECT

private slots:
    void sameCollectionAggregatesIntoOneRowWithCount();
    void differentPlatformsSameTitleDoNotMerge();
    void samePlatformSameTitleDifferentIdsStaySeparate();
    void entriesWithoutIdFallBackToTitleGrouping();
    void oldAndNewEntriesOfOneCollectionMerge();
    void sameIdDifferentTitleStaysOneRow();
    void ambiguousTitleOnlyEntriesStaySeparateFromMultipleIdGroups();
    void coverComesFromMostRecentIngestedEntry();
    void kindFilterAndNoCollectionExcluded();
    void emptyInputYieldsNoRows();

    // CollectionListModel 接缝
    void modelSyncsAggregatesIntoRows();
    void modelCoverSourceIsLocalFirstThenRemoteThenEmpty();
    void modelSearchFiltersByTitleIgnoringCase();
    void modelScopeAtMapsVisibleRowToIdentity();
    void modelKindFilterAndEmpty();

    // EntryListModel 合集 scope 接缝
    void detailShowsOnlyLibraryEntriesOfScopedCollection();
    void scopeExcludesInFlightTasksAndOtherCollections();
    void searchAndSortWorkWithinScope();
    void clearingScopeRestoresCategoryRows();
    void scopeMergesOldTitleOnlyEntries();
};

// 同一合集（同 ID）多条条目聚合为一行，计数正确。
void TstCollection::sameCollectionAggregatesIntoOneRowWithCount()
{
    const auto id = QStringLiteral("PL123");
    const QList<MediaEntry> entries{
        libEntry(QStringLiteral("v1"), QStringLiteral("第一集"), CollectionKind::Playlist, QStringLiteral("我的列表"), id),
        libEntry(QStringLiteral("v2"), QStringLiteral("第二集"), CollectionKind::Playlist, QStringLiteral("我的列表"), id),
        libEntry(QStringLiteral("v3"), QStringLiteral("第三集"), CollectionKind::Playlist, QStringLiteral("我的列表"), id),
    };
    const auto aggregates = aggregateCollections(entries, CollectionKind::Playlist);
    QCOMPARE(aggregates.size(), 1);
    QCOMPARE(aggregates.at(0).count, 3);
    QCOMPARE(aggregates.at(0).scope.title, QStringLiteral("我的列表"));
    QCOMPARE(aggregates.at(0).scope.id, id);
}

// 跨平台同名合集不合并：平台在键里。
void TstCollection::differentPlatformsSameTitleDoNotMerge()
{
    const QList<MediaEntry> entries{
        libEntry(QStringLiteral("a1"), QStringLiteral("甲"), CollectionKind::Playlist, QStringLiteral("同名"), QStringLiteral("ID-A"), QStringLiteral("youtube")),
        libEntry(QStringLiteral("b1"), QStringLiteral("乙"), CollectionKind::Playlist, QStringLiteral("同名"), QStringLiteral("ID-B"), QStringLiteral("bilibili")),
    };
    const auto aggregates = aggregateCollections(entries, CollectionKind::Playlist);
    QCOMPARE(aggregates.size(), 2);
}

// 同平台同名不同 ID 合集各自成行。
void TstCollection::samePlatformSameTitleDifferentIdsStaySeparate()
{
    const QList<MediaEntry> entries{
        libEntry(QStringLiteral("a1"), QStringLiteral("甲"), CollectionKind::Playlist, QStringLiteral("同名"), QStringLiteral("ID-A")),
        libEntry(QStringLiteral("a2"), QStringLiteral("乙"), CollectionKind::Playlist, QStringLiteral("同名"), QStringLiteral("ID-A")),
        libEntry(QStringLiteral("b1"), QStringLiteral("丙"), CollectionKind::Playlist, QStringLiteral("同名"), QStringLiteral("ID-B")),
    };
    const auto aggregates = aggregateCollections(entries, CollectionKind::Playlist);
    QCOMPARE(aggregates.size(), 2);
    const int a = indexOfKey(aggregates, kPlatform, CollectionKind::Playlist, QStringLiteral("同名"), QStringLiteral("ID-A"));
    const int b = indexOfKey(aggregates, kPlatform, CollectionKind::Playlist, QStringLiteral("同名"), QStringLiteral("ID-B"));
    QVERIFY(a >= 0 && b >= 0 && a != b);
    QCOMPARE(aggregates.at(a).count, 2);
    QCOMPARE(aggregates.at(b).count, 1);
}

// 无 ID（老 sidecar、dtk 主页批）按平台 + 种类 + 标题兜底分组。
void TstCollection::entriesWithoutIdFallBackToTitleGrouping()
{
    const QList<MediaEntry> entries{
        libEntry(QStringLiteral("o1"), QStringLiteral("旧一"), CollectionKind::Channel, QStringLiteral("某频道")),
        libEntry(QStringLiteral("o2"), QStringLiteral("旧二"), CollectionKind::Channel, QStringLiteral("某频道")),
        libEntry(QStringLiteral("o3"), QStringLiteral("别的"), CollectionKind::Channel, QStringLiteral("另一频道")),
    };
    const auto aggregates = aggregateCollections(entries, CollectionKind::Channel);
    QCOMPARE(aggregates.size(), 2);
    const int idx = indexOfKey(aggregates, kPlatform, CollectionKind::Channel, QStringLiteral("某频道"), std::nullopt);
    QVERIFY(idx >= 0);
    QCOMPARE(aggregates.at(idx).count, 2);
    QVERIFY(!aggregates.at(idx).scope.id.has_value());
}

// 新老条目混在同一合集时合并为一行：无 ID 老条目并入同标题的唯一 ID 组。
void TstCollection::oldAndNewEntriesOfOneCollectionMerge()
{
    const auto id = QStringLiteral("PL999");
    const QList<MediaEntry> entries{
        libEntry(QStringLiteral("new1"), QStringLiteral("新一"), CollectionKind::Playlist, QStringLiteral("混合列表"), id),
        libEntry(QStringLiteral("old1"), QStringLiteral("旧一"), CollectionKind::Playlist, QStringLiteral("混合列表")),
        libEntry(QStringLiteral("new2"), QStringLiteral("新二"), CollectionKind::Playlist, QStringLiteral("混合列表"), id),
    };
    const auto aggregates = aggregateCollections(entries, CollectionKind::Playlist);
    QCOMPARE(aggregates.size(), 1);
    QCOMPARE(aggregates.at(0).count, 3);
    QCOMPARE(aggregates.at(0).scope.id, id);
}

// 分组合键认 ID 不认标题：同一合集改名（同 ID 不同标题）仍聚合成一行（spec：键 = 平台+种类+ID）。
void TstCollection::sameIdDifferentTitleStaysOneRow()
{
    const auto id = QStringLiteral("PLrename");
    const QList<MediaEntry> entries{
        libEntry(QStringLiteral("n1"), QStringLiteral("新名条目"), CollectionKind::Playlist, QStringLiteral("改名后"), id),
        libEntry(QStringLiteral("o1"), QStringLiteral("旧名条目"), CollectionKind::Playlist, QStringLiteral("改名前"), id),
    };
    const auto aggregates = aggregateCollections(entries, CollectionKind::Playlist);
    QCOMPARE(aggregates.size(), 1);
    QCOMPARE(aggregates.at(0).count, 2);
    QCOMPARE(aggregates.at(0).scope.id, id);
    // 详情谓词认 ID：两条改名前后的条目都收。
    QVERIFY(aggregates.at(0).scope.matches(entries.at(0)));
    QVERIFY(aggregates.at(0).scope.matches(entries.at(1)));
}

// 同名标题桶里有多个 ID 时，无 ID 条目不猜归属，自成一标题组。
void TstCollection::ambiguousTitleOnlyEntriesStaySeparateFromMultipleIdGroups()
{
    const QList<MediaEntry> entries{
        libEntry(QStringLiteral("a1"), QStringLiteral("甲"), CollectionKind::Playlist, QStringLiteral("同名"), QStringLiteral("ID-A")),
        libEntry(QStringLiteral("b1"), QStringLiteral("乙"), CollectionKind::Playlist, QStringLiteral("同名"), QStringLiteral("ID-B")),
        libEntry(QStringLiteral("o1"), QStringLiteral("旧"), CollectionKind::Playlist, QStringLiteral("同名")),
    };
    const auto aggregates = aggregateCollections(entries, CollectionKind::Playlist);
    QCOMPARE(aggregates.size(), 3);
    const int titleOnly = indexOfKey(aggregates, kPlatform, CollectionKind::Playlist, QStringLiteral("同名"), std::nullopt);
    QVERIFY(titleOnly >= 0);
    QCOMPARE(aggregates.at(titleOnly).count, 1);
}

// 封面取组内最近入库条目（输入库序最近在前）：本地优先，无本地用远端。
void TstCollection::coverComesFromMostRecentIngestedEntry()
{
    const auto id = QStringLiteral("PLcov");
    auto recent = libEntry(QStringLiteral("r1"), QStringLiteral("最近"), CollectionKind::Playlist, QStringLiteral("封面列表"), id);
    recent.localThumbnailPath = QStringLiteral("D:/Lib/r1.jpg");
    recent.thumbnailUrl = QUrl{QStringLiteral("https://img/recent.jpg")};
    auto older = libEntry(QStringLiteral("o1"), QStringLiteral("较早"), CollectionKind::Playlist, QStringLiteral("封面列表"), id);
    older.localThumbnailPath = QStringLiteral("D:/Lib/o1.jpg");
    const auto aggregates = aggregateCollections({recent, older}, CollectionKind::Playlist);
    QCOMPARE(aggregates.size(), 1);
    QCOMPARE(aggregates.at(0).coverLocalPath, QStringLiteral("D:/Lib/r1.jpg"));

    // 最近条目无本地封面时取它的远端缩略图，不去翻较早条目的本地封面。
    recent.localThumbnailPath.clear();
    const auto remoteOnly = aggregateCollections({recent, older}, CollectionKind::Playlist);
    QCOMPARE(remoteOnly.at(0).coverLocalPath, QString());
    QCOMPARE(remoteOnly.at(0).coverRemoteUrl, QUrl{QStringLiteral("https://img/recent.jpg")});
}

// 种类过滤：只收匹配种类；没有合集信息的条目两个分类都不收。
void TstCollection::kindFilterAndNoCollectionExcluded()
{
    MediaEntry single;
    single.platform = kPlatform;
    single.contentId = QStringLiteral("single");
    single.title = QStringLiteral("单条");
    single.libraryPath = QStringLiteral("D:/Lib/single.webm");
    const QList<MediaEntry> entries{
        libEntry(QStringLiteral("p1"), QStringLiteral("播放列表条"), CollectionKind::Playlist, QStringLiteral("列表"), QStringLiteral("PL1")),
        libEntry(QStringLiteral("c1"), QStringLiteral("频道条"), CollectionKind::Channel, QStringLiteral("频道"), QStringLiteral("CH1")),
        single,
    };
    const auto playlists = aggregateCollections(entries, CollectionKind::Playlist);
    QCOMPARE(playlists.size(), 1);
    QCOMPARE(playlists.at(0).scope.title, QStringLiteral("列表"));
    const auto channels = aggregateCollections(entries, CollectionKind::Channel);
    QCOMPARE(channels.size(), 1);
    QCOMPARE(channels.at(0).scope.title, QStringLiteral("频道"));
}

void TstCollection::emptyInputYieldsNoRows()
{
    QCOMPARE(aggregateCollections({}, CollectionKind::Playlist).size(), 0);
}

// ---- CollectionListModel 接缝 ----

QVariant collectionRoleAt(const CollectionListModel &model, int row, CollectionListModel::Role role)
{
    return model.data(model.index(row), role);
}

void TstCollection::modelSyncsAggregatesIntoRows()
{
    CollectionListModel model;
    const auto id = QStringLiteral("PL1");
    model.sync({libEntry(QStringLiteral("v1"), QStringLiteral("一"), CollectionKind::Playlist, QStringLiteral("列表甲"), id),
                libEntry(QStringLiteral("v2"), QStringLiteral("二"), CollectionKind::Playlist, QStringLiteral("列表甲"), id),
                libEntry(QStringLiteral("v3"), QStringLiteral("三"), CollectionKind::Playlist, QStringLiteral("列表乙"), QStringLiteral("PL2"))},
               CollectionKind::Playlist);
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(collectionRoleAt(model, 0, CollectionListModel::TitleRole).toString(), QStringLiteral("列表甲"));
    QCOMPARE(collectionRoleAt(model, 0, CollectionListModel::CountRole).toInt(), 2);
    QCOMPARE(collectionRoleAt(model, 1, CollectionListModel::TitleRole).toString(), QStringLiteral("列表乙"));
    QCOMPARE(collectionRoleAt(model, 1, CollectionListModel::CountRole).toInt(), 1);
}

void TstCollection::modelCoverSourceIsLocalFirstThenRemoteThenEmpty()
{
    CollectionListModel model;
    auto withLocal = libEntry(QStringLiteral("v1"), QStringLiteral("一"), CollectionKind::Playlist, QStringLiteral("本地"), QStringLiteral("PL1"));
    withLocal.localThumbnailPath = QStringLiteral("D:/Lib/v1.jpg");
    withLocal.thumbnailUrl = QUrl{QStringLiteral("https://img/remote.jpg")};
    auto remoteOnly = libEntry(QStringLiteral("v2"), QStringLiteral("二"), CollectionKind::Playlist, QStringLiteral("远端"), QStringLiteral("PL2"));
    remoteOnly.thumbnailUrl = QUrl{QStringLiteral("https://img/only.jpg")};
    auto none = libEntry(QStringLiteral("v3"), QStringLiteral("三"), CollectionKind::Playlist, QStringLiteral("无图"), QStringLiteral("PL3"));
    model.sync({withLocal, remoteOnly, none}, CollectionKind::Playlist);
    QCOMPARE(collectionRoleAt(model, 0, CollectionListModel::CoverSourceRole).toUrl(),
             QUrl::fromLocalFile(QStringLiteral("D:/Lib/v1.jpg")));
    QCOMPARE(collectionRoleAt(model, 1, CollectionListModel::CoverSourceRole).toUrl(),
             QUrl{QStringLiteral("https://img/only.jpg")});
    QCOMPARE(collectionRoleAt(model, 2, CollectionListModel::CoverSourceRole).toUrl(), QUrl());
}

void TstCollection::modelSearchFiltersByTitleIgnoringCase()
{
    CollectionListModel model;
    model.sync({libEntry(QStringLiteral("v1"), QStringLiteral("一"), CollectionKind::Playlist, QStringLiteral("Never Gonna"), QStringLiteral("PL1")),
                libEntry(QStringLiteral("v2"), QStringLiteral("二"), CollectionKind::Playlist, QStringLiteral("Me at the zoo"), QStringLiteral("PL2"))},
               CollectionKind::Playlist);
    QCOMPARE(model.rowCount(), 2);
    model.setSearchText(QStringLiteral("never"));
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(collectionRoleAt(model, 0, CollectionListModel::TitleRole).toString(), QStringLiteral("Never Gonna"));
    model.setSearchText(QStringLiteral("查不到"));
    QCOMPARE(model.rowCount(), 0);
    model.setSearchText(QString());
    QCOMPARE(model.rowCount(), 2);
}

void TstCollection::modelScopeAtMapsVisibleRowToIdentity()
{
    CollectionListModel model;
    const auto id = QStringLiteral("PLscope");
    model.sync({libEntry(QStringLiteral("v1"), QStringLiteral("一"), CollectionKind::Playlist, QStringLiteral("目标"), id),
                libEntry(QStringLiteral("v2"), QStringLiteral("二"), CollectionKind::Playlist, QStringLiteral("别的"), QStringLiteral("PLother"))},
               CollectionKind::Playlist);
    const auto scope = model.scopeAt(0);
    QVERIFY(scope.has_value());
    QCOMPARE(scope->title, QStringLiteral("目标"));
    QCOMPARE(scope->id, id);
    QCOMPARE(scope->kind, CollectionKind::Playlist);
    // 搜索过滤后行号认的是过滤后的行。
    model.setSearchText(QStringLiteral("别的"));
    const auto filtered = model.scopeAt(0);
    QVERIFY(filtered.has_value());
    QCOMPARE(filtered->title, QStringLiteral("别的"));
    QVERIFY(!model.scopeAt(5).has_value());
}

void TstCollection::modelKindFilterAndEmpty()
{
    CollectionListModel model;
    model.sync({libEntry(QStringLiteral("p1"), QStringLiteral("播放"), CollectionKind::Playlist, QStringLiteral("列表"), QStringLiteral("PL1")),
                libEntry(QStringLiteral("c1"), QStringLiteral("频道"), CollectionKind::Channel, QStringLiteral("频道"), QStringLiteral("CH1"))},
               CollectionKind::Channel);
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(collectionRoleAt(model, 0, CollectionListModel::TitleRole).toString(), QStringLiteral("频道"));
    model.sync({}, CollectionKind::Channel);
    QCOMPARE(model.rowCount(), 0);
}

// ---- EntryListModel 合集 scope 接缝 ----

CollectionScope playlistScope(const QString &title, const std::optional<QString> &id)
{
    CollectionScope scope;
    scope.platform = kPlatform;
    scope.kind = CollectionKind::Playlist;
    scope.title = title;
    scope.id = id;
    return scope;
}

QVariant entryRoleAt(const EntryListModel &model, int row, EntryListModel::Role role)
{
    return model.data(model.index(row), role);
}

void TstCollection::detailShowsOnlyLibraryEntriesOfScopedCollection()
{
    EntryListModel model;
    const auto idA = QStringLiteral("PLA");
    model.sync({},
               {libEntry(QStringLiteral("a1"), QStringLiteral("甲一"), CollectionKind::Playlist, QStringLiteral("列表A"), idA),
                libEntry(QStringLiteral("a2"), QStringLiteral("甲二"), CollectionKind::Playlist, QStringLiteral("列表A"), idA),
                libEntry(QStringLiteral("b1"), QStringLiteral("乙一"), CollectionKind::Playlist, QStringLiteral("列表B"), QStringLiteral("PLB"))});
    model.setCategory(EntryListModel::Category::Playlist);
    QCOMPARE(model.rowCount(), 3);

    model.setCollectionScope(playlistScope(QStringLiteral("列表A"), idA));
    QCOMPARE(model.rowCount(), 2);
    QCOMPARE(entryRoleAt(model, 0, EntryListModel::TitleRole).toString(), QStringLiteral("甲一"));
    QCOMPARE(entryRoleAt(model, 1, EntryListModel::TitleRole).toString(), QStringLiteral("甲二"));
}

void TstCollection::scopeExcludesInFlightTasksAndOtherCollections()
{
    EntryListModel model;
    const auto idA = QStringLiteral("PLA");
    auto inFlight = libEntry(QStringLiteral("fly"), QStringLiteral("在飞"), CollectionKind::Playlist, QStringLiteral("列表A"), idA);
    inFlight.libraryPath.clear();   // 还没入库
    model.sync({RoutedEntry{inFlight, {Provenance{BackendId::YtDlp, true}}}},
               {libEntry(QStringLiteral("a1"), QStringLiteral("甲一"), CollectionKind::Playlist, QStringLiteral("列表A"), idA),
                libEntry(QStringLiteral("b1"), QStringLiteral("乙一"), CollectionKind::Playlist, QStringLiteral("列表B"), QStringLiteral("PLB"))});
    model.setCategory(EntryListModel::Category::Playlist);
    model.setCollectionScope(playlistScope(QStringLiteral("列表A"), idA));
    // 在飞任务不计入详情，别的合集也不收：只剩列表A 的那一条库条目。
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(entryRoleAt(model, 0, EntryListModel::TitleRole).toString(), QStringLiteral("甲一"));
    QCOMPARE(entryRoleAt(model, 0, EntryListModel::DownloadStateRole).toString(), EntryListModel::stateLibrary);
}

void TstCollection::searchAndSortWorkWithinScope()
{
    EntryListModel model;
    const auto idA = QStringLiteral("PLA");
    auto first = libEntry(QStringLiteral("a1"), QStringLiteral("Banana"), CollectionKind::Playlist, QStringLiteral("列表A"), idA);
    auto second = libEntry(QStringLiteral("a2"), QStringLiteral("Apple"), CollectionKind::Playlist, QStringLiteral("列表A"), idA);
    second.author = QStringLiteral("某人");
    model.sync({}, {first, second});
    model.setCategory(EntryListModel::Category::Playlist);
    model.setCollectionScope(playlistScope(QStringLiteral("列表A"), idA));
    QCOMPARE(model.rowCount(), 2);

    model.setSearchText(QStringLiteral("app"));
    QCOMPARE(model.rowCount(), 1);
    QCOMPARE(entryRoleAt(model, 0, EntryListModel::TitleRole).toString(), QStringLiteral("Apple"));
    model.setSearchText(QString());

    model.setSortOrder(EntryListModel::SortOrder::Title);
    QCOMPARE(entryRoleAt(model, 0, EntryListModel::TitleRole).toString(), QStringLiteral("Apple"));
    QCOMPARE(entryRoleAt(model, 1, EntryListModel::TitleRole).toString(), QStringLiteral("Banana"));
}

void TstCollection::clearingScopeRestoresCategoryRows()
{
    EntryListModel model;
    model.sync({},
               {libEntry(QStringLiteral("a1"), QStringLiteral("甲一"), CollectionKind::Playlist, QStringLiteral("列表A"), QStringLiteral("PLA")),
                libEntry(QStringLiteral("b1"), QStringLiteral("乙一"), CollectionKind::Playlist, QStringLiteral("列表B"), QStringLiteral("PLB"))});
    model.setCategory(EntryListModel::Category::Playlist);
    model.setCollectionScope(playlistScope(QStringLiteral("列表A"), QStringLiteral("PLA")));
    QCOMPARE(model.rowCount(), 1);
    model.setCollectionScope(std::nullopt);
    QCOMPARE(model.rowCount(), 2);
}

void TstCollection::scopeMergesOldTitleOnlyEntries()
{
    EntryListModel model;
    const auto idA = QStringLiteral("PLA");
    model.sync({},
               {libEntry(QStringLiteral("new1"), QStringLiteral("新一"), CollectionKind::Playlist, QStringLiteral("混合"), idA),
                libEntry(QStringLiteral("old1"), QStringLiteral("旧一"), CollectionKind::Playlist, QStringLiteral("混合"))});
    model.setCategory(EntryListModel::Category::Playlist);
    model.setCollectionScope(playlistScope(QStringLiteral("混合"), idA));
    // ID 组收同标题的无 ID 老条目：新老合并为一行详情。
    QCOMPARE(model.rowCount(), 2);
}

QTEST_APPLESS_MAIN(TstCollection)
#include "tst_collection.moc"