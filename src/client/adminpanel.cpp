#include "uiicons.h"
#include "adminpanel.h"

#include "changepassworddialog.h"
#include "csvwriter.h"
#include "networkmanager.h"
#include "orderstatus.h"
#include "thememanager.h"

#include <QBarCategoryAxis>
#include <QBarSeries>
#include <QBarSet>
#include <QChart>
#include <QChartView>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFrame>
#include <QFormLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPieSeries>
#include <QPushButton>
#include <QStatusBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QValueAxis>
#include <QVBoxLayout>

#include <algorithm>

AdminPanel::AdminPanel(QWidget *parent) : QMainWindow(parent)
{
    setupUI();
    setupConnections();

    // Network manager BEFORE any data request is issued (the original
    // build called loadUsers() through an uninitialised pointer).
    m_network = &NetworkManager::instance();
    connect(m_network, &NetworkManager::jsonReceived, this, &AdminPanel::onServerResponse);
    connect(m_network, &NetworkManager::connected, this, [this]() {
        m_connectionLabel->setText(QStringLiteral("متصل به سرور"));
        loadUsers();
        loadOrders();
        loadReviews();
        loadCoupons();
        loadServerStats();
    });
    connect(m_network, &NetworkManager::disconnected, this, [this]() {
        m_connectionLabel->setText(QStringLiteral("اتصال قطع است — سرور را اجرا کنید"));
    });

    m_network->connectToServer(); // port 1234, matching the server default
    // The shared singleton may already be connected (the customer window
    // connects too) - the connected() signal would then never fire again.
    if (m_network->isConnected()) {
        m_connectionLabel->setText(QStringLiteral("متصل به سرور"));
        loadUsers();
        loadOrders();
        loadReviews();
        loadCoupons();
        loadServerStats();
    }

    // Light/dark switch in the menu bar (admin console follows the app theme).
    QAction *themeAction = menuBar()->addAction(
        ThemeManager::isDark() ? QStringLiteral("تم روشن") : QStringLiteral("تم تاریک"));
    connect(themeAction, &QAction::triggered, this, [this, themeAction]() {
        ThemeManager::toggle();
        themeAction->setText(ThemeManager::isDark() ? QStringLiteral("تم روشن")
                                                    : QStringLiteral("تم تاریک"));
    });

    // v2.18: the admin password can be rotated from the console itself -
    // the server warns at startup while the demo admin123 is still valid.
    QAction *passwordAction = menuBar()->addAction(QStringLiteral("تغییر رمز عبور"));
    connect(passwordAction, &QAction::triggered, this, [this]() {
        if (m_accountId <= 0)
            return;
        ChangePasswordDialog dialog(m_accountId, m_accountUsername, this);
        dialog.exec();
    });
}

AdminPanel::~AdminPanel() = default;

void AdminPanel::setAccount(int userId, const QString &username)
{
    m_accountId = userId;
    m_accountUsername = username;
}

void AdminPanel::setupUI()
{
    auto *central = new QWidget(this);
    auto *mainLayout = new QVBoxLayout(central);
    mainLayout->setContentsMargins(26, 22, 26, 24);
    mainLayout->setSpacing(16);

    auto *header = new QFrame(central);
    header->setObjectName(QStringLiteral("dashboardHeader"));
    auto *headerLayout = new QVBoxLayout(header);
    headerLayout->setContentsMargins(22, 18, 22, 18);
    headerLayout->setSpacing(5);
    auto *title = new QLabel(QStringLiteral("مرکز مدیریت IUT-Food"), header);
    title->setObjectName(QStringLiteral("heroTitle"));
    QString subtitleText = QStringLiteral("مدیریت کاربران، سفارش‌ها،");
    subtitleText += QStringLiteral(" رستوران‌ها و سلامت سرویس");
    auto *subtitle = new QLabel(subtitleText, header);
    subtitle->setObjectName(QStringLiteral("heroDescription"));
    headerLayout->addWidget(title);
    headerLayout->addWidget(subtitle);
    mainLayout->addWidget(header);

    m_connectionLabel = new QLabel(QStringLiteral("در حال اتصال…"), central);
    m_connectionLabel->setObjectName(QStringLiteral("connectionStatus"));
    m_connectionLabel->setAlignment(Qt::AlignCenter);
    m_connectionLabel->setMinimumHeight(36);
    mainLayout->addWidget(m_connectionLabel, 0, Qt::AlignRight);

    tabWidget = new QTabWidget(central);
    tabWidget->setObjectName(QStringLiteral("adminTabs"));
    tabWidget->setDocumentMode(true);
    mainLayout->addWidget(tabWidget, 1);

    setupUserTab();
    setupOrdersTab();
    setupCouponsTab();
    setupReportsTab();
    setupServerTab();
    setupAuditTab();

    tabWidget->addTab(userTab, QStringLiteral("مدیریت کاربران"));
    tabWidget->addTab(ordersTab, QStringLiteral("سفارش‌ها"));
    tabWidget->addTab(couponsTab, QStringLiteral("کدهای تخفیف"));
    tabWidget->addTab(reportsTab, QStringLiteral("گزارش‌ها"));
    tabWidget->addTab(serverTab, QStringLiteral("سلامت سرور"));
    tabWidget->addTab(auditTab, QStringLiteral("گزارش رخدادها"));

    // v2.6: opening the health tab refreshes the counters instead of
    // showing stale numbers from whenever the panel was constructed.
    // v2.16: the audit tab follows the same rule - records land in the
    // trail continuously, so the view must refresh on every visit.
    connect(tabWidget, &QTabWidget::currentChanged, this, [this](int index) {
        if (tabWidget->widget(index) == serverTab)
            loadServerStats();
        else if (tabWidget->widget(index) == auditTab)
            loadAuditLog();
    });

    setCentralWidget(central);
    setWindowTitle(QStringLiteral("IUT-Food — پنل مدیریت"));
    setLayoutDirection(Qt::RightToLeft);
    setMinimumSize(1000, 680);
    resize(1180, 760);

    // Standardize all admin tables without changing their models or actions.
    const auto tables = findChildren<QTableWidget *>();
    for (QTableWidget *table : tables) {
        table->setAlternatingRowColors(true);
        table->setShowGrid(false);
        table->verticalHeader()->hide();
        table->horizontalHeader()->setMinimumHeight(38);
        table->setWordWrap(false);
        table->setSelectionBehavior(QAbstractItemView::SelectRows);
        // v2.18: fill the available width (the tables used to hug the
        // right edge and leave most of the panel empty).
        table->horizontalHeader()->setStretchLastSection(true);
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    }

    // Destructive moderation actions read as such; routine ones are quiet.
    for (QPushButton *button : {btnBlock, btnDelete, btnDisapprove})
        UiIcons::setStyleClass(button, QStringLiteral("danger"));
    for (QPushButton *button : {btnUnblock, btnRefreshUsers, btnRefreshOrders, btnRefreshCoupons,
                                btnExportOrders, btnExportCsv})
        UiIcons::setStyleClass(button, QStringLiteral("secondary"));
    for (QPushButton *button : findChildren<QPushButton *>())
        button->setCursor(Qt::PointingHandCursor);

    // The panel intentionally carries no hard-coded stylesheet any more:
    // it follows the global light/dark ThemeManager styles.
}

