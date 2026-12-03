#include "client.h"
#include "ui_client.h"

#include "databasehandler.h"
#include "checkoutdialog.h"
#include "mealplan.h"
#include "menudialog.h"
#include "networkmanager.h"
#include "notificationsound.h"
#include "orderstatus.h"
#include "ordertrackerdialog.h"
#include "profilepanel.h"
#include "reservation.h"
#include "restaurantlistdialog.h"
#include "shoppingcart.h"
#include "shoppingcartpopup.h"
#include "thememanager.h"
#include "version.h"

#ifdef IUT_HAVE_VOICE_SEARCH
#include "voicesearchdialog.h"
#include "voicesearchengine.h"
#endif

#include <QAction>
#include <QDebug>
#include <QEvent>
#include <QLabel>
#include <QMenuBar>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSet>
#include <QShortcut>
#include <QStatusBar>
#include <QToolButton>
#include <QWidgetAction>

Client::Client(int userId, const QString &username, DataBaseHandler *dbHandler, QWidget *parent)
    : QMainWindow(parent), ui(new Ui::Client), m_dbHandler(dbHandler), m_userId(userId),
      m_username(username)
{
    ui->setupUi(this);
    ui->welcomeLabel->setText(QStringLiteral("سلام %1! چه چیزی میل دارید؟").arg(m_username));
    // v2.8: the release in the title bar, so a screenshot always tells
    // which build produced it.
    setWindowTitle(
        QStringLiteral("IUT-Food %1 — سفارش آنلاین").arg(QString::fromLatin1(IUT_FOOD_VERSION)));

    setupActions();
    createCartMenu();

    // Live connection feedback in the status bar.
    NetworkManager &net = NetworkManager::instance();
    net.connectToServer();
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

    onNetworkStatusChanged();
}

Client::~Client()
{
    delete ui;
}

void Client::setupActions()
{
    connect(ui->actionProfile, &QAction::triggered, this, &Client::on_actionProfile_triggered);
    connect(ui->showRestaurantsButton, &QPushButton::clicked, this,
            &Client::on_showRestaurantsButton_clicked);

    // v2.8: every interactive element explains itself - tooltips on the
    // toolbar and the search row, a clear button on the search field and
    // Ctrl+F jumping straight into it.
    ui->actionProfile->setToolTip(QStringLiteral(
        "پروفایل، کیف پول، تاریخچه سفارش‌ها و گفت‌وگو"));
    ui->actionCart->setToolTip(QStringLiteral(
        "سبد خرید — باز و بسته می‌شود؛ پرداخت از همین‌جا"));
    ui->showRestaurantsButton->setToolTip(QStringLiteral(
        "نمایش رستوران‌ها با فیلترهای انتخاب‌شده (Enter)"));
    ui->searchLineEdit->setToolTip(QStringLiteral(
        "جست‌وجو در نام رستوران‌ها و غذاها — Ctrl+F می‌آورد اینجا"));
#ifdef IUT_HAVE_VOICE_SEARCH
    ui->searchLineEdit->setPlaceholderText(
        QStringLiteral("نام غذا یا رستوران را بنویسید یا با میکروفون بگویید…"));
#else
    ui->searchLineEdit->setPlaceholderText(QStringLiteral("نام غذا یا رستوران را بنویسید…"));
#endif
    ui->searchLineEdit->setClearButtonEnabled(true);

#ifdef IUT_HAVE_VOICE_SEARCH
    // v2.16: the mic rides on the search field - speak the dish, and
    // the exact same launcher query the keyboard would have run fires.
    // The icon follows the active theme; the action disappears when no
    // whisper model is installed yet (it reappears right after the
    // dialog's first-run download).
    QAction *micAction = ui->searchLineEdit->addAction(
        QIcon(ThemeManager::isDark() ? QStringLiteral(":/icons/mic-dark.png")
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
            ui->searchLineEdit->setText(dialog.transcribedText());
            on_showRestaurantsButton_clicked();
        }
    });
