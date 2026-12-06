#include "changepassworddialog.h"

#include "databasehandler.h"
#include "networkmanager.h"
#include "passwordpolicy.h"
#include "uiformat.h"
#include "uiicons.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

ChangePasswordDialog::ChangePasswordDialog(int userId, const QString &username, QWidget *parent)
    : QDialog(parent), m_userId(userId), m_username(username)
{
    setWindowTitle(QStringLiteral("تغییر رمز عبور"));
    setLayoutDirection(Qt::RightToLeft);
    setMinimumWidth(440);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 22, 24, 22);
    layout->setSpacing(14);

    auto *title = new QLabel(QStringLiteral("تغییر رمز عبور «%1»").arg(username), this);
    title->setObjectName(QStringLiteral("pageHeaderTitle"));
    layout->addWidget(title);

    auto *hint = new QLabel(
        QStringLiteral(
            "رمز تازه باید دست‌کم %1 کاراکتر باشد، با نام کاربری یکی نباشد و از "
            "رمزهای رایج نباشد. پس از ثبت، دستگاه‌های دیگرِ این حساب خارج می‌شوند.")
            .arg(UiFormat::persianNumber(PasswordPolicy::MinLength)),
        this);
    hint->setWordWrap(true);
    hint->setProperty("uiClass", QStringLiteral("mutedLabel"));
    layout->addWidget(hint);

    auto *form = new QFormLayout;
    form->setSpacing(10);
    const auto passwordField = [this](const QString &accessibleName) {
        auto *edit = new QLineEdit(this);
        edit->setEchoMode(QLineEdit::Password);
        edit->setMaxLength(PasswordPolicy::MaxLength);
        edit->setAccessibleName(accessibleName);
        return edit;
    };
    m_currentEdit = passwordField(QStringLiteral("رمز عبور فعلی"));
    m_newEdit = passwordField(QStringLiteral("رمز عبور تازه"));
    m_confirmEdit = passwordField(QStringLiteral("تکرار رمز عبور تازه"));
    form->addRow(QStringLiteral("رمز فعلی:"), m_currentEdit);
    form->addRow(QStringLiteral("رمز تازه:"), m_newEdit);
    form->addRow(QStringLiteral("تکرار رمز تازه:"), m_confirmEdit);
    layout->addLayout(form);

    m_messageLabel = new QLabel(this);
    m_messageLabel->setObjectName(QStringLiteral("messageLabel"));
    m_messageLabel->setWordWrap(true);
    m_messageLabel->setVisible(false); // no empty tinted box before the first message
    layout->addWidget(m_messageLabel);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_submitButton = buttons->button(QDialogButtonBox::Ok);
    m_submitButton->setText(QStringLiteral("ثبت رمز تازه"));
    m_submitButton->setDefault(true);
    QPushButton *cancelButton = buttons->button(QDialogButtonBox::Cancel);
    cancelButton->setText(QStringLiteral("انصراف"));
    UiIcons::setStyleClass(cancelButton, QStringLiteral("ghost")); // as in the checkout dialog
    layout->addWidget(buttons);

    connect(m_submitButton, &QPushButton::clicked, this, &ChangePasswordDialog::submit);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(&NetworkManager::instance(), &NetworkManager::jsonReceived, this,
            &ChangePasswordDialog::onServerJson);
    m_currentEdit->setFocus();
}

void ChangePasswordDialog::showMessage(const QString &text, bool isError)
{
    m_messageLabel->setText(text);
    m_messageLabel->setVisible(!text.isEmpty());
    m_messageLabel->setProperty("kind", isError ? QStringLiteral("error") : QStringLiteral("info"));
    m_messageLabel->style()->unpolish(m_messageLabel);
    m_messageLabel->style()->polish(m_messageLabel);
}

void ChangePasswordDialog::setBusy(bool busy)
{
    m_submitButton->setEnabled(!busy);
    m_currentEdit->setEnabled(!busy);
    m_newEdit->setEnabled(!busy);
    m_confirmEdit->setEnabled(!busy);
}