void AdminPanel::setupUserTab()
{
    userTab = new QWidget();
    auto *layout = new QVBoxLayout(userTab);

    // v2.16: instant narrowing of the user table - no round-trip, the
    // same client-side pattern the customer's dish list uses.
    userFilterEdit = new QLineEdit(userTab);
    userFilterEdit->setPlaceholderText(QStringLiteral("جست‌وجو در کاربران…"));
    userFilterEdit->setClearButtonEnabled(true);
    layout->addWidget(userFilterEdit);

    tableUsers = new QTableWidget();
    tableUsers->setSelectionBehavior(QAbstractItemView::SelectRows);
    tableUsers->setSelectionMode(QAbstractItemView::SingleSelection);
    tableUsers->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layout->addWidget(tableUsers);

    auto *buttonLayout = new QHBoxLayout();
    btnBlock = new QPushButton(QStringLiteral("مسدودسازی"));
    btnUnblock = new QPushButton(QStringLiteral("رفع مسدودی"));
    btnDelete = new QPushButton(QStringLiteral("حذف کاربر"));
    btnApprove = new QPushButton(QStringLiteral("تأیید رستوران"));
    btnDisapprove = new QPushButton(QStringLiteral("رد رستوران"));
    btnRefreshUsers = new QPushButton(QStringLiteral("به‌روزرسانی"));

    buttonLayout->addWidget(btnBlock);
    buttonLayout->addWidget(btnUnblock);
    buttonLayout->addWidget(btnDelete);
    buttonLayout->addWidget(btnApprove);
    buttonLayout->addWidget(btnDisapprove);
    buttonLayout->addWidget(btnRefreshUsers);
    layout->addLayout(buttonLayout);
}

void AdminPanel::setupOrdersTab()
{
    ordersTab = new QWidget();
    auto *layout = new QVBoxLayout(ordersTab);

    // v2.16: the same instant narrowing for the order browser, with a
    // live "n of m" counter so filtering is never a silent surprise.
    auto *filterRow = new QHBoxLayout();
    orderFilterEdit = new QLineEdit(ordersTab);
    orderFilterEdit->setPlaceholderText(
        QStringLiteral("جست‌وجو در سفارش‌ها…"));
    orderFilterEdit->setClearButtonEnabled(true);
    orderFilterCount = new QLabel(ordersTab);
    filterRow->addWidget(orderFilterEdit, 1);
    filterRow->addWidget(orderFilterCount);
    layout->addLayout(filterRow);

    tableOrders = new QTableWidget();
    tableOrders->setSelectionBehavior(QAbstractItemView::SelectRows);
    tableOrders->setEditTriggers(QAbstractItemView::NoEditTriggers);
    btnRefreshOrders = new QPushButton(QStringLiteral("به‌روزرسانی سفارش‌ها"));
    // v2.7: hand the whole order browser to a spreadsheet when needed.
    btnExportOrders = new QPushButton(QStringLiteral("خروجی CSV"));
    auto *buttons = new QHBoxLayout();
    buttons->addWidget(btnRefreshOrders);
    buttons->addWidget(btnExportOrders);
    buttons->addStretch();
    layout->addWidget(tableOrders);
    layout->addLayout(buttons);
}

void AdminPanel::setupCouponsTab()
{
    couponsTab = new QWidget();
    auto *layout = new QVBoxLayout(couponsTab);
    tableCoupons = new QTableWidget();
    tableCoupons->setSelectionBehavior(QAbstractItemView::SelectRows);
    tableCoupons->setSelectionMode(QAbstractItemView::SingleSelection);
    tableCoupons->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layout->addWidget(tableCoupons);

    auto *buttonLayout = new QHBoxLayout();
    btnAddCoupon = new QPushButton(QStringLiteral("افزودن کد تخفیف"));
    btnToggleCoupon = new QPushButton(QStringLiteral("فعال/غیرفعال کردن کد انتخابی"));
    btnRefreshCoupons = new QPushButton(QStringLiteral("به‌روزرسانی"));
    buttonLayout->addWidget(btnAddCoupon);
    buttonLayout->addWidget(btnToggleCoupon);
    buttonLayout->addWidget(btnRefreshCoupons);
    buttonLayout->addStretch();
    layout->addLayout(buttonLayout);
}

void AdminPanel::setupReportsTab()
{
    reportsTab = new QWidget();
    auto *mainLayout = new QVBoxLayout(reportsTab);

    auto *topLayout = new QHBoxLayout();
    comboChartType = new QComboBox();
    comboChartType->addItems({
        QStringLiteral("وضعیت سفارش‌ها"),
        QStringLiteral("درآمد رستوران‌ها"),
        QStringLiteral("پرکاربردترین رستوران‌ها"),
        QStringLiteral("میانگین امتیاز رستوران‌ها"),
    });
    btnGenerateChart = new QPushButton(QStringLiteral("نمایش نمودار"));
    // v2.7: the chart is for the screen, the CSV is for the report
    // attachment - same table, one click apart.
    btnExportCsv = new QPushButton(QStringLiteral("خروجی CSV"));
    topLayout->addWidget(comboChartType);
    topLayout->addWidget(btnGenerateChart);
    topLayout->addWidget(btnExportCsv);
    topLayout->addStretch();
    mainLayout->addLayout(topLayout);

    chartView = new QChartView();
    chartView->setRenderHint(QPainter::Antialiasing);
    mainLayout->addWidget(chartView);
}

