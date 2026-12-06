#include "profilepanel.h"
#include "uiformat.h"
#include "databasehandler.h"
#include "networkmanager.h"
#include "orderstatus.h"
#include "toast.h"
#include "uiicons.h"

#include <QDebug>
#include <QFormLayout>
#include <QFrame>
#include <QJsonArray>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTextEdit>
#include <QVBoxLayout>

ProfilePanel::ProfilePanel(DataBaseHandler *dbHandler, int userId, const QString &username,
                           QWidget *parent)
    : QWidget(parent), m_dbHandler(dbHandler), m_userId(userId), m_username(username)
{
    setLayoutDirection(Qt::RightToLeft);
    resize(920, 660);
    setMinimumSize(780, 560);
    setWindowTitle(QStringLiteral("پروفایل کاربری"));
    NetworkManager &net = NetworkManager::instance();
    connect(&net, &NetworkManager::jsonReceived, this, &ProfilePanel::onServerJsonReceived);
    connect(&net, &NetworkManager::sessionEstablished, this,
            [this](bool success, const QString &role, int) {
                if (success && role == QLatin1String("customer")) {
                    refreshHistory();
                    refreshWallet();
                }
            });
    setupUi();
}

void ProfilePanel::refreshHistory()
{
    if (!m_historyList || !m_dbHandler)
        return;

    NetworkManager &net = NetworkManager::instance();
    if (net.isConnected() && net.hasSession()) {
        m_historyList->clear();
        m_historyList->addItem(QStringLiteral("در حال دریافت تاریخچه از سرور…"));
        net.sendJson(QJsonObject{{QStringLiteral("command"), QStringLiteral("get_my_orders")}});
        return;
    }

    m_historyList->clear();

    // Only THIS customer's orders (the old build listed every order in
    // the database for every user).
    QSqlQuery query = m_dbHandler->getOrdersForCustomer(m_userId);
    while (query.next()) {
        const int orderId = query.value(QStringLiteral("id")).toInt();
        const QString status = query.value(QStringLiteral("status")).toString();
        const QString restaurant = query.value(QStringLiteral("restaurant_name")).toString();
        const QString payment = query.value(QStringLiteral("payment_method")).toString();
        const double discount = query.value(QStringLiteral("discount")).toDouble();

        QString displayText =
            QStringLiteral("سفارش #%1 — %2 — %3 — وضعیت: %4")
                .arg(UiFormat::persianNumber(orderId), restaurant,
                     UiFormat::price(query.value(QStringLiteral("total_price")).toDouble()),
                     OrderStatus::toPersian(status));
        const QString scheduledFor = query.value(QStringLiteral("scheduled_for")).toString();
        if (!scheduledFor.isEmpty()) {
            const QDateTime pickup = QDateTime::fromString(scheduledFor, Qt::ISODate);
            displayText +=
                QStringLiteral(" — تحویل رزروشده: %1")
                    .arg(pickup.isValid() ? pickup.toString(QStringLiteral("MM-dd hh:mm"))
                                          : scheduledFor);
        }
        if (discount > 0)
            displayText += QStringLiteral(" — تخفیف: %1").arg(UiFormat::price(discount));
        if (payment == QLatin1String("wallet"))
            displayText += QStringLiteral(" — کیف پول");
        auto *item = new QListWidgetItem(displayText, m_historyList);
        item->setData(Qt::UserRole, orderId);
    }
}

void ProfilePanel::refreshWallet()
{
    if (!m_dbHandler)
        return;
    NetworkManager &net = NetworkManager::instance();
    if (net.isConnected() && net.hasSession()) {
        if (m_walletBalanceLabel)
            m_walletBalanceLabel->setText(QStringLiteral("در حال دریافت موجودی…"));
        if (m_walletTxList)
            m_walletTxList->clear();
        net.sendJson(QJsonObject{{QStringLiteral("command"), QStringLiteral("get_wallet_balance")},
                                 {QStringLiteral("user_id"), m_userId}});
        net.sendJson(
            QJsonObject{{QStringLiteral("command"), QStringLiteral("get_wallet_transactions")},
                        {QStringLiteral("user_id"), m_userId}});
        return;
    }
    if (m_walletBalanceLabel)
        m_walletBalanceLabel->setText(UiFormat::price(m_dbHandler->getWalletBalance(m_userId)));
    if (m_walletTxList) {
        m_walletTxList->clear();
        QSqlQuery tx = m_dbHandler->getWalletTransactions(m_userId);
        while (tx.next()) {
            const double amount = tx.value(QStringLiteral("amount")).toDouble();
            const QString kind = tx.value(QStringLiteral("kind")).toString();
            const int orderId = tx.value(QStringLiteral("order_id")).toInt();
            QString text = UiFormat::walletEntry(kind, amount, orderId);
            text += QStringLiteral("  (%1)").arg(tx.value(QStringLiteral("created_at")).toString());
            m_walletTxList->addItem(text);
        }
    }
}

