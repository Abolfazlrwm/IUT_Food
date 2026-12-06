#ifndef SHOPPINGCART_H
#define SHOPPINGCART_H

#include <QObject>
#include <QMap>
#include <QJsonObject>
#include "datatypes.h"

//! Application-wide shopping cart keyed by food id.
class ShoppingCart : public QObject
{
    Q_OBJECT
public:
    static ShoppingCart *getInstance();

    void addItem(const QJsonObject &foodData, int quantity);
    //! v2.18: change a line's quantity in place; 0 (or less) removes it.
    void setQuantity(int foodId, int quantity);
    void removeItem(int foodId);
    const QMap<int, CartItem> &getItems() const;
    double getTotalPrice() const;
    //! Total number of portions (the badge on the cart button).
    int itemCount() const;
    bool isEmpty() const { return m_items.isEmpty(); }
    //! Restaurant every line belongs to (-1 when empty).  An order is
    //! always placed with exactly one kitchen.
    int restaurantId() const;
    QString restaurantName() const;
    void clearCart();

    static constexpr int MaxPerLine = 50;

signals:
    void cartUpdated();

private:
    explicit ShoppingCart(QObject *parent = nullptr);
    static ShoppingCart *instance;
    QMap<int, CartItem> m_items;
};

#endif // SHOPPINGCART_H