void AdminPanel::setupConnections()
{
    connect(btnRefreshUsers, &QPushButton::clicked, this, &AdminPanel::loadUsers);
    connect(btnBlock, &QPushButton::clicked, this, &AdminPanel::blockSelectedUser);
    connect(btnUnblock, &QPushButton::clicked, this, &AdminPanel::unblockSelectedUser);
    connect(btnDelete, &QPushButton::clicked, this, &AdminPanel::deleteSelectedUser);
    connect(btnApprove, &QPushButton::clicked, this, &AdminPanel::approveSelectedRestaurant);
    connect(btnDisapprove, &QPushButton::clicked, this, &AdminPanel::disapproveSelectedRestaurant);
    connect(userFilterEdit, &QLineEdit::textChanged, this,
            [this](const QString &text) { applyTableFilter(tableUsers, text); });
    connect(btnRefreshOrders, &QPushButton::clicked, this, &AdminPanel::loadOrders);
    connect(orderFilterEdit, &QLineEdit::textChanged, this, [this](const QString &text) {
        const int visible = applyTableFilter(tableOrders, text);
        orderFilterCount->setText(
            QStringLiteral("%1 از %2 سفارش").arg(visible).arg(tableOrders->rowCount()));
    });
    connect(btnExportOrders, &QPushButton::clicked, this, &AdminPanel::exportOrdersCsv);
    connect(btnRefreshCoupons, &QPushButton::clicked, this, &AdminPanel::loadCoupons);
    connect(btnAddCoupon, &QPushButton::clicked, this, &AdminPanel::addCoupon);
    connect(btnToggleCoupon, &QPushButton::clicked, this, &AdminPanel::toggleSelectedCoupon);
    connect(btnGenerateChart, &QPushButton::clicked, this, &AdminPanel::generateChart);
    connect(btnExportCsv, &QPushButton::clicked, this, &AdminPanel::exportReportCsv);
    connect(btnRefreshAudit, &QPushButton::clicked, this, &AdminPanel::loadAuditLog);
    connect(comboAuditLimit, &QComboBox::currentIndexChanged, this, [this]() { loadAuditLog(); });
    connect(btnExportAudit, &QPushButton::clicked, this, &AdminPanel::exportAuditCsv);
}

int AdminPanel::getSelectedUserId() const
{
    if (!tableUsers)
        return -1;
    const QModelIndex index = tableUsers->currentIndex();
    if (!index.isValid())
        return -1;
    // The id now travels in UserRole of column 0 (it was never stored in
    // the original build, so every action hit user_id = 0).
    return index.sibling(index.row(), 0).data(Qt::UserRole).toInt();
}

// ============================ user actions ============================

void AdminPanel::loadUsers()
{
    m_network->sendJson(QJsonObject{{QStringLiteral("command"), QStringLiteral("get_users")}});
}

void AdminPanel::loadOrders()
{
    m_network->sendJson(QJsonObject{{QStringLiteral("command"), QStringLiteral("get_orders")}});
}

void AdminPanel::loadReviews()
{
    m_network->sendJson(QJsonObject{{QStringLiteral("command"), QStringLiteral("get_reviews")}});
}

void AdminPanel::loadCoupons()
{
    m_network->sendJson(QJsonObject{{QStringLiteral("command"), QStringLiteral("get_coupons")}});
}

//! v2.6: one round-trip of the admin-only get_server_stats command keeps
//! the health tab honest (uptime, sessions, connections, TLS, served and
//! rejected requests, auth failures).
void AdminPanel::loadServerStats()
{
    m_network->sendJson(
        QJsonObject{{QStringLiteral("command"), QStringLiteral("get_server_stats")}});
}

//! v2.16: asks the server for the newest audit records.  The limit
//! follows the combo box (50/200/1000 - sent as plain digits on the
//! wire, whatever the localized label shows).
void AdminPanel::loadAuditLog()
{
    static const int limits[] = {50, 200, 1000};
    const int index = comboAuditLimit ? comboAuditLimit->currentIndex() : 1;
    const int limit = limits[qBound(0, index, 2)];
    m_network->sendJson(QJsonObject{{QStringLiteral("command"), QStringLiteral("get_audit_log")},
                                    {QStringLiteral("limit"), limit}});
}

//! Builds the "سلامت سرور" tab: a read-only scoreboard of the live
//! server counters with a manual refresh button.  The values come back
//! through onServerResponse() as a get_server_stats reply.
void AdminPanel::setupServerTab()
{
    serverTab = new QWidget(this);
    auto *layout = new QVBoxLayout(serverTab);

    auto *hint = new QLabel(
        QStringLiteral(
            "شمارنده‌های زندهٔ سرور — با باز کردن این تب یا دکمهٔ زیر تازه می‌شوند."),
        serverTab);
    hint->setAlignment(Qt::AlignCenter);
    layout->addWidget(hint);

    auto *form = new QFormLayout;
    form->setSpacing(12);

    const auto makeValueLabel = [this]() {
        auto *label = new QLabel(QStringLiteral("—"), serverTab);
        QFont bold = label->font();
        bold.setBold(true);
        bold.setPointSizeF(bold.pointSizeF() + 1.5);
        label->setFont(bold);
        label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        return label;
    };
    statUptime = makeValueLabel();
    statSessions = makeValueLabel();
    statSessionsTotal = makeValueLabel();
    statConnections = makeValueLabel();
    statTlsConnections = makeValueLabel();
    statRequestsServed = makeValueLabel();
    statRequestsRejected = makeValueLabel();
    statAuthFailures = makeValueLabel();

    form->addRow(QStringLiteral("مدت کار سرور:"), statUptime);
    form->addRow(QStringLiteral("نشست‌های فعال:"), statSessions);
    form->addRow(QStringLiteral("کل نشست‌های ایجادشده:"), statSessionsTotal);
    form->addRow(QStringLiteral("اتصال‌های پذیرفته‌شده:"), statConnections);
    form->addRow(QStringLiteral("اتصال‌های رمزگذاری‌شده (TLS):"),
                 statTlsConnections);
    form->addRow(QStringLiteral("درخواست‌های پاسخ‌داده‌شده:"),
                 statRequestsServed);
    form->addRow(QStringLiteral("درخواست‌های ردشده (محدودسازی نرخ):"),
                 statRequestsRejected);
    form->addRow(QStringLiteral("خطاهای احراز هویت:"), statAuthFailures);
    layout->addLayout(form);
    layout->addStretch();

    btnRefreshStats = new QPushButton(QStringLiteral("به‌روزرسانی"), serverTab);
    connect(btnRefreshStats, &QPushButton::clicked, this, &AdminPanel::loadServerStats);
    layout->addWidget(btnRefreshStats, 0, Qt::AlignCenter);

    // v2.16: an optional 5-second heartbeat for the counters - off by
    // default (the panel must not hammer the server uninvited), one
    // tick mark away for a demo or a busy evening.
    autoRefreshCheck = new QCheckBox(
        QStringLiteral("به‌روزرسانی خودکار (۵ ثانیه)"), serverTab);
    layout->addWidget(autoRefreshCheck, 0, Qt::AlignCenter);
    autoRefreshTimer = new QTimer(this);
    autoRefreshTimer->setInterval(5 * 1000);
    connect(autoRefreshCheck, &QCheckBox::toggled, autoRefreshTimer, [this](bool on) {
        if (on)
            autoRefreshTimer->start();
        else
            autoRefreshTimer->stop();
    });
    connect(autoRefreshTimer, &QTimer::timeout, this, &AdminPanel::loadServerStats);
}