void ProfilePanel::onServerJsonReceived(const QJsonObject &response)
{
    const QString command = response.value(QLatin1String("command")).toString();
    if (command == QLatin1String("get_my_orders") &&
        response.value(QLatin1String("success")).toBool()) {
        m_remoteOrders.clear();
        if (m_historyList)
            m_historyList->clear();
        const QJsonArray orders = response.value(QLatin1String("data")).toArray();
        for (const QJsonValue &value : orders) {
            const QJsonObject order = value.toObject();
            const int orderId = order.value(QLatin1String("id")).toInt();
            if (orderId <= 0)
                continue;
            m_remoteOrders.insert(orderId, order);

            QString displayText =
                QStringLiteral("سفارش #%1 — %2 — %3 — وضعیت: %4")
                    .arg(UiFormat::persianNumber(orderId),
                         order.value(QLatin1String("restaurant_name")).toString(),
                         UiFormat::price(order.value(QLatin1String("total_price")).toDouble()),
                         OrderStatus::toPersian(order.value(QLatin1String("status")).toString()));
            const QString scheduledFor = order.value(QLatin1String("scheduled_for")).toString();
            if (!scheduledFor.isEmpty())
                displayText += QStringLiteral(" — تحویل رزروشده: %1").arg(scheduledFor);
            const double discount = order.value(QLatin1String("discount")).toDouble();
            if (discount > 0.0)
                displayText += QStringLiteral(" — تخفیف: %1").arg(UiFormat::price(discount));
            if (order.value(QLatin1String("payment_method")).toString() == QLatin1String("wallet"))
                displayText += QStringLiteral(" — کیف پول");
            auto *item = new QListWidgetItem(displayText, m_historyList);
            item->setData(Qt::UserRole, orderId);
        }
        if (m_historyList && orders.isEmpty())
            m_historyList->addItem(
                QStringLiteral("هنوز سفارشی ثبت نکرده‌اید."));
        return;
    }

    if (command == QLatin1String("get_wallet_balance") && m_walletBalanceLabel) {
        m_walletBalanceLabel->setText(
            UiFormat::price(response.value(QLatin1String("balance")).toDouble()));
        return;
    }

    if (command == QLatin1String("get_wallet_transactions") && m_walletTxList &&
        response.value(QLatin1String("success")).toBool()) {
        m_walletTxList->clear();
        const QJsonArray transactions = response.value(QLatin1String("data")).toArray();
        for (const QJsonValue &value : transactions) {
            const QJsonObject tx = value.toObject();
            const double amount = tx.value(QLatin1String("amount")).toDouble();
            const int orderId = tx.value(QLatin1String("order_id")).toInt();
            const QString kind = tx.value(QLatin1String("kind")).toString();
            QString text = UiFormat::walletEntry(kind, amount, orderId);
            text += QStringLiteral(" (%1)").arg(tx.value(QLatin1String("created_at")).toString());
            m_walletTxList->addItem(text);
        }
        return;
    }

    if (command == QLatin1String("update_order_status") && m_pendingStatusOrderId > 0) {
        const int orderId = m_pendingStatusOrderId;
        const QString requested = m_pendingStatusValue;
        m_pendingStatusOrderId = -1;
        m_pendingStatusValue.clear();
        if (response.value(QLatin1String("success")).toBool()) {
            if (m_remoteOrders.contains(orderId)) {
                QJsonObject order = m_remoteOrders.value(orderId);
                order[QLatin1String("status")] = requested;
                m_remoteOrders.insert(orderId, order);
            }
            loadOrderDetails(orderId);
            if (requested == OrderStatus::Cancelled) {
                const double refunded = response.value(QLatin1String("refunded")).toDouble();
                Toast::show(this,
                            refunded > 0.0
                                ? QStringLiteral("سفارش لغو شد — %1 به کیف پول شما برگشت")
                                      .arg(UiFormat::price(refunded))
                                : QStringLiteral("سفارش لغو شد."),
                            Toast::Kind::Success, 5000);
                refreshHistory();
                refreshWallet();
            }
        } else {
            QMessageBox::warning(this, QStringLiteral("خطا"),
                                 response.value(QLatin1String("message")).toString().isEmpty()
                                     ? QStringLiteral("سرور تغییر وضعیت سفارش را نپذیرفت.")
                                     : response.value(QLatin1String("message")).toString());
            loadOrderDetails(orderId);
        }
        return;
    }

    if (command == QLatin1String("submit_review") && m_pendingReviewOrderId > 0) {
        const int orderId = m_pendingReviewOrderId;
        m_pendingReviewOrderId = -1;
        if (response.value(QLatin1String("success")).toBool()) {
            if (m_remoteOrders.contains(orderId)) {
                QJsonObject order = m_remoteOrders.value(orderId);
                order[QLatin1String("review_submitted")] = true;
                m_remoteOrders.insert(orderId, order);
            }
            loadOrderDetails(orderId);
            QMessageBox::information(this, QStringLiteral("ثبت نظر"),
                                     QStringLiteral("نظر شما با موفقیت ثبت شد."));
        } else {
            loadOrderDetails(orderId);
            QMessageBox::warning(this, QStringLiteral("ثبت نظر"),
                                 QStringLiteral("سرور نتوانست نظر را ثبت کند."));
        }
        return;
    }

    if (response.value(QLatin1String("type")).toString() ==
        QLatin1String("order_status_update_notification")) {
        const QJsonObject data = response.value(QLatin1String("data")).toObject();
        const int orderId = data.value(QLatin1String("order_id")).toInt();
        if (m_remoteOrders.contains(orderId)) {
            QJsonObject order = m_remoteOrders.value(orderId);
            order[QLatin1String("status")] = data.value(QLatin1String("new_status")).toString();
            m_remoteOrders.insert(orderId, order);
            if (orderId == m_currentOrderId)
                loadOrderDetails(orderId);
        }
    }
}

