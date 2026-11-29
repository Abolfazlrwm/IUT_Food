#include "restaurantmodel.h"

#include <QSqlRecord>

namespace {
QString readString(const QSqlQuery &query, std::initializer_list<const char *> columns)
{
    for (const char *column : columns) {
        const int idx = query.record().indexOf(QString::fromLatin1(column));
        if (idx >= 0)
            return query.value(idx).toString();
    }
    return QString();
}

//! Persian text is typed with or without the half-space (U+200C) and
//! with different Arabic variants; comparing with both stripped keeps
//! the instant search forgiving the way people actually type.
QString searchable(const QString &text)
{
    QString out = text;
    out.remove(QChar(0x200C)); // ZWNJ
    out.remove(QChar(0x200F)); // RLM
    return out;
}
} // namespace

RestaurantModel::RestaurantModel(QObject *parent) : QAbstractListModel(parent) {}

int RestaurantModel::rowCount(const QModelIndex &parent) const
{
    Q_UNUSED(parent);
    return m_visible.count();
}

QVariant RestaurantModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || role != Qt::DisplayRole)
        return QVariant();
    return QVariant::fromValue(m_visible.at(index.row()));
}

void RestaurantModel::populateData(QSqlQuery &query)
{
    beginResetModel();
    m_restaurants.clear();
    while (query.next()) {
        RestaurantData r;
        r.id = query.value(QStringLiteral("id")).toInt();
        r.name = readString(query, {"name"});
        r.type = readString(query, {"type", "restaurant_type"});
        r.location = readString(query, {"location"});
        r.priceRange = query.record().indexOf(QStringLiteral("price_range")) >= 0
                           ? query.value(QStringLiteral("price_range")).toInt() : 0;
        m_restaurants.append(r);
    }
    refilter();
    endResetModel();
}

void RestaurantModel::appendUnique(QSqlQuery &query)
{
    while (query.next()) {
        RestaurantData r;
        r.id = query.value(QStringLiteral("id")).toInt();
        r.name = readString(query, {"name"});
        r.type = readString(query, {"type", "restaurant_type"});
        r.location = readString(query, {"location"});

        const bool alreadyShown = std::any_of(m_restaurants.cbegin(), m_restaurants.cend(),
                                              [&r](const RestaurantData &existing) {
                                                  return existing.name == r.name &&
                                                         existing.location == r.location;
                                              });
        if (alreadyShown)
            continue;

        beginResetModel();
        m_restaurants.append(r);
        refilter();
        endResetModel();
    }
}

RestaurantData RestaurantModel::getRestaurant(int row) const
{
    if (row >= 0 && row < m_visible.count())
        return m_visible.at(row);
    return RestaurantData{};
}

void RestaurantModel::setNameFilter(const QString &text)
{
    if (m_filter == text)
        return;
    beginResetModel();
    m_filter = text;
    refilter();
    endResetModel();
}

void RestaurantModel::refilter()
{
    m_visible.clear();
    const QString needle = searchable(m_filter.trimmed());
    for (const RestaurantData &restaurant : m_restaurants) {
        if (needle.isEmpty() || searchable(restaurant.name).contains(needle, Qt::CaseInsensitive))
            m_visible.append(restaurant);
    }
}
