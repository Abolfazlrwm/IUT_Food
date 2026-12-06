#include "restaurantwindow.h"
#include "changepassworddialog.h"
#include "mealplandialog.h"
#include "networkmanager.h"
#include "notificationsound.h"
#include "orderstatus.h"
#include "restaurant.h"
#include "uiformat.h"
#include "uiicons.h"

#include <QAction>
#include <QComboBox>
#include <QDateTime>
#include <QFrame>
#include <QJsonArray>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextEdit>
#include <QVBoxLayout>

RestaurantWindow::RestaurantWindow(Restaurant *restaurant, QWidget *parent)
    : QMainWindow(parent), m_restaurant(restaurant)
{
    setupUi();
    setupConnections();
    updateProfileView();
    updateMenuView();
    updateOrdersView();

    // Live chat + push notifications use the authenticated connection
    // established by LoginDialog; do not reset its host/TLS settings here.
    NetworkManager &net = NetworkManager::instance();
    connect(&net, &NetworkManager::jsonReceived, this, &RestaurantWindow::onServerJsonReceived);
    connect(&net, &NetworkManager::sessionEstablished, this,
            [this](bool success, const QString &role, int) {
                if (success && role == QLatin1String("restaurant"))
                    refreshOrdersFromServer();
            });
    connect(&net, &NetworkManager::chatMessageReceived, this, [this](const QJsonObject &data) {
        // v2.13: only this order's customer and restaurant ever
        // receive a line, so every line shown here belongs to one
        // of the orders in the picker above.
        const QString sender = data.value(QLatin1String("sender")).toString();
        const QString text = data.value(QLatin1String("message_text")).toString();
        const int orderId = data.value(QLatin1String("order_id")).toInt();
        m_chatHistory->append(
            QStringLiteral("سفارش #%1 — %2: %3").arg(orderId).arg(sender).arg(text));
        // v2.15: the customer's question deserves an ear, not just an eye.
        NotificationSound::play(NotificationSound::Kind::Chat);
    });
    connect(&net, &NetworkManager::orderStatusUpdated, this,
            [this](const QJsonObject &) { refreshOrdersFromServer(); });

    // v2.15: the kitchen hears the sale land.  The server validated the
    // announcement against the order row and routed it here alone, and
    // it never echoes the restaurant's own status changes back - so
    // this chime always means a customer just paid.
    connect(&net, &NetworkManager::newOrderReceived, this, [this](const QJsonObject &data) {
        refreshOrdersFromServer();
        NotificationSound::play(NotificationSound::Kind::NewOrder);
        statusBar()->showMessage(
            QStringLiteral("سفارش جدید #%1 از %2 — %3")
                .arg(UiFormat::persianNumber(data.value(QLatin1String("order_id")).toInt()),
                     data.value(QLatin1String("customer")).toString(),
                     UiFormat::price(data.value(QLatin1String("total_price")).toDouble())),
            8000);
    });

    // v2.15: the same mute switch as the customer's window, remembered
    // in the same QSettings key.
    auto *settingsMenu = menuBar()->addMenu(QStringLiteral("تنظیمات"));
    QAction *soundAction = settingsMenu->addAction(QStringLiteral("صدای اعلان‌ها"));
    soundAction->setCheckable(true);
    soundAction->setChecked(NotificationSound::enabled());
    connect(soundAction, &QAction::toggled, this,
            [](bool on) { NotificationSound::setEnabled(on); });
    // v2.18: kitchens can rotate their password (the demo kitchens all
    // ship with the same published one).
    settingsMenu->addSeparator();
    QAction *passwordAction = settingsMenu->addAction(QStringLiteral("تغییر رمز عبور…"));
    connect(passwordAction, &QAction::triggered, this, [this]() {
        ChangePasswordDialog dialog(m_restaurant->getId(), m_restaurant->getUsername(), this);
        dialog.exec();
    });
    refreshOrdersFromServer();
}

RestaurantWindow::~RestaurantWindow() = default;

