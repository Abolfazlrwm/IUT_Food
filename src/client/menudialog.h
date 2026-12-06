#ifndef MENUDIALOG_H
#define MENUDIALOG_H

#include <QDialog>
#include <QJsonArray>
#include <QJsonObject>

class DataBaseHandler;
class QLabel;
class QLineEdit;
class QPushButton;

namespace Ui {
class MenuDialog;
}

//! Shows the menu of one restaurant; each row is a MenuItemWidget that
//! can push dishes into the shared shopping cart.  The header carries a
//! favorite (bookmark) toggle persisted in the favorites table, and
//! since v2.10 an instant search box that narrows the dishes as you
//! type (handy in the 30-plus-item menus the demo data seeds).
//!
//! v2.18: store-page layout (header card with the kitchen's monogram,
//! cuisine and rating; dish cards; a sticky cart bar at the bottom), and
//! the menu is also fetched from the server - a restaurant served only by
//! the server used to open with an empty menu, because the dialog read
//! nothing but the local database.
class MenuDialog : public QDialog
{
    Q_OBJECT
public:
    explicit MenuDialog(int restaurantId, const QString &restaurantName, DataBaseHandler *dbHandler,
                        int userId = -1, QWidget *parent = nullptr);
    ~MenuDialog() override;

signals:
    void itemAddedToCart(const QJsonObject &foodData, int quantity);
    //! "ادامه خرید" in the cart bar: the dialog closes and the workspace
    //! opens the checkout.
    void checkoutRequested();

private slots:
    void toggleFavorite();
    void onServerJson(const QJsonObject &message);
    void refreshCartBar();

private:
    QWidget *buildHeader(const QString &restaurantName);
    QWidget *buildCartBar();
    void populateMenuItems();
    void renderDishes(const QJsonArray &dishes);
    void refreshFavoriteButton();
    void applyMenuFilter();

    Ui::MenuDialog *ui;
    DataBaseHandler *m_dbHandler;
    int m_restaurantId;
    int m_userId;
    QString m_restaurantName; //!< v2.12: for the weekly-plan viewer title
    QPushButton *m_favoriteButton = nullptr;
    QLineEdit *m_searchEdit = nullptr; //!< v2.10: instant in-menu search
    QLabel *m_emptyLabel = nullptr;
    QWidget *m_cartBar = nullptr;
    QLabel *m_cartSummary = nullptr;
    QJsonArray m_localDishes;
};

#endif // MENUDIALOG_H
