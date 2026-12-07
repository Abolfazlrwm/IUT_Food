#include "client.h"
#include "ui_client.h"

#include "databasehandler.h"
#include "changepassworddialog.h"
#include "checkoutdialog.h"
#include "mealplan.h"
#include "menudialog.h"
#include "networkmanager.h"
#include "notificationsound.h"
#include "orderstatus.h"
#include "ordertrackerdialog.h"
#include "profilepanel.h"
#include "reservation.h"
#include "restaurantcard.h"
#include "restaurantlistdialog.h"
#include "shoppingcart.h"
#include "shoppingcartpopup.h"
#include "thememanager.h"
#include "toast.h"
#include "uiformat.h"
#include "uiicons.h"
#include "version.h"

#ifdef IUT_HAVE_VOICE_SEARCH
#include "voicesearchdialog.h"
#include "voicesearchengine.h"
#endif

#include <QAction>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDebug>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QShortcut>
#include <QStatusBar>
#include <QStyle>
#include <QToolButton>
#include <QUuid>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <algorithm>

namespace {

constexpr int kGridGap = 18;

QString normalizedForSearch(QString text)
{
    text.remove(QChar(0x200C)); // ZWNJ
    text.remove(QChar(0x200F)); // RLM
    return text.trimmed();
}

} // namespace

