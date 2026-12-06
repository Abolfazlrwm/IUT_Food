#include "logindialog.h"
#include "databasehandler.h"
#include "networkmanager.h"
#include "passwordpolicy.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QStyle>
#include <QVBoxLayout>

LoginDialog::LoginDialog(Mode mode, QWidget *parent)
    : QDialog(parent), m_mode(mode), m_db(&DataBaseHandler::instance())
{
    buildUi();

    setLayoutDirection(Qt::RightToLeft);
    setWindowTitle(mode == Mode::Customer     ? QStringLiteral("ورود مشتری")
                   : mode == Mode::Restaurant ? QStringLiteral("ورود رستوران")
                                              : QStringLiteral("ورود مدیر سیستم"));
    // v2.18: let the layout decide the height.  The old fixed 430/470 px
    // was shorter than the content, so Qt squeezed the server fields of
    // the connection box into unreadable 6-px slivers.
    setMinimumWidth(480);
    layout()->setSizeConstraint(QLayout::SetMinimumSize);
    adjustSize();
}

void LoginDialog::showMessage(const QString &text, const char *kind)
{
    m_messageLabel->setText(text);
    m_messageLabel->setProperty("kind", QString::fromLatin1(kind));
    m_messageLabel->style()->unpolish(m_messageLabel);
    m_messageLabel->style()->polish(m_messageLabel);
}