#endif
    ui->typeFilterCombo->setToolTip(QStringLiteral("فیلتر نوع غذا"));
    ui->locationFilterCombo->setToolTip(
        QStringLiteral("فیلتر منطقه‌ی دانشگاه"));
    auto *findShortcut = new QShortcut(QKeySequence::Find, this);
    connect(findShortcut, &QShortcut::activated, this, [this] {
        ui->searchLineEdit->setFocus(Qt::ShortcutFocusReason);
        ui->searchLineEdit->selectAll();
    });

    // Light/dark switch lives in the toolbar next to profile & cart.
    m_themeAction = ui->toolBar->addAction(ThemeManager::isDark() ? QStringLiteral("تم روشن")
                                                                  : QStringLiteral("تم تاریک"));
    connect(m_themeAction, &QAction::triggered, this, [this]() {
        ThemeManager::toggle();
        m_themeAction->setText(ThemeManager::isDark() ? QStringLiteral("تم روشن")
                                                      : QStringLiteral("تم تاریک"));
    });
}

void Client::createCartMenu()
{
    m_cartMenu = new QMenu(this);
    m_cartPopup = new ShoppingCartPopup(this);
    auto *widgetAction = new QWidgetAction(this);
    widgetAction->setDefaultWidget(m_cartPopup);
    m_cartMenu->addAction(widgetAction);
    ui->actionCart->setMenu(m_cartMenu);

    auto *cartButton = qobject_cast<QToolButton *>(ui->toolBar->widgetForAction(ui->actionCart));
    if (cartButton)
        cartButton->setPopupMode(QToolButton::InstantPopup);

    connect(m_cartMenu, &QMenu::aboutToShow, this, &Client::onCartMenuAboutToShow);
    connect(m_cartPopup, &ShoppingCartPopup::checkoutRequested, this,
            &Client::onShowCheckoutDialog);
}

void Client::on_actionProfile_triggered()
{
    if (m_profilePanel) {
        m_profilePanel->raise();
        m_profilePanel->activateWindow();
        return;
    }
    m_profilePanel = new ProfilePanel(m_dbHandler, m_userId, m_username);
    m_profilePanel->setAttribute(Qt::WA_DeleteOnClose);
    m_profilePanel->setWindowFlags(Qt::Dialog);
    m_profilePanel->setWindowTitle(QStringLiteral("پروفایل کاربری"));

    connect(this, &Client::historyChanged, m_profilePanel, &ProfilePanel::refreshHistory);
    connect(m_profilePanel, &ProfilePanel::reorderRequested, this,
            [this](const QJsonObject &foodData, int quantity) {
                ShoppingCart::getInstance()->addItem(foodData, quantity);
                statusBar()->showMessage(QStringLiteral("%1 عدد %2 به سبد اضافه شد (سفارش دوباره).")
                                             .arg(quantity)
                                             .arg(foodData.value(QLatin1String("name")).toString()),
                                         4000);
            });
    connect(m_profilePanel, &QObject::destroyed, this, [this]() { m_profilePanel = nullptr; });

    m_profilePanel->show();
}

bool Client::eventFilter(QObject *watched, QEvent *event)
{
    return QMainWindow::eventFilter(watched, event);
}

void Client::onCartMenuAboutToShow()
{
    m_cartPopup->updateContent();
}