//! v2.16: the audit tab.  One row per security-relevant event the
//! server already records (logins, moderation, wallet, coupons) -
//! newest first, with a limit selector and the CSV hand-off every
//! other table in this panel already has.
void AdminPanel::setupAuditTab()
{
    auditTab = new QWidget(this);
    auto *layout = new QVBoxLayout(auditTab);

    auto *hint = new QLabel(
        QStringLiteral(
            "هر رخداد مهم سرور - ورودها، مسدودسازی‌ها، کیف پول - "
            "تازه‌ترین در ابتدا. همان فایلی که با --audit-file روی دیسک می‌نشیند."),
        auditTab);
    hint->setAlignment(Qt::AlignCenter);
    layout->addWidget(hint);

    auto *controls = new QHBoxLayout();
    comboAuditLimit = new QComboBox(auditTab);
    comboAuditLimit->addItems({QStringLiteral("۵۰ رخداد آخر"), QStringLiteral("۲۰۰ رخداد آخر"),
                               QStringLiteral("۱۰۰۰ رخداد آخر")});
    comboAuditLimit->setCurrentIndex(1);
    btnRefreshAudit = new QPushButton(QStringLiteral("به‌روزرسانی"), auditTab);
    btnExportAudit = new QPushButton(QStringLiteral("خروجی CSV"), auditTab);
    controls->addWidget(comboAuditLimit);
    controls->addWidget(btnRefreshAudit);
    controls->addWidget(btnExportAudit);
    controls->addStretch();
    layout->addLayout(controls);

    tableAudit = new QTableWidget(auditTab);
    tableAudit->setSelectionBehavior(QAbstractItemView::SelectRows);
    tableAudit->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layout->addWidget(tableAudit);
}

int AdminPanel::applyTableFilter(QTableWidget *table, const QString &needle)
{
    if (!table)
        return 0;
    // Same forgiving matching as the dish list: strip the ZWNJ and the
    // RTL mark, ignore case, "contains" over any column.
    QString clean = needle.trimmed();
    clean.remove(QChar(0x200C)); // ZWNJ
    clean.remove(QChar(0x200F)); // RLM
    const bool showAll = clean.isEmpty();
    int visible = 0;
    for (int row = 0; row < table->rowCount(); ++row) {
        bool match = showAll;
        if (!showAll) {
            for (int col = 0; col < table->columnCount(); ++col) {
                const QTableWidgetItem *item = table->item(row, col);
                if (item && item->text().contains(clean, Qt::CaseInsensitive)) {
                    match = true;
                    break;
                }
            }
        }
        table->setRowHidden(row, !match);
        if (match)
            ++visible;
    }
    return visible;
}

//! Small wizard-style input chain: code, kind, value, minimum order and
//! usage limit.  Expiry stays empty (= never expires) for the demo.
void AdminPanel::addCoupon()
{
    bool ok = false;
    const QString code = QInputDialog::getText(this, QStringLiteral("کد تخفیف جدید"),
                                               QStringLiteral("کد (مثلاً NOROOZ1405):"),
                                               QLineEdit::Normal, QString(), &ok)
                             .trimmed()
                             .toUpper();
    if (!ok || code.isEmpty())
        return;

    const QString kind = QInputDialog::getItem(
        this, QStringLiteral("نوع تخفیف"), QStringLiteral("نوع:"),
        {QStringLiteral("درصدی (percent)"), QStringLiteral("مبلغ ثابت (amount)")}, 0, false, &ok);
    if (!ok)
        return;

    double value = 0.0;
    if (kind.startsWith(QLatin1String("درصدی"))) {
        value = QInputDialog::getDouble(this, QStringLiteral("درصد تخفیف"),
                                        QStringLiteral("درصد (1-100):"), 10, 1, 100, 1, &ok);
    } else {
        value = QInputDialog::getDouble(this, QStringLiteral("مبلغ تخفیف"),
                                        QStringLiteral("مبلغ (تومان):"), 50000, 1000, 100000000,
                                        1000, &ok);
    }
    if (!ok)
        return;

    const double minOrder = QInputDialog::getDouble(this, QStringLiteral("حداقل سفارش"),
                                                    QStringLiteral("حداقل مبلغ سفارش (تومان):"), 0,
                                                    0, 100000000, 1000, &ok);
    if (!ok)
        return;

    const int maxUses = QInputDialog::getInt(
        this, QStringLiteral("سقف استفاده"),
        QStringLiteral("حداکثر تعداد استفاده (0 = بی‌نهایت):"), 100, 0,
        1000000, 10, &ok);
    if (!ok)
        return;

    m_network->sendJson(QJsonObject{{QStringLiteral("command"), QStringLiteral("create_coupon")},
                                    {QStringLiteral("code"), code},
                                    {QStringLiteral("kind"), kind.startsWith(QLatin1String("درصدی"))
                                                                 ? QStringLiteral("percent")
                                                                 : QStringLiteral("amount")},
                                    {QStringLiteral("value"), value},
                                    {QStringLiteral("min_order"), minOrder},
                                    {QStringLiteral("max_uses"), maxUses},
                                    {QStringLiteral("expires_at"), QString()}});
}

void AdminPanel::toggleSelectedCoupon()
{
    const QModelIndex index = tableCoupons->currentIndex();
    if (!index.isValid()) {
        QMessageBox::warning(this, QStringLiteral("انتخابی نیست"),
                             QStringLiteral("ابتدا یک کد تخفیف را انتخاب کنید!"));
        return;
    }
    const int couponId = index.sibling(index.row(), 0).data(Qt::UserRole).toInt();
    const bool currentlyActive =
        tableCoupons->item(index.row(), 5)->text() == QStringLiteral("فعال");
    m_network->sendJson(QJsonObject{{QStringLiteral("command"), QStringLiteral("toggle_coupon")},
                                    {QStringLiteral("coupon_id"), couponId},
                                    {QStringLiteral("active"), !currentlyActive}});
}

void AdminPanel::blockSelectedUser()
{
    const int userId = getSelectedUserId();
    if (userId < 0) {
        QMessageBox::warning(this, QStringLiteral("انتخابی نیست"),
                             QStringLiteral("ابتدا یک کاربر را انتخاب کنید!"));
        return;
    }
    m_network->sendJson(QJsonObject{{QStringLiteral("command"), QStringLiteral("block_user")},
                                    {QStringLiteral("user_id"), userId}});
}

void AdminPanel::unblockSelectedUser()
{
    const int userId = getSelectedUserId();
    if (userId < 0) {
        QMessageBox::warning(this, QStringLiteral("انتخابی نیست"),
                             QStringLiteral("ابتدا یک کاربر را انتخاب کنید!"));
        return;
    }
    m_network->sendJson(QJsonObject{{QStringLiteral("command"), QStringLiteral("unblock_user")},
                                    {QStringLiteral("user_id"), userId}});
}

