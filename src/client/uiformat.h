#ifndef UIFORMAT_H
#define UIFORMAT_H

#include <QColor>
#include <QString>
#include <QStringList>

/*!
 * Small presentation helpers shared by every customer-facing window.
 *
 * Persian ordering apps (SnappFood, Reyhoon, the campus self-service
 * portals) all print prices the same way: Persian digits, a thousands
 * separator and the currency after the number - "۲۵۰٬۰۰۰ تومان".  The
 * client used to print raw doubles ("250000"), which is hard to read at
 * a glance and looked different in every dialog.
 */
namespace UiFormat {

//! Latin digits -> Persian digits (everything else untouched).
inline QString persianDigits(const QString &text)
{
    QString out = text;
    for (QChar &ch : out) {
        if (ch >= QLatin1Char('0') && ch <= QLatin1Char('9'))
            ch = QChar(0x06F0 + (ch.unicode() - '0'));
    }
    return out;
}

inline QString persianNumber(qint64 value)
{
    return persianDigits(QString::number(value));
}

//! 250000 -> "۲۵۰٬۰۰۰"
inline QString groupedNumber(double value)
{
    const qint64 rounded = qRound64(value);
    QString digits = QString::number(qAbs(rounded));
    for (int pos = digits.size() - 3; pos > 0; pos -= 3)
        digits.insert(pos, QChar(0x066C)); // Arabic thousands separator
    if (rounded < 0)
        digits.prepend(QLatin1Char('-'));
    return persianDigits(digits);
}

//! 250000 -> "۲۵۰٬۰۰۰ تومان"
inline QString price(double value)
{
    return groupedNumber(value) + QStringLiteral(" تومان");
}

//! price_range 1..3 -> "$", "$$", "$$$" style label in Persian.
inline QString priceRangeLabel(int range)
{
    switch (range) {
    case 1:
        return QStringLiteral("اقتصادی");
    case 2:
        return QStringLiteral("متوسط");
    case 3:
        return QStringLiteral("لوکس");
    default:
        return QString();
    }
}

//! Stable accent colour per restaurant so its card cover, avatar and
//! menu header always match (no images ship with the demo data).
inline QColor accentFor(const QString &key)
{
    static const QColor palette[] = {
        QColor(0xE8, 0x6F, 0x35), // orange
        QColor(0x2F, 0x9E, 0x6E), // green
        QColor(0x3B, 0x7D, 0xD8), // blue
        QColor(0xC2, 0x4E, 0x8A), // berry
        QColor(0x8A, 0x63, 0xD2), // purple
        QColor(0xD9, 0xA4, 0x1E), // saffron
        QColor(0x1F, 0x9A, 0xA8), // teal
    };
    uint hash = 0;
    for (const QChar ch : key)
        hash = hash * 31u + ch.unicode();
    return palette[hash % (sizeof(palette) / sizeof(palette[0]))];
}

//! First visible letter of a name, for the monogram avatars.
inline QString monogram(const QString &name)
{
    for (const QChar ch : name) {
        if (ch.isLetterOrNumber())
            return QString(ch);
    }
    return QStringLiteral("؟");
}

//! "۴٫۵" rating text.
inline QString rating(double value)
{
    return persianDigits(QString::number(value, 'f', 1)).replace(QLatin1Char('.'), QChar(0x066B));
}

//! v2.18: one wording for every wallet ledger row.  The profile page
//! renders both the local cache and the server's answer through it (the
//! two copies had drifted), and cancellation refunds - credited back by
//! the server since v2.18 - read as what they are instead of looking
//! like a second payment.
inline QString walletEntry(const QString &kind, double amount, int orderId)
{
    if (kind == QLatin1String("topup"))
        return QStringLiteral("+ شارژ کیف پول — %1").arg(price(amount));
    if (kind == QLatin1String("refund"))
        return QStringLiteral("+ بازگشت وجه سفارش لغوشده #%1 — %2")
            .arg(persianNumber(orderId), price(amount));
    return QStringLiteral("− پرداخت سفارش #%1 — %2").arg(persianNumber(orderId), price(amount));
}

} // namespace UiFormat

#endif // UIFORMAT_H
