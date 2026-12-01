#ifndef MEALPLAN_H
#define MEALPLAN_H

#include <QDate>
#include <QString>
#include <QStringList>

//! The weekly plan every campus food-automation suite publishes: which
//! dishes the kitchen serves on which weekday.  IUT-Food gives each
//! restaurant the same instrument, and scheduled reservations (v2.11)
//! are checked against it - reserving a dish for a day the kitchen
//! does not serve it is refused by the server.
//!
//! The Iranian week starts on Saturday, so weekdays are numbered
//! 0=شنبه .. 6=جمعه, which is NOT Qt's dayOfWeek() (1=Monday..7=Sunday).
//! Both sides run the same helpers: the server for the off-plan check,
//! the client for the editor, the viewer and the checkout hint.
namespace MealPlan {

//! Saturday-based weekday index (0=شنبه .. 6=جمعه) for a calendar date.
inline int weekdayOf(const QDate &date)
{
    // Qt: Mon=1 Tue=2 Wed=3 Thu=4 Fri=5 Sat=6 Sun=7
    // Plan: Sat=0 Sun=1 Mon=2 Tue=3 Wed=4 Thu=5 Fri=6
    return (date.dayOfWeek() + 1) % 7;
}

inline QStringList dayNames()
{
    return {QStringLiteral("شنبه"), QStringLiteral("یکشنبه"),
            QStringLiteral("دوشنبه"), QStringLiteral("سه‌شنبه"),
            QStringLiteral("چهارشنبه"), QStringLiteral("پنجشنبه"),
            QStringLiteral("جمعه")};
}

inline QString dayName(int weekday)
{
    const QStringList names = dayNames();
    return (weekday >= 0 && weekday < names.size()) ? names.at(weekday)
                                                    : QString();
}

} // namespace MealPlan

#endif // MEALPLAN_H