void LoginDialog::buildUi()
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(30, 28, 30, 28);
    layout->setSpacing(16);

    auto *title = new QLabel(m_mode == Mode::Customer     ? QStringLiteral("به IUT-Food خوش آمدید")
                             : m_mode == Mode::Restaurant ? QStringLiteral("پنل مدیریت رستوران")
                                                          : QStringLiteral("پنل مدیریت سیستم"));
    title->setObjectName("pageHeaderTitle");
    layout->addWidget(title);
    QString subtitleText;
    if (m_mode == Mode::Customer) {
        subtitleText = QStringLiteral("برای ادامه، وارد حساب کاربری خود شوید.");
    } else if (m_mode == Mode::Restaurant) {
        subtitleText = QStringLiteral("به پنل مدیریت رستوران خود وارد شوید.");
    } else {
        subtitleText = QStringLiteral("دسترسی امن مدیر سامانه.");
    }
    auto *subtitle = new QLabel(subtitleText, this);
    subtitle->setObjectName("pageHeaderSubtitle");
    subtitle->setWordWrap(true);
    layout->addWidget(subtitle);

    auto *form = new QFormLayout;
    form->setSpacing(10);
    // Remember the last successful login's username: the field a person
    // retypes every single day should already be there (the password stays
    // typed - we never persist those).  The Android emulator E2E leans on
    // the same prefill: injected keystrokes race the fresh IME connection,
    // so the less the driver must type the better.
    m_usernameEdit =
        new QLineEdit(QSettings().value(QStringLiteral("login/last_username")).toString());
    m_usernameEdit->setPlaceholderText(QStringLiteral("نام کاربری"));
    m_usernameEdit->setAccessibleName(QStringLiteral("نام کاربری"));
    m_usernameEdit->setMinimumWidth(300); // keeps the dialog comfortably wide
    m_passwordEdit = new QLineEdit;
    m_passwordEdit->setPlaceholderText(QStringLiteral("رمز عبور"));
    m_passwordEdit->setAccessibleName(QStringLiteral("رمز عبور"));
    m_passwordEdit->setEchoMode(QLineEdit::Password);
    form->addRow(QStringLiteral("نام کاربری:"), m_usernameEdit);
    form->addRow(QStringLiteral("رمز عبور:"), m_passwordEdit);
    auto *showPassword = new QCheckBox(QStringLiteral("نمایش رمز"));
    showPassword->setCursor(Qt::PointingHandCursor);
    connect(showPassword, &QCheckBox::toggled, this, [this](bool on) {
        m_passwordEdit->setEchoMode(on ? QLineEdit::Normal : QLineEdit::Password);
    });
    form->addRow(QString(), showPassword);
    layout->addLayout(form);
    // Enter signs in through the default button (m_loginButton) - no extra
    // returnPressed hook, which would fire the login a second time.

    // Extra fields only used when creating a new restaurant account.
    auto *restaurantBox =
        new QGroupBox(QStringLiteral("اطلاعات رستوران (فقط ثبت‌نام)"));
    auto *restaurantForm = new QFormLayout(restaurantBox);
    restaurantForm->setSpacing(8);
    m_nameEdit = new QLineEdit;
    m_nameEdit->setPlaceholderText(QStringLiteral("مثلاً: پیتزا پاردیس"));
    m_typeCombo = new QComboBox;
    m_typeCombo->addItems({QStringLiteral("فست فود"), QStringLiteral("ایرانی"),
                           QStringLiteral("ساندویچ"), QStringLiteral("گیلانی")});
    m_locationCombo = new QComboBox;
    m_locationCombo->addItems({QStringLiteral("منطقه یک"), QStringLiteral("منطقه 2")});
    m_priceCombo = new QComboBox;
    m_priceCombo->addItems(
        {QStringLiteral("اقتصادی"), QStringLiteral("متوسط"), QStringLiteral("گران")});
    restaurantForm->addRow(QStringLiteral("نام رستوران:"), m_nameEdit);
    restaurantForm->addRow(QStringLiteral("نوع غذا:"), m_typeCombo);
    restaurantForm->addRow(QStringLiteral("منطقه:"), m_locationCombo);
    restaurantForm->addRow(QStringLiteral("محدوده قیمت:"), m_priceCombo);
    layout->addWidget(restaurantBox);
    // Registration fields only make sense for the restaurant role; the
    // customer/admin dialogs stay compact.
    restaurantBox->setVisible(m_mode == Mode::Restaurant);

    // v2.3 connection settings: where to reach the server and whether to
    // wrap the channel in TLS.  Persisted so a demo setup survives a restart.
    const QSettings settings;
    auto *connBox = new QGroupBox(QStringLiteral("اتصال به سرور"));
    auto *connForm = new QFormLayout(connBox);
    connForm->setSpacing(8);
    m_hostEdit = new QLineEdit(
        settings.value(QStringLiteral("connection/host"), QStringLiteral("127.0.0.1")).toString());
    m_portEdit = new QLineEdit(
        settings.value(QStringLiteral("connection/port"), QStringLiteral("1234")).toString());
    m_portEdit->setValidator(new QIntValidator(1, 65535, m_portEdit));
    connForm->addRow(QStringLiteral("آدرس سرور:"), m_hostEdit);
    connForm->addRow(QStringLiteral("درگاه:"), m_portEdit);
    m_tlsCheck = new QCheckBox(QStringLiteral("رمزگذاری TLS"));
    // TLS is the default: credentials cross the network on every login, so
    // plaintext is the opt-OUT. Existing persisted settings still win.
    m_tlsCheck->setChecked(settings.value(QStringLiteral("connection/tls"), true).toBool());
    m_tlsTrustCheck = new QCheckBox(QStringLiteral("پذیرش گواهی self-signed (دمو)"));
    // Fail closed by default: accepting arbitrary certificates silently
    // defeats TLS. Demo setups opt in explicitly.
    m_tlsTrustCheck->setChecked(
        settings.value(QStringLiteral("connection/tlsTrust"), false).toBool());
    m_tlsTrustCheck->setEnabled(m_tlsCheck->isChecked());
    connect(m_tlsCheck, &QCheckBox::toggled, m_tlsTrustCheck, &QWidget::setEnabled);
    auto *tlsRow = new QHBoxLayout;
    tlsRow->setContentsMargins(0, 0, 0, 0);
    tlsRow->addWidget(m_tlsCheck);
    tlsRow->addWidget(m_tlsTrustCheck);
    tlsRow->addStretch(1);
    connForm->addRow(QString(), tlsRow);