Client::Client(int userId, const QString &username, DataBaseHandler *dbHandler, QWidget *parent)
    : QMainWindow(parent), ui(new Ui::Client), m_dbHandler(dbHandler), m_userId(userId),
      m_username(username)
{
    ui->setupUi(this);
    resize(1180, 780);
    // v2.8: the release in the title bar, so a screenshot always tells
    // which build produced it.
    setWindowTitle(
        QStringLiteral("IUT-Food %1 — سفارش آنلاین").arg(QString::fromLatin1(IUT_FOOD_VERSION)));

    buildHome();
    createCartMenu();
    setupShortcuts();

    // Live connection feedback in the status bar.
    NetworkManager &net = NetworkManager::instance();
    // LoginDialog already established the configured host/TLS connection.
    // Do not overwrite those settings with localhost defaults here.
    connect(&net, &NetworkManager::connected, this, &Client::onNetworkStatusChanged);
    connect(&net, &NetworkManager::disconnected, this, &Client::onNetworkStatusChanged);
    connect(&net, &NetworkManager::connectionError, this, [this](const QString &message) {
        statusBar()->showMessage(QStringLiteral("اتصال به سرور برقرار نشد: %1").arg(message), 4000);
    });

    // v2.8: permanent status widgets - the link state and the server
    // release stay pinned on the right side of the status bar instead of
    // flashing away in a transient message right when you start wondering.
    m_connLabel = new QLabel(this);
    m_connLabel->setObjectName(QStringLiteral("connectionStatusLabel"));
    m_serverLabel = new QLabel(this);
    m_serverLabel->setObjectName(QStringLiteral("serverVersionLabel"));
    m_serverLabel->setToolTip(QStringLiteral(
        "نسخه‌ای که سرور در پاسخ لاگین اعلام کرده است"));
    statusBar()->addPermanentWidget(m_serverLabel);
    statusBar()->addPermanentWidget(m_connLabel);
    connect(&net, &NetworkManager::serverVersionReceived, this, &Client::onServerVersionReceived);
    connect(&net, &NetworkManager::outdatedClientWarning, this, &Client::onOutdatedClient);
    // v2.10: the server locked this account after repeated failed logins.
    connect(&net, &NetworkManager::accountLocked, this, [this](int retryAfterSeconds) {
        statusBar()->showMessage(QStringLiteral("این حساب پس از چند ورود ناموفق موقتاً قفل شده است؛ "
                                                "حدود %1 دقیقه دیگر دوباره تلاش کنید.")
                                     .arg(qMax(1, (retryAfterSeconds + 59) / 60)),
                                 10'000);
    });
    const QString announced = net.serverVersion();
    if (!announced.isEmpty()) // re-login into a kept window: restore the pin
        onServerVersionReceived(announced);

    // Push notifications from the server (restaurant confirms/ships an order).
    connect(&net, &NetworkManager::orderStatusUpdated, this, &Client::onOrderStatusUpdated);
    connect(&net, &NetworkManager::chatMessageReceived, this, &Client::onNewChatMessage);
    connect(&net, &NetworkManager::jsonReceived, this, &Client::onServerJsonReceived);

    // The server's restaurant list refreshes the local cache and the grid.
    connect(&net, &NetworkManager::restaurantsReceived, this, [this](const QJsonArray &data) {
        // Only an unfiltered answer may replace the whole cache; the results
        // window asks with filters and handles its own answers.
        if (data.isEmpty() && !m_restaurants.isEmpty())
            return;
        m_dbHandler->clearRestaurantsTable();
        for (const QJsonValue &value : data)
            m_dbHandler->addRestaurant(value.toObject());
        reloadRestaurants();
    });

    // v2.15: the chimes behind those pushes live in NotificationSound;
    // this menu is the single switch that mutes them, remembered by
    // QSettings for the next launch like the connection settings.
    auto *settingsMenu = menuBar()->addMenu(QStringLiteral("تنظیمات"));
    QAction *soundAction = settingsMenu->addAction(QStringLiteral("صدای اعلان‌ها"));
    soundAction->setCheckable(true);
    soundAction->setChecked(NotificationSound::enabled());
    soundAction->setToolTip(QStringLiteral("پخش صدا هنگام رسیدن اعلان وضعیت سفارش یا پیام جدید"));
    connect(soundAction, &QAction::toggled, this,
            [](bool on) { NotificationSound::setEnabled(on); });
    QAction *refreshAction = settingsMenu->addAction(
        QStringLiteral("به‌روزرسانی فهرست رستوران‌ها"));
    refreshAction->setShortcut(QKeySequence::Refresh); // F5
    connect(refreshAction, &QAction::triggered, this, [this]() {
        reloadRestaurants();
        requestRestaurantsFromServer();
    });
    // v2.18: the account's password can finally be changed (server-side
    // when connected, mirrored into the local cache).
    settingsMenu->addSeparator();
    QAction *passwordAction = settingsMenu->addAction(QStringLiteral("تغییر رمز عبور…"));
    connect(passwordAction, &QAction::triggered, this, [this]() {
        ChangePasswordDialog dialog(m_userId, m_username, this);
        dialog.exec();
    });

    connect(ShoppingCart::getInstance(), &ShoppingCart::cartUpdated, this,
            &Client::refreshCartButton);
    refreshCartButton();

    reloadRestaurants();
    onNetworkStatusChanged();
}

Client::~Client()
{
    delete ui;
}

// --------------------------------------------------------------------------
// Home screen
// --------------------------------------------------------------------------

void Client::buildHome()
{
    auto *root = ui->mainLayout;
    root->addWidget(buildAppBar());

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    root->addWidget(scroll, 1);

    auto *page = new QWidget(scroll);
    page->setObjectName(QStringLiteral("homePage"));
    scroll->setWidget(page);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(32, 24, 32, 28);
    layout->setSpacing(18);

    layout->addWidget(buildOfferBanner());

    // ---- cuisine chips + zone + favourites --------------------------------
    auto *filterRow = new QHBoxLayout;
    filterRow->setSpacing(10);
    m_chipLayout = new QHBoxLayout;
    m_chipLayout->setSpacing(8);
    m_chipGroup = new QButtonGroup(this);
    m_chipGroup->setExclusive(true);
    filterRow->addLayout(m_chipLayout);
    filterRow->addStretch(1);

    m_favoritesOnly = new QCheckBox(QStringLiteral("فقط علاقه‌مندی‌ها"), page);
    m_favoritesOnly->setCursor(Qt::PointingHandCursor);
    connect(m_favoritesOnly, &QCheckBox::toggled, this, &Client::applyHomeFilters);
    filterRow->addWidget(m_favoritesOnly);

    m_locationCombo = new QComboBox(page);
    m_locationCombo->setMinimumWidth(140);
    m_locationCombo->setToolTip(QStringLiteral("فیلتر منطقه‌ی دانشگاه"));
    connect(m_locationCombo, &QComboBox::currentIndexChanged, this, &Client::applyHomeFilters);
    filterRow->addWidget(m_locationCombo);
    layout->addLayout(filterRow);

    // ---- section header ---------------------------------------------------
    auto *sectionRow = new QHBoxLayout;
    auto *sectionTitle = new QLabel(QStringLiteral("رستوران‌های دانشگاه"), page);
    sectionTitle->setObjectName(QStringLiteral("sectionTitle"));
    m_resultCount = new QLabel(page);
    m_resultCount->setObjectName(QStringLiteral("mutedLabel"));
    auto *dishSearch = new QPushButton(
        QStringLiteral("جست‌وجوی غذا در همه رستوران‌ها"), page);
    dishSearch->setProperty("uiClass", QStringLiteral("link"));
    dishSearch->setCursor(Qt::PointingHandCursor);
    dishSearch->setToolTip(QStringLiteral(
        "نتایج کامل: رستوران‌ها و غذاهای مطابق جست‌وجو (Enter)"));
    connect(dishSearch, &QPushButton::clicked, this, &Client::showSearchResults);
    sectionRow->addWidget(sectionTitle);
    sectionRow->addSpacing(8);
    sectionRow->addWidget(m_resultCount);
    sectionRow->addStretch(1);
    sectionRow->addWidget(dishSearch);
    layout->addLayout(sectionRow);

    // ---- the grid ---------------------------------------------------------
    m_gridHost = new QWidget(page);
    m_gridHost->installEventFilter(this); // reflow on resize
    m_grid = new QGridLayout(m_gridHost);
    m_grid->setContentsMargins(0, 0, 0, 0);
    m_grid->setHorizontalSpacing(kGridGap);
    m_grid->setVerticalSpacing(kGridGap);
    m_grid->setAlignment(Qt::AlignTop | Qt::AlignRight);
    layout->addWidget(m_gridHost);

    m_emptyState = new QLabel(page);
    m_emptyState->setProperty("uiClass", QStringLiteral("emptyState"));
    m_emptyState->setAlignment(Qt::AlignCenter);
    m_emptyState->setWordWrap(true);
    m_emptyState->hide();
    layout->addWidget(m_emptyState);

    layout->addStretch(1);
}

QWidget *Client::buildAppBar()
{
    auto *bar = new QFrame(this);
    bar->setObjectName(QStringLiteral("appBar"));
    auto *row = new QHBoxLayout(bar);
    row->setContentsMargins(28, 12, 28, 12);
    row->setSpacing(12);

    auto *brand = new QLabel(QStringLiteral("IUT-Food"), bar);
    brand->setObjectName(QStringLiteral("brandLabel"));
    row->addWidget(brand);

    auto *greeting = new QLabel(QStringLiteral("سلام %1").arg(m_username.toHtmlEscaped()), bar);
    greeting->setObjectName(QStringLiteral("mutedLabel"));
    row->addWidget(greeting);
    row->addSpacing(12);

    m_searchEdit = new QLineEdit(bar);
    m_searchEdit->setObjectName(QStringLiteral("appSearch"));
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->setMinimumWidth(260);
#ifdef IUT_HAVE_VOICE_SEARCH
    m_searchEdit->setPlaceholderText(QStringLiteral(
        "جست‌وجوی رستوران یا غذا… (Enter برای نتایج کامل، یا با میکروفون بگویید)"));
#else
    m_searchEdit->setPlaceholderText(QStringLiteral(
        "جست‌وجوی رستوران یا غذا…  (Enter برای نتایج کامل)"));
#endif
    m_searchEdit->setToolTip(QStringLiteral(
        "تایپ کنید تا رستوران‌ها همین‌جا فیلتر شوند؛ Enter غذاها را هم جست‌وجو می‌کند — Ctrl+F"));
    connect(m_searchEdit, &QLineEdit::textChanged, this, &Client::applyHomeFilters);
    connect(m_searchEdit, &QLineEdit::returnPressed, this, &Client::showSearchResults);
    row->addWidget(m_searchEdit, 1);

#ifdef IUT_HAVE_VOICE_SEARCH
    // v2.16: the mic rides on the search field - speak the dish, and
    // the exact same query the keyboard would have run fires.  The icon
    // follows the active theme; the action disappears when no whisper
    // model is installed yet (it reappears after the first-run download).
    QAction *micAction = m_searchEdit->addAction(QIcon(ThemeManager::isDark()
                                                           ? QStringLiteral(":/icons/mic-dark.png")
                                                           : QStringLiteral(":/icons/mic.png")),
                                                 QLineEdit::TrailingPosition);
    micAction->setToolTip(QStringLiteral(
        "جست‌وجوی صوتی: نام غذا را بگویید (مدل، آفلاین روی همین دستگاه)"));
    micAction->setVisible(VoiceSearchEngine::instance().modelInstalled());
    connect(micAction, &QAction::triggered, this, [this, micAction]() {
        VoiceSearchDialog dialog(this);
        dialog.exec();
        micAction->setVisible(VoiceSearchEngine::instance().modelInstalled());
        if (dialog.result() == QDialog::Accepted && !dialog.transcribedText().isEmpty()) {
            m_searchEdit->setText(dialog.transcribedText());
            showSearchResults();
        }
    });
#endif

    auto *ordersButton = new QToolButton(bar);
    ordersButton->setProperty("uiClass", QStringLiteral("appBarButton"));
    ordersButton->setText(QStringLiteral("سفارش‌ها و کیف پول"));
    ordersButton->setIcon(QIcon(QStringLiteral(":/icons/user.png")));
    ordersButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    ordersButton->setCursor(Qt::PointingHandCursor);
    ordersButton->setToolTip(QStringLiteral(
        "پروفایل، کیف پول، تاریخچه سفارش‌ها و گفت‌وگو"));
    connect(ordersButton, &QToolButton::clicked, this, &Client::openProfile);
    row->addWidget(ordersButton);

    m_themeButton = new QToolButton(bar);
    m_themeButton->setProperty("uiClass", QStringLiteral("appBarButton"));
    m_themeButton->setCursor(Qt::PointingHandCursor);
    const auto refreshThemeIcon = [this]() {
        m_themeButton->setIcon(
            UiIcons::themeToggle(ThemeManager::isDark(), ThemeManager::color("textMuted")));
        m_themeButton->setToolTip(ThemeManager::isDark() ? QStringLiteral("تم روشن")
                                                         : QStringLiteral("تم تاریک"));
    };
    m_themeButton->setIconSize(QSize(20, 20));
    refreshThemeIcon();
    connect(m_themeButton, &QToolButton::clicked, this, [this, refreshThemeIcon]() {
        ThemeManager::toggle();
        refreshThemeIcon();
        // painted widgets (cards, stars) pick the new tokens up on repaint
        reloadRestaurants();
    });
    row->addWidget(m_themeButton);

    m_cartButton = new QToolButton(bar);
    m_cartButton->setObjectName(QStringLiteral("cartButton"));
    m_cartButton->setProperty("uiClass", QStringLiteral("appBarButton"));
    m_cartButton->setIcon(QIcon(QStringLiteral(":/icons/shopping-cart-white.png")));
    m_cartButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_cartButton->setCursor(Qt::PointingHandCursor);
    m_cartButton->setPopupMode(QToolButton::InstantPopup);
    m_cartButton->setToolTip(QStringLiteral(
        "سبد خرید — تغییر تعداد و پرداخت از همین‌جا"));
    row->addWidget(m_cartButton);

    return bar;
}

QWidget *Client::buildOfferBanner()
{
    auto *banner = new QFrame(this);
    banner->setObjectName(QStringLiteral("dashboardHeader"));
    banner->setMinimumHeight(170);
    auto *row = new QHBoxLayout(banner);
    row->setContentsMargins(30, 24, 30, 24);
    row->setSpacing(24);

    auto *textColumn = new QVBoxLayout;
    textColumn->setSpacing(8);
    auto *eyebrow = new QLabel(QStringLiteral("امروز چی بخوریم؟"), banner);
    eyebrow->setObjectName(QStringLiteral("heroEyebrow"));
    auto *title = new QLabel(QStringLiteral("غذای خوب، بدون معطلی."), banner);
    title->setObjectName(QStringLiteral("heroTitle"));
    auto *description = new QLabel(
        QStringLiteral(
            "از رستوران‌های دانشگاه سفارش بده، از کیف پول پرداخت کن و "
            "سفارشت را لحظه‌به‌لحظه تا تحویل دنبال کن."),
        banner);
    description->setObjectName(QStringLiteral("heroDescription"));
    description->setWordWrap(true);
    textColumn->addWidget(eyebrow);
    textColumn->addWidget(title);
    textColumn->addWidget(description);
    textColumn->addStretch(1);
    row->addLayout(textColumn, 1);

    // Offer card - the coupon every marketplace greets new users with.
    auto *offer = new QFrame(banner);
    offer->setObjectName(QStringLiteral("heroBadge"));
    offer->setMinimumWidth(230);
    auto *offerLayout = new QVBoxLayout(offer);
    offerLayout->setContentsMargins(18, 16, 18, 16);
    offerLayout->setSpacing(8);
    auto *offerTitle = new QLabel(QStringLiteral("۲۰٪ تخفیف اولین سفارش"), offer);
    offerTitle->setObjectName(QStringLiteral("heroBadgeText"));
    offerTitle->setAlignment(Qt::AlignCenter);
    auto *code = new QLabel(QStringLiteral("WELCOME20"), offer);
    code->setProperty("uiClass", QStringLiteral("couponCode"));
    code->setAlignment(Qt::AlignCenter);
    code->setTextInteractionFlags(Qt::TextSelectableByMouse);
    code->setToolTip(QStringLiteral("این کد را هنگام پرداخت وارد کنید"));
    auto *offerHint = new QLabel(QStringLiteral("کد را هنگام پرداخت وارد کن"), offer);
    offerHint->setObjectName(QStringLiteral("heroDescription"));
    offerHint->setAlignment(Qt::AlignCenter);
    offerLayout->addWidget(offerTitle);
    offerLayout->addWidget(code);
    offerLayout->addWidget(offerHint);
    row->addWidget(offer, 0, Qt::AlignVCenter);

    return banner;
}

void Client::setupShortcuts()
{
    auto *findShortcut = new QShortcut(QKeySequence::Find, this);
    connect(findShortcut, &QShortcut::activated, this, [this] {
        m_searchEdit->setFocus(Qt::ShortcutFocusReason);
        m_searchEdit->selectAll();
    });
}

void Client::reloadRestaurants()
{
    m_restaurants.clear();
    if (!m_dbHandler)
        return;

    // Registered on this machine first, then whatever the server served
    // (cached), de-duplicated the same way the results window does it.
    QSet<int> seenIds;
    QSet<QString> seenKeys;
    const auto absorb = [&](QSqlQuery query) {
        while (query.next()) {
            RestaurantData r;
            r.id = query.value(QStringLiteral("id")).toInt();
            r.name = query.value(QStringLiteral("name")).toString();
            r.type = query.value(QStringLiteral("type")).toString();
            r.location = query.value(QStringLiteral("location")).toString();
            r.priceRange = query.value(QStringLiteral("price_range")).toInt();
            const QString key = r.name + QLatin1Char('|') + r.location;
            if (r.id <= 0 || seenIds.contains(r.id) || seenKeys.contains(key))
                continue;
            seenIds.insert(r.id);
            seenKeys.insert(key);
            m_restaurants.append(r);
        }
    };
    // Each call reuses a cached prepared statement, so drain one result
    // set completely before asking for the next.
    absorb(m_dbHandler->getAllRestaurants());
    absorb(m_dbHandler->getCachedRestaurants());

    const auto ratings = m_dbHandler->restaurantRatings();
    const QVector<int> favorites =
        m_userId > 0 ? m_dbHandler->getFavoriteRestaurantIds(m_userId) : QVector<int>();

    qDeleteAll(m_cards);
    m_cards.clear();
    m_visibleCards.clear();
    m_gridColumns = 0;
    for (const RestaurantData &restaurant : std::as_const(m_restaurants)) {
        auto *card = new RestaurantCard(restaurant, m_gridHost);
        card->hide();
        const auto rating = ratings.value(restaurant.id, qMakePair(0.0, 0));
        card->setRating(rating.first, rating.second);
        card->setFavoriteEnabled(m_userId > 0);
        card->setFavorite(favorites.contains(restaurant.id));
        connect(card, &RestaurantCard::activated, this, &Client::openMenu);
        connect(card, &RestaurantCard::favoriteToggled, this, [this](int id, bool favorite) {
            m_dbHandler->setFavorite(m_userId, id, favorite);
            Toast::show(
                this, favorite ? QStringLiteral("به علاقه‌مندی‌ها اضافه شد")
                               : QStringLiteral("از علاقه‌مندی‌ها حذف شد"));
            if (m_favoritesOnly->isChecked())
                applyHomeFilters();
        });
        m_cards.append(card);
    }

    rebuildCategoryChips();

    // Zones present in the data (keeps the current choice when possible).
    const QString currentZone = m_locationCombo->currentText();
    QStringList zones;
    for (const RestaurantData &r : std::as_const(m_restaurants))
        if (!r.location.isEmpty() && !zones.contains(r.location))
            zones << r.location;
    zones.sort();
    m_locationCombo->blockSignals(true);
    m_locationCombo->clear();
    m_locationCombo->addItem(QStringLiteral("همه مناطق"), QString());
    for (const QString &zone : std::as_const(zones))
        m_locationCombo->addItem(UiFormat::persianDigits(zone), zone);
    const int zoneIndex = m_locationCombo->findText(currentZone);
    m_locationCombo->setCurrentIndex(zoneIndex >= 0 ? zoneIndex : 0);
    m_locationCombo->blockSignals(false);

    applyHomeFilters();
}

void Client::rebuildCategoryChips()
{
    QStringList types;
    for (const RestaurantData &r : std::as_const(m_restaurants))
        if (!r.type.isEmpty() && !types.contains(r.type))
            types << r.type;
    types.sort();
    types.prepend(QString()); // "all"
    if (!types.contains(m_selectedType))
        m_selectedType.clear();

    const auto buttons = m_chipGroup->buttons();
    for (QAbstractButton *button : buttons) {
        m_chipGroup->removeButton(button);
        button->deleteLater();
    }
    for (const QString &type : std::as_const(types)) {
        auto *chip = new QPushButton(type.isEmpty() ? QStringLiteral("همه") : type);
        chip->setProperty("uiClass", QStringLiteral("categoryChip"));
        chip->setCheckable(true);
        chip->setCursor(Qt::PointingHandCursor);
        chip->setChecked(type == m_selectedType);
        connect(chip, &QPushButton::clicked, this, [this, type]() {
            m_selectedType = type;
            applyHomeFilters();
        });
        m_chipGroup->addButton(chip);
        m_chipLayout->addWidget(chip);
    }
}

void Client::applyHomeFilters()
{
    if (!m_gridHost)
        return;
    const QString needle = normalizedForSearch(m_searchEdit ? m_searchEdit->text() : QString());
    const QString zone = m_locationCombo ? m_locationCombo->currentData().toString() : QString();
    QVector<int> favorites;
    const bool favoritesOnly = m_favoritesOnly && m_favoritesOnly->isChecked();
    if (favoritesOnly)
        favorites = m_dbHandler->getFavoriteRestaurantIds(m_userId);

    m_visibleCards.clear();
    for (RestaurantCard *card : std::as_const(m_cards)) {
        const RestaurantData &r = card->restaurant();
        bool visible = true;
        if (!m_selectedType.isEmpty() && r.type != m_selectedType)
            visible = false;
        if (!zone.isEmpty() && r.location != zone)
            visible = false;
        if (favoritesOnly && !favorites.contains(r.id))
            visible = false;
        if (!needle.isEmpty() &&
            !normalizedForSearch(r.name).contains(needle, Qt::CaseInsensitive) &&
            !normalizedForSearch(r.type).contains(needle, Qt::CaseInsensitive))
            visible = false;
        if (visible)
            m_visibleCards.append(card);
    }

    m_resultCount->setText(
        QStringLiteral("%1 رستوران").arg(UiFormat::persianNumber(m_visibleCards.size())));
    if (m_visibleCards.isEmpty()) {
        if (m_cards.isEmpty())
            m_emptyState->setText(QStringLiteral(
                "هنوز رستورانی ثبت نشده است.\nبه سرور متصل شوید یا کمی بعد دوباره سر بزنید."));
        else if (!needle.isEmpty())
            m_emptyState->setText(
                QStringLiteral(
                    "رستورانی با «%1» پیدا نشد.\nEnter را بزنید تا در غذاها هم جست‌وجو شود.")
                    .arg(needle.toHtmlEscaped()));
        else
            m_emptyState->setText(QStringLiteral("با این فیلترها رستورانی پیدا نشد."));
    }
    m_emptyState->setVisible(m_visibleCards.isEmpty());
    m_gridColumns = 0; // force a reflow
    relayoutGrid();
}

void Client::relayoutGrid()
{
    if (!m_grid)
        return;
    const int available = qMax(RestaurantCard::kCardWidth, m_gridHost->width());
    const int columns = qMax(1, (available + kGridGap) / (RestaurantCard::kCardWidth + kGridGap));
    if (columns == m_gridColumns)
        return;
    m_gridColumns = columns;

    while (m_grid->count() > 0)
        delete m_grid->takeAt(0);
    for (RestaurantCard *card : std::as_const(m_cards))
        card->hide();
    for (int i = 0; i < m_visibleCards.size(); ++i) {
        m_grid->addWidget(m_visibleCards.at(i), i / columns, i % columns);
        m_visibleCards.at(i)->show();
    }
    // keep the cards left-packed... in RTL that means right-packed
    m_grid->setColumnStretch(columns, 1);
}

bool Client::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_gridHost && event->type() == QEvent::Resize)
        relayoutGrid();
    return QMainWindow::eventFilter(watched, event);
}

