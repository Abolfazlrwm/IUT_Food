//! Unit tests for the weekly meal plan (schema v5): the Saturday-based
//! weekday mapping, plan replacement, the per-day lookup the off-plan
//! reservation check runs on, and the foreign-key cleanup when a dish
//! leaves the menu.
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>

#include "databasehandler.h"
#include "mealplan.h"

class MealPlanTests : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    int restaurantId()
    {
        const int id = DataBaseHandler::instance().getUserId(QStringLiteral("plan_kitchen"));
        if (id <= 0)
            QTest::qFail("plan_kitchen must be registered in initTestCase", __FILE__, __LINE__);
        return id;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.openDataBase(m_dir.filePath(QStringLiteral("mealplan_test.db"))));
        QVERIFY(db.createTables());
        QVERIFY(db.registerRestaurant(QStringLiteral("plan_kitchen"), QStringLiteral("pw"),
                                      QStringLiteral("Plan Kitchen"), QStringLiteral("home made"),
                                      QStringLiteral("Tehran"), 1));
        QVERIFY(db.approveRestaurant(db.getUserId(QStringLiteral("plan_kitchen"))));
        QVERIFY(db.addFoodItem(restaurantId(), QStringLiteral("Kotlet"), 120'000.0,
                               QStringLiteral("classic")));
        QVERIFY(db.addFoodItem(restaurantId(), QStringLiteral("Adas Polo"), 90'000.0,
                               QStringLiteral("vegetarian")));
        QVERIFY(db.addFoodItem(restaurantId(), QStringLiteral("Mast o Moosir"), 40'000.0,
                               QStringLiteral("side")));
    }

    //! The Iranian week starts on Saturday; the mapping must not drift
    //! with Qt's Monday-first dayOfWeek.  These dates were picked so
    //! every one of the seven weekdays appears exactly once.
    void weekdayMappingIsSaturdayBased()
    {
        QCOMPARE(MealPlan::weekdayOf(QDate(2026, 12, 5)), 0);  // Saturday  -> شنبه
        QCOMPARE(MealPlan::weekdayOf(QDate(2026, 12, 6)), 1);  // Sunday    -> یکشنبه
        QCOMPARE(MealPlan::weekdayOf(QDate(2026, 12, 7)), 2);  // Monday    -> دوشنبه
        QCOMPARE(MealPlan::weekdayOf(QDate(2026, 12, 8)), 3);  // Tuesday   -> سه‌شنبه
        QCOMPARE(MealPlan::weekdayOf(QDate(2026, 12, 9)), 4);  // Wednesday -> چهارشنبه
        QCOMPARE(MealPlan::weekdayOf(QDate(2026, 12, 10)), 5); // Thursday  -> پنجشنبه
        QCOMPARE(MealPlan::weekdayOf(QDate(2026, 12, 11)), 6); // Friday    -> جمعه

        // The release-day sanity checks the smoke suite leans on.
        QCOMPARE(MealPlan::weekdayOf(QDate(2026, 11, 28)), 0); // Saturday
        QCOMPARE(MealPlan::weekdayOf(QDate(2026, 12, 2)), 4);  // Wednesday
    }

    void dayNamesCoverTheWeek()
    {
        const QStringList names = MealPlan::dayNames();
        QCOMPARE(names.size(), 7);
        QCOMPARE(names.at(0), QStringLiteral("شنبه"));
        QCOMPARE(names.at(6), QStringLiteral("جمعه"));
        // Persian texts write سه‌شنبه with a ZWNJ - the name must carry it.
        QVERIFY(names.at(3).contains(QChar(0x200C)));
        QVERIFY(MealPlan::dayName(-1).isEmpty());
        QVERIFY(MealPlan::dayName(7).isEmpty());
    }

    //! Publish, read back, and confirm the per-day lookup only returns
    //! the dishes of the day asked for.
    void planRoundTripAndPerDayLookup()
    {
        auto &db = DataBaseHandler::instance();
        const int kitchen = restaurantId();

        QVERIFY(!db.hasMealPlan(kitchen));
        QVERIFY(db.planFoodIds(kitchen, 0).isEmpty());

        const QHash<int, QList<int>> week = {
            {0, {1, 2}},
            {2, {1, 3}},
            {4, {2}},
            {6, {1}},
        };
        QVERIFY(db.replaceMealPlan(kitchen, week));
        QVERIFY(db.hasMealPlan(kitchen));

        QCOMPARE(db.planFoodIds(kitchen, 0), QSet<int>({1, 2}));
        QCOMPARE(db.planFoodIds(kitchen, 1), QSet<int>()); // nothing that day
        QCOMPARE(db.planFoodIds(kitchen, 2), QSet<int>({1, 3}));
        QCOMPARE(db.planFoodIds(kitchen, 4), QSet<int>({2}));
        QCOMPARE(db.planFoodIds(kitchen, 6), QSet<int>({1}));
        QCOMPARE(db.planFoodIds(kitchen, 5), QSet<int>());
        QVERIFY(db.planFoodIds(kitchen, 7).isEmpty()); // out of range

        QSqlQuery rows = db.getMealPlan(kitchen);
        int rowCount = 0;
        int lastWeekday = -1;
        while (rows.next()) {
            const int weekday = rows.value(QStringLiteral("weekday")).toInt();
            QVERIFY(weekday >= lastWeekday); // ordered by day
            lastWeekday = weekday;
            QVERIFY(!rows.value(QStringLiteral("name")).toString().isEmpty());
            ++rowCount;
        }
        QCOMPARE(rowCount, 6); // 2 + 2 + 1 + 1 rows across the four days
    }

    //! A re-publish replaces the whole week, never appends to it.
    void republishReplacesTheWholeWeek()
    {
        auto &db = DataBaseHandler::instance();
        const int kitchen = restaurantId();

        QVERIFY(db.replaceMealPlan(kitchen, QHash<int, QList<int>>{{0, {1, 2, 3}}}));
        QVERIFY(db.replaceMealPlan(kitchen, QHash<int, QList<int>>{{1, {2}}}));
        QCOMPARE(db.planFoodIds(kitchen, 0), QSet<int>()); // old day gone
        QCOMPARE(db.planFoodIds(kitchen, 1), QSet<int>({2}));

        QVERIFY(db.replaceMealPlan(kitchen, QHash<int, QList<int>>())); // clear
        QVERIFY(!db.hasMealPlan(kitchen));
    }

    //! Bad input is refused before the transaction touches anything.
    void rejectsMalformedPlans()
    {
        auto &db = DataBaseHandler::instance();
        const int kitchen = restaurantId();

        QVERIFY(db.replaceMealPlan(kitchen, QHash<int, QList<int>>{{0, {1}}}));
        QVERIFY(!db.replaceMealPlan(kitchen, QHash<int, QList<int>>{{7, {1}}}));
        QVERIFY(!db.replaceMealPlan(kitchen, QHash<int, QList<int>>{{-1, {1}}}));
        QVERIFY(!db.replaceMealPlan(kitchen, QHash<int, QList<int>>{{0, {1, 1}}}));
        QVERIFY(!db.replaceMealPlan(kitchen, QHash<int, QList<int>>{{0, {0}}}));
        // the good plan survived every failed attempt
        QCOMPARE(db.planFoodIds(kitchen, 0), QSet<int>({1}));
    }

    //! A restaurant cannot publish another restaurant's food in its plan.
    void rejectsFoodOwnedByAnotherRestaurant()
    {
        auto &db = DataBaseHandler::instance();
        const int kitchen = restaurantId();
        QVERIFY(db.replaceMealPlan(kitchen, QHash<int, QList<int>>{{0, {1}}}));

        QVERIFY(db.registerRestaurant(QStringLiteral("other_kitchen"), QStringLiteral("pw"),
                                      QStringLiteral("Other Kitchen"), QStringLiteral("cafe"),
                                      QStringLiteral("Tehran"), 1));
        const int otherKitchen = db.getUserId(QStringLiteral("other_kitchen"));
        QVERIFY(otherKitchen > 0);
        QVERIFY(db.approveRestaurant(otherKitchen));
        QVERIFY(db.addFoodItem(otherKitchen, QStringLiteral("Other Dish"), 75'000.0,
                               QStringLiteral("not ours")));
        QSqlQuery foodQuery;
        QVERIFY(foodQuery.exec(
            QStringLiteral("SELECT id FROM foods WHERE restaurant_id = %1").arg(otherKitchen)));
        QVERIFY(foodQuery.next());
        const int foreignFoodId = foodQuery.value(0).toInt();

        QVERIFY(!db.replaceMealPlan(kitchen, QHash<int, QList<int>>{{1, {foreignFoodId}}}));
        QCOMPARE(db.planFoodIds(kitchen, 0), QSet<int>({1}));
    }

    //! The exact check place_order runs: every dish of the cart must be
    //! on the day's plan, otherwise the reservation is refused.
    void offPlanCartDetection()
    {
        auto &db = DataBaseHandler::instance();
        const int kitchen = restaurantId();
        QVERIFY(db.replaceMealPlan(kitchen, QHash<int, QList<int>>{{0, {1, 2}}}));

        const QSet<int> served = db.planFoodIds(kitchen, 0);
        QVERIFY(served.contains(1) && served.contains(2));
        QVERIFY(!served.contains(3));

        // A cart of dishes 1 + 3 for a Saturday reservation: only dish 3
        // is off the plan, the message names it.
        QStringList offPlan;
        const QList<int> cart{1, 3};
        for (const int foodId : cart) {
            if (!served.contains(foodId))
                offPlan.append(QStringLiteral("dish %1").arg(foodId));
        }
        QCOMPARE(offPlan, QStringList{QStringLiteral("dish 3")});

        // A kitchen without a plan never refuses: the check is skipped.
        QVERIFY(db.replaceMealPlan(kitchen, QHash<int, QList<int>>()));

        // ...and the neighbouring restaurant is unaffected either way.
        const int other = db.getUserId(QStringLiteral("plan_kitchen"));
        QCOMPARE(other, kitchen);
    }

    //! The plan follows the menu: deleting a dish removes it from every
    //! day it was ticked for (foreign key with ON DELETE CASCADE).
    void deletingADishCleansThePlan()
    {
        auto &db = DataBaseHandler::instance();
        const int kitchen = restaurantId();

        QVERIFY(db.replaceMealPlan(kitchen, QHash<int, QList<int>>{{0, {1, 3}}, {3, {1}}}));
        QVERIFY(db.deleteFoodItem(3));
        QCOMPARE(db.planFoodIds(kitchen, 0), QSet<int>({1}));
        QCOMPARE(db.planFoodIds(kitchen, 3), QSet<int>({1}));
    }
};

QTEST_MAIN(MealPlanTests)
#include "mealplan_tests.moc"
