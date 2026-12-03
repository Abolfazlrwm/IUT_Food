#ifndef RESTAURANTLISTDIALOG_H
#define RESTAURANTLISTDIALOG_H

#include <QDialog>
#include <QJsonArray>
#include <QJsonObject>

class DataBaseHandler;
class RestaurantModel;
class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;

namespace Ui {
class RestaurantListDialog;
}

//! Search results window.  Shows the restaurants registered on this
//! machine and merges in any restaurant served by the TCP server.
//! The "favorites only" toggle filters the list down to bookmarked ones.
//! Since v2.14 the launcher's query also searches dishes: below the
//! restaurant list the dialog renders every matching meal from every
//! approved kitchen on the server (local rows first, then the
//! authoritative wire answer), each row ready to join the cart.
class RestaurantListDialog : public QDialog
{
    Q_OBJECT
public:
    explicit RestaurantListDialog(const QString &name, const QString &type, const QString &location,
                                  DataBaseHandler *dbHandler, int userId = -1,
                                  QWidget *parent = nullptr);
    ~RestaurantListDialog() override;

signals:
    void itemAddedToCart(const QJsonObject &foodData, int quantity);

private slots:
    void onRestaurantsReceived(const QJsonArray &restaurantsData);
    void onRestaurantItemClicked(const QModelIndex &index);
    //! v2.14: the authoritative answer to `search_foods` replaces the
    //! locally-searched rows, keeping any local-only dish the server
    //! does not know about (the merge rule the restaurant list uses).
    void onFoodsReceived(const QJsonObject &message);

private:
    void populateModelFromDb();
    void populateFoodListFromDb();
    void renderFoodList(const QJsonArray &rows);
    void appendFoodRow(const QJsonObject &foodData);
    //! Same forgiving narrowing as the restaurant list and the menu
    //! dialog: strip the ZWNJ/RLM marks, ignore case, "contains".
    void applyDishFilter();
    //! v2.16: a voice transcript re-enters the typed-query pipeline.
    void rerunSearchWith(const QString &query);

    Ui::RestaurantListDialog *ui;
    DataBaseHandler *m_dbHandler;
    RestaurantModel *m_model;
    QString m_nameFilter;
    QString m_typeFilter;
    QString m_locationFilter;
    int m_userId;
    QCheckBox *m_favOnlyCheck = nullptr;
    QLineEdit *m_searchEdit = nullptr; //!< v2.10: instant in-list search
    QLabel *m_foodHeader = nullptr;    //!< v2.14: dish results section header
    QListWidget *m_foodList = nullptr; //!< v2.14: dish results rows
    QJsonArray m_localFoods;           //!< v2.14: local matches, kept across server refreshes
};

#endif // RESTAURANTLISTDIALOG_H
