#ifndef RESTAURANTMODEL_H
#define RESTAURANTMODEL_H

#include <QAbstractListModel>
#include "datatypes.h"

#include <QSqlQuery>

//! List model over RestaurantData rows for the search-results view.
//! Since v2.10 it carries a live client-side name filter (the instant
//! search box in the restaurant list) so narrowing "دونِ کباب" to
//! "کباب" never needs another round-trip to the database.
class RestaurantModel : public QAbstractListModel
{
    Q_OBJECT
public:
    explicit RestaurantModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;

    void populateData(QSqlQuery &query);
    void appendUnique(QSqlQuery &query); //!< adds rows not already present
    RestaurantData getRestaurant(int row) const;

    //! Keeps only the restaurants whose name contains \p text (case
    //! and ZWNJ-insensitive; empty text shows everything).
    void setNameFilter(const QString &text);

private:
    void refilter();

    QList<RestaurantData> m_restaurants; //!< everything the sources sent
    QList<RestaurantData> m_visible;     //!< the subset matching the filter
    QString m_filter;
};

#endif // RESTAURANTMODEL_H