void ProfilePanel::setupUi()
{
    auto *rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(24, 22, 24, 24);
    rootLayout->setSpacing(16);

    auto *header = new QFrame(this);
    header->setObjectName(QStringLiteral("sectionPanel"));
    auto *headerLayout = new QVBoxLayout(header);
    headerLayout->setContentsMargins(20, 16, 20, 16);
    headerLayout->setSpacing(4);
    auto *title = new QLabel(QStringLiteral("پروفایل و حساب کاربری"), header);
    title->setObjectName(QStringLiteral("pageHeaderTitle"));
    QString subtitleText = QStringLiteral("تاریخچه سفارش‌ها، کیف پول و");
    subtitleText += QStringLiteral(" اطلاعات حساب خود را مدیریت کنید.");
    auto *subtitle = new QLabel(subtitleText, header);
    subtitle->setObjectName(QStringLiteral("pageHeaderSubtitle"));
    headerLayout->addWidget(title);
    headerLayout->addWidget(subtitle);
    rootLayout->addWidget(header);

    auto *mainLayout = new QHBoxLayout;
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(16);

    m_navigationList = new QListWidget(this);
    m_navigationList->setObjectName(QStringLiteral("profileNavigation"));
    m_navigationList->setFixedWidth(205);
    m_navigationList->setSpacing(3);
    m_navigationList->addItem(QStringLiteral("تاریخچه سفارشات"));
    m_navigationList->addItem(QStringLiteral("کیف پول"));
    m_navigationList->addItem(QStringLiteral("تنظیمات پروفایل"));

    m_contentStack = new QStackedWidget(this);
    m_contentStack->addWidget(createHistoryPage());     // index 0
    m_contentStack->addWidget(createWalletPage());      // index 1
    m_contentStack->addWidget(createSettingsPage());    // index 2
    m_contentStack->addWidget(createOrderDetailPage()); // index 3

    m_contentStack->setObjectName(QStringLiteral("profileContentStack"));
    mainLayout->addWidget(m_navigationList);
    mainLayout->addWidget(m_contentStack, 1);
    rootLayout->addLayout(mainLayout, 1);

    connect(m_navigationList, &QListWidget::currentRowChanged, this, [this](int index) {
        if (index < 0)
            return;
        m_navigationList->setVisible(true);
        if (index == 0)
            refreshHistory();
        else if (index == 1)
            refreshWallet();
        m_contentStack->setCurrentIndex(index);
    });

    m_navigationList->setCurrentRow(0);
    refreshHistory();
}