void RestaurantWindow::setupUi()
{
    auto *centralWidget = new QWidget(this);
    auto *mainLayout = new QVBoxLayout(centralWidget);
    mainLayout->setContentsMargins(26, 22, 26, 24);
    mainLayout->setSpacing(18);

    auto *header = new QFrame(centralWidget);
    header->setObjectName(QStringLiteral("dashboardHeader"));
    auto *headerLayout = new QVBoxLayout(header);
    headerLayout->setContentsMargins(24, 20, 24, 20);
    headerLayout->setSpacing(6);
    auto *headerTitle = new QLabel(QStringLiteral("مدیریت رستوران"), header);
    headerTitle->setObjectName(QStringLiteral("heroTitle"));
    auto *headerSubtitle = new QLabel(
        QStringLiteral("منو، سفارش‌ها و ارتباط با مشتریان") +
            QStringLiteral(" را از یکجا مدیریت کنید."),
        header);
    headerSubtitle->setObjectName(QStringLiteral("heroDescription"));
    headerLayout->addWidget(headerTitle);
    headerLayout->addWidget(headerSubtitle);
    mainLayout->addWidget(header);

    auto *tabWidget = new QTabWidget(centralWidget);
    tabWidget->setDocumentMode(true);

    // ----------------------------- profile tab -------------------------
    auto *profileTab = new QWidget();
    auto *profileForm = new QFormLayout(profileTab);
    profileForm->setContentsMargins(24, 24, 24, 24);
    profileForm->setHorizontalSpacing(18);
    profileForm->setVerticalSpacing(16);
    profileForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

    m_nameEdit = new QLineEdit();
    m_typeEdit = new QLineEdit();
    m_locationEdit = new QLineEdit();
    m_priceRangeCombo = new QComboBox();
    m_priceRangeCombo->addItems(
        {QStringLiteral("اقتصادی"), QStringLiteral("متوسط"), QStringLiteral("گران")});
    m_saveProfileButton = new QPushButton(QStringLiteral("ذخیره اطلاعات"));

    profileForm->addRow(QStringLiteral("نام رستوران:"), m_nameEdit);
    profileForm->addRow(QStringLiteral("نوع غذا:"), m_typeEdit);
    profileForm->addRow(QStringLiteral("منطقه:"), m_locationEdit);
    profileForm->addRow(QStringLiteral("محدوده قیمت:"), m_priceRangeCombo);
    profileForm->addRow(m_saveProfileButton);

    tabWidget->addTab(profileTab, QStringLiteral("پروفایل"));

    // ----------------------------- menu tab ----------------------------
    auto *menuTab = new QWidget();
    auto *menuLayout = new QHBoxLayout(menuTab);
    menuLayout->setContentsMargins(18, 18, 18, 18);
    menuLayout->setSpacing(18);

    auto *menuFormHolder = new QWidget();
    auto *foodForm = new QFormLayout(menuFormHolder);
    foodForm->setContentsMargins(8, 8, 8, 8);
    foodForm->setHorizontalSpacing(12);
    foodForm->setVerticalSpacing(12);
    foodForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

    m_foodNameEdit = new QLineEdit();
    m_foodPriceEdit = new QLineEdit();
    m_foodDescEdit = new QTextEdit();
    m_foodDescEdit->setMaximumHeight(80);
    m_addFoodButton = new QPushButton(QStringLiteral("افزودن غذا"));
    m_editFoodButton = new QPushButton(QStringLiteral("ویرایش غذا"));
    m_deleteFoodButton = new QPushButton(QStringLiteral("حذف غذا"));
    m_editFoodButton->setEnabled(false);
    m_deleteFoodButton->setEnabled(false);

    foodForm->addRow(QStringLiteral("نام غذا:"), m_foodNameEdit);
    foodForm->addRow(QStringLiteral("قیمت (تومان):"), m_foodPriceEdit);
    foodForm->addRow(QStringLiteral("توضیحات:"), m_foodDescEdit);
    foodForm->addRow(m_addFoodButton);
    foodForm->addRow(m_editFoodButton);
    foodForm->addRow(m_deleteFoodButton);

    // v2.12: the weekly plan lives with the menu - it decides which
    // dishes a day is serving and what reservations can aim at.
    m_mealPlanButton = new QPushButton(QStringLiteral("برنامه هفتگی منو"));
    m_mealPlanButton->setToolTip(QStringLiteral("غذاهای هر روز هفته را اعلام کنید"));
    foodForm->addRow(m_mealPlanButton);

    m_menuTable = new QTableWidget(0, 4);
    m_menuTable->setHorizontalHeaderLabels({QStringLiteral("#"), QStringLiteral("نام"),
                                            QStringLiteral("قیمت"), QStringLiteral("توضیحات")});
    m_menuTable->setColumnHidden(0, true);
    m_menuTable->horizontalHeader()->setStretchLastSection(true);
    m_menuTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_menuTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_menuTable->setMinimumWidth(380);

    menuFormHolder->setMinimumWidth(270);
    menuFormHolder->setMaximumWidth(360);
    menuLayout->addWidget(menuFormHolder, 1);
    menuLayout->addWidget(m_menuTable, 2);

    tabWidget->addTab(menuTab, QStringLiteral("منو"));

    // ----------------------------- orders tab ---------------------------
    auto *ordersTab = new QWidget();
    auto *ordersLayout = new QVBoxLayout(ordersTab);
    ordersLayout->setContentsMargins(18, 18, 18, 18);
    ordersLayout->setSpacing(14);

    m_ordersTable = new QTableWidget(0, 6);
    m_ordersTable->setHorizontalHeaderLabels(
        {QStringLiteral("#"), QStringLiteral("مشتری"), QStringLiteral("وضعیت"),
         QStringLiteral("مبلغ (تومان)"), QStringLiteral("زمان ثبت"),
         QStringLiteral("زمان تحویل رزرو")});
    m_ordersTable->setColumnHidden(0, true);
    m_ordersTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_ordersTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_ordersTable->setSelectionMode(QAbstractItemView::SingleSelection);

    m_confirmOrderButton = new QPushButton(QStringLiteral("تأیید سفارش"));
    m_shipOrderButton = new QPushButton(QStringLiteral("ارسال پیک"));
    // v2.18: the server always let a kitchen reject a pending order, but
    // the dashboard offered no way to do it - an order the kitchen could
    // not cook just sat in "pending" with the customer's money held.
    m_rejectOrderButton = new QPushButton(QStringLiteral("رد سفارش"));
    UiIcons::setStyleClass(m_rejectOrderButton, QStringLiteral("danger"));
    m_confirmOrderButton->setEnabled(false);
    m_shipOrderButton->setEnabled(false);
    m_rejectOrderButton->setEnabled(false);

    auto *orderButtons = new QHBoxLayout();
    orderButtons->addWidget(m_confirmOrderButton);
    orderButtons->addWidget(m_shipOrderButton);
    orderButtons->addStretch(1);
    orderButtons->addWidget(m_rejectOrderButton);

    ordersLayout->addWidget(m_ordersTable);
    ordersLayout->addLayout(orderButtons);

    tabWidget->addTab(ordersTab, QStringLiteral("سفارش‌ها"));

    // ----------------------------- chat tab -----------------------------
    // v2.13: chat lives inside per-order rooms.  The kitchen picks the
    // order it wants to talk about; the server refuses anything else and
    // only the order's customer and this restaurant ever see the line.
    auto *chatTab = new QWidget();
    auto *chatLayout = new QVBoxLayout(chatTab);
    chatLayout->setContentsMargins(18, 18, 18, 18);
    chatLayout->setSpacing(12);
    m_chatOrderCombo = new QComboBox();
    m_chatOrderCombo->setPlaceholderText(
        QStringLiteral("سفارش مورد گفت‌وگو را انتخاب کنید…"));
    m_chatHistory = new QTextEdit();
    m_chatHistory->setReadOnly(true);
    m_chatHistory->setPlaceholderText(QStringLiteral(
        "پیام‌های سفارش انتخاب‌شده اینجا نمایش داده می‌شود…"));
    m_chatInput = new QLineEdit();
    m_chatInput->setPlaceholderText(QStringLiteral("پاسخ خود را بنویسید…"));
    m_chatSendButton = new QPushButton(QStringLiteral("ارسال پاسخ"));
    auto *chatInputRow = new QHBoxLayout();
    chatInputRow->addWidget(m_chatInput, 1);
    chatInputRow->addWidget(m_chatSendButton);
    chatLayout->addWidget(new QLabel(QStringLiteral(
        "گفت‌وگوی سفارش‌ها — پیام‌ها فقط بین مشتری و رستوران همان سفارش رد و بدل می‌شود")));
    chatLayout->addWidget(m_chatOrderCombo);
    chatLayout->addWidget(m_chatHistory, 1);
    chatLayout->addLayout(chatInputRow);
    refreshChatOrders();

    tabWidget->addTab(chatTab, QStringLiteral("گفت‌وگو"));

    mainLayout->addWidget(tabWidget, 1);
    setCentralWidget(centralWidget);
    resize(1180, 760);
    setMinimumSize(1000, 680);
    setLayoutDirection(Qt::RightToLeft);
    setWindowTitle(QStringLiteral("IUT-Food — پنل رستوران"));
}

