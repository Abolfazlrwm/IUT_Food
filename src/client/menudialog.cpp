#include "menudialog.h"
#include "ui_menudialog.h"

#include "databasehandler.h"
#include "mealplandialog.h"
#include "menuitemwidget.h"
#include "networkmanager.h"
#include "shoppingcart.h"
#include "thememanager.h"
#include "uiformat.h"
#include "uiicons.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QSet>
#include <QVBoxLayout>

namespace {

//! Round monogram avatar in the restaurant's accent colour.
QPixmap monogramPixmap(const QString &name, int size, const QFont &baseFont)
{
    const qreal dpr = 2.0;
    QPixmap pixmap(int(size * dpr), int(size * dpr));
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(UiFormat::accentFor(name));
    painter.drawEllipse(QRectF(0, 0, size, size));
    QFont font = baseFont;
    font.setPixelSize(size / 2);
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.drawText(QRectF(0, 0, size, size), Qt::AlignCenter, UiFormat::monogram(name));
    return pixmap;
}

QString searchable(QString text)
{
    text.remove(QChar(0x200C)); // ZWNJ
    text.remove(QChar(0x200F)); // RLM
    return text.trimmed();
}

} // namespace

MenuDialog::MenuDialog(int restaurantId, const QString &restaurantName, DataBaseHandler *dbHandler,
                       int userId, QWidget *parent)
    : QDialog(parent), ui(new Ui::MenuDialog), m_dbHandler(dbHandler), m_restaurantId(restaurantId),
      m_userId(userId), m_restaurantName(restaurantName)
{
    ui->setupUi(this);
    setWindowTitle(QStringLiteral("منوی %1").arg(restaurantName));
    resize(720, 660);

    // The designer label is replaced by the richer header card.
    ui->restaurantNameLabel->hide();
    ui->verticalLayout->insertWidget(0, buildHeader(restaurantName));

    if (auto *closeButton = ui->buttonBox->button(QDialogButtonBox::Close)) {
        closeButton->setText(QStringLiteral("بستن"));
        UiIcons::setStyleClass(closeButton, QStringLiteral("ghost"));
    }
    connect(ui->buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(ui->buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);

    // v2.10: instant search over the dishes.  Rows keep their name in
    // Qt::UserRole so the filter never has to reach into the widgets.
    m_searchEdit = new QLineEdit(this);
    m_searchEdit->setPlaceholderText(QStringLiteral("جستجوی غذا در این منو…"));
    m_searchEdit->setClearButtonEnabled(true);
    ui->verticalLayout->insertWidget(ui->verticalLayout->indexOf(ui->menuListWidget), m_searchEdit);
    connect(m_searchEdit, &QLineEdit::textChanged, this, &MenuDialog::applyMenuFilter);

    m_emptyLabel = new QLabel(this);
    m_emptyLabel->setProperty("uiClass", QStringLiteral("emptyState"));
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->setWordWrap(true);
    m_emptyLabel->hide();
    ui->verticalLayout->insertWidget(ui->verticalLayout->indexOf(ui->menuListWidget) + 1,
                                     m_emptyLabel);

    // Sticky cart bar just above the close button.
    ui->verticalLayout->insertWidget(ui->verticalLayout->indexOf(ui->buttonBox), buildCartBar());
    connect(ShoppingCart::getInstance(), &ShoppingCart::cartUpdated, this,
            &MenuDialog::refreshCartBar);
    refreshCartBar();

    populateMenuItems();

    // v2.18: ask the server for the authoritative menu as well.
    NetworkManager &net = NetworkManager::instance();
    connect(&net, &NetworkManager::jsonReceived, this, &MenuDialog::onServerJson);
    if (net.isConnected() && m_restaurantId > 0) {
        net.sendJson(QJsonObject{
            {QStringLiteral("command"), QStringLiteral("get_menu_items_for_restaurant")},
            {QStringLiteral("restaurant_id"), m_restaurantId}});
    }
}

MenuDialog::~MenuDialog()
{
    delete ui;
}

QWidget *MenuDialog::buildHeader(const QString &restaurantName)
{
    auto *card = new QFrame(this);
    card->setProperty("uiClass", QStringLiteral("card"));
    auto *row = new QHBoxLayout(card);
    row->setContentsMargins(18, 16, 18, 16);
    row->setSpacing(14);

    auto *avatar = new QLabel(card);
    avatar->setPixmap(monogramPixmap(restaurantName, 58, font()));
    avatar->setFixedSize(58, 58);
    row->addWidget(avatar);

    auto *textColumn = new QVBoxLayout;
    textColumn->setSpacing(4);
    auto *name = new QLabel(restaurantName, card);
    name->setObjectName(QStringLiteral("pageHeaderTitle"));
    textColumn->addWidget(name);

    QStringList meta;
    if (m_dbHandler && m_restaurantId > 0) {
        QSqlQuery details = m_dbHandler->readRestaurantDetails(m_restaurantId);
        if (details.next()) {
            const QString type = details.value(1).toString();
            const QString location = details.value(2).toString();
            const QString price = UiFormat::priceRangeLabel(details.value(3).toInt());
            if (!type.isEmpty())
                meta << type;
            if (!location.isEmpty())
                meta << UiFormat::persianDigits(location);
            if (!price.isEmpty())
                meta << price;
        }
        const auto rating = m_dbHandler->restaurantRatings().value(m_restaurantId);
        if (rating.second > 0)
            meta << QStringLiteral("امتیاز %1 از ۵ (%2 نظر)")
                        .arg(UiFormat::rating(rating.first),
                             UiFormat::persianNumber(rating.second));
    }
    auto *metaLabel = new QLabel(meta.join(QStringLiteral("  •  ")), card);
    metaLabel->setObjectName(QStringLiteral("mutedLabel"));
    textColumn->addWidget(metaLabel);
    row->addLayout(textColumn, 1);

    // v2.12: the weekly plan, read-only - which dishes the kitchen
    // serves on which day, and the reference for scheduled reservations.
    auto *mealPlanButton = new QPushButton(QStringLiteral("برنامه هفتگی"), card);
    mealPlanButton->setProperty("uiClass", QStringLiteral("ghost"));
    mealPlanButton->setCursor(Qt::PointingHandCursor);
    mealPlanButton->setToolTip(QStringLiteral(
        "بررسی کنید هر روز هفته چه غذاهایی می‌پزد"));
    connect(mealPlanButton, &QPushButton::clicked, this, [this]() {
        MealPlanDialog *plan = MealPlanDialog::viewer(m_restaurantId, m_restaurantName, this);
        plan->setAttribute(Qt::WA_DeleteOnClose);
        plan->show();
    });
    row->addWidget(mealPlanButton);

    // Favorite (bookmark) toggle - only meaningful for a signed-in customer.
    if (m_userId > 0) {
        m_favoriteButton = new QPushButton(card);
        m_favoriteButton->setProperty("uiClass", QStringLiteral("secondary"));
        m_favoriteButton->setCursor(Qt::PointingHandCursor);
        connect(m_favoriteButton, &QPushButton::clicked, this, &MenuDialog::toggleFavorite);
        row->addWidget(m_favoriteButton);
        refreshFavoriteButton();
    }
    return card;
}

QWidget *MenuDialog::buildCartBar()
{
    auto *bar = new QFrame(this);
    bar->setProperty("uiClass", QStringLiteral("card"));
    auto *row = new QHBoxLayout(bar);
    row->setContentsMargins(16, 10, 16, 10);
    row->setSpacing(12);
    m_cartSummary = new QLabel(bar);
    m_cartSummary->setObjectName(QStringLiteral("cardTitle"));
    row->addWidget(m_cartSummary, 1);
    auto *checkout = new QPushButton(QStringLiteral("ادامه خرید و پرداخت"), bar);
    checkout->setCursor(Qt::PointingHandCursor);
    connect(checkout, &QPushButton::clicked, this, [this]() {
        emit checkoutRequested();
        accept();
    });
    row->addWidget(checkout);
    m_cartBar = bar;
    return bar;
}

void MenuDialog::refreshCartBar()
{
    const ShoppingCart *cart = ShoppingCart::getInstance();
    // Only this kitchen's basket is relevant on its store page.
    const bool relevant = !cart->isEmpty() && cart->restaurantId() == m_restaurantId;
    m_cartBar->setVisible(relevant);
    if (relevant)
        m_cartSummary->setText(QStringLiteral("سبد شما: %1 مورد  •  %2")
                                   .arg(UiFormat::persianNumber(cart->itemCount()),
                                        UiFormat::price(cart->getTotalPrice())));
}

void MenuDialog::refreshFavoriteButton()
{
    if (!m_dbHandler || !m_favoriteButton)
        return;
    const bool fav = m_dbHandler->isFavorite(m_userId, m_restaurantId);
    m_favoriteButton->setText(
        fav ? QStringLiteral("در علاقه‌مندی‌ها")
            : QStringLiteral("افزودن به علاقه‌مندی‌ها"));
    m_favoriteButton->setIcon(
        UiIcons::heart(fav, fav ? QColor(0xd6, 0x45, 0x3d) : ThemeManager::color("primaryText")));
    m_favoriteButton->setToolTip(
        fav ? QStringLiteral("برای حذف از علاقه‌مندی‌ها کلیک کنید")
            : QString());
}

void MenuDialog::toggleFavorite()
{
    if (!m_dbHandler)
        return;
    const bool fav = m_dbHandler->isFavorite(m_userId, m_restaurantId);
    m_dbHandler->setFavorite(m_userId, m_restaurantId, !fav);
    refreshFavoriteButton();
}

void MenuDialog::populateMenuItems()
{
    m_localDishes = QJsonArray();
    if (m_dbHandler && m_restaurantId > 0) {
        // The `foods` table is the single authoritative local menu source.
        const QVector<FoodItem> menu = m_dbHandler->getMenuForRestaurant(m_restaurantId);
        for (const FoodItem &food : menu) {
            m_localDishes.append(QJsonObject{{QStringLiteral("id"), food.id},
                                             {QStringLiteral("name"), food.name},
                                             {QStringLiteral("description"), food.description},
                                             {QStringLiteral("price"), food.price}});
        }
    }
    renderDishes(m_localDishes);
}

void MenuDialog::onServerJson(const QJsonObject &message)
{
    if (message.value(QLatin1String("command")).toString() !=
            QLatin1String("get_menu_items_for_restaurant") ||
        !message.value(QLatin1String("success")).toBool())
        return;
    const QJsonArray serverDishes = message.value(QLatin1String("data")).toArray();
    if (serverDishes.isEmpty())
        return; // keep whatever the local database knows

    // Server rows are authoritative; local-only dishes survive (the same
    // merge rule the restaurant list and dish search use).
    QSet<int> seen;
    QJsonArray merged;
    for (const QJsonValue &value : serverDishes) {
        seen.insert(value.toObject().value(QLatin1String("id")).toInt());
        merged.append(value);
    }
    for (const QJsonValue &value : std::as_const(m_localDishes))
        if (!seen.contains(value.toObject().value(QLatin1String("id")).toInt()))
            merged.append(value);
    renderDishes(merged);
}

void MenuDialog::renderDishes(const QJsonArray &dishes)
{
    ui->menuListWidget->clear();
    for (const QJsonValue &value : dishes) {
        QJsonObject foodData = value.toObject();
        foodData[QLatin1String("restaurant_id")] = m_restaurantId;
        // lets the cart name the kitchen ("سبد شما غذاهای «…» را دارد")
        foodData[QLatin1String("restaurant_name")] = m_restaurantName;

        auto *item = new QListWidgetItem(ui->menuListWidget);
        auto *widget = new MenuItemWidget(foodData, ui->menuListWidget);
        widget->setShowRestaurant(false);
        connect(widget, &MenuItemWidget::addToCartRequested, this, &MenuDialog::itemAddedToCart);

        item->setSizeHint(widget->sizeHint());
        item->setData(Qt::UserRole, foodData.value(QLatin1String("name")).toString() +
                                        QLatin1Char(' ') +
                                        foodData.value(QLatin1String("description")).toString());
        ui->menuListWidget->setItemWidget(item, widget);
    }
    applyMenuFilter();
}

void MenuDialog::applyMenuFilter()
{
    // Same forgiving matching as the restaurant list: strip the ZWNJ
    // and the RTL mark, ignore case, "contains" (name or description).
    const QString needle = searchable(m_searchEdit ? m_searchEdit->text() : QString());
    int visible = 0;
    for (int row = 0; row < ui->menuListWidget->count(); ++row) {
        const QString haystack =
            searchable(ui->menuListWidget->item(row)->data(Qt::UserRole).toString());
        const bool show = needle.isEmpty() || haystack.contains(needle, Qt::CaseInsensitive);
        ui->menuListWidget->item(row)->setHidden(!show);
        visible += show ? 1 : 0;
    }
    const bool empty = visible == 0;
    m_emptyLabel->setVisible(empty);
    ui->menuListWidget->setVisible(!empty);
    if (empty)
        m_emptyLabel->setText(ui->menuListWidget->count() == 0
                                  ? QStringLiteral("این رستوران هنوز غذایی در منو ندارد.")
                                  : QStringLiteral("غذایی با «%1» در این منو نیست.").arg(needle));
}