QWidget *ProfilePanel::createHistoryPage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    m_historyList = new QListWidget(page);
    layout->addWidget(new QLabel(QStringLiteral("تاریخچه سفارشات شما:"), page));
    layout->addWidget(m_historyList);

    auto *reorderButton = new QPushButton(QStringLiteral("سفارش دوباره"), page);
    reorderButton->setEnabled(false);
    layout->addWidget(reorderButton);

    connect(m_historyList, &QListWidget::itemClicked, this,
            [this](QListWidgetItem *item) { loadOrderDetails(item->data(Qt::UserRole).toInt()); });
    connect(m_historyList, &QListWidget::itemSelectionChanged, this, [this, reorderButton]() {
        reorderButton->setEnabled(m_historyList->currentItem() != nullptr);
    });
    connect(reorderButton, &QPushButton::clicked, this, &ProfilePanel::reorderSelectedOrder);
    return page;
}

//! Push every dish of the selected order back into the shopping cart.
void ProfilePanel::reorderSelectedOrder()
{
    auto *item = m_historyList->currentItem();
    if (!item || !m_dbHandler)
        return;
    const int orderId = item->data(Qt::UserRole).toInt();

    if (m_remoteOrders.contains(orderId)) {
        const QJsonObject order = m_remoteOrders.value(orderId);
        const int restaurantId = order.value(QLatin1String("restaurant_id")).toInt();
        int added = 0;
        for (const QJsonValue &value : order.value(QLatin1String("items")).toArray()) {
            const QJsonObject row = value.toObject();
            QJsonObject foodData{
                {QStringLiteral("id"), row.value(QLatin1String("food_id")).toInt()},
                {QStringLiteral("name"), row.value(QLatin1String("food_name")).toString()},
                {QStringLiteral("price"), row.value(QLatin1String("price_per_item")).toDouble()},
                {QStringLiteral("restaurant_id"), restaurantId}};
            emit reorderRequested(foodData, row.value(QLatin1String("quantity")).toInt());
            ++added;
        }
        if (added > 0)
            QMessageBox::information(this, QStringLiteral("سفارش دوباره"),
                                     QStringLiteral("%1 آیتم به سبد خرید اضافه شد.").arg(added));
        return;
    }

    int restaurantId = -1;
    QSqlQuery orderQuery = m_dbHandler->getOrderDetails(orderId);
    if (orderQuery.next())
        restaurantId = orderQuery.value(QStringLiteral("restaurant_id")).toInt();
    if (restaurantId <= 0)
        return;

    QSqlQuery itemsQuery = m_dbHandler->getOrderItems(orderId);
    int added = 0;
    while (itemsQuery.next()) {
        QJsonObject foodData;
        foodData[QLatin1String("id")] = itemsQuery.value(QStringLiteral("food_id")).toInt();
        foodData[QLatin1String("name")] = itemsQuery.value(QStringLiteral("food_name")).toString();
        foodData[QLatin1String("price")] =
            itemsQuery.value(QStringLiteral("price_per_item")).toDouble();
        foodData[QLatin1String("restaurant_id")] = restaurantId;
        emit reorderRequested(foodData, itemsQuery.value(QStringLiteral("quantity")).toInt());
        ++added;
    }

    if (added > 0)
        QMessageBox::information(
            this, QStringLiteral("سفارش دوباره"),
            QStringLiteral("%1 آیتم به سبد خرید اضافه شد\n"
                           "از دکمه سبد خرید می‌توانید checkout کنید.")
                .arg(added));
}