void AdminPanel::deleteSelectedUser()
{
    const int userId = getSelectedUserId();
    if (userId < 0) {
        QMessageBox::warning(this, QStringLiteral("انتخابی نیست"),
                             QStringLiteral("ابتدا یک کاربر را انتخاب کنید!"));
        return;
    }
    // v2.18: the delete cascades through the account's orders, reviews,
    // favourites, menu and wallet history and cannot be undone - it used
    // to fire on a single click.  Blocking is the reversible alternative.
    const auto answer = QMessageBox::warning(
        this, QStringLiteral("حذف دائمی حساب"),
        QStringLiteral(
            "حساب شماره %1 برای همیشه حذف شود؟\n\n"
            "سفارش‌ها، نظرها، منو و تراکنش‌های کیف پولِ این حساب هم پاک می‌شوند "
            "و این کار برگشت‌پذیر نیست. اگر فقط می‌خواهید دسترسی را قطع کنید، "
            "«مسدود کردن» را انتخاب کنید.")
            .arg(userId),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
    if (answer != QMessageBox::Yes)
        return;
    m_network->sendJson(QJsonObject{{QStringLiteral("command"), QStringLiteral("delete_user")},
                                    {QStringLiteral("user_id"), userId}});
}

void AdminPanel::approveSelectedRestaurant()
{
    const int userId = getSelectedUserId();
    if (userId < 0) {
        QMessageBox::warning(this, QStringLiteral("انتخابی نیست"),
                             QStringLiteral("ابتدا یک رستوران را انتخاب کنید!"));
        return;
    }
    m_network->sendJson(
        QJsonObject{{QStringLiteral("command"), QStringLiteral("approve_restaurant")},
                    {QStringLiteral("user_id"), userId}});
}

void AdminPanel::disapproveSelectedRestaurant()
{
    const int userId = getSelectedUserId();
    if (userId < 0) {
        QMessageBox::warning(this, QStringLiteral("انتخابی نیست"),
                             QStringLiteral("ابتدا یک رستوران را انتخاب کنید!"));
        return;
    }
    m_network->sendJson(
        QJsonObject{{QStringLiteral("command"), QStringLiteral("disapprove_restaurant")},
                    {QStringLiteral("user_id"), userId}});
}

// ============================ server data ============================

void AdminPanel::onServerResponse(const QJsonObject &response)
{
    const QString command = response.value(QLatin1String("command")).toString();

    if (command == QLatin1String("get_users")) {
        m_lastUsers = response;
        const QJsonArray users = response.value(QLatin1String("data")).toArray();

        tableUsers->clearContents();
        tableUsers->setRowCount(0);
        tableUsers->setColumnCount(5);
        tableUsers->setHorizontalHeaderLabels(
            {QStringLiteral("شناسه"), QStringLiteral("نام کاربری"), QStringLiteral("نقش"),
             QStringLiteral("فعال"), QStringLiteral("تأیید شده")});

        for (int i = 0; i < users.size(); ++i) {
            const QJsonObject u = users[i].toObject();
            tableUsers->insertRow(i);
            auto *idItem =
                new QTableWidgetItem(QString::number(u.value(QLatin1String("id")).toInt()));
            idItem->setData(Qt::UserRole, u.value(QLatin1String("id")).toInt());
            tableUsers->setItem(i, 0, idItem);
            tableUsers->setItem(
                i, 1, new QTableWidgetItem(u.value(QLatin1String("username")).toString()));
            tableUsers->setItem(i, 2,
                                new QTableWidgetItem(u.value(QLatin1String("role")).toString()));
            tableUsers->setItem(i, 3,
                                new QTableWidgetItem(u.value(QLatin1String("is_active")).toBool()
                                                         ? QStringLiteral("بله")
                                                         : QStringLiteral("خیر")));
            tableUsers->setItem(i, 4,
                                new QTableWidgetItem(u.value(QLatin1String("is_approved")).toBool()
                                                         ? QStringLiteral("بله")
                                                         : QStringLiteral("خیر")));
        }
        tableUsers->resizeColumnsToContents();
        // v2.16: a refresh must not reset a filter the admin is mid-way
        // through typing.
        applyTableFilter(tableUsers, userFilterEdit->text());
    }

    else if (command == QLatin1String("get_orders")) {
        m_lastOrders = response;
        const QJsonArray orders = response.value(QLatin1String("data")).toArray();

        tableOrders->clearContents();
        tableOrders->setRowCount(0);
        tableOrders->setColumnCount(6);
        tableOrders->setHorizontalHeaderLabels(
            {QStringLiteral("شناسه"), QStringLiteral("مشتری"), QStringLiteral("رستوران"),
             QStringLiteral("وضعیت"), QStringLiteral("مبلغ (تومان)"), QStringLiteral("زمان")});

        // id -> username lookup for readable customer/restaurant columns.
        QHash<int, QString> names;
        const QJsonArray users = m_lastUsers.value(QLatin1String("data")).toArray();
        for (const QJsonValue &u : users) {
            const QJsonObject obj = u.toObject();
            names.insert(obj.value(QLatin1String("id")).toInt(),
                         obj.value(QLatin1String("username")).toString());
        }

        for (int i = 0; i < orders.size(); ++i) {
            const QJsonObject o = orders[i].toObject();
            const int customerId = o.value(QLatin1String("customer_id")).toInt();
            const int restaurantId = o.value(QLatin1String("restaurant_id")).toInt();
            tableOrders->insertRow(i);
            tableOrders->setItem(
                i, 0, new QTableWidgetItem(QString::number(o.value(QLatin1String("id")).toInt())));
            tableOrders->setItem(
                i, 1,
                new QTableWidgetItem(
                    names.value(customerId, QStringLiteral("#") + QString::number(customerId))));
            tableOrders->setItem(
                i, 2,
                new QTableWidgetItem(names.value(restaurantId, QStringLiteral("#") +
                                                                   QString::number(restaurantId))));
            tableOrders->setItem(i, 3,
                                 new QTableWidgetItem(OrderStatus::toPersian(
                                     o.value(QLatin1String("status")).toString())));
            tableOrders->setItem(i, 4,
                                 new QTableWidgetItem(QString::number(
                                     o.value(QLatin1String("total_price")).toDouble())));
            tableOrders->setItem(
                i, 5, new QTableWidgetItem(o.value(QLatin1String("created_at")).toString()));
        }
        tableOrders->resizeColumnsToContents();
        // v2.16: re-apply the live filter and refresh the counter.
        const int visible = applyTableFilter(tableOrders, orderFilterEdit->text());
        orderFilterCount->setText(
            QStringLiteral("%1 از %2 سفارش").arg(visible).arg(tableOrders->rowCount()));
    }

    else if (command == QLatin1String("get_reviews")) {
        m_lastReviews = response;
    }

    else if (command == QLatin1String("get_coupons")) {
        m_lastCoupons = response;
        const QJsonArray coupons = response.value(QLatin1String("data")).toArray();

        tableCoupons->clearContents();
        tableCoupons->setRowCount(0);
        tableCoupons->setColumnCount(7);
        tableCoupons->setHorizontalHeaderLabels(
            {QStringLiteral("شناسه"), QStringLiteral("کد"), QStringLiteral("نوع"),
             QStringLiteral("مقدار"), QStringLiteral("حداقل سفارش"), QStringLiteral("وضعیت"),
             QStringLiteral("استفاده شده")});

        for (int i = 0; i < coupons.size(); ++i) {
            const QJsonObject c = coupons[i].toObject();
            tableCoupons->insertRow(i);
            auto *idItem =
                new QTableWidgetItem(QString::number(c.value(QLatin1String("id")).toInt()));
            idItem->setData(Qt::UserRole, c.value(QLatin1String("id")).toInt());
            tableCoupons->setItem(i, 0, idItem);
            tableCoupons->setItem(i, 1,
                                  new QTableWidgetItem(c.value(QLatin1String("code")).toString()));
            const QString kind = c.value(QLatin1String("kind")).toString();
            tableCoupons->setItem(i, 2,
                                  new QTableWidgetItem(kind == QLatin1String("percent")
                                                           ? QStringLiteral("درصدی")
                                                           : QStringLiteral("مبلغ ثابت")));
            const double value = c.value(QLatin1String("value")).toDouble();
            tableCoupons->setItem(
                i, 3,
                new QTableWidgetItem(
                    kind == QLatin1String("percent")
                        ? QStringLiteral("%1٪").arg(QString::number(value, 'f', 0))
                        : QStringLiteral("%1 تومان").arg(QString::number(value, 'f', 0))));
            tableCoupons->setItem(i, 4,
                                  new QTableWidgetItem(QString::number(
                                      c.value(QLatin1String("min_order")).toDouble(), 'f', 0)));
            tableCoupons->setItem(i, 5,
                                  new QTableWidgetItem(c.value(QLatin1String("is_active")).toBool()
                                                           ? QStringLiteral("فعال")
                                                           : QStringLiteral("غیرفعال")));
            const int maxUses = c.value(QLatin1String("max_uses")).toInt();
            tableCoupons->setItem(
                i, 6,
                new QTableWidgetItem(
                    QStringLiteral("%1 / %2")
                        .arg(c.value(QLatin1String("used_count")).toInt())
                        .arg(maxUses > 0 ? QString::number(maxUses) : QStringLiteral("∞"))));
        }
        tableCoupons->resizeColumnsToContents();
    }

    else if (command == QLatin1String("create_coupon") ||
             command == QLatin1String("toggle_coupon")) {
        if (response.value(QLatin1String("success")).toBool())
            loadCoupons();
        else
            QMessageBox::warning(this, QStringLiteral("خطا"),
                                 QStringLiteral("عملیات روی کد تخفیف ناموفق بود (کد تکراری؟)"));
    }

    else if (command == QLatin1String("delete_user")) {
        if (response.value(QLatin1String("success")).toBool()) {
            QMessageBox::information(this, QStringLiteral("حذف شد"),
                                     QStringLiteral("کاربر با موفقیت حذف شد."));
            loadUsers();
        } else {
            QMessageBox::warning(this, QStringLiteral("خطا"), QStringLiteral("خطا در حذف کاربر."));
        }
    }

    else if (command == QLatin1String("block_user")) {
        QMessageBox::information(this, QStringLiteral("نتیجه"),
                                 response.value(QLatin1String("success")).toBool()
                                     ? QStringLiteral("کاربر مسدود شد.")
                                     : QStringLiteral("عملیات مسدودسازی ناموفق بود."));
        loadUsers();
    } else if (command == QLatin1String("unblock_user")) {
        QMessageBox::information(this, QStringLiteral("نتیجه"),
                                 response.value(QLatin1String("success")).toBool()
                                     ? QStringLiteral("کاربر آزاد شد.")
                                     : QStringLiteral("عملیات آزادسازی ناموفق بود."));
        loadUsers();
    } else if (command == QLatin1String("approve_restaurant")) {
        QMessageBox::information(this, QStringLiteral("نتیجه"),
                                 response.value(QLatin1String("success")).toBool()
                                     ? QStringLiteral("رستوران تأیید شد.")
                                     : QStringLiteral("خطا در تأیید رستوران."));
        loadUsers();
    } else if (command == QLatin1String("disapprove_restaurant")) {
        QMessageBox::information(this, QStringLiteral("نتیجه"),
                                 response.value(QLatin1String("success")).toBool()
                                     ? QStringLiteral("رستوران رد شد.")
                                     : QStringLiteral("خطا در رد رستوران."));
        loadUsers();
    }

    else if (command == QLatin1String("get_audit_log")) {
        // v2.16: fill the audit table - newest record first, exactly as
        // the server (and AuditLog::recentEvents) delivers them.
        const QJsonArray events = response.value(QLatin1String("data")).toArray();
        m_auditHeaders = {QStringLiteral("زمان"), QStringLiteral("نوع رخداد"),
                          QStringLiteral("کاربر"), QStringLiteral("جزئیات")};
        m_auditRows.clear();

        tableAudit->clearContents();
        tableAudit->setRowCount(0);
        tableAudit->setColumnCount(4);
        tableAudit->setHorizontalHeaderLabels(m_auditHeaders);

        for (int i = 0; i < events.size(); ++i) {
            const QJsonObject e = events[i].toObject();
            const QString extra =
                QString::fromUtf8(QJsonDocument(e.value(QLatin1String("extra")).toObject())
                                      .toJson(QJsonDocument::Compact));
            const QStringList row = {e.value(QLatin1String("ts")).toString(),
                                     e.value(QLatin1String("kind")).toString(),
                                     e.value(QLatin1String("actor")).toString(), extra};
            m_auditRows << row;
            tableAudit->insertRow(i);
            for (int c = 0; c < row.size(); ++c)
                tableAudit->setItem(i, c, new QTableWidgetItem(row[c]));
        }
        tableAudit->resizeColumnsToContents();
        statusBar()->showMessage(
            QStringLiteral("%1 رخداد از گزارش رخدادها بارگذاری شد.").arg(events.size()), 6000);
    }

    else if (command == QLatin1String("get_server_stats")) {
        // v2.6: fill the health tab.  The counters are 64-bit JSON
        // numbers on the wire - read them through double so the code
        // also compiles against the Qt 5.15 fallback.
        const qint64 up = qint64(response.value(QLatin1String("uptime_seconds")).toDouble());
        const qint64 hours = up / 3600;
        const qint64 minutes = (up % 3600) / 60;
        statUptime->setText(hours > 0
                                ? QStringLiteral("%1 ساعت و %2 دقیقه").arg(hours).arg(minutes)
                                : QStringLiteral("%1 دقیقه و %2 ثانیه").arg(minutes).arg(up % 60));
        statSessions->setText(
            QString::number(qint64(response.value(QLatin1String("active_sessions")).toDouble())));
        statSessionsTotal->setText(QString::number(
            qint64(response.value(QLatin1String("sessions_opened_total")).toDouble())));
        statConnections->setText(QString::number(
            qint64(response.value(QLatin1String("connections_accepted")).toDouble())));
        statTlsConnections->setText(
            QString::number(qint64(response.value(QLatin1String("tls_connections")).toDouble())));
        statRequestsServed->setText(
            QString::number(qint64(response.value(QLatin1String("requests_served")).toDouble())));
        statRequestsRejected->setText(
            QString::number(qint64(response.value(QLatin1String("requests_rejected")).toDouble())));
        statAuthFailures->setText(
            QString::number(qint64(response.value(QLatin1String("auth_failures")).toDouble())));
    }
}

// ============================== charts ================================

//! v2.16: the audit tab's CSV hand-off - the exact table on screen, so
//! a security review can diff the trail in a spreadsheet.
void AdminPanel::exportAuditCsv()
{
    if (m_auditRows.isEmpty()) {
        loadAuditLog();
        if (m_auditRows.isEmpty()) {
            QMessageBox::information(this, QStringLiteral("خروجی CSV"),
                                     QStringLiteral("رخدادی برای خروجی گرفتن ثبت نشده است."));
            return;
        }
    }
    saveCsvFile(QStringLiteral("رخدادها"), m_auditHeaders, m_auditRows);
}

void AdminPanel::generateChart()
{
    // All four reports are computed from the freshest server data.
    loadUsers();
    loadOrders();
    loadReviews();

    const QString selected = comboChartType->currentText();
    if (selected == QStringLiteral("وضعیت سفارش‌ها"))
        showOrdersByStatusChart();
    else if (selected == QStringLiteral("درآمد رستوران‌ها"))
        showRestaurantRevenueChart();
    else if (selected == QStringLiteral("پرکاربردترین رستوران‌ها"))
        showActiveRestaurantsChart();
    else
        showAverageRatingChart();
}

//! v2.7: shared save path for both CSV buttons.  The writer adds the
//! UTF-8 BOM so Persian headers survive Excel's Windows decoder, and
//! the RFC 4180 quoting keeps commas/newlines inside one field.
bool AdminPanel::saveCsvFile(const QString &suggestedName, const QStringList &headers,
                             const QList<QStringList> &rows)
{
    const QString path =
        QFileDialog::getSaveFileName(this, QStringLiteral("ذخیره خروجی CSV"),
                                     QDir::home().filePath(suggestedName + QStringLiteral(".csv")),
                                     QStringLiteral("CSV (*.csv);;همه فایل‌ها (*)"));
    if (path.isEmpty())
        return false;

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QMessageBox::warning(this, QStringLiteral("خروجی CSV"),
                             QStringLiteral("نوشتن فایل ممکن نشد: %1").arg(file.errorString()));
        return false;
    }
    file.write(CsvWriter::tableToCsv(headers, rows).toUtf8());
    file.close();
    QMessageBox::information(
        this, QStringLiteral("خروجی CSV"),
        QStringLiteral("%1 ردیف در «%2» ذخیره شد.").arg(rows.size()).arg(path));
    return true;
}

