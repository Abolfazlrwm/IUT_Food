#include "checkoutdialog.h"
#include "ui_checkoutdialog.h"

#include "databasehandler.h"
#include "networkmanager.h"
#include "shoppingcart.h"
#include "uiformat.h"
#include "uiicons.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QDateTimeEdit>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRadioButton>
#include <QStyle>
#include <QTimer>
#include <QUuid>

namespace {

void repolish(QWidget *widget)
{
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
}

} // namespace

CheckoutDialog::CheckoutDialog(ShoppingCart *cart, int userId, DataBaseHandler *dbHandler,
                               QWidget *parent)
    : QDialog(parent), ui(new Ui::CheckoutDialog), m_dbHandler(dbHandler), m_userId(userId)
{
    ui->setupUi(this);
    resize(560, 740);

    // Persian captions for the standard buttons.
    if (auto *okButton = ui->buttonBox->button(QDialogButtonBox::Ok))
        okButton->setText(QStringLiteral("پرداخت و ثبت سفارش"));
    if (auto *cancelButton = ui->buttonBox->button(QDialogButtonBox::Cancel)) {
        cancelButton->setText(QStringLiteral("انصراف"));
        UiIcons::setStyleClass(cancelButton, QStringLiteral("ghost"));
    }

    const QString kitchen = cart->restaurantName();
    ui->kitchenLabel->setText(
        kitchen.isEmpty() ? QStringLiteral("بازبینی اقلام، کد تخفیف و روش پرداخت")
                          : QStringLiteral("سفارش از «%1» — بازبینی اقلام و پرداخت").arg(kitchen));

    // ---- receipt lines ----------------------------------------------------
    m_baseTotal = cart->getTotalPrice();
    const auto &items = cart->getItems();
    for (const CartItem &cartItem : items) {
        auto *row = new QWidget;
        row->setObjectName(QStringLiteral("receiptRow"));
        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(2, 4, 2, 4);
        auto *name = new QLabel(QStringLiteral("%1  × %2")
                                    .arg(cartItem.foodData.value(QLatin1String("name")).toString(),
                                         UiFormat::persianNumber(cartItem.quantity)),
                                row);
        auto *lineTotal =
            new QLabel(UiFormat::price(cartItem.foodData.value(QLatin1String("price")).toDouble() *
                                       cartItem.quantity),
                       row);
        lineTotal->setProperty("uiClass", QStringLiteral("price"));
        rowLayout->addWidget(name, 1);
        rowLayout->addWidget(lineTotal);
        auto *item = new QListWidgetItem(ui->summaryListWidget);
        item->setSizeHint(QSize(0, 36));
        ui->summaryListWidget->setItemWidget(item, row);
    }
    ui->summaryListWidget->setMaximumHeight(qMin(220, 40 * int(items.size()) + 8));
    ui->subtotalValue->setText(UiFormat::price(m_baseTotal));

    // ---- payment option cards ---------------------------------------------
    auto *paymentGroup = new QButtonGroup(this);
    paymentGroup->addButton(ui->cashRadio, 0);
    paymentGroup->addButton(ui->walletRadio, 1);
    for (QWidget *option :
         {static_cast<QWidget *>(ui->cashOption), static_cast<QWidget *>(ui->walletOption)})
        option->setCursor(Qt::PointingHandCursor);
    ui->cashOption->installEventFilter(this);
    ui->walletOption->installEventFilter(this);
    connect(paymentGroup, &QButtonGroup::idToggled, this, [this](int, bool checked) {
        if (checked)
            refreshTotals();
    });
    if (m_dbHandler && m_userId > 0)
        m_walletBalance = m_dbHandler->getWalletBalance(m_userId); // local cache first

    connect(ui->applyCouponButton, &QPushButton::clicked, this, &CheckoutDialog::onApplyCoupon);
    connect(ui->couponEdit, &QLineEdit::returnPressed, this, &CheckoutDialog::onApplyCoupon);
    connect(ui->buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(ui->buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);

    // v2.11: optional pickup-slot reservation.  The picker is clamped to
    // the same window the server enforces (30 minutes .. 7 days ahead),
    // so a valid choice here is never rejected on the wire.
    auto *scheduleRow = new QHBoxLayout;
    m_scheduleCheck = new QCheckBox(QStringLiteral("رزرو برای زمان دیگر"), this);
    m_scheduleCheck->setCursor(Qt::PointingHandCursor);
    m_scheduleEdit = new QDateTimeEdit(this);
    m_scheduleEdit->setCalendarPopup(true);
    m_scheduleEdit->setDisplayFormat(QStringLiteral("yyyy-MM-dd HH:mm"));
    m_scheduleEdit->setEnabled(false);
    m_scheduleEdit->setMinimumDateTime(QDateTime::currentDateTime().addSecs(30 * 60));
    m_scheduleEdit->setMaximumDateTime(QDateTime::currentDateTime().addDays(7));
    m_scheduleEdit->setDateTime(QDateTime::currentDateTime().addSecs(2 * 60 * 60));
    scheduleRow->addWidget(m_scheduleCheck);
    scheduleRow->addWidget(m_scheduleEdit, 1);
    // buttonBox is the last child of verticalLayout, so inserting the
    // schedule row at its index parks the row right above the buttons.
    auto *vertical = static_cast<QVBoxLayout *>(ui->verticalLayout);
    vertical->insertLayout(vertical->indexOf(ui->buttonBox), scheduleRow);
    vertical->insertStretch(vertical->indexOf(ui->buttonBox), 1);
    connect(m_scheduleCheck, &QCheckBox::toggled, this, &CheckoutDialog::onScheduleToggled);

    // ---- live server answers ----------------------------------------------
    NetworkManager &net = NetworkManager::instance();
    connect(&net, &NetworkManager::jsonReceived, this, &CheckoutDialog::onServerJson);
    connect(&net, &NetworkManager::disconnected, this, &CheckoutDialog::interruptPreview);
    if (net.isConnected() && net.hasSession() && m_userId > 0)
        net.sendJson(QJsonObject{{QStringLiteral("command"), QStringLiteral("get_wallet_balance")},
                                 {QStringLiteral("user_id"), m_userId}});

    refreshTotals();
}

CheckoutDialog::~CheckoutDialog()
{
    delete ui;
}

bool CheckoutDialog::eventFilter(QObject *watched, QEvent *event)
{
    // A click anywhere on an option card selects its radio button.
    if (event->type() == QEvent::MouseButtonRelease) {
        if (watched == ui->cashOption)
            ui->cashRadio->setChecked(true);
        else if (watched == ui->walletOption)
            ui->walletRadio->setChecked(true);
    }
    return QDialog::eventFilter(watched, event);
}

QString CheckoutDialog::paymentMethod() const
{
    return ui->walletRadio->isChecked() ? QStringLiteral("wallet") : QStringLiteral("cash");
}

QString CheckoutDialog::scheduledForIso() const
{
    if (!m_scheduleCheck || !m_scheduleCheck->isChecked())
        return QString();
    return m_scheduleEdit->dateTime().toString(QStringLiteral("yyyy-MM-ddTHH:mm"));
}

void CheckoutDialog::onScheduleToggled(bool checked)
{
    m_scheduleEdit->setEnabled(checked);
    if (checked)
        m_scheduleEdit->setFocus();
}

double CheckoutDialog::finalTotal() const
{
    return qMax(0.0, m_baseTotal - m_discount);
}

void CheckoutDialog::setCouponState(const QString &message, bool ok)
{
    ui->discountLabel->setText(message);
    ui->discountLabel->setProperty("uiClass", ok ? QStringLiteral("successText")
                                                 : QStringLiteral("dangerText"));
    repolish(ui->discountLabel);
    ui->discountLabel->setVisible(!message.isEmpty());
}

void CheckoutDialog::clearCoupon()
{
    m_discount = 0.0;
    m_couponId = -1;
    m_couponCode.clear();
    m_couponPending = false;
    ui->couponEdit->setEnabled(true);
    ui->couponEdit->clear();
    ui->applyCouponButton->setText(QStringLiteral("اعمال کد"));
    ui->applyCouponButton->setEnabled(true);
    setCouponState(QString(), true);
    refreshTotals();
}

void CheckoutDialog::interruptPreview()
{
    if (!m_couponPending)
        return;
    const QString code = m_couponCode;
    clearCoupon();
    ui->couponEdit->setText(code);
    setCouponState(
        QStringLiteral("پاسخ بررسی کد دریافت نشد؛ تخفیفی اعمال نشده است. دوباره تلاش کنید."),
        false);
}

void CheckoutDialog::onApplyCoupon()
{
    if (m_couponPending)
        return;
    // Second click on an applied code removes it.
    if (!m_couponCode.isEmpty() && !m_couponPending) {
        clearCoupon();
        return;
    }

    const QString code = ui->couponEdit->text().trimmed();
    if (code.isEmpty()) {
        setCouponState(QStringLiteral("ابتدا یک کد تخفیف وارد کنید."), false);
        return;
    }
    if (code.size() > 64) {
        setCouponState(QStringLiteral("طول کد تخفیف بیش از حد مجاز است."), false);
        return;
    }

    m_couponCode = code.toUpper();
    m_discount = 0.0;
    m_couponId = -1;

    NetworkManager &net = NetworkManager::instance();
    if (net.isConnected() && net.hasSession()) {
        // Read-only preview; the order transaction re-validates and
        // consumes the code atomically.
        m_couponPending = true;
        m_previewId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const QString previewId = m_previewId;
        QTimer::singleShot(10000, this, [this, previewId] {
            if (m_previewId == previewId)
                interruptPreview();
        });
        refreshTotals();
        ui->couponEdit->setEnabled(false);
        ui->applyCouponButton->setEnabled(false);
        setCouponState(QStringLiteral("در حال بررسی کد…"), true);
        net.sendJson(QJsonObject{{QStringLiteral("command"), QStringLiteral("validate_coupon")},
                                 {QStringLiteral("code"), m_couponCode},
                                 {QStringLiteral("preview_id"), previewId},
                                 {QStringLiteral("total"), m_baseTotal}});
        return;
    }

    // Offline: preview against the local cache only, and say so.
    if (m_dbHandler) {
        const CouponResult result = m_dbHandler->validateCoupon(m_couponCode, m_baseTotal);
        if (result.ok) {
            m_discount = result.discount;
            m_couponId = result.couponId;
            ui->couponEdit->setEnabled(false);
            ui->applyCouponButton->setText(QStringLiteral("حذف کد"));
            setCouponState(
                QStringLiteral(
                    "پیش‌نمایش محلی: %1 تخفیف — تأیید نهایی با سرور است.")
                    .arg(UiFormat::price(m_discount)),
                true);
        } else {
            setCouponState(result.message.isEmpty() ? QStringLiteral("کد تخفیف معتبر نیست.")
                                                    : result.message,
                           false);
            m_couponCode.clear();
        }
    }
    refreshTotals();
}

void CheckoutDialog::onServerJson(const QJsonObject &message)
{
    const QString command = message.value(QLatin1String("command")).toString();
    if (command == QLatin1String("get_wallet_balance") &&
        message.contains(QLatin1String("balance"))) {
        m_walletBalance = message.value(QLatin1String("balance")).toDouble();
        refreshTotals();
        return;
    }
    if (command != QLatin1String("validate_coupon") || !m_couponPending)
        return;

    if (NetworkManager::instance().supportsCheckoutCeiling() &&
        message.value(QLatin1String("preview_id")).toString() != m_previewId)
        return;
    m_couponPending = false;
    ui->applyCouponButton->setEnabled(true);
    const QString serverMessage = message.value(QLatin1String("message")).toString().trimmed();
    if (message.value(QLatin1String("ok")).toBool()) {
        m_discount = message.value(QLatin1String("discount")).toDouble();
        m_couponId = message.value(QLatin1String("coupon_id")).toInt();
        ui->applyCouponButton->setText(QStringLiteral("حذف کد"));
        setCouponState(
            QStringLiteral("%1 — %2 تخفیف")
                .arg(serverMessage.isEmpty() ? QStringLiteral("کد تخفیف اعمال شد") : serverMessage,
                     UiFormat::price(m_discount)),
            true);
    } else {
        m_couponCode.clear();
        ui->couponEdit->setEnabled(true);
        ui->couponEdit->selectAll();
        ui->couponEdit->setFocus();
        setCouponState(serverMessage.isEmpty() ? QStringLiteral("کد تخفیف معتبر نیست.")
                                               : serverMessage,
                       false);
    }
    refreshTotals();
}

void CheckoutDialog::refreshTotals()
{
    const bool wallet = (paymentMethod() == QLatin1String("wallet"));
    const double payable = finalTotal();

    ui->discountValue->setText(QStringLiteral("− %1").arg(UiFormat::price(m_discount)));
    ui->discountValue->setVisible(m_discount > 0.0);
    ui->discountCaption->setVisible(m_discount > 0.0);
    ui->finalPriceLabel->setText(UiFormat::price(payable));

    ui->cashOption->setProperty("selected", !wallet);
    ui->walletOption->setProperty("selected", wallet);
    repolish(ui->cashOption);
    repolish(ui->walletOption);

    QString walletText = QStringLiteral("موجودی در سرور بررسی می‌شود");
    bool insufficient = false;
    if (m_walletBalance >= 0.0) {
        walletText = QStringLiteral("موجودی: %1").arg(UiFormat::price(m_walletBalance));
        insufficient = m_walletBalance + 0.5 < payable;
        if (insufficient)
            walletText += QStringLiteral(" — کافی نیست");
    }
    ui->walletHintLabel->setText(walletText);
    ui->walletHintLabel->setProperty("uiClass", insufficient ? QStringLiteral("dangerText")
                                                             : QStringLiteral("mutedLabel"));
    repolish(ui->walletHintLabel);

    if (auto *okButton = ui->buttonBox->button(QDialogButtonBox::Ok)) {
        // The server stays authoritative; locally we only block the
        // obviously failing case (known balance below the payable total)
        // and a coupon check still in flight.
        okButton->setEnabled(!(wallet && insufficient) && !m_couponPending);
        okButton->setText(payable == 0.0
                              ? QStringLiteral("ثبت سفارش بدون پرداخت")
                              : QStringLiteral("پرداخت %1").arg(UiFormat::price(payable)));
        okButton->setToolTip(QStringLiteral(
            "موجودی و کد تخفیف هنگام ثبت سفارش در سرور نهایی می‌شوند."));
    }
}
