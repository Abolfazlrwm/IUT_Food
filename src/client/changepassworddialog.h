#ifndef CHANGEPASSWORDDIALOG_H
#define CHANGEPASSWORDDIALOG_H

#include <QDialog>
#include <QJsonObject>

class QLabel;
class QLineEdit;
class QPushButton;

//! v2.18: password change for every role (customer, restaurant, admin).
//!
//! Until v2.18 a password could not be changed at all - there was no
//! wire command and no screen - so even the published demo passwords
//! could never be rotated.  With a server session the change is made on
//! the server (which verifies the current password, applies the shared
//! PasswordPolicy, counts failures toward the login lockout and signs
//! every other device out) and then mirrored into the local SQLite cache
//! so the offline-first sign-in keeps accepting it.  Without a session
//! only the local account changes, and the dialog says so.
class ChangePasswordDialog : public QDialog
{
    Q_OBJECT
public:
    ChangePasswordDialog(int userId, const QString &username, QWidget *parent = nullptr);

private slots:
    void submit();
    void onServerJson(const QJsonObject &message);

private:
    void showMessage(const QString &text, bool isError);
    void setBusy(bool busy);
    //! Makes the local cache accept the new password (see class docs).
    void mirrorLocally();

    int m_userId;
    QString m_username;
    QLineEdit *m_currentEdit = nullptr;
    QLineEdit *m_newEdit = nullptr;
    QLineEdit *m_confirmEdit = nullptr;
    QLabel *m_messageLabel = nullptr;
    QPushButton *m_submitButton = nullptr;
    bool m_waitingForServer = false;
    QString m_pendingCurrent; //!< kept only while the server answers
    QString m_pendingNew;
};

#endif // CHANGEPASSWORDDIALOG_H