//! Exports the table behind the currently displayed report.  When no
//! report was generated yet (or the last one found no data) the chart
//! is regenerated from the cached server data first.
void AdminPanel::exportReportCsv()
{
    if (m_reportRows.isEmpty())
        generateChart();
    if (m_reportRows.isEmpty()) {
        QMessageBox::information(
            this, QStringLiteral("خروجی CSV"),
            QStringLiteral("گزارشی برای خروجی گرفتن وجود ندارد. "
                           "ابتدا داده‌ها را به‌روزرسانی کنید."));
        return;
    }
    saveCsvFile(
        comboChartType->currentText().simplified().replace(QLatin1Char(' '), QLatin1Char('_')),
        m_reportHeaders, m_reportRows);
}

//! Dumps the whole order browser (every column, every row) to CSV - the
//! raw "who ordered what, when" extract for offline analysis.
void AdminPanel::exportOrdersCsv()
{
    if (!tableOrders || tableOrders->rowCount() == 0) {
        QMessageBox::information(
            this, QStringLiteral("خروجی CSV"),
            QStringLiteral(
                "سفارشی برای خروجی گرفتن نیست. "
                "ابتدا «به‌روزرسانی سفارش‌ها» را بزنید."));
        return;
    }
    const int columns = tableOrders->columnCount();
    QStringList headers;
    for (int c = 0; c < columns; ++c) {
        const QTableWidgetItem *item = tableOrders->horizontalHeaderItem(c);
        headers << (item ? item->text() : QStringLiteral("ستون %1").arg(c + 1));
    }
    QList<QStringList> rows;
    rows.reserve(tableOrders->rowCount());
    for (int r = 0; r < tableOrders->rowCount(); ++r) {
        QStringList row;
        row.reserve(columns);
        for (int c = 0; c < columns; ++c) {
            const QTableWidgetItem *item = tableOrders->item(r, c);
            row << (item ? item->text() : QString());
        }
        rows << row;
    }
    saveCsvFile(QStringLiteral("سفارش‌ها"), headers, rows);
}