void Client::onShowCheckoutDialog()
{
    if (m_cartMenu && m_cartMenu->isVisible())
        m_cartMenu->hide();

    ShoppingCart *cart = ShoppingCart::getInstance();
    if (cart->getItems().isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("سبد خالی"),
                             QStringLiteral("سبد خرید شما خالی است!"));
        return;
    }

    CheckoutDialog checkoutDialog(cart, m_userId, m_dbHandler, this);
    if (checkoutDialog.exec() != QDialog::Accepted)
        return;

    const double finalTotal = cart->getTotalPrice() - checkoutDialog.discount();
    const QString paymentMethod = checkoutDialog.paymentMethod();

    // Wallet payment: verify the balance BEFORE creating the order so a
    // failed payment never leaves an orphan row behind.
    if (paymentMethod == QLatin1String("wallet") &&
        m_dbHandler->getWalletBalance(m_userId) < finalTotal) {
        QMessageBox::warning(
            this, QStringLiteral("موجودی کافی نیست"),
            QStringLiteral(
                "موجودی کیف پول شما کافی نیست.\n"
                "از پنل پروفایل می‌توانید کیف پول را شارژ کنید."));
        return;
    }

    // Build the order payload.  The database assigns the real id, so no
    // timestamp-derived id collisions can happen anymore.
    QJsonObject orderData;
    orderData[QLatin1String("customer_id")] = m_userId;
    orderData[QLatin1String("restaurant_id")] =
        cart->getItems().first().foodData.value(QLatin1String("restaurant_id")).toInt();
    orderData[QLatin1String("status")] = QString::fromLatin1("pending");
    orderData[QLatin1String("total_price")] = finalTotal;
    orderData[QLatin1String("discount")] = checkoutDialog.discount();
    orderData[QLatin1String("coupon_code")] = checkoutDialog.couponCode();
    orderData[QLatin1String("payment_method")] = paymentMethod;
    orderData[QLatin1String("created_at")] =
        QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss"));

    // v2.11: optional pickup-slot reservation.  The dialog clamps the
    // picker, so this is a belt-and-braces re-check of the same rules
    // the server applies to protocol-placed orders.
    const QString scheduledFor = checkoutDialog.scheduledForIso();
    if (!scheduledFor.isEmpty()) {
        const ReservationCheck reservation =
            validateReservation(QDateTime::currentDateTime(), scheduledFor);
        if (!reservation.ok) {
            QMessageBox::warning(this, QStringLiteral("رزرو سفارش"), reservation.message);
            return;
        }
        orderData[QLatin1String("scheduled_for")] = reservation.normalized;

        // v2.12: a scheduled pickup is a reservation against the
        // restaurant's weekly plan - a dish the kitchen does not serve
        // that day is refused, the same rule the server enforces.
        const int restaurantId = orderData.value(QLatin1String("restaurant_id")).toInt();
        if (m_dbHandler->hasMealPlan(restaurantId)) {
            const QDate planDay = QDateTime::fromString(reservation.normalized, Qt::ISODate).date();
            const QSet<int> served =
                m_dbHandler->planFoodIds(restaurantId, MealPlan::weekdayOf(planDay));
            QStringList missing;
            for (auto it = cart->getItems().cbegin(); it != cart->getItems().cend(); ++it) {
                if (!served.contains(it.key()))
                    missing << it.value().foodData.value(QLatin1String("name")).toString();
            }
            if (!missing.isEmpty()) {
                QMessageBox::warning(
                    this, QStringLiteral("رزرو سفارش"),
                    QStringLiteral("برنامه هفتگی این رستوران برای روز %1 این غذاها را ندارد: %2.\n"
                                   "روز دیگری را انتخاب کنید یا غذای دیگری به سبد بگذارید.")
                        .arg(MealPlan::dayName(MealPlan::weekdayOf(planDay)),
                             missing.join(QStringLiteral("، "))));
                return;
            }
        }
    }

    const int newOrderId = m_dbHandler->createNewOrder(orderData);
    if (newOrderId <= 0) {
        QMessageBox::critical(this, QStringLiteral("خطا"),
                              QStringLiteral("ثبت سفارش در پایگاه داده ناموفق بود."));
        return;
    }

    if (!m_dbHandler->addOrderItems(newOrderId, cart->getItems())) {
        QMessageBox::critical(this, QStringLiteral("خطا"),
                              QStringLiteral("ذخیره اقلام سفارش ناموفق بود."));
        return;
    }

    // Wallet charge + coupon consumption happen only after the order and
    // its items are safely on disk.
    if (paymentMethod == QLatin1String("wallet")) {
        if (!m_dbHandler->payFromWallet(m_userId, finalTotal, newOrderId)) {
            m_dbHandler->updateOrderStatus(newOrderId, QString(OrderStatus::Cancelled));
            QMessageBox::warning(this, QStringLiteral("پرداخت ناموفق"),
                                 QStringLiteral("پرداخت از کیف پول انجام نشد؛ سفارش لغو شد."));
            return;
        }
    }
    if (checkoutDialog.couponId() > 0)
        m_dbHandler->consumeCoupon(checkoutDialog.couponId());

    // Tell the other live sessions about the order WITHOUT re-inserting it
    // (the old flow sent place_order again, creating duplicate rows).
    if (NetworkManager::instance().isConnected()) {
        QJsonObject note;
        note[QLatin1String("command")] = QLatin1String("notify_order_placed");
        note[QLatin1String("order_id")] = newOrderId;
        note[QLatin1String("restaurant_id")] = orderData.value(QLatin1String("restaurant_id"));
        note[QLatin1String("total_price")] = finalTotal;
        note[QLatin1String("customer")] = m_username;
        NetworkManager::instance().sendJson(note);
    }

    // The old code forgot this - the cart stayed full after paying.
    cart->clearCart();
    m_cartPopup->updateContent();

    statusBar()->showMessage(QStringLiteral("سفارش شما با شماره %1 ثبت شد").arg(newOrderId), 6000);
    emit historyChanged();

    // Open the live tracker so the customer immediately sees the pipeline.
    if (m_trackerDialog)
        m_trackerDialog->close();
    m_trackerDialog = new OrderTrackerDialog(newOrderId, QString(OrderStatus::Pending), this);
    m_trackerDialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(m_trackerDialog, &QObject::destroyed, this, [this]() { m_trackerDialog = nullptr; });
    m_trackerDialog->show();
}

