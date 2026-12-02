//! Unit tests for the v2.14 global dish search
//! (DataBaseHandler::searchFoods): approved-kitchen visibility, rows
//! that carry the kitchen's display name, cross-restaurant answers,
//! substring matching, ASCII case-folding and the empty-needle
//! contract ("match nothing", never "match everything").
#include <QtTest>

#include "databasehandler.h"

#include <QSqlQuery>

class FoodSearchTests : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.openDataBase(m_dir.filePath(QStringLiteral("foodsearch_test.db"))));
        QVERIFY(db.createTables());

        // Two approved kitchens whose menus overlap on purpose: "کوبیده"
        // lives in the kebab kitchen's classic dish and inside a pizza
        // kitchen's fusion dish, so one needle must cross the kitchens.
        QVERIFY(db.registerRestaurant(QStringLiteral("search_kebab"), QStringLiteral("pw"),
                                      QStringLiteral("آشپزخانه کباب"), QStringLiteral("ایرانی"),
                                      QStringLiteral("منطقه یک"), 2));
        const int kebabId = db.getUserId(QStringLiteral("search_kebab"));
        QVERIFY(kebabId > 0);
        QVERIFY(db.approveRestaurant(kebabId));
        QVERIFY(db.addFoodItem(kebabId, QStringLiteral("چلوکباب کوبیده"), 250000.0,
                               QStringLiteral("دو سیخ کباب کوبیده")));
        QVERIFY(db.addFoodItem(kebabId, QStringLiteral("جوجه کباب زعفرانی"), 180000.0,
                               QStringLiteral("یک سیخ")));
        QVERIFY(db.addFoodItem(kebabId, QStringLiteral("Double Burger"), 200000.0,
                               QStringLiteral("beef, cheddar")));

        QVERIFY(db.registerRestaurant(QStringLiteral("search_pizza"), QStringLiteral("pw"),
                                      QStringLiteral("آشپزخانه پیتزا"), QStringLiteral("فست فود"),
                                      QStringLiteral("منطقه دو"), 1));
        const int pizzaId = db.getUserId(QStringLiteral("search_pizza"));
        QVERIFY(pizzaId > 0);
        QVERIFY(db.approveRestaurant(pizzaId));
        QVERIFY(db.addFoodItem(pizzaId, QStringLiteral("پیتزا کوبیده‌ای"), 320000.0,
                               QStringLiteral("خمیر ایتالیایی")));
        QVERIFY(db.addFoodItem(pizzaId, QStringLiteral("سیب‌زمینی سرخ‌کرده"),
                               90000.0, QStringLiteral("خلالی")));

        // ...and a kitchen that was never approved, seeded below the
        // public API on purpose (addFoodItem refuses unapproved rows, so
        // legacy leftovers are exactly what this exercises).
        QVERIFY(db.registerRestaurant(QStringLiteral("search_ghost"), QStringLiteral("pw"),
                                      QStringLiteral("آشپزخانه نامرئی"), QStringLiteral("ایرانی"),
                                      QStringLiteral("منطقه یک"), 2));
        const int ghostId = db.getUserId(QStringLiteral("search_ghost"));
        QVERIFY(ghostId > 0);
        QSqlQuery raw;
        raw.prepare(QStringLiteral("INSERT INTO foods (restaurant_id, name, price, description) "
                                   "VALUES (:r, :n, :p, :d)"));
        raw.bindValue(QStringLiteral(":r"), ghostId);
        raw.bindValue(QStringLiteral(":n"), QStringLiteral("پیتزا مخفی"));
        raw.bindValue(QStringLiteral(":p"), 100000.0);
        raw.bindValue(QStringLiteral(":d"), QStringLiteral("نباید دیده شود"));
        QVERIFY(raw.exec());
    }

    //! One needle, two kitchens: the answer joins the kitchen's display
    //! name onto every row and skips the never-approved kitchen.
    void crossKitchenSearchCarriesKitchens()
    {
        QSqlQuery rows = DataBaseHandler::instance().searchFoods(QStringLiteral("کوبیده"));
        QStringList kitchens;
        QStringList names;
        while (rows.next()) {
            const QString kitchen = rows.value(QStringLiteral("restaurant_name")).toString();
            kitchens << kitchen;
            names << rows.value(QStringLiteral("name")).toString();
            QVERIFY(!kitchen.isEmpty());
            QVERIFY(rows.value(QStringLiteral("restaurant_id")).toInt() > 0);
        }
        QCOMPARE(names.size(), 2);
        QVERIFY(names.contains(QStringLiteral("چلوکباب کوبیده")));
        QVERIFY(names.contains(QStringLiteral("پیتزا کوبیده‌ای")));
        QVERIFY(kitchens.contains(QStringLiteral("آشپزخانه کباب")));
        QVERIFY(kitchens.contains(QStringLiteral("آشپزخانه پیتزا")));
    }

    //! Never-approved kitchens must not surface, even when their dishes
    //! match the needle.
    void unapprovedKitchenIsInvisible()
    {
        QSqlQuery rows = DataBaseHandler::instance().searchFoods(QStringLiteral("پیتزا"));
        QStringList names;
        while (rows.next())
            names << rows.value(QStringLiteral("name")).toString();
        QVERIFY(names.contains(QStringLiteral("پیتزا کوبیده‌ای")));
        QVERIFY(!names.contains(QStringLiteral("پیتزا مخفی")));
    }

    //! LIKE semantics are ASCII case-insensitive, so "double" finds
    //! "Double Burger".
    void asciiNeedleFoldsCase()
    {
        QSqlQuery rows = DataBaseHandler::instance().searchFoods(QStringLiteral("double"));
        QStringList names;
        while (rows.next())
            names << rows.value(QStringLiteral("name")).toString();
        QCOMPARE(names.size(), 1);
        QCOMPARE(names.first(), QStringLiteral("Double Burger"));
    }

    //! A needle that matches nothing is an empty answer, not an error.
    void unmatchedNeedleYieldsNoRows()
    {
        QSqlQuery rows = DataBaseHandler::instance().searchFoods(QStringLiteral("ناگت"));
        QVERIFY(!rows.next());
    }

    //! The empty-needle contract: blank input answers nothing at all.
    //! (The wire layer refuses it as `empty_query` before it gets here,
    //! but the data layer must not turn a blank into LIKE '%%'.)
    void blankNeedleMatchesNothing()
    {
        QSqlQuery rows = DataBaseHandler::instance().searchFoods(QStringLiteral("   "));
        QVERIFY(!rows.next());
        QSqlQuery empty = DataBaseHandler::instance().searchFoods(QString());
        QVERIFY(!empty.next());
    }
};

QTEST_MAIN(FoodSearchTests)
#include "foodsearch_tests.moc"