void RestaurantWindow::setupConnections()
{
    connect(m_saveProfileButton, &QPushButton::clicked, this,
            &RestaurantWindow::on_saveProfileButton_clicked);
    connect(m_addFoodButton, &QPushButton::clicked, this,
            &RestaurantWindow::on_addFoodButton_clicked);
    connect(m_editFoodButton, &QPushButton::clicked, this,
            &RestaurantWindow::on_editFoodButton_clicked);
    connect(m_deleteFoodButton, &QPushButton::clicked, this,
            &RestaurantWindow::on_deleteFoodButton_clicked);
    connect(m_mealPlanButton, &QPushButton::clicked, this, [this]() {
        MealPlanDialog dialog(m_restaurant->getId(), this);
        dialog.exec();
    });
    connect(m_confirmOrderButton, &QPushButton::clicked, this,
            &RestaurantWindow::on_confirmOrderButton_clicked);
    connect(m_shipOrderButton, &QPushButton::clicked, this,
            &RestaurantWindow::on_shipOrderButton_clicked);
    connect(m_rejectOrderButton, &QPushButton::clicked, this,
            &RestaurantWindow::on_rejectOrderButton_clicked);

    connect(m_menuTable, &QTableWidget::itemSelectionChanged, this, [this]() {
        const int row = m_menuTable->currentRow();
        const bool hasSelection = row >= 0;
        m_editFoodButton->setEnabled(hasSelection);
        m_deleteFoodButton->setEnabled(hasSelection);
        if (!hasSelection)
            return;
        const int foodId = m_menuTable->item(row, 0)->text().toInt();
        const FoodItem item = m_restaurant->getFoodItemById(foodId);
        m_foodNameEdit->setText(item.name);
        m_foodPriceEdit->setText(QString::number(item.price));
        m_foodDescEdit->setPlainText(item.description);
    });

    connect(m_ordersTable, &QTableWidget::itemSelectionChanged, this, [this]() {
        const int row = m_ordersTable->currentRow();
        if (row < 0) {
            m_confirmOrderButton->setEnabled(false);
            m_shipOrderButton->setEnabled(false);
            m_rejectOrderButton->setEnabled(false);
            return;
        }
        // Canonical status travels in UserRole; the visible column is Persian.
        const QString status = m_ordersTable->item(row, 2)->data(Qt::UserRole).toString();
        m_confirmOrderButton->setEnabled(status == OrderStatus::Pending);
        m_shipOrderButton->setEnabled(status == OrderStatus::Confirmed);
        m_rejectOrderButton->setEnabled(status == OrderStatus::Pending);
    });

    connect(m_chatSendButton, &QPushButton::clicked, this, [this]() {
        const QString text = m_chatInput->text().trimmed();
        const int orderId = m_chatOrderCombo->currentData().toInt();
        if (text.isEmpty() || orderId <= 0)
            return;
        // The server names the sender itself and refuses orders that are
        // not this restaurant's - only this kitchen's own rooms exist here.
        NetworkManager::instance().sendJson(
            QJsonObject{{QStringLiteral("command"), QStringLiteral("send_chat_message")},
                        {QStringLiteral("order_id"), orderId},
                        {QStringLiteral("message_text"), text}});
        m_chatHistory->append(QStringLiteral("شما: %1").arg(text));
        m_chatInput->clear();
    });

    connect(m_restaurant, &Restaurant::profileChanged, this, &RestaurantWindow::updateProfileView);
    connect(m_restaurant, &Restaurant::menuChanged, this, &RestaurantWindow::updateMenuView);
    connect(m_restaurant, &Restaurant::ordersChanged, this, [this]() {
        updateOrdersView();
        refreshChatOrders();
    });
    connect(m_restaurant, &Restaurant::newOrderReceived, this, [this](const QString &customerName) {
        QMessageBox::information(
            this, QStringLiteral("سفارش جدید"),
            QStringLiteral(
                "سفارش جدید از مشتری «%1» ثبت شد.\nبخش سفارش‌ها را بررسی کنید.")
                .arg(customerName));
    });
}

