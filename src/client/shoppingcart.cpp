#include "shoppingcart.h"

#include <QDebug>

ShoppingCart *ShoppingCart::instance = nullptr;

ShoppingCart *ShoppingCart::getInstance()
{
    if (!instance)
        instance = new ShoppingCart();
    return instance;
}

ShoppingCart::ShoppingCart(QObject *parent) : QObject(parent)
{
}

void ShoppingCart::addItem(const QJsonObject &foodData, int quantity)
{
    if (quantity <= 0)
        return;
    const int foodId = foodData.value(QLatin1String("id")).toInt();
    if (m_items.contains(foodId)) {
        // Cap a line like the menu spin box does, so repeated clicks can
        // never build an absurd order.
        m_items[foodId].quantity = qMin(m_items[foodId].quantity + quantity, MaxPerLine);
        // a search-result row may know the kitchen name the menu row lacked
        if (!foodData.value(QLatin1String("restaurant_name")).toString().isEmpty())
            m_items[foodId].foodData[QLatin1String("restaurant_name")] =
                foodData.value(QLatin1String("restaurant_name"));
    } else {
        CartItem newItem;
        newItem.foodData = foodData;
        newItem.quantity = qMin(quantity, MaxPerLine);
        m_items.insert(foodId, newItem);
    }
    emit cartUpdated();
}

const QMap<int, CartItem> &ShoppingCart::getItems() const
{
    return m_items;
}

double ShoppingCart::getTotalPrice() const
{
    double total = 0;
    for (const CartItem &item : m_items)
        total += item.foodData.value(QLatin1String("price")).toDouble() * item.quantity;
    return total;
}

void ShoppingCart::setQuantity(int foodId, int quantity)
{
    if (!m_items.contains(foodId))
        return;
    if (quantity <= 0)
        m_items.remove(foodId);
    else
        m_items[foodId].quantity = qMin(quantity, MaxPerLine);
    emit cartUpdated();
}

void ShoppingCart::removeItem(int foodId)
{
    if (m_items.remove(foodId) > 0)
        emit cartUpdated();
}

int ShoppingCart::itemCount() const
{
    int count = 0;
    for (const CartItem &item : m_items)
        count += item.quantity;
    return count;
}

int ShoppingCart::restaurantId() const
{
    if (m_items.isEmpty())
        return -1;
    return m_items.first().foodData.value(QLatin1String("restaurant_id")).toInt();
}

QString ShoppingCart::restaurantName() const
{
    for (const CartItem &item : m_items) {
        const QString name = item.foodData.value(QLatin1String("restaurant_name")).toString();
        if (!name.isEmpty())
            return name;
    }
    return QString();
}

void ShoppingCart::clearCart()
{
    m_items.clear();
    emit cartUpdated();
}
