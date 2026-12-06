#ifndef MENUITEMWIDGET_H
#define MENUITEMWIDGET_H

#include <QJsonObject>
#include <QWidget>

namespace Ui {
class MenuItemWidget;
}

//! One dish card: name, description, formatted price, a − n + quantity
//! stepper and an "add to cart" button.  Used by the restaurant menu and
//! by the cross-restaurant dish search (where it also names the kitchen).
class MenuItemWidget : public QWidget
{
    Q_OBJECT
public:
    explicit MenuItemWidget(const QJsonObject &foodData, QWidget *parent = nullptr);
    ~MenuItemWidget() override;

    //! The kitchen line is only useful in cross-restaurant results.
    void setShowRestaurant(bool show);

signals:
    void addToCartRequested(const QJsonObject &foodData, int quantity);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void setQuantity(int quantity);

    Ui::MenuItemWidget *ui;
    QJsonObject m_foodData;
    int m_quantity = 1;
};

#endif // MENUITEMWIDGET_H