void RestaurantWindow::updateProfileView()
{
    m_nameEdit->setText(m_restaurant->getName());
    m_typeEdit->setText(m_restaurant->getType());
    m_locationEdit->setText(m_restaurant->getLocation());
    m_priceRangeCombo->setCurrentIndex(qBound(0, m_restaurant->getPriceRange() - 1, 2));
}

void RestaurantWindow::updateMenuView()
{
    m_menuTable->setRowCount(0);
    const auto &menu = m_restaurant->getMenu();
    for (const auto &food : menu) {
        const int row = m_menuTable->rowCount();
        m_menuTable->insertRow(row);
        m_menuTable->setItem(row, 0, new QTableWidgetItem(QString::number(food.id)));
        m_menuTable->setItem(row, 1, new QTableWidgetItem(food.name));
        m_menuTable->setItem(row, 2, new QTableWidgetItem(UiFormat::groupedNumber(food.price)));
        m_menuTable->setItem(row, 3, new QTableWidgetItem(food.description));
    }
}

void RestaurantWindow::refreshOrdersFromServer()
{
    NetworkManager &net = NetworkManager::instance();
    if (!net.isConnected() || !net.hasSession())
        return;
    net.sendJson(
        QJsonObject{{QStringLiteral("command"), QStringLiteral("get_orders_for_restaurant")}});
}

