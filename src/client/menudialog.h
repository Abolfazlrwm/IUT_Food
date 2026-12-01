#ifndef MENUDIALOG_H
#define MENUDIALOG_H

#include <QDialog>
#include <QJsonObject>

class DataBaseHandler;
class QLineEdit;

namespace Ui { class MenuDialog; }

//! Shows the menu of one restaurant; each row is a MenuItemWidget that
//! can push dishes into the shared shopping cart.  The header carries a
//! favorite (bookmark) toggle persisted in the favorites table, and
//! since v2.10 an instant search box that narrows the dishes as you
//! type (handy in the 30-plus-item menus the demo data seeds).
class MenuDialog : public QDialog
{
    Q_OBJECT
public:
    explicit MenuDialog(int restaurantId, const QString &restaurantName,
                        DataBaseHandler *dbHandler, int userId = -1,
                        QWidget *parent = nullptr);
    ~MenuDialog() override;

signals:
    void itemAddedToCart(const QJsonObject &foodData, int quantity);

private slots:
    void toggleFavorite();

private:
    void populateMenuItems();
    void refreshFavoriteButton();
    void applyMenuFilter();

    Ui::MenuDialog *ui;
    DataBaseHandler *m_dbHandler;
    int m_restaurantId;
    int m_userId;
    QString m_restaurantName; //!< v2.12: for the weekly-plan viewer title
    class QPushButton *m_favoriteButton = nullptr;
    class QLineEdit *m_searchEdit = nullptr; //!< v2.10: instant in-menu search
};

#endif // MENUDIALOG_H