#ifdef Q_OS_ANDROID
    // Phones (and the Android E2E drive, which TAB-walks to the TLS switch
    // and asserts that no checkable control is left checked) get the
    // connection panel unfolded and no fold button at all.
    layout->addWidget(connBox);
#else
    // v2.18: the connection settings are an "advanced" panel - folded by
    // default behind a one-line summary, like the server field of most
    // desktop clients; a first-time user only sees username + password.
    // Deliberately NOT a checkable button: accessibility tools report a
    // checkable control's state, and the panel state is not a setting.
    auto *connToggle = new QPushButton(this);
    connToggle->setProperty("uiClass", QStringLiteral("link"));
    connToggle->setCursor(Qt::PointingHandCursor);
    const auto updateToggle = [this, connToggle, connBox]() {
        connToggle->setText(
            QStringLiteral("%1 — سرور %2:%3%4")
                .arg(connBox->isVisibleTo(this) ? QStringLiteral("بستن تنظیمات اتصال")
                                                : QStringLiteral("تنظیمات اتصال"),
                     m_hostEdit->text().trimmed(), m_portEdit->text().trimmed(),
                     m_tlsCheck->isChecked() ? QStringLiteral(" (TLS)") : QString()));
    };
    connect(connToggle, &QPushButton::clicked, this, [this, connBox, updateToggle]() {
        connBox->setVisible(!connBox->isVisibleTo(this));
        updateToggle();
        adjustSize();
    });
    connect(m_hostEdit, &QLineEdit::textChanged, this, updateToggle);
    connect(m_portEdit, &QLineEdit::textChanged, this, updateToggle);
    connect(m_tlsCheck, &QCheckBox::toggled, this, updateToggle);
    connBox->setVisible(false);
    updateToggle();
    auto *toggleRow = new QHBoxLayout;
    toggleRow->addWidget(connToggle);
    toggleRow->addStretch(1);
    layout->addLayout(toggleRow);
    layout->addWidget(connBox);
#endif

    m_messageLabel = new QLabel;
    m_messageLabel->setObjectName("messageLabel");
    m_messageLabel->setWordWrap(true);
    layout->addWidget(m_messageLabel);

    auto *buttons = new QHBoxLayout;
    m_loginButton = new QPushButton(QStringLiteral("ورود"));
    m_loginButton->setDefault(true);
    m_loginButton->setMinimumHeight(44);
    m_loginButton->setCursor(Qt::PointingHandCursor);
    m_registerButton =
        new QPushButton(m_mode == Mode::Customer ? QStringLiteral("ایجاد حساب کاربری")
                                                 : QStringLiteral("ثبت رستوران"));
    m_registerButton->setProperty("uiClass", QStringLiteral("secondary"));
    m_registerButton->setMinimumHeight(44);
    m_registerButton->setCursor(Qt::PointingHandCursor);
    buttons->addWidget(m_loginButton, 1);
    buttons->addWidget(m_registerButton, 1);
    layout->addLayout(buttons);
    m_registerButton->setVisible(m_mode != Mode::Admin);

    if (m_mode == Mode::Customer)
        m_messageLabel->setText(QStringLiteral("حساب نمونه: demo_customer / 123456"));
    else if (m_mode == Mode::Restaurant)
        m_messageLabel->setText(QStringLiteral("حساب نمونه: kebab_hafez / 123456"));
    else
        m_messageLabel->setText(QStringLiteral("حساب نمونه: admin / admin123"));

    connect(m_loginButton, &QPushButton::clicked, this, &LoginDialog::onLoginClicked);
    connect(m_registerButton, &QPushButton::clicked, this, &LoginDialog::onRegisterClicked);
}