void Client::requestRestaurantsFromServer()
{
    NetworkManager &net = NetworkManager::instance();
    if (!net.isConnected())
        return;
    QJsonObject request;
    request[QLatin1String("command")] = QLatin1String("get_restaurants");
    request[QLatin1String("name")] = QString();
    request[QLatin1String("type")] = QString();
    request[QLatin1String("location")] = QString();
    net.sendJson(request);
}

void Client::openMenu(int restaurantId, const QString &name)
{
    MenuDialog menuDialog(restaurantId, name, m_dbHandler, m_userId, this);
    connect(&menuDialog, &MenuDialog::itemAddedToCart, this, &Client::addToCart);
    connect(&menuDialog, &MenuDialog::checkoutRequested, this, &Client::onShowCheckoutDialog,
            Qt::QueuedConnection);
    menuDialog.exec();
    // the heart inside the menu may have changed
    const QVector<int> favorites = m_dbHandler->getFavoriteRestaurantIds(m_userId);
    for (RestaurantCard *card : std::as_const(m_cards))
        card->setFavorite(favorites.contains(card->restaurant().id));
    if (m_favoritesOnly->isChecked())
        applyHomeFilters();
}

// --------------------------------------------------------------------------
// Cart
// --------------------------------------------------------------------------

void Client::createCartMenu()
{
    m_cartMenu = new QMenu(this);
    m_cartPopup = new ShoppingCartPopup(this);
    auto *widgetAction = new QWidgetAction(this);
    widgetAction->setDefaultWidget(m_cartPopup);
    m_cartMenu->addAction(widgetAction);
    m_cartButton->setMenu(m_cartMenu);

    connect(m_cartMenu, &QMenu::aboutToShow, this, &Client::onCartMenuAboutToShow);
    connect(m_cartPopup, &ShoppingCartPopup::checkoutRequested, this,
            &Client::onShowCheckoutDialog);
}