QWidget *ProfilePanel::createWalletPage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setSpacing(10);

    auto *balanceBox = new QGroupBox(QStringLiteral("موجودی کیف پول"), page);
    auto *balanceLayout = new QVBoxLayout(balanceBox);
    m_walletBalanceLabel = new QLabel(UiFormat::price(0), balanceBox);
    m_walletBalanceLabel->setObjectName(QStringLiteral("walletBalanceLabel"));
    m_walletBalanceLabel->setAlignment(Qt::AlignCenter);
    m_walletBalanceLabel->setStyleSheet(QStringLiteral("font-size: 22px; font-weight: bold;"));
    balanceLayout->addWidget(m_walletBalanceLabel);

    auto *chargeButton =
        new QPushButton(QStringLiteral("شارژ کیف پول (درگاه پرداخت هنوز فعال نیست)"), balanceBox);
    chargeButton->setToolTip(QStringLiteral("شارژ کیف پول تا اتصال درگاه پرداخت غیرفعال است."));
    chargeButton->setEnabled(false);
    balanceLayout->addWidget(chargeButton);
    layout->addWidget(balanceBox);

    layout->addWidget(new QLabel(QStringLiteral("آخرین تراکنش‌ها:"), page));
    m_walletTxList = new QListWidget(page);
    layout->addWidget(m_walletTxList, 1);


    return page;
}

QWidget *ProfilePanel::createSettingsPage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);

    auto *form = new QFormLayout;
    form->setContentsMargins(20, 20, 20, 20);
    m_nameEdit = new QLineEdit;
    m_addressEdit = new QLineEdit;
    m_addressEdit->setPlaceholderText(QStringLiteral("مثلاً: دانشکده کامپیوتر، طبقه ۲"));
    form->addRow(QStringLiteral("نام نمایشی:"), m_nameEdit);
    form->addRow(QStringLiteral("آدرس:"), m_addressEdit);
    layout->addLayout(form);

    auto *saveButton = new QPushButton(QStringLiteral("ذخیره تغییرات"), page);
    layout->addWidget(saveButton);
    layout->addStretch();

    // The old settings page created its fields inside the function body
    // and never connected the button - nothing was ever saved.
    QSqlQuery details = m_dbHandler->getUserDetails(m_userId);
    if (details.next()) {
        // v2.18: the field is the display name; the login name is not
        // editable here (it used to be renamed by mistake on save).
        const QString displayName = details.value(QStringLiteral("name")).toString();
        m_nameEdit->setText(displayName.isEmpty()
                                ? details.value(QStringLiteral("username")).toString()
                                : displayName);
        m_addressEdit->setText(details.value(QStringLiteral("address")).toString());
    }
    m_nameEdit->setMaxLength(60);
    m_addressEdit->setMaxLength(300);

    connect(saveButton, &QPushButton::clicked, this, [this]() {
        const QString newName = m_nameEdit->text().trimmed();
        if (newName.isEmpty() ||
            !m_dbHandler->updateDisplayProfile(m_userId, newName, m_addressEdit->text())) {
            QMessageBox::warning(
                this, QStringLiteral("خطا"),
                QStringLiteral("ذخیره اطلاعات ناموفق بود؛ نام نمایشی نباید خالی باشد."));
            return;
        }
        QMessageBox::information(
            this, QStringLiteral("ذخیره شد"),
            QStringLiteral("اطلاعات پروفایل به‌روزرسانی شد."));
    });

    return page;
}

