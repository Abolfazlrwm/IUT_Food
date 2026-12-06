#include "shoppingcartpopup.h"

#include "shoppingcart.h"
#include "uiformat.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

ShoppingCartPopup::ShoppingCartPopup(QWidget *parent) : QWidget(parent)
{
    setLayoutDirection(Qt::RightToLeft);
    setFixedSize(380, 440);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(14, 12, 14, 12);
    layout->setSpacing(10);

    m_titleLabel = new QLabel(this);
    m_titleLabel->setObjectName(QStringLiteral("cardTitle"));
    m_titleLabel->setWordWrap(true);
    layout->addWidget(m_titleLabel);

    m_scroll = new QScrollArea(this);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_rows = new QWidget(m_scroll);
    m_rowsLayout = new QVBoxLayout(m_rows);
    m_rowsLayout->setContentsMargins(0, 0, 0, 0);
    m_rowsLayout->setSpacing(6);
    m_rowsLayout->addStretch(1);
    m_scroll->setWidget(m_rows);
    layout->addWidget(m_scroll, 1);

    m_emptyLabel = new QLabel(
        QStringLiteral(
            "سبد خرید شما خالی است.\nاز منوی رستوران‌ها غذا اضافه کنید."),
        this);
    m_emptyLabel->setProperty("uiClass", QStringLiteral("emptyState"));
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    layout->addWidget(m_emptyLabel, 1);

    auto *divider = new QFrame(this);
    divider->setProperty("uiClass", QStringLiteral("divider"));
    layout->addWidget(divider);

    auto *totalRow = new QHBoxLayout;
    auto *totalCaption = new QLabel(QStringLiteral("جمع کل"), this);
    totalCaption->setObjectName(QStringLiteral("mutedLabel"));
    m_totalPriceLabel = new QLabel(this);
    m_totalPriceLabel->setProperty("uiClass", QStringLiteral("totalValue"));
    totalRow->addWidget(totalCaption);
    totalRow->addStretch(1);
    totalRow->addWidget(m_totalPriceLabel);
    layout->addLayout(totalRow);

    auto *buttons = new QHBoxLayout;
    m_clearButton = new QPushButton(QStringLiteral("خالی کردن"), this);
    m_clearButton->setProperty("uiClass", QStringLiteral("ghost"));
    m_clearButton->setCursor(Qt::PointingHandCursor);
    m_checkoutButton = new QPushButton(QStringLiteral("ادامه و پرداخت نهایی"), this);
    m_checkoutButton->setCursor(Qt::PointingHandCursor);
    buttons->addWidget(m_checkoutButton, 1);
    buttons->addWidget(m_clearButton);
    layout->addLayout(buttons);

    connect(m_checkoutButton, &QPushButton::clicked, this, &ShoppingCartPopup::checkoutRequested);
    connect(m_clearButton, &QPushButton::clicked, this,
            []() { ShoppingCart::getInstance()->clearCart(); });
    // Rows are rebuilt after the click that changed the cart has fully
    // returned (queued): a row must not delete its own button mid-signal.
    connect(ShoppingCart::getInstance(), &ShoppingCart::cartUpdated, this,
            &ShoppingCartPopup::updateContent, Qt::QueuedConnection);

    updateContent();
}

void ShoppingCartPopup::updateContent()
{
    // drop the old rows (keep the trailing stretch)
    while (m_rowsLayout->count() > 1) {
        QLayoutItem *item = m_rowsLayout->takeAt(0);
        if (item->widget())
            item->widget()->deleteLater();
        delete item;
    }

    ShoppingCart *cart = ShoppingCart::getInstance();
    const auto &items = cart->getItems();
    const bool empty = items.isEmpty();
    m_scroll->setVisible(!empty);
    m_emptyLabel->setVisible(empty);
    m_checkoutButton->setEnabled(!empty);
    m_clearButton->setEnabled(!empty);

    const QString kitchen = cart->restaurantName();
    m_titleLabel->setText(
        empty
            ? QStringLiteral("سبد خرید")
            : (kitchen.isEmpty() ? QStringLiteral("سبد خرید — %1 مورد")
                                       .arg(UiFormat::persianNumber(cart->itemCount()))
                                 : QStringLiteral("سبد خرید از «%1» — %2 مورد")
                                       .arg(kitchen, UiFormat::persianNumber(cart->itemCount()))));

    for (auto it = items.constBegin(); it != items.constEnd(); ++it) {
        const int foodId = it.key();
        const CartItem &cartItem = it.value();
        const double unitPrice = cartItem.foodData.value(QLatin1String("price")).toDouble();

        auto *row = new QFrame(m_rows);
        row->setProperty("uiClass", QStringLiteral("card"));
        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(10, 8, 10, 8);
        rowLayout->setSpacing(8);

        auto *textColumn = new QVBoxLayout;
        textColumn->setSpacing(2);
        auto *name = new QLabel(cartItem.foodData.value(QLatin1String("name")).toString(), row);
        name->setProperty("uiClass", QStringLiteral("dishName"));
        auto *lineTotal = new QLabel(UiFormat::price(unitPrice * cartItem.quantity), row);
        lineTotal->setObjectName(QStringLiteral("mutedLabel"));
        textColumn->addWidget(name);
        textColumn->addWidget(lineTotal);
        rowLayout->addLayout(textColumn, 1);

        auto *plus = new QPushButton(QStringLiteral("+"), row);
        plus->setProperty("uiClass", QStringLiteral("stepper"));
        plus->setCursor(Qt::PointingHandCursor);
        plus->setEnabled(cartItem.quantity < ShoppingCart::MaxPerLine);
        auto *qty = new QLabel(UiFormat::persianNumber(cartItem.quantity), row);
        qty->setProperty("uiClass", QStringLiteral("qtyLabel"));
        qty->setAlignment(Qt::AlignCenter);
        auto *minus =
            new QPushButton(cartItem.quantity > 1 ? QStringLiteral("−") : QStringLiteral("×"), row);
        minus->setProperty("uiClass", QStringLiteral("stepper"));
        minus->setCursor(Qt::PointingHandCursor);
        minus->setToolTip(cartItem.quantity > 1 ? QStringLiteral("کم کردن")
                                                : QStringLiteral("حذف از سبد"));
        const int quantity = cartItem.quantity;
        connect(plus, &QPushButton::clicked, this, [foodId, quantity]() {
            ShoppingCart::getInstance()->setQuantity(foodId, quantity + 1);
        });
        connect(minus, &QPushButton::clicked, this, [foodId, quantity]() {
            ShoppingCart::getInstance()->setQuantity(foodId, quantity - 1);
        });
        rowLayout->addWidget(plus);
        rowLayout->addWidget(qty);
        rowLayout->addWidget(minus);

        m_rowsLayout->insertWidget(m_rowsLayout->count() - 1, row);
    }

    m_totalPriceLabel->setText(UiFormat::price(cart->getTotalPrice()));
}
