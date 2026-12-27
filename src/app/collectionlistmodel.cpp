#include "collectionlistmodel.h"

#include <QUrl>

namespace octograb {

CollectionListModel::CollectionListModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int CollectionListModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid())
        return 0;
    return m_visible.size();
}

QVariant CollectionListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_visible.size())
        return {};
    const CollectionAggregate &aggregate = m_aggregates.at(m_visible.at(index.row()));
    switch (role) {
    case TitleRole:
        return aggregate.scope.title;
    case CountRole:
        return aggregate.count;
    case CoverSourceRole:
        // 本地优先、远端兜底、再无则空（界面停骨架）——照 EntryListModel.thumbnailUrl 先例。
        if (!aggregate.coverLocalPath.isEmpty())
            return QUrl::fromLocalFile(aggregate.coverLocalPath);
        if (aggregate.coverRemoteUrl.isValid())
            return aggregate.coverRemoteUrl;
        return QUrl();
    case GroupKeyRole:
        return collectionScopeKey(aggregate.scope);
    case PlatformRole:
        return aggregate.scope.platform;
    }
    return {};
}

QHash<int, QByteArray> CollectionListModel::roleNames() const
{
    return {
        {TitleRole, "title"},
        {CountRole, "count"},
        {CoverSourceRole, "coverSource"},
        {GroupKeyRole, "groupKey"},
        {PlatformRole, "platform"},
    };
}

void CollectionListModel::sync(const QList<MediaEntry> &libraryEntries, CollectionKind kind)
{
    m_aggregates = aggregateCollections(libraryEntries, kind);
    applyFilter();
}

void CollectionListModel::setSearchText(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (m_searchText == trimmed)
        return;
    m_searchText = trimmed;
    applyFilter();
}

std::optional<CollectionScope> CollectionListModel::scopeAt(int row) const
{
    if (row < 0 || row >= m_visible.size())
        return std::nullopt;
    return m_aggregates.at(m_visible.at(row)).scope;
}

void CollectionListModel::applyFilter()
{
    beginResetModel();
    m_visible.clear();
    m_visible.reserve(m_aggregates.size());
    for (int i = 0; i < m_aggregates.size(); ++i) {
        if (m_searchText.isEmpty()
            || m_aggregates.at(i).scope.title.contains(m_searchText, Qt::CaseInsensitive))
            m_visible.append(i);
    }
    endResetModel();
}

} // namespace octograb