QWidget *ProfilePanel::createOrderDetailPage()
{
    auto *page = new QWidget();
    auto *mainLayout = new QVBoxLayout(page);
    mainLayout->setSpacing(8);

    auto *backButton = new QPushButton(QStringLiteral("بازگشت به لیست"), page);
    connect(backButton, &QPushButton::clicked, this, [this]() {
        refreshHistory();
        m_contentStack->setCurrentIndex(0);
        m_navigationList->setVisible(true);
    });

    auto *orderIdLabel = new QLabel(QStringLiteral("سفارش: -"), page);
    orderIdLabel->setObjectName(QStringLiteral("orderIdLabel"));
    orderIdLabel->setStyleSheet(QStringLiteral("font-weight: bold; font-size: 15px;"));

    auto *statusLabel = new QLabel(QStringLiteral("وضعیت: -"), page);
    statusLabel->setObjectName(QStringLiteral("statusLabel"));

    auto *paymentLabel = new QLabel(QStringLiteral("پرداخت: -"), page);
    paymentLabel->setObjectName(QStringLiteral("paymentLabel"));

    auto *itemsList = new QListWidget(page);
    itemsList->setObjectName(QStringLiteral("itemsList"));
    itemsList->setMaximumHeight(110);

    auto *deliveredButton = new QPushButton(QStringLiteral("دریافت کردم"), page);
    deliveredButton->setObjectName(QStringLiteral("deliveredButton"));
    deliveredButton->setVisible(false);
    connect(deliveredButton, &QPushButton::clicked, this, &ProfilePanel::markOrderDelivered);

    // v2.18: the server always allowed a customer to cancel a pending
    // order, but no screen offered it.  Only shown while the kitchen has
    // not accepted the order yet - the same rule the server enforces.
    auto *cancelOrderButton = new QPushButton(QStringLiteral("لغو سفارش"), page);
    cancelOrderButton->setObjectName(QStringLiteral("cancelOrderButton"));
    UiIcons::setStyleClass(cancelOrderButton, QStringLiteral("danger"));
    cancelOrderButton->setVisible(false);
    connect(cancelOrderButton, &QPushButton::clicked, this, &ProfilePanel::cancelCurrentOrder);

    auto *chatHistory = new QTextEdit(page);
    chatHistory->setReadOnly(true);
    chatHistory->setObjectName(QStringLiteral("chatHistory"));
    chatHistory->setPlaceholderText(QStringLiteral(
        "گفت‌وگوی این سفارش با رستوران اینجا نمایش داده می‌شود…"));
    m_trackerChatHistory = chatHistory; // lives as long as the panel does

    auto *messageInput = new QLineEdit(page);
    messageInput->setPlaceholderText(QStringLiteral("پیام خود را بنویسید…"));
    messageInput->setObjectName(QStringLiteral("messageInput"));

    auto *sendButton = new QPushButton(QStringLiteral("ارسال"), page);
    connect(sendButton, &QPushButton::clicked, this, [this, messageInput, chatHistory]() {
        if (messageInput->text().isEmpty() || m_currentOrderId == -1)
            return;
        // v2.13: the server stamps the sender from the session and only
        // the order's restaurant ever receives the line.
        QJsonObject chatRequest;
        chatRequest[QLatin1String("command")] = QLatin1String("send_chat_message");
        chatRequest[QLatin1String("order_id")] = m_currentOrderId;
        chatRequest[QLatin1String("message_text")] = messageInput->text();
        NetworkManager::instance().sendJson(chatRequest);
        chatHistory->append(QStringLiteral("شما: %1").arg(messageInput->text()));
        messageInput->clear();
    });

    auto *ratingBox = new QGroupBox(QStringLiteral("ثبت امتیاز و نظر"), page);
    ratingBox->setObjectName(QStringLiteral("ratingBox"));
    ratingBox->setVisible(false);
    auto *ratingLayout = new QFormLayout(ratingBox);
    auto *ratingSpinBox = new QSpinBox(ratingBox);
    ratingSpinBox->setRange(1, 5);
    ratingSpinBox->setValue(5);
    ratingSpinBox->setSuffix(QStringLiteral(" ستاره"));
    auto *reviewTextEdit = new QTextEdit(ratingBox);
    reviewTextEdit->setPlaceholderText(QStringLiteral("نظر خود را بنویسید…"));
    reviewTextEdit->setMaximumHeight(70);
    auto *submitReviewButton = new QPushButton(QStringLiteral("ثبت نهایی نظر"), ratingBox);
    connect(submitReviewButton, &QPushButton::clicked, this,
            [this, ratingSpinBox, reviewTextEdit, submitReviewButton]() {
                if (m_pendingReviewOrderId > 0)
                    return;
                NetworkManager &net = NetworkManager::instance();
                if (!net.isConnected() || !net.hasSession()) {
                    QMessageBox::warning(this, QStringLiteral("عدم اتصال"),
                                         QStringLiteral("برای ثبت نظر باید به سرور متصل باشید."));
                    return;
                }
                m_pendingReviewOrderId = m_currentOrderId;
                m_pendingReviewRating = ratingSpinBox->value();
                m_pendingReviewText = reviewTextEdit->toPlainText().trimmed();
                submitReviewButton->setEnabled(false);
                net.sendJson(
                    QJsonObject{{QStringLiteral("command"), QStringLiteral("submit_review")},
                                {QStringLiteral("order_id"), m_currentOrderId},
                                {QStringLiteral("rating"), m_pendingReviewRating},
                                {QStringLiteral("review_text"), m_pendingReviewText}});
            });
    ratingLayout->addRow(QStringLiteral("امتیاز شما:"), ratingSpinBox);
    ratingLayout->addRow(QStringLiteral("متن نظر:"), reviewTextEdit);
    ratingLayout->addRow(submitReviewButton);

    mainLayout->addWidget(backButton);
    mainLayout->addWidget(orderIdLabel);
    mainLayout->addWidget(statusLabel);
    mainLayout->addWidget(paymentLabel);
    mainLayout->addWidget(new QLabel(QStringLiteral("اقلام سفارش:"), page));
    mainLayout->addWidget(itemsList);
    mainLayout->addWidget(deliveredButton);
    mainLayout->addWidget(cancelOrderButton);
    mainLayout->addWidget(new QLabel(QStringLiteral("گفت‌وگو با رستوران:"), page));
    mainLayout->addWidget(chatHistory, 1);
    mainLayout->addWidget(messageInput);
    mainLayout->addWidget(sendButton);
    mainLayout->addWidget(ratingBox);

    return page;
}

