#ifndef RESERVATION_H
#define RESERVATION_H

#include <QDateTime>
#include <QString>

//! Rules for the v2.11 scheduled reservations: an order may be placed
//! NOW for a pickup window in the future, the way the university
//! food-automation suites reserve meals up to a week ahead.
//!
//! The clock is injected so the rules are deterministic and directly
//! unit-testable.  Both the server (`place_order`) and the client
//! (checkout dialog) run the same check - the server stays the
//! authority, the client only wants the same error message its user
//! would get from the wire.
struct ReservationCheck
{
    bool ok = false;
    QString message;    //!< Persian explanation when !ok
    QString normalized; //!< canonical "yyyy-MM-ddTHH:mm" when ok
};

inline ReservationCheck validateReservation(const QDateTime &now, const QString &raw,
                                            int minLeadMinutes = 30, int horizonDays = 7)
{
    ReservationCheck check;
    const QString text = raw.trimmed();

    QDateTime when = QDateTime::fromString(text, Qt::ISODate);
    if (!when.isValid())
        when = QDateTime::fromString(text, QStringLiteral("yyyy-MM-dd HH:mm"));
    if (!when.isValid()) {
        check.message = QStringLiteral("قالب زمان رزرو درست نیست؛ مثلاً: 2026-12-05T12:30");
        return check;
    }
    // v2.18: an ISO string with an explicit offset ("...Z", "+03:30")
    // names a moment, not a wall-clock reading.  Normalizing it in its own
    // zone stored a different local time than the customer picked (and
    // the meal-plan weekday check could look at the wrong day), so the
    // canonical form is always the server's local time.
    when = when.toLocalTime();

    // The pickup slot is stored to the minute. Check that same minute, not
    // seconds that would disappear on save and shorten the minimum lead.
    const QTime time = when.time();
    const QDateTime slot = when.addMSecs(-time.second() * 1000 - time.msec());
    if (slot < now.addSecs(minLeadMinutes * 60)) {
        check.message =
            QStringLiteral(
                "رزرو باید دست‌کم %1 دقیقه بعد از الآن باشد.")
                .arg(minLeadMinutes);
        return check;
    }
    if (when > now.addDays(horizonDays)) {
        check.message =
            QStringLiteral(
                "رزرو بیشتر از %1 روز آینده امکان‌پذیر نیست.")
                .arg(horizonDays);
        return check;
    }

    check.ok = true;
    check.normalized = slot.toString(QStringLiteral("yyyy-MM-ddTHH:mm"));
    return check;
}

#endif // RESERVATION_H