void AdminPanel::showOrdersByStatusChart()
{
    // Count orders per canonical status from the live server data instead
    // of the hard-coded numbers the original build displayed.
    m_reportHeaders.clear();
    m_reportRows.clear();
    QHash<QString, int> counts;
    const QJsonArray orders = m_lastOrders.value(QLatin1String("data")).toArray();
    for (const QJsonValue &v : orders) {
        const QString status = v.toObject().value(QLatin1String("status")).toString();
        counts[status] += 1;
    }
    if (counts.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("گزارش"),
                                 QStringLiteral("هنوز سفارشی ثبت نشده است."));
        return;
    }

    auto *set = new QBarSet(QStringLiteral("تعداد سفارش"));
    QStringList categories;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
        categories << OrderStatus::toPersian(it.key());
        *set << it.value();
        m_reportRows << QStringList{categories.last(), QString::number(it.value())};
    }
    m_reportHeaders = {QStringLiteral("وضعیت"), QStringLiteral("تعداد سفارش")};

    auto *series = new QBarSeries();
    series->append(set);

    auto *chart = new QChart();
    chart->addSeries(series);
    chart->setTitle(
        QStringLiteral("وضعیت سفارش‌ها (داده‌های زنده سرور)"));
    chart->setAnimationOptions(QChart::SeriesAnimations);

    auto *axisX = new QBarCategoryAxis();
    axisX->append(categories);
    chart->addAxis(axisX, Qt::AlignBottom);
    series->attachAxis(axisX);

    auto *axisY = new QValueAxis();
    axisY->setLabelFormat(QStringLiteral("%d"));
    chart->addAxis(axisY, Qt::AlignLeft);
    series->attachAxis(axisY);
    chart->legend()->hide();

    chartView->setChart(chart);
}