//! A line the server forwarded for one of this customer's chat rooms.
//! Only the order that is open on the detail page is rendered; the
//! sender name comes from the server, stamped from the session.
void ProfilePanel::appendIncomingChat(int orderId, const QString &sender, const QString &message)
{
    if (orderId != m_currentOrderId || !m_trackerChatHistory)
        return;
    m_trackerChatHistory->append(QStringLiteral("%1: %2").arg(sender, message));
}

void ProfilePanel::loadOrderDetails(int orderId)
{
    if (orderId <= 0)
        return;
    m_currentOrderId = orderId;
    m_currentRating = 0;
    QString status;
    QString paymentMethod;
    double discount = 0.0;
    QString couponCode;
    bool alreadyReviewed = false;
    QJsonObject remoteOrder;
    if (m_remoteOrders.contains(orderId)) {
        remoteOrder = m_remoteOrders.value(orderId);
        status = remoteOrder.value(QLatin1String("status")).toString();
        m_currentRestaurantId = remoteOrder.value(QLatin1String("restaurant_id")).toInt();
        alreadyReviewed = remoteOrder.value(QLatin1String("review_submitted")).toBool();
        paymentMethod = remoteOrder.value(QLatin1String("payment_method")).toString();
        discount = remoteOrder.value(QLatin1String("discount")).toDouble();
        couponCode = remoteOrder.value(QLatin1String("coupon_code")).toString();
    } else {
        QSqlQuery orderQuery = m_dbHandler->getOrderDetails(orderId);
        if (orderQuery.next()) {
            status = orderQuery.value(QStringLiteral("status")).toString();
            m_currentRestaurantId = orderQuery.value(QStringLiteral("restaurant_id")).toInt();
            alreadyReviewed = orderQuery.value(QStringLiteral("review_submitted")).toInt() == 1;
            paymentMethod = orderQuery.value(QStringLiteral("payment_method")).toString();
            discount = orderQuery.value(QStringLiteral("discount")).toDouble();
            couponCode = orderQuery.value(QStringLiteral("coupon_code")).toString();
        } else {
            m_currentRestaurantId = -1;
            return;
        }
    }

    QWidget *detailPage = m_contentStack->widget(3);
    if (!detailPage || !m_dbHandler)
        return;

    auto *idLabel = detailPage->findChild<QLabel *>(QStringLiteral("orderIdLabel"));
    auto *statusLabel = detailPage->findChild<QLabel *>(QStringLiteral("statusLabel"));
    auto *paymentLabel = detailPage->findChild<QLabel *>(QStringLiteral("paymentLabel"));
    auto *itemsList = detailPage->findChild<QListWidget *>(QStringLiteral("itemsList"));
    auto *deliveredButton = detailPage->findChild<QPushButton *>(QStringLiteral("deliveredButton"));
    auto *cancelOrderButton =
        detailPage->findChild<QPushButton *>(QStringLiteral("cancelOrderButton"));

    idLabel->setText(QStringLiteral("سفارش شماره: %1").arg(orderId));
    statusLabel->setText(QStringLiteral("وضعیت: %1").arg(OrderStatus::toPersian(status)));

    QString paymentText = (paymentMethod == QLatin1String("wallet"))
                              ? QStringLiteral("پرداخت: کیف پول")
                              : QStringLiteral("پرداخت: نقدی");
    if (discount > 0)
        paymentText +=
            QStringLiteral(" — تخفیف (%1): %2").arg(couponCode, UiFormat::price(discount));
    paymentLabel->setText(paymentText);

    // Single pass over the items (the old build had a nested duplicate
    // loop that appended every item twice).
    itemsList->clear();
    if (!remoteOrder.isEmpty()) {
        const QJsonArray remoteItems = remoteOrder.value(QLatin1String("items")).toArray();
        for (const QJsonValue &value : remoteItems) {
            const QJsonObject item = value.toObject();
            const QString name = item.value(QLatin1String("food_name")).toString();
            const int quantity = item.value(QLatin1String("quantity")).toInt();
            const double price = item.value(QLatin1String("price_per_item")).toDouble();
            itemsList->addItem(QStringLiteral("%1 × %2 — %3")
                                   .arg(name, UiFormat::persianNumber(quantity),
                                        UiFormat::price(price * quantity)));
        }
    } else {
        QSqlQuery itemsQuery = m_dbHandler->getOrderItems(orderId);
        while (itemsQuery.next()) {
            const QString name = itemsQuery.value(QStringLiteral("food_name")).toString();
            const int quantity = itemsQuery.value(QStringLiteral("quantity")).toInt();
            const double price = itemsQuery.value(QStringLiteral("price_per_item")).toDouble();
            itemsList->addItem(QStringLiteral("%1 × %2 — %3")
                                   .arg(name, UiFormat::persianNumber(quantity),
                                        UiFormat::price(price * quantity)));
        }
    }

    const bool canConfirmDelivery = (status == OrderStatus::Shipped);
    deliveredButton->setVisible(canConfirmDelivery);
    if (cancelOrderButton)
        cancelOrderButton->setVisible(status == OrderStatus::Pending);

    auto *ratingBox = detailPage->findChild<QGroupBox *>(QStringLiteral("ratingBox"));
    if (ratingBox) {
        const bool isDelivered = (status == OrderStatus::Delivered);
        ratingBox->setVisible(isDelivered);
        ratingBox->setEnabled(isDelivered && !alreadyReviewed);
        if (isDelivered && alreadyReviewed)
            ratingBox->setTitle(QStringLiteral("نظر شما قبلاً ثبت شده"));
    }

    m_contentStack->setCurrentIndex(3);
    m_navigationList->setVisible(false);
}