void RestaurantWindow::onServerJsonReceived(const QJsonObject &response)
{
    const QString command = response.value(QLatin1String("command")).toString();
    if (command == QLatin1String("get_orders_for_restaurant") &&
        response.value(QLatin1String("success")).toBool()) {
        m_remoteOrders.clear();
        for (const QJsonValue &value : response.value(QLatin1String("data")).toArray())
            m_remoteOrders.append(value.toObject());
        m_remoteOrdersLoaded = true;
        updateOrdersView();
        refreshChatOrders();
        return;
    }

    if (command == QLatin1String("update_order_status") && m_pendingStatusOrderId > 0) {
        const int orderId = m_pendingStatusOrderId;
        const QString newStatus = m_pendingStatusValue;
        m_pendingStatusOrderId = -1;
        m_pendingStatusValue.clear();
        if (!response.value(QLatin1String("success")).toBool()) {
            QMessageBox::warning(this, QStringLiteral("تغییر وضعیت ناموفق بود"),
                                 response.value(QLatin1String("message")).toString().isEmpty()
                                     ? QStringLiteral("سرور تغییر وضعیت سفارش را نپذیرفت.")
                                     : response.value(QLatin1String("message")).toString());
            refreshOrdersFromServer();
            return;
        }
        for (QJsonObject &order : m_remoteOrders) {
            if (order.value(QLatin1String("id")).toInt() == orderId)
                order[QLatin1String("status")] = newStatus;
        }
        updateOrdersView();
        refreshChatOrders();
        const double refunded = response.value(QLatin1String("refunded")).toDouble();
        statusBar()->showMessage(
            refunded > 0.0 ? QStringLiteral("سفارش #%1 رد شد و %2 به کیف پول مشتری برگشت.")
                                 .arg(UiFormat::persianNumber(orderId), UiFormat::price(refunded))
                           : QStringLiteral("وضعیت سفارش به‌روزرسانی شد."),
            6000);
    }
}