void Client::refreshCartButton()
{
    const ShoppingCart *cart = ShoppingCart::getInstance();
    const int count = cart->itemCount();
    if (count == 0)
        m_cartButton->setText(QStringLiteral("سبد خرید"));
    else
        m_cartButton->setText(
            QStringLiteral("سبد خرید  •  %1  •  %2")
                .arg(UiFormat::persianNumber(count), UiFormat::price(cart->getTotalPrice())));
}

void Client::addToCart(const QJsonObject &foodData, int quantity)
{
    ShoppingCart *cart = ShoppingCart::getInstance();
    const int restaurantId = foodData.value(QLatin1String("restaurant_id")).toInt();
    if (!cart->isEmpty() && cart->restaurantId() != restaurantId) {
        // One order = one kitchen.  Ask now instead of failing at checkout.
        const QString current = cart->restaurantName();
        QMessageBox box(QMessageBox::Question, QStringLiteral("سبد خرید"),
                        current.isEmpty() ? QStringLiteral("سبد خرید شما غذای رستوران دیگری دارد.\n"
                                                           "سبد خالی شود و این غذا اضافه شود؟")
                                          : QStringLiteral("سبد خرید شما غذاهای «%1» را دارد.\n"
                                                           "سبد خالی شود و این غذا اضافه شود؟")
                                                .arg(current),
                        QMessageBox::NoButton, this);
        QPushButton *replace =
            box.addButton(QStringLiteral("خالی کن و اضافه کن"), QMessageBox::AcceptRole);
        box.addButton(QStringLiteral("انصراف"), QMessageBox::RejectRole);
        box.exec();
        if (box.clickedButton() != replace)
            return;
        cart->clearCart();
    }
    cart->addItem(foodData, quantity);
    Toast::show(this,
                QStringLiteral("%1 × %2 به سبد اضافه شد")
                    .arg(UiFormat::persianNumber(quantity),
                         foodData.value(QLatin1String("name")).toString()),
                Toast::Kind::Success);
}

