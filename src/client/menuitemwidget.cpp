#include "menuitemwidget.h"
#include "ui_menuitemwidget.h"

#include <QPushButton>

MenuItemWidget::MenuItemWidget(const QJsonObject &foodData, QWidget *parent)
    : QWidget(parent), ui(new Ui::MenuItemWidget), m_foodData(foodData)
{
    ui->setupUi(this);

    ui->nameLabel->setText(foodData.value(QLatin1String("name")).toString());
    ui->descLabel->setText(foodData.value(QLatin1String("description")).toString());
    ui->descLabel->setStyleSheet(QStringLiteral("color: #777; font-size: 11px;"));
    ui->priceLabel->setText(
        QStringLiteral("%1 تومان").arg(foodData.value(QLatin1String("price")).toDouble()));
    ui->priceLabel->setStyleSheet(QStringLiteral("color: #0078d7; font-weight: bold;"));

    // v2.14: cross-restaurant search results carry the kitchen's name.
    // The in-menu rows (MenuDialog) never set restaurant_name, so the
    // label stays hidden there and the row keeps its old shape.
    const QString restaurantName = foodData.value(QLatin1String("restaurant_name")).toString();
    if (!restaurantName.isEmpty()) {
        ui->restaurantLabel->setText(QStringLiteral("از رستوران %1").arg(restaurantName));
        ui->restaurantLabel->setStyleSheet(QStringLiteral("color: #0078d7; font-size: 11px;"));
        ui->restaurantLabel->setVisible(true);
    }

    connect(ui->addButton, &QPushButton::clicked, this,
            [this]() { emit addToCartRequested(m_foodData, ui->quantitySpinBox->value()); });
}

MenuItemWidget::~MenuItemWidget()
{
    delete ui;
}
