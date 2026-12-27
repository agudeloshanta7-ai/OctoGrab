#pragma once

#include <optional>

#include <QAbstractListModel>
#include <QHash>
#include <QList>
#include <QString>
#include <QVariant>

#include <core/collectionaggregate.h>
#include <core/mediaentry.h>

namespace octograb {

// 「播放列表」「频道」两个分类 tab 的合集实体行模型（v0.6 票 06）。一个实例只住一种
// 合集种类：sync 收库条目（最近入库在前），按分组合键聚合成实体行——封面、标题、库条目
// 计数。进行中任务不在库条目里，自然不计入（票面：仍在「全部」与下载队列可见）。
//
// 搜索按合集标题过滤（大小写不算），跨过滤行身份认组键。详情视图复用 EntryListModel
// 的合集 scope 过滤，scopeAt 把可见行号翻成那个 scope。
//
// 只依赖 QtCore（QML_ELEMENT 在 AppSession）：无 GUI 的测试直接编 .cpp 跑。
class CollectionListModel : public QAbstractListModel
{
    Q_OBJECT
public:
    enum Role {
        TitleRole = Qt::UserRole + 1,
        CountRole,
        // 本地优先、远端兜底、再无则空 QUrl（界面停骨架）——照 EntryListModel.thumbnailUrl 先例。
        CoverSourceRole,
        GroupKeyRole,
        PlatformRole,
    };

    explicit CollectionListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    // 收库条目聚合成实体行。kind 决定只收哪种合集；搜索词跨 sync 保留。
    void sync(const QList<MediaEntry> &libraryEntries, CollectionKind kind);
    void setSearchText(const QString &text);

    // 可见行号 → 合集身份（详情过滤谓词）。行号越界返回 nullopt。
    std::optional<CollectionScope> scopeAt(int row) const;

private:
    void applyFilter();

    QList<CollectionAggregate> m_aggregates;
    // 暴露给界面的行，值是 m_aggregates 的下标（搜索过滤后）。
    QList<int> m_visible;
    QString m_searchText;
};

} // namespace octograb