void Client::onNetworkStatusChanged()
{
    const NetworkManager &net = NetworkManager::instance();
    if (net.isConnected()) {
        // v2.8: pinned link state - and the TLS badge when the socket is
        // actually encrypted, so the demo screenshots prove it.
        m_connLabel->setText(net.isUsingTls() ? QStringLiteral("متصل به سرور (TLS)")
                                              : QStringLiteral("متصل به سرور"));
        statusBar()->showMessage(QStringLiteral("اتصال به سرور برقرار شد."), 3000);
    } else {
        m_connLabel->setText(QStringLiteral("آفلاین"));
        statusBar()->showMessage(
            QStringLiteral(
                "حالت آفلاین — سفارش‌ها به‌صورت محلی ثبت می‌شوند"),
            6000);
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

    m_dbHandler->updateOrderStatus(orderId, newStatus);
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

void Client::on_showRestaurantsButton_clicked()
{
    const QString nameFilter = ui->searchLineEdit->text().trimmed();
    const QString typeFilter = ui->typeFilterCombo->currentText();
    const QString locationFilter = ui->locationFilterCombo->currentText();

    RestaurantListDialog resultsDialog(nameFilter, typeFilter, locationFilter, m_dbHandler,
                                       m_userId, this);
    connect(&resultsDialog, &RestaurantListDialog::itemAddedToCart, this,
            [this](const QJsonObject &foodData, int quantity) {
                ShoppingCart::getInstance()->addItem(foodData, quantity);
                statusBar()->showMessage(QStringLiteral("%1 عدد %2 به سبد اضافه شد.")
                                             .arg(quantity)
                                             .arg(foodData.value(QLatin1String("name")).toString()),
                                         3000);
            });
    resultsDialog.exec();
}