void RestaurantWindow::updateOrdersView()
{
    const int selectedRow = m_ordersTable->currentRow();
    const int selectedOrderId =
        selectedRow >= 0 ? m_ordersTable->item(selectedRow, 0)->text().toInt() : -1;
    m_ordersTable->setRowCount(0);

    if (m_remoteOrdersLoaded) {
        for (const QJsonObject &order : m_remoteOrders) {
            const int orderId = order.value(QLatin1String("id")).toInt();
            const QString status = order.value(QLatin1String("status")).toString();
            const int row = m_ordersTable->rowCount();
            m_ordersTable->insertRow(row);
            m_ordersTable->setItem(row, 0, new QTableWidgetItem(QString::number(orderId)));
            m_ordersTable->setItem(
                row, 1,
                new QTableWidgetItem(order.value(QLatin1String("customer_username")).toString()));
            auto *statusItem = new QTableWidgetItem(OrderStatus::toPersian(status));
            statusItem->setData(Qt::UserRole, status);
            m_ordersTable->setItem(row, 2, statusItem);
            m_ordersTable->setItem(row, 3,
                                   new QTableWidgetItem(UiFormat::groupedNumber(
                                       order.value(QLatin1String("total_price")).toDouble())));
            const QString createdAt = order.value(QLatin1String("created_at")).toString();
            const QDateTime created =
                QDateTime::fromString(createdAt, QStringLiteral("yyyy-MM-dd hh:mm:ss"));
            m_ordersTable->setItem(
                row, 4,
                new QTableWidgetItem(created.isValid()
                                         ? created.toString(QStringLiteral("yyyy-MM-dd hh:mm"))
                                         : createdAt));
            const QString scheduledFor = order.value(QLatin1String("scheduled_for")).toString();
            const QDateTime pickup = QDateTime::fromString(scheduledFor, Qt::ISODate);
            m_ordersTable->setItem(
                row, 5,
                new QTableWidgetItem(scheduledFor.isEmpty()
                                         ? QStringLiteral("—")
                                         : (pickup.isValid()
                                                ? pickup.toString(QStringLiteral("MM-dd hh:mm"))
                                                : scheduledFor)));
            if (orderId == selectedOrderId)
                m_ordersTable->selectRow(row);
        }
        return;
    }

    const auto &orders = m_restaurant->getOrders();
    for (const auto &order : orders) {
        const int row = m_ordersTable->rowCount();
        m_ordersTable->insertRow(row);
        m_ordersTable->setItem(row, 0, new QTableWidgetItem(QString::number(order.id)));
        m_ordersTable->setItem(row, 1, new QTableWidgetItem(order.customerUsername));
        auto *statusItem = new QTableWidgetItem(OrderStatus::toPersian(order.status));
        statusItem->setData(Qt::UserRole, order.status);
        m_ordersTable->setItem(row, 2, statusItem);
        m_ordersTable->setItem(row, 3,
                               new QTableWidgetItem(UiFormat::groupedNumber(order.totalPrice)));
        m_ordersTable->setItem(
            row, 4,
            new QTableWidgetItem(order.createdAt.toString(QStringLiteral("yyyy-MM-dd hh:mm"))));
        const QString pickup = order.scheduledFor.isEmpty()
                                   ? QStringLiteral("—")
                                   : QDateTime::fromString(order.scheduledFor, Qt::ISODate)
                                         .toString(QStringLiteral("MM-dd hh:mm"));
        m_ordersTable->setItem(row, 5, new QTableWidgetItem(pickup));
        if (order.id == selectedOrderId)
            m_ordersTable->selectRow(row);
    }
}

