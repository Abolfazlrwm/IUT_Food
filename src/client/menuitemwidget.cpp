#include "menuitemwidget.h"
#include "ui_menuitemwidget.h"

#include "shoppingcart.h"
#include "uiformat.h"

#include <QPainter>
#include <QPushButton>
#include <QStyleOption>

MenuItemWidget::MenuItemWidget(const QJsonObject &foodData, QWidget *parent)
    : QWidget(parent), ui(new Ui::MenuItemWidget), m_foodData(foodData)
{
    ui->setupUi(this);
    setAttribute(Qt::WA_StyledBackground);
    setAttribute(Qt::WA_Hover);

    ui->nameLabel->setText(foodData.value(QLatin1String("name")).toString());
    const QString description = foodData.value(QLatin1String("description")).toString();
    ui->descLabel->setText(description);
    ui->descLabel->setVisible(!description.isEmpty());
    ui->priceLabel->setText(UiFormat::price(foodData.value(QLatin1String("price")).toDouble()));

    // v2.14: cross-restaurant search results carry the kitchen's name.
    setShowRestaurant(true);

    for (QPushButton *button : {ui->minusButton, ui->plusButton, ui->addButton})
        button->setCursor(Qt::PointingHandCursor);
    ui->minusButton->setToolTip(QStringLiteral("کم کردن تعداد"));
    ui->plusButton->setToolTip(QStringLiteral("زیاد کردن تعداد"));
    connect(ui->minusButton, &QPushButton::clicked, this,
            [this]() { setQuantity(m_quantity - 1); });
    connect(ui->plusButton, &QPushButton::clicked, this, [this]() { setQuantity(m_quantity + 1); });
    connect(ui->addButton, &QPushButton::clicked, this, [this]() {
        emit addToCartRequested(m_foodData, m_quantity);
        setQuantity(1); // ready for the next portion
    });
    setQuantity(1);
}

MenuItemWidget::~MenuItemWidget()
{
    delete ui;
}

void MenuItemWidget::setShowRestaurant(bool show)
{
    const QString restaurantName = m_foodData.value(QLatin1String("restaurant_name")).toString();
    const bool visible = show && !restaurantName.isEmpty();
    if (visible)
        ui->restaurantLabel->setText(QStringLiteral("از رستوران %1").arg(restaurantName));
    ui->restaurantLabel->setVisible(visible);
}

void MenuItemWidget::setQuantity(int quantity)
{
    m_quantity = qBound(1, quantity, ShoppingCart::MaxPerLine);
    ui->qtyLabel->setText(UiFormat::persianNumber(m_quantity));
    ui->minusButton->setEnabled(m_quantity > 1);
    ui->plusButton->setEnabled(m_quantity < ShoppingCart::MaxPerLine);
}

void MenuItemWidget::paintEvent(QPaintEvent *event)
{
    // A plain QWidget subclass ignores stylesheet backgrounds unless it
    // paints the PE_Widget primitive itself (the card border/radius).
    Q_UNUSED(event);
    QStyleOption option;
    option.initFrom(this);
    QPainter painter(this);
    style()->drawPrimitive(QStyle::PE_Widget, &option, &painter, this);
}
