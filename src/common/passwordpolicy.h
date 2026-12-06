#ifndef PASSWORDPOLICY_H
#define PASSWORDPOLICY_H

#include <QString>
#include <QStringList>

/*!
 * v2.18: the single rule every NEW password must pass - account
 * registration in the client, the `change_password` wire command and the
 * server's first-admin bootstrap all call it, so the three can never
 * disagree.  Existing passwords are never re-checked: the demo accounts
 * keep signing in with their short demo passwords.
 *
 * The rule follows the spirit of NIST SP 800-63B: a minimum length, a
 * generous maximum (PBKDF2 hashes any length, the cap only bounds the
 * work per request), and a small deny-list of the passwords attackers
 * try first - instead of composition rules ("one digit, one symbol")
 * that push people toward predictable patterns.
 */
namespace PasswordPolicy {

constexpr int MinLength = 8;
constexpr int MaxLength = 128;

enum class Issue
{
    None,
    TooShort,
    TooLong,
    SameAsUsername,
    SingleCharacter,
    TooCommon,
};

//! Checks \p password as a new password for \p username.
inline Issue check(const QString &username, const QString &password)
{
    if (password.size() < MinLength)
        return Issue::TooShort;
    if (password.size() > MaxLength)
        return Issue::TooLong;
    if (!username.trimmed().isEmpty() &&
        password.compare(username.trimmed(), Qt::CaseInsensitive) == 0)
        return Issue::SameAsUsername;
    if (password.count(password.at(0)) == password.size())
        return Issue::SingleCharacter;
    static const QStringList common = {
        QStringLiteral("12345678"),    QStringLiteral("123456789"), QStringLiteral("1234567890"),
        QStringLiteral("87654321"),    QStringLiteral("password"),  QStringLiteral("password1"),
        QStringLiteral("password123"), QStringLiteral("qwertyui"),  QStringLiteral("qwerty123"),
        QStringLiteral("1q2w3e4r"),    QStringLiteral("abcd1234"),  QStringLiteral("iloveyou"),
        QStringLiteral("admin123"),    QStringLiteral("admin1234"), QStringLiteral("123123123"),
        QStringLiteral("11223344"),
    };
    if (common.contains(password.toLower()))
        return Issue::TooCommon;
    return Issue::None;
}

inline bool isAcceptable(const QString &username, const QString &password)
{
    return check(username, password) == Issue::None;
}

//! Stable snake_case code for the wire (`reason` of a weak_password error).
inline QString code(Issue issue)
{
    switch (issue) {
    case Issue::None:
        return QString();
    case Issue::TooShort:
        return QStringLiteral("too_short");
    case Issue::TooLong:
        return QStringLiteral("too_long");
    case Issue::SameAsUsername:
        return QStringLiteral("same_as_username");
    case Issue::SingleCharacter:
        return QStringLiteral("single_character");
    case Issue::TooCommon:
        return QStringLiteral("too_common");
    }
    return QString();
}

//! Persian explanation the UI shows as-is (empty for Issue::None).
inline QString message(Issue issue)
{
    switch (issue) {
    case Issue::None:
        return QString();
    case Issue::TooShort:
        return QStringLiteral("رمز عبور باید دست‌کم %1 کاراکتر باشد.")
            .arg(MinLength);
    case Issue::TooLong:
        return QStringLiteral("رمز عبور نباید بیشتر از %1 کاراکتر باشد.").arg(MaxLength);
    case Issue::SameAsUsername:
        return QStringLiteral("رمز عبور نباید با نام کاربری یکی باشد.");
    case Issue::SingleCharacter:
        return QStringLiteral("رمز عبور نباید فقط از یک کاراکتر تکراری ساخته شود.");
    case Issue::TooCommon:
        return QStringLiteral("این رمز عبور بسیار رایج است؛ رمز دیگری انتخاب کنید.");
    }
    return QString();
}

} // namespace PasswordPolicy

#endif // PASSWORDPOLICY_H