//! The chat tab speaks per order: the picker lists every order the
//! kitchen currently has, Persian status included, and carries the
//! canonical order id in Qt::UserRole for the send handler.
void RestaurantWindow::refreshChatOrders()
{
    if (!m_chatOrderCombo)
        return;
    const int previous = m_chatOrderCombo->currentData().toInt();
    m_chatOrderCombo->clear();
    if (m_remoteOrdersLoaded) {
        for (const QJsonObject &order : m_remoteOrders) {
            const int orderId = order.value(QLatin1String("id")).toInt();
            m_chatOrderCombo->addItem(
                QStringLiteral("سفارش #%1 — %2")
                    .arg(orderId)
                    .arg(OrderStatus::toPersian(order.value(QLatin1String("status")).toString())),
                orderId);
        }
    } else {
        const auto &orders = m_restaurant->getOrders();
        for (const auto &order : orders) {
            m_chatOrderCombo->addItem(QStringLiteral("سفارش #%1 — %2")
                                          .arg(order.id)
                                          .arg(OrderStatus::toPersian(order.status)),
                                      order.id);
        }
    }
    // Keep the conversation the kitchen was following, if it is still
    // on the list; otherwise the picker lands on the newest order.
    const int restored = m_chatOrderCombo->findData(previous);
    if (restored >= 0)
        m_chatOrderCombo->setCurrentIndex(restored);
}

void RestaurantWindow::on_saveProfileButton_clicked()
{
    if (m_nameEdit->text().isEmpty() || m_typeEdit->text().isEmpty() ||
        m_locationEdit->text().isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("خطا"),
                             QStringLiteral("لطفاً تمام فیلدهای ضروری را پر کنید"));
        return;
    }
    m_restaurant->setName(m_nameEdit->text());
    m_restaurant->setType(m_typeEdit->text());
    m_restaurant->setLocation(m_locationEdit->text());
    m_restaurant->setPriceRange(m_priceRangeCombo->currentIndex() + 1);

    if (m_restaurant->saveProfileToDB())
        QMessageBox::information(this, QStringLiteral("موفقیت"),
                                 QStringLiteral("اطلاعات با موفقیت ذخیره شد"));
    else
        QMessageBox::critical(this, QStringLiteral("خطا"), QStringLiteral("خطا در ذخیره اطلاعات"));
}

void RestaurantWindow::on_addFoodButton_clicked()
{
    if (m_foodNameEdit->text().isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("خطا"),
                             QStringLiteral("لطفاً نام غذا را وارد کنید"));
        return;
    }
    bool priceOk = false;
    const double price = m_foodPriceEdit->text().toDouble(&priceOk);
    if (!priceOk || price <= 0) {
        QMessageBox::warning(this, QStringLiteral("خطا"),
                             QStringLiteral("قیمت وارد شده نامعتبر است"));
        return;
    }

    if (m_restaurant->addFood(m_foodNameEdit->text(), price, m_foodDescEdit->toPlainText())) {
        m_foodNameEdit->clear();
        m_foodPriceEdit->clear();
        m_foodDescEdit->clear();
        QMessageBox::information(this, QStringLiteral("موفقیت"),
                                 QStringLiteral("غذا با موفقیت اضافه شد"));
    } else {
        QMessageBox::critical(this, QStringLiteral("خطا"),
                              QStringLiteral("خطا در افزودن غذا به دیتابیس"));
    }
}

void RestaurantWindow::on_editFoodButton_clicked()
{
    const int row = m_menuTable->currentRow();
    if (row < 0)
        return;
    const int foodId = m_menuTable->item(row, 0)->text().toInt();
    bool priceOk = false;
    const double price = m_foodPriceEdit->text().toDouble(&priceOk);
    if (m_foodNameEdit->text().isEmpty() || !priceOk || price <= 0) {
        QMessageBox::warning(this, QStringLiteral("خطا"),
                             QStringLiteral("اطلاعات غذا را کامل و معتبر وارد کنید"));
        return;
    }
    if (m_restaurant->updateFood(foodId, m_foodNameEdit->text(), price,
                                 m_foodDescEdit->toPlainText()))
        QMessageBox::information(this, QStringLiteral("موفقیت"),
                                 QStringLiteral("غذا با موفقیت ویرایش شد"));
    else
        QMessageBox::critical(this, QStringLiteral("خطا"), QStringLiteral("خطا در ویرایش غذا"));
}