void ProfilePanel::markOrderDelivered()
{
    requestStatusChange(QString(OrderStatus::Delivered));
}

void ProfilePanel::cancelCurrentOrder()
{
    if (m_currentOrderId <= 0 || m_pendingStatusOrderId > 0)
        return;
    const auto answer = QMessageBox::question(
        this, QStringLiteral("لغو سفارش"),
        QStringLiteral(
            "سفارش #%1 لغو شود؟\nاگر هزینه را از کیف پول پرداخت کرده‌اید، "
            "مبلغ بلافاصله به کیف پول شما برمی‌گردد.")
            .arg(UiFormat::persianNumber(m_currentOrderId)),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer == QMessageBox::Yes)
        requestStatusChange(QString(OrderStatus::Cancelled));
}

void ProfilePanel::requestStatusChange(const QString &newStatus)
{
    if (m_currentOrderId <= 0 || m_pendingStatusOrderId > 0)
        return;

    NetworkManager &net = NetworkManager::instance();
    if (!net.isConnected() || !net.hasSession()) {
        QMessageBox::warning(this, QStringLiteral("عدم اتصال"),
                             QStringLiteral("برای تغییر وضعیت سفارش باید به سرور متصل باشید."));
        return;
    }

    m_pendingStatusOrderId = m_currentOrderId;
    m_pendingStatusValue = newStatus;
    net.sendJson(QJsonObject{{QStringLiteral("command"), QStringLiteral("update_order_status")},
                             {QStringLiteral("order_id"), m_currentOrderId},
                             {QStringLiteral("new_status"), newStatus}});
}