void Client::onCartMenuAboutToShow()
{
    m_cartPopup->updateContent();
}

// --------------------------------------------------------------------------
// Profile / search
// --------------------------------------------------------------------------

void Client::openProfile()
{
    if (m_profilePanel) {
        m_profilePanel->show();
        m_profilePanel->raise();
        m_profilePanel->activateWindow();
        return;
    }
    m_profilePanel = new ProfilePanel(m_dbHandler, m_userId, m_username);
    m_profilePanel->setAttribute(Qt::WA_DeleteOnClose);
    m_profilePanel->setWindowFlags(Qt::Dialog);
    m_profilePanel->setWindowTitle(QStringLiteral("پروفایل کاربری"));

    connect(this, &Client::historyChanged, m_profilePanel, &ProfilePanel::refreshHistory);
    connect(m_profilePanel, &ProfilePanel::reorderRequested, this, &Client::addToCart);
    connect(m_profilePanel, &QObject::destroyed, this, [this]() { m_profilePanel = nullptr; });

    m_profilePanel->show();
}

void Client::showSearchResults()
{
    const QString nameFilter = m_searchEdit->text().trimmed();
    const QString typeFilter = m_selectedType.isEmpty() ? QStringLiteral("همه") : m_selectedType;
    const QString zone = m_locationCombo->currentData().toString();
    const QString locationFilter = zone.isEmpty() ? QStringLiteral("همه") : zone;

    RestaurantListDialog resultsDialog(nameFilter, typeFilter, locationFilter, m_dbHandler,
                                       m_userId, this);
    connect(&resultsDialog, &RestaurantListDialog::itemAddedToCart, this, &Client::addToCart);
    resultsDialog.exec();

    // The results window caches its (filtered) server answer; ask for the
    // full list again so the home grid never shrinks to a search result.
    reloadRestaurants();
    requestRestaurantsFromServer();
}