void RestaurantWindow::on_deleteFoodButton_clicked()
{
    const int row = m_menuTable->currentRow();
    if (row < 0)
        return;
    const int foodId = m_menuTable->item(row, 0)->text().toInt();
    if (m_restaurant->removeFood(foodId))
        QMessageBox::information(this, QStringLiteral("موفقیت"),
                                 QStringLiteral("غذا با موفقیت حذف شد"));
    else
        QMessageBox::critical(this, QStringLiteral("خطا"), QStringLiteral("خطا در حذف غذا"));
}

void RestaurantWindow::on_confirmOrderButton_clicked()
{
    const int row = m_ordersTable->currentRow();
    if (row < 0)
        return;
    const int orderId = m_ordersTable->item(row, 0)->text().toInt();

    NetworkManager &net = NetworkManager::instance();
    if (!net.isConnected() || !net.hasSession() || m_pendingStatusOrderId > 0) {
        QMessageBox::warning(this, QStringLiteral("عدم اتصال"),
                             QStringLiteral("برای تغییر وضعیت سفارش باید به سرور متصل باشید."));
        return;
    }
    m_pendingStatusOrderId = orderId;
    m_pendingStatusValue = QString(OrderStatus::Confirmed);
    net.sendJson(QJsonObject{{QStringLiteral("command"), QStringLiteral("update_order_status")},
                             {QStringLiteral("order_id"), orderId},
                             {QStringLiteral("new_status"), m_pendingStatusValue}});
}

void RestaurantWindow::on_shipOrderButton_clicked()
{
    const int row = m_ordersTable->currentRow();
    if (row < 0)
        return;
    const int orderId = m_ordersTable->item(row, 0)->text().toInt();

    NetworkManager &net = NetworkManager::instance();
    if (!net.isConnected() || !net.hasSession() || m_pendingStatusOrderId > 0) {
        QMessageBox::warning(this, QStringLiteral("عدم اتصال"),
                             QStringLiteral("برای تغییر وضعیت سفارش باید به سرور متصل باشید."));
        return;
    }
    m_pendingStatusOrderId = orderId;
    m_pendingStatusValue = QString(OrderStatus::Shipped);
    net.sendJson(QJsonObject{{QStringLiteral("command"), QStringLiteral("update_order_status")},
                             {QStringLiteral("order_id"), orderId},
                             {QStringLiteral("new_status"), m_pendingStatusValue}});
}

void RestaurantWindow::on_rejectOrderButton_clicked()
{
    const int row = m_ordersTable->currentRow();
    if (row < 0)
        return;
    const int orderId = m_ordersTable->item(row, 0)->text().toInt();

    NetworkManager &net = NetworkManager::instance();
    if (!net.isConnected() || !net.hasSession() || m_pendingStatusOrderId > 0) {
        QMessageBox::warning(this, QStringLiteral("عدم اتصال"),
                             QStringLiteral("برای تغییر وضعیت سفارش باید به سرور متصل باشید."));
        return;
    }
    const auto answer = QMessageBox::question(
        this, QStringLiteral("رد سفارش"),
        QStringLiteral(
            "سفارش #%1 رد شود؟\nاین کار برگشت‌پذیر نیست؛ اگر مشتری با کیف پول "
            "پرداخت کرده باشد، مبلغ به‌طور خودکار به او برمی‌گردد.")
            .arg(UiFormat::persianNumber(orderId)),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes)
        return;

    m_pendingStatusOrderId = orderId;
    m_pendingStatusValue = QString(OrderStatus::Cancelled);
    net.sendJson(QJsonObject{{QStringLiteral("command"), QStringLiteral("update_order_status")},
                             {QStringLiteral("order_id"), orderId},
                             {QStringLiteral("new_status"), m_pendingStatusValue}});
}