void AdminPanel::showRestaurantRevenueChart()
{
    m_reportHeaders.clear();
    m_reportRows.clear();
    const QJsonArray orders = m_lastOrders.value(QLatin1String("data")).toArray();
    const QJsonArray users = m_lastUsers.value(QLatin1String("data")).toArray();

    QHash<int, double> revenue;
    for (const QJsonValue &v : orders) {
        const QJsonObject o = v.toObject();
        revenue[o.value(QLatin1String("restaurant_id")).toInt()] +=
            o.value(QLatin1String("total_price")).toDouble();
    }
    QHash<int, QString> names;
    for (const QJsonValue &u : users) {
        const QJsonObject obj = u.toObject();
        if (obj.value(QLatin1String("role")).toString() == QLatin1String("restaurant"))
            names.insert(obj.value(QLatin1String("id")).toInt(),
                         obj.value(QLatin1String("username")).toString());
    }
    if (revenue.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("گزارش"),
                                 QStringLiteral("هنوز سفارشی ثبت نشده است."));
        return;
    }

    auto *series = new QPieSeries();
    for (auto it = revenue.cbegin(); it != revenue.cend(); ++it) {
        const QString name = names.value(it.key(), QStringLiteral("رستوران #%1").arg(it.key()));
        series->append(name, it.value());
        m_reportRows << QStringList{name, QString::number(it.value(), 'f', 0)};
    }
    m_reportHeaders = {QStringLiteral("رستوران"), QStringLiteral("درآمد (تومان)")};

    auto *chart = new QChart();
    chart->addSeries(series);
    chart->setTitle(QStringLiteral("درآمد رستوران‌ها (تومان)"));
    chartView->setChart(chart);
}

void AdminPanel::showActiveRestaurantsChart()
{
    m_reportHeaders.clear();
    m_reportRows.clear();
    const QJsonArray orders = m_lastOrders.value(QLatin1String("data")).toArray();
    const QJsonArray users = m_lastUsers.value(QLatin1String("data")).toArray();

    QHash<int, int> orderCount;
    for (const QJsonValue &v : orders)
        orderCount[v.toObject().value(QLatin1String("restaurant_id")).toInt()] += 1;

    QHash<int, QString> names;
    for (const QJsonValue &u : users) {
        const QJsonObject obj = u.toObject();
        if (obj.value(QLatin1String("role")).toString() == QLatin1String("restaurant"))
            names.insert(obj.value(QLatin1String("id")).toInt(),
                         obj.value(QLatin1String("username")).toString());
    }
    if (orderCount.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("گزارش"),
                                 QStringLiteral("هنوز سفارشی ثبت نشده است."));
        return;
    }

    auto *set = new QBarSet(QStringLiteral("تعداد سفارش"));
    QStringList categories;
    for (auto it = orderCount.cbegin(); it != orderCount.cend(); ++it) {
        categories << names.value(it.key(), QStringLiteral("رستوران #%1").arg(it.key()));
        *set << it.value();
        m_reportRows << QStringList{categories.last(), QString::number(it.value())};
    }
    m_reportHeaders = {QStringLiteral("رستوران"), QStringLiteral("تعداد سفارش")};

    auto *series = new QBarSeries();
    series->append(set);

    auto *chart = new QChart();
    chart->addSeries(series);
    chart->setTitle(QStringLiteral("پرکاربردترین رستوران‌ها"));
    chart->setAnimationOptions(QChart::SeriesAnimations);

    auto *axisX = new QBarCategoryAxis();
    axisX->append(categories);
    chart->addAxis(axisX, Qt::AlignBottom);
    series->attachAxis(axisX);

    auto *axisY = new QValueAxis();
    chart->addAxis(axisY, Qt::AlignLeft);
    series->attachAxis(axisY);
    chart->legend()->hide();

    chartView->setChart(chart);
}

void AdminPanel::showAverageRatingChart()
{
    m_reportHeaders.clear();
    m_reportRows.clear();
    const QJsonArray reviews = m_lastReviews.value(QLatin1String("data")).toArray();
    if (reviews.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("گزارش"),
                                 QStringLiteral("هنوز نظری ثبت نشده است."));
        return;
    }

    QHash<QString, QPair<int, int>> ratingPerRestaurant; // name -> (sum, count)
    for (const QJsonValue &v : reviews) {
        const QJsonObject r = v.toObject();
        const QString name = r.value(QLatin1String("restaurant_name")).toString();
        auto &entry = ratingPerRestaurant[name];
        entry.first += r.value(QLatin1String("rating")).toInt();
        entry.second += 1;
    }

    auto *set = new QBarSet(QStringLiteral("میانگین امتیاز (از ۵)"));
    QStringList categories;
    for (auto it = ratingPerRestaurant.cbegin(); it != ratingPerRestaurant.cend(); ++it) {
        categories << it.key();
        const double average = double(it.value().first) / it.value().second;
        *set << average;
        m_reportRows << QStringList{categories.last(), QString::number(average, 'f', 2)};
    }
    m_reportHeaders = {QStringLiteral("رستوران"), QStringLiteral("میانگین امتیاز")};

    auto *series = new QBarSeries();
    series->append(set);

    auto *chart = new QChart();
    chart->addSeries(series);
    chart->setTitle(
        QStringLiteral("میانگین امتیاز مشتریان از رستوران‌ها"));
    chart->setAnimationOptions(QChart::SeriesAnimations);

    auto *axisX = new QBarCategoryAxis();
    axisX->append(categories);
    chart->addAxis(axisX, Qt::AlignBottom);
    series->attachAxis(axisX);

    auto *axisY = new QValueAxis();
    axisY->setRange(0, 5);
    chart->addAxis(axisY, Qt::AlignLeft);
    series->attachAxis(axisY);
    chart->legend()->hide();

    chartView->setChart(chart);
}