void Client::onShowCheckoutDialog()
{
    if (m_checkoutPending) {
        QMessageBox::information(this, QStringLiteral("ثبت سفارش"),
                                 QStringLiteral("درخواست قبلی هنوز تعیین تکلیف نشده است؛ "
                                                "تا دریافت پاسخ صبر کنید."));
        return;
    }

    NetworkManager &net = NetworkManager::instance();
    if (!net.isConnected() || !net.hasSession()) {
        QMessageBox::warning(this, QStringLiteral("عدم اتصال به سرور"),
                             QStringLiteral("برای ثبت سفارش باید به سرور متصل باشید "
                                            "و نشست کاربری معتبر داشته باشید."));
        return;
    }

    if (m_cartMenu && m_cartMenu->isVisible())
        m_cartMenu->hide();

    ShoppingCart *cart = ShoppingCart::getInstance();
    const auto &cartItems = cart->getItems();
    if (cartItems.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("سبد خالی"),
                             QStringLiteral("سبد خرید شما خالی است!"));
        return;
    }

    const int restaurantId =
        cartItems.first().foodData.value(QLatin1String("restaurant_id")).toInt();
    if (restaurantId <= 0) {
        QMessageBox::warning(this, QStringLiteral("سبد خرید"),
                             QStringLiteral("رستوران سبد خرید معتبر نیست."));
        return;
    }
    for (auto it = cartItems.constBegin(); it != cartItems.constEnd(); ++it) {
        if (it.value().foodData.value(QLatin1String("restaurant_id")).toInt() != restaurantId) {
            QMessageBox::warning(
                this, QStringLiteral("سبد خرید"),
                QStringLiteral("تمام غذاهای یک سفارش باید متعلق به یک رستوران باشند."));
            return;
        }
    }

    CheckoutDialog checkoutDialog(cart, m_userId, m_dbHandler, this);
    if (checkoutDialog.exec() != QDialog::Accepted)
        return;

    if (!net.isConnected() || !net.hasSession()) {
        QMessageBox::warning(this, QStringLiteral("قطع اتصال"),
                             QStringLiteral("سفارش ارسال نشد. پس از اتصال دوباره تلاش کنید."));
        return;
    }
    if (!net.supportsCheckoutCeiling() &&
        QMessageBox::question(
            this, QStringLiteral("سرور قدیمی"),
            QStringLiteral(
                "این سرور سقف مبلغ رسید را تضمین نمی‌کند. سفارش با قیمت نهایی سرور ثبت شود؟"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        return;

    QJsonArray requestedItems;
    for (auto it = cartItems.constBegin(); it != cartItems.constEnd(); ++it) {
        requestedItems.append(QJsonObject{{QStringLiteral("id"), it.key()},
                                          {QStringLiteral("quantity"), it.value().quantity}});
    }

    QJsonObject request;
    request[QLatin1String("command")] = QLatin1String("place_order");
    request[QLatin1String("request_id")] = QUuid::createUuid().toString(QUuid::WithoutBraces);
    request[QLatin1String("restaurant_id")] = restaurantId;
    request[QLatin1String("payment_method")] = checkoutDialog.paymentMethod();
    request[QLatin1String("coupon_code")] = checkoutDialog.couponCode();
    request[QLatin1String("max_total")] = checkoutDialog.finalTotal();
    request[QLatin1String("scheduled_for")] = checkoutDialog.scheduledForIso();
    request[QLatin1String("items")] = requestedItems;

    // Keep the exact request (including its idempotency key) until the
    // server answers. If the connection is restored, the same payload can
    // be retried without creating or charging a duplicate order.
    m_pendingCheckoutPayload = request;
    m_checkoutPending = true;
    net.sendJson(m_pendingCheckoutPayload);
    statusBar()->showMessage(QStringLiteral("در حال ثبت سفارش روی سرور…"), 0);
}

void Client::onServerJsonReceived(const QJsonObject &response)
{
    if (!m_checkoutPending ||
        response.value(QLatin1String("type")).toString() != QLatin1String("response") ||
        response.value(QLatin1String("command")).toString() != QLatin1String("place_order"))
        return;

    if (!response.value(QLatin1String("success")).toBool()) {
        m_checkoutPending = false;
        m_pendingCheckoutPayload = QJsonObject();
        QString message = response.value(QLatin1String("message")).toString();
        if (message.isEmpty())
            message = response.value(QLatin1String("error")).toString();
        if (message.isEmpty())
            message = QStringLiteral("سرور نتوانست سفارش را ثبت کند.");
        QMessageBox::warning(this, QStringLiteral("ثبت سفارش ناموفق بود"), message);
        statusBar()->showMessage(QStringLiteral("ثبت سفارش ناموفق بود."), 5000);
        return;
    }

    const int orderId = response.value(QLatin1String("order_id")).toInt();
    const double finalTotal = response.value(QLatin1String("total_price")).toDouble(-1.0);
    if (orderId <= 0 || !(finalTotal >= 0.0)) {
        QMessageBox::critical(
            this, QStringLiteral("پاسخ نامعتبر سرور"),
            QStringLiteral("پاسخ سرور ناقص است؛ درخواست با همان شناسه نگه داشته شد "
                           "تا پس از اتصال دوباره پیگیری شود."));
        return;
    }
    m_checkoutPending = false;
    m_pendingCheckoutPayload = QJsonObject();

    const QString orderStatus =
        response.value(QLatin1String("status")).toString(QStringLiteral("pending"));
    // The order already exists on the server. Only a still-pending order
    // needs its first kitchen announcement after a lost-response retry.
    if (orderStatus == QLatin1String("pending")) {
        QJsonObject announcement;
        announcement[QLatin1String("command")] = QLatin1String("notify_order_placed");
        announcement[QLatin1String("order_id")] = orderId;
        announcement[QLatin1String("customer")] = m_username;
        NetworkManager::instance().sendJson(announcement);
    }

    ShoppingCart *cart = ShoppingCart::getInstance();
    cart->clearCart(); // cartUpdated() refreshes the button badge and popup

    statusBar()->showMessage(
        QStringLiteral("سفارش شماره %1 با مبلغ %2 ثبت شد")
            .arg(UiFormat::persianNumber(orderId), UiFormat::price(finalTotal)),
        7000);
    Toast::show(this,
                QStringLiteral("سفارش #%1 ثبت شد — %2")
                    .arg(UiFormat::persianNumber(orderId), UiFormat::price(finalTotal)),
                Toast::Kind::Success, 4000);
    emit historyChanged();

    if (m_trackerDialog)
        m_trackerDialog->close();
    m_trackerDialog = new OrderTrackerDialog(orderId, orderStatus, this);
    m_trackerDialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(m_trackerDialog, &QObject::destroyed, this, [this]() { m_trackerDialog = nullptr; });
    m_trackerDialog->show();
}

void Client::onNetworkStatusChanged()
{
    NetworkManager &net = NetworkManager::instance();
    if (net.isConnected()) {
        // v2.8: pinned link state - and the TLS badge when the socket is
        // actually encrypted, so the demo screenshots prove it.
        m_connLabel->setText(net.isUsingTls() ? QStringLiteral("متصل به سرور (TLS)")
                                              : QStringLiteral("متصل به سرور"));
        m_connLabel->setProperty("online", true);
        m_connLabel->style()->unpolish(m_connLabel);
        m_connLabel->style()->polish(m_connLabel);
        requestRestaurantsFromServer();
        if (m_checkoutPending && !m_pendingCheckoutPayload.isEmpty()) {
            // Reuse the same request_id after reconnect: the server's
            // idempotency key makes this safe even if the previous reply was lost.
            net.sendJson(m_pendingCheckoutPayload);
            statusBar()->showMessage(QStringLiteral("در حال پیگیری ثبت سفارش روی سرور…"), 0);
        } else {
            statusBar()->showMessage(QStringLiteral("اتصال به سرور برقرار شد."), 3000);
        }
    } else {
        m_connLabel->setText(QStringLiteral("آفلاین"));
        m_connLabel->setProperty("online", false);
        m_connLabel->style()->unpolish(m_connLabel);
        m_connLabel->style()->polish(m_connLabel);
        if (m_checkoutPending) {
            statusBar()->showMessage(
                QStringLiteral(
                    "اتصال قطع شد؛ نتیجه سفارش هنوز مشخص نیست و درخواست برای پیگیری نگه داشته شده است."),
                0);
        } else {
            statusBar()->showMessage(
                QStringLiteral("آفلاین — برای ثبت سفارش باید اتصال به سرور برقرار باشد."), 6000);
        }
    }
}

void Client::onServerVersionReceived(const QString &version)
{
    m_serverLabel->setText(QStringLiteral("سرور v%1").arg(version));
}

void Client::onOutdatedClient(const QString &serverVersion)
{
    statusBar()->showMessage(
        QStringLiteral(
            "هشدار: سرور نسخه %1 را اجرا می‌کند؛ این کلاینت قدیمی‌تر است — لطفاً به‌روزرسانی کنید.")
            .arg(serverVersion),
        12000);
}

void Client::onOrderStatusUpdated(const QJsonObject &orderData)
{
    const int orderId = orderData.value(QLatin1String("order_id")).toInt();
    const QString newStatus = orderData.value(QLatin1String("new_status")).toString();
    if (orderId <= 0 || newStatus.isEmpty())
        return;

    // The server owns order state; this client only refreshes its remote view.
    emit historyChanged();

    // Non-blocking live tracking: the pipeline dialog updates in place
    // instead of the old modal message box interrupting every step.
    if (!m_trackerDialog || m_trackerDialog->orderId() != orderId) {
        if (m_trackerDialog)
            m_trackerDialog->close();
        m_trackerDialog = new OrderTrackerDialog(orderId, newStatus, this);
        m_trackerDialog->setAttribute(Qt::WA_DeleteOnClose);
        connect(m_trackerDialog, &QObject::destroyed, this,
                [this]() { m_trackerDialog = nullptr; });
        m_trackerDialog->show();
    } else {
        m_trackerDialog->setStatus(newStatus);
        m_trackerDialog->raise();
    }

    statusBar()->showMessage(
        QStringLiteral("وضعیت سفارش #%1: %2").arg(orderId).arg(OrderStatus::toPersian(newStatus)),
        8000);

    // v2.18: a cancelled wallet order is refunded by the server in the
    // same transaction; say so, and refresh the wallet page behind it.
    const double refunded = orderData.value(QLatin1String("refunded")).toDouble();
    if (newStatus == OrderStatus::Cancelled && refunded > 0.0) {
        Toast::show(this,
                    QStringLiteral("سفارش #%1 لغو شد — %2 به کیف پول شما برگشت")
                        .arg(UiFormat::persianNumber(orderId), UiFormat::price(refunded)),
                    Toast::Kind::Success, 6000);
        if (m_profilePanel)
            m_profilePanel->refreshWallet();
    }

    // v2.15: the audible version of the same news - the tracker dialog
    // updates in place, the chime reaches the user who is elsewhere.
    NotificationSound::play(NotificationSound::Kind::StatusUpdate);
}

void Client::onNewChatMessage(const QJsonObject &chatData)
{
    // v2.13: the server already filtered this line down to the order's
    // two parties; the tracker page renders it when that very order is
    // open (and ignores everything else).
    const int orderId = chatData.value(QLatin1String("order_id")).toInt();
    const QString sender = chatData.value(QLatin1String("sender")).toString();
    const QString message = chatData.value(QLatin1String("message_text")).toString();
    if (m_profilePanel)
        m_profilePanel->appendIncomingChat(orderId, sender, message);

    // v2.15: a reply is only a reply when someone else sent it - the
    // server already excludes the acting session from its own pushes.
    NotificationSound::play(NotificationSound::Kind::Chat);
}