void ChangePasswordDialog::submit()
{
    if (m_waitingForServer)
        return;
    const QString current = m_currentEdit->text();
    const QString next = m_newEdit->text();
    if (current.isEmpty()) {
        showMessage(QStringLiteral("رمز عبور فعلی را وارد کنید."), true);
        m_currentEdit->setFocus();
        return;
    }
    if (next != m_confirmEdit->text()) {
        showMessage(QStringLiteral("تکرار رمز تازه با خودِ آن یکی نیست."), true);
        m_confirmEdit->selectAll();
        m_confirmEdit->setFocus();
        return;
    }
    if (next == current) {
        showMessage(QStringLiteral("رمز تازه باید با رمز فعلی فرق داشته باشد."), true);
        return;
    }
    const PasswordPolicy::Issue issue = PasswordPolicy::check(m_username, next);
    if (issue != PasswordPolicy::Issue::None) {
        showMessage(PasswordPolicy::message(issue), true);
        m_newEdit->selectAll();
        m_newEdit->setFocus();
        return;
    }

    NetworkManager &net = NetworkManager::instance();
    if (net.isConnected() && net.hasSession()) {
        m_pendingCurrent = current;
        m_pendingNew = next;
        m_waitingForServer = true;
        setBusy(true);
        showMessage(QStringLiteral("در حال ثبت روی سرور…"), false);
        net.sendJson(QJsonObject{{QStringLiteral("command"), QStringLiteral("change_password")},
                                 {QStringLiteral("current_password"), current},
                                 {QStringLiteral("new_password"), next}});
        return;
    }

    // Offline: only this device's account changes.
    if (!DataBaseHandler::instance().changePassword(m_userId, current, next)) {
        showMessage(QStringLiteral("رمز عبور فعلی درست نیست."), true);
        m_currentEdit->selectAll();
        m_currentEdit->setFocus();
        return;
    }
    QMessageBox::information(
        this, QStringLiteral("رمز عبور تغییر کرد"),
        QStringLiteral("رمز عبور روی همین دستگاه تغییر کرد. سرور در دسترس نبود؛ اگر حساب "
                       "شما روی سرور هم هست، پس از اتصال دوباره رمز را آنجا هم تغییر دهید."));
    accept();
}

void ChangePasswordDialog::mirrorLocally()
{
    DataBaseHandler &db = DataBaseHandler::instance();
    QString role;
    int id = -1;
    // Same machine as the server (shared database): already done there.
    if (db.loginUser(m_username, m_pendingNew, role, id))
        return;
    // A separate local cache: bring it in line so offline sign-in works.
    db.changePassword(m_userId, m_pendingCurrent, m_pendingNew);
}

void ChangePasswordDialog::onServerJson(const QJsonObject &message)
{
    if (!m_waitingForServer ||
        message.value(QLatin1String("command")).toString() != QLatin1String("change_password"))
        return;
    m_waitingForServer = false;
    setBusy(false);

    if (!message.value(QLatin1String("success")).toBool()) {
        m_pendingCurrent.clear();
        m_pendingNew.clear();
        const QString error = message.value(QLatin1String("error")).toString();
        if (error == QLatin1String("account_locked")) {
            showMessage(
                QStringLiteral("چند تلاش ناموفق پشت سر هم؛ %1 ثانیه دیگر دوباره امتحان کنید.")
                    .arg(UiFormat::persianNumber(
                        message.value(QLatin1String("retry_after_seconds")).toInt())),
                true);
            return;
        }
        const QString text = message.value(QLatin1String("message")).toString();
        showMessage(text.isEmpty() ? QStringLiteral("سرور تغییر رمز را نپذیرفت.") : text, true);
        if (error == QLatin1String("wrong_password")) {
            m_currentEdit->selectAll();
            m_currentEdit->setFocus();
        }
        return;
    }

    mirrorLocally();
    m_pendingCurrent.clear();
    m_pendingNew.clear();
    const int others = message.value(QLatin1String("other_sessions_revoked")).toInt();
    QMessageBox::information(
        this, QStringLiteral("رمز عبور تغییر کرد"),
        others > 0 ? QStringLiteral("رمز عبور تازه ثبت شد و %1 نشست دیگرِ این حساب بسته شد.")
                         .arg(UiFormat::persianNumber(others))
                   : QStringLiteral("رمز عبور تازه ثبت شد."));
    accept();
}