void LoginDialog::onLoginClicked()
{
    const QString username = m_usernameEdit->text().trimmed();
    const QString password = m_passwordEdit->text();
    if (username.isEmpty() || password.isEmpty()) {
        showMessage(QStringLiteral("نام کاربری و رمز عبور را وارد کنید."), "error");
        return;
    }

    QString role;
    int userId = -1;
    if (!m_db->loginUser(username, password, role, userId)) {
        showMessage(
            QStringLiteral(
                "ورود ناموفق بود؛ اطلاعات را بررسی کنید "
                "(یا اگر رستوران تازه ثبت کرده‌اید، منتظر تأیید مدیر بمانید)."),
            "error");
        m_passwordEdit->selectAll();
        m_passwordEdit->setFocus();
        return;
    }
    const QString expectedRole = m_mode == Mode::Customer     ? QStringLiteral("customer")
                                 : m_mode == Mode::Restaurant ? QStringLiteral("restaurant")
                                                              : QStringLiteral("admin");
    if (role != expectedRole) {
        showMessage(QStringLiteral("این حساب برای این بخش نیست."), "error");
        return;
    }

    // remember this login's username for the next launch (above)
    QSettings().setValue(QStringLiteral("login/last_username"), username);

    // Open the authenticated server session for this role as well: the
    // TCP answer carries the session token every later request needs.
    // With the TLS switch on the same JSON lines travel encrypted.
    QSettings settings;
    settings.setValue(QStringLiteral("connection/host"), m_hostEdit->text().trimmed());
    settings.setValue(QStringLiteral("connection/port"), m_portEdit->text().trimmed());
    settings.setValue(QStringLiteral("connection/tls"), m_tlsCheck->isChecked());
    settings.setValue(QStringLiteral("connection/tlsTrust"), m_tlsTrustCheck->isChecked());

    NetworkManager &net = NetworkManager::instance();
    net.connectToServer(m_hostEdit->text().trimmed(), quint16(m_portEdit->text().toInt()),
                        m_tlsCheck->isChecked(), m_tlsTrustCheck->isChecked());
    net.authenticateWith(username, password);

    m_userId = userId;
    m_username = username;
    accept();
}

void LoginDialog::onRegisterClicked()
{
    const QString username = m_usernameEdit->text().trimmed();
    const QString password = m_passwordEdit->text();
    if (username.isEmpty() || password.isEmpty()) {
        showMessage(QStringLiteral("نام کاربری و رمز عبور را وارد کنید."), "error");
        return;
    }
    // v2.18: the shared policy (8+ characters, not the username, not a
    // top-of-the-list password) instead of the old 4-character minimum.
    // Existing accounts keep signing in with whatever they already have.
    const PasswordPolicy::Issue issue = PasswordPolicy::check(username, password);
    if (issue != PasswordPolicy::Issue::None) {
        showMessage(PasswordPolicy::message(issue), "error");
        return;
    }

    bool ok = false;
    if (m_mode == Mode::Customer) {
        ok = m_db->registerCustomer(username, password,
                                    username, // display name defaults to the username
                                    QString());
    } else if (m_mode == Mode::Restaurant) {
        if (m_nameEdit->text().trimmed().isEmpty()) {
            showMessage(QStringLiteral("نام رستوران را وارد کنید."), "error");
            return;
        }
        ok = m_db->registerRestaurant(username, password, m_nameEdit->text().trimmed(),
                                      m_typeCombo->currentText(), m_locationCombo->currentText(),
                                      m_priceCombo->currentIndex() + 1);
    }

    if (!ok) {
        showMessage(QStringLiteral("این نام کاربری قبلاً استفاده شده است."), "error");
        return;
    }

    showMessage(
        m_mode == Mode::Customer
            ? QStringLiteral("حساب ساخته شد؛ حالا وارد شوید.")
            : QStringLiteral(
                  "رستوران ثبت شد؛ پس از تأیید مدیر سیستم می‌توانید وارد شوید."),
        "success");
}
