//! v2.18 input validation at the data layer and in the shared policy
//! helpers.  Each case pins a value the old code stored or accepted:
//!   - updateFoodItem() took an empty name and a zero/negative price
//!     (every later checkout with that dish then failed)
//!   - createCoupon() took negative limits and arbitrary expiry text, and
//!     a date-only expiry ended at 00:00 of the day it named
//!   - the coupon minimum printed as "1e+06" in the Persian message
//!   - the customer "display name" field renamed the login username
//!   - a reservation with an explicit UTC offset was stored in that
//!     offset's wall-clock time instead of the server's local time
//!   - PasswordPolicy: the one rule for every new password
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>

#include "databasehandler.h"
#include "passwordpolicy.h"
#include "reservation.h"

class ValidationTests : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    int m_kitchen = -1;

    static QString storedExpiry(const QString &code)
    {
        QSqlQuery q(QSqlDatabase::database());
        q.prepare(QStringLiteral("SELECT expires_at FROM coupons WHERE code = :c"));
        q.bindValue(QStringLiteral(":c"), code);
        return (q.exec() && q.next()) ? q.value(0).toString() : QStringLiteral("<missing>");
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.openDataBase(m_dir.filePath(QStringLiteral("validation_test.db"))));
        QVERIFY(db.createTables());
        QVERIFY(db.registerRestaurant(QStringLiteral("v_kitchen"), QStringLiteral("pw-kitchen"),
                                      QStringLiteral("V Kitchen"), QStringLiteral("fast food"),
                                      QStringLiteral("zone 1"), 1));
        m_kitchen = db.getUserId(QStringLiteral("v_kitchen"));
        QVERIFY(db.approveRestaurant(m_kitchen));
    }

    void menuWritesShareOneRule()
    {
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.addFoodItem(m_kitchen, QStringLiteral("  Kebab  "), 150'000.0, QString()));
        const FoodItem kebab = db.getMenuForRestaurant(m_kitchen).value(0);
        QCOMPARE(kebab.name, QStringLiteral("Kebab")); // stored trimmed

        // Rejected on add...
        QVERIFY(!db.addFoodItem(m_kitchen, QStringLiteral("   "), 10'000.0, QString()));
        QVERIFY(!db.addFoodItem(m_kitchen, QString(101, QLatin1Char('x')), 10'000.0, QString()));
        QVERIFY(!db.addFoodItem(m_kitchen, QStringLiteral("Gold"), 2.0e12, QString()));
        QVERIFY(!db.addFoodItem(m_kitchen, QStringLiteral("Essay"), 1.0,
                                QString(1001, QLatin1Char('d'))));

        // ...and, new in v2.18, on update too.
        QVERIFY(!db.updateFoodItem(kebab.id, QString(), 10'000.0, QString()));
        QVERIFY(!db.updateFoodItem(kebab.id, QStringLiteral("Kebab"), 0.0, QString()));
        QVERIFY(!db.updateFoodItem(kebab.id, QStringLiteral("Kebab"), -5'000.0, QString()));
        QVERIFY(!db.updateFoodItem(kebab.id, QStringLiteral("Kebab"), 2.0e12, QString()));
        const FoodItem unchanged = db.getMenuForRestaurant(m_kitchen).value(0);
        QCOMPARE(unchanged.price, 150'000.0);
        QCOMPARE(unchanged.name, QStringLiteral("Kebab"));

        QVERIFY(db.updateFoodItem(kebab.id, QStringLiteral(" Kebab XL "), 180'000.0,
                                  QStringLiteral("bigger")));
        QCOMPARE(db.getMenuForRestaurant(m_kitchen).value(0).name, QStringLiteral("Kebab XL"));
    }

    void couponsRejectNonsenseAndNormalizeExpiry()
    {
        auto &db = DataBaseHandler::instance();
        QVERIFY(!db.createCoupon(QStringLiteral("NEGMIN"), QStringLiteral("amount"), 10.0, -1.0,
                                 QString(), 0));
        QVERIFY(!db.createCoupon(QStringLiteral("NEGUSE"), QStringLiteral("amount"), 10.0, 0.0,
                                 QString(), -3));
        QVERIFY(!db.createCoupon(QStringLiteral("JUNK"), QStringLiteral("amount"), 10.0, 0.0,
                                 QStringLiteral("next tuesday"), 0));
        QVERIFY(!db.createCoupon(QString(65, QLatin1Char('C')), QStringLiteral("amount"), 10.0, 0.0,
                                 QString(), 0));

        // A date-only expiry is valid through the END of that day...
        const QString today = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));
        QVERIFY(db.createCoupon(QStringLiteral("TODAY"), QStringLiteral("amount"), 5'000.0, 0.0,
                                today, 0));
        QCOMPARE(storedExpiry(QStringLiteral("TODAY")), today + QStringLiteral(" 23:59:59"));
        QVERIFY2(db.validateCoupon(QStringLiteral("TODAY"), 100'000.0).ok,
                 "a coupon must still be valid on the day its expiry names");

        // ...a full timestamp is kept as given, and an empty one never expires.
        QVERIFY(db.createCoupon(QStringLiteral("STAMP"), QStringLiteral("amount"), 5'000.0, 0.0,
                                QStringLiteral("2031-01-02 03:04:05"), 0));
        QCOMPARE(storedExpiry(QStringLiteral("STAMP")), QStringLiteral("2031-01-02 03:04:05"));
        QVERIFY(db.createCoupon(QStringLiteral("FOREVER"), QStringLiteral("amount"), 5'000.0, 0.0,
                                QString(), 0));
        QCOMPARE(storedExpiry(QStringLiteral("FOREVER")), QString());
    }

    void couponMinimumReadsLikeMoney()
    {
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.createCoupon(QStringLiteral("BIGSPEND"), QStringLiteral("percent"), 10.0,
                                1'000'000.0, QString(), 0));
        const CouponResult r = db.validateCoupon(QStringLiteral("BIGSPEND"), 50'000.0);
        QVERIFY(!r.ok);
        QVERIFY2(r.message.contains(QStringLiteral("1000000")), qPrintable(r.message));
        QVERIFY2(!r.message.contains(QStringLiteral("e+")), qPrintable(r.message));
    }

    void displayProfileNeverRenamesTheLogin()
    {
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.registerCustomer(QStringLiteral("login_name"), QStringLiteral("pw-12345"),
                                    QStringLiteral("Old Display"), QStringLiteral("Dorm 1")));
        const int id = db.getUserId(QStringLiteral("login_name"));
        QVERIFY(
            db.updateDisplayProfile(id, QStringLiteral("  Sara K.  "), QStringLiteral("Dorm 9")));

        QSqlQuery details = db.getUserDetails(id);
        QVERIFY(details.next());
        QCOMPARE(details.value(QStringLiteral("username")).toString(),
                 QStringLiteral("login_name"));
        QCOMPARE(details.value(QStringLiteral("name")).toString(), QStringLiteral("Sara K."));
        QCOMPARE(details.value(QStringLiteral("address")).toString(), QStringLiteral("Dorm 9"));

        QVERIFY(!db.updateDisplayProfile(id, QStringLiteral("   "), QString()));
        QVERIFY(!db.updateDisplayProfile(id, QString(61, QLatin1Char('n')), QString()));
        QVERIFY(!db.updateDisplayProfile(424242, QStringLiteral("Ghost"), QString()));
    }

    //! The same instant written with a foreign offset is stored as the
    //! server's local wall-clock time.
    void reservationOffsetsAreNormalizedToLocalTime()
    {
        const QDateTime now = QDateTime::currentDateTime();
        const QDateTime target = now.addSecs(3 * 60 * 60);
        // Pick an offset that differs from local time so the test bites
        // in every time zone (CI runners are usually UTC).
        int offset = 5 * 3600 + 1800; // +05:30
        if (target.offsetFromUtc() == offset)
            offset = -4 * 3600;
        // toOffsetFromUtc() (not QTimeZone::fromSecondsAheadOfUtc, which
        // is Qt >= 6.5) keeps the suite building on the distro Qt 6.4 leg.
        const QString foreign = target.toOffsetFromUtc(offset).toString(Qt::ISODate);

        const ReservationCheck check = validateReservation(now, foreign);
        QVERIFY2(check.ok, qPrintable(foreign + QStringLiteral(" -> ") + check.message));
        QCOMPARE(check.normalized, target.toString(QStringLiteral("yyyy-MM-ddTHH:mm")));
    }

    void passwordPolicy()
    {
        using PasswordPolicy::Issue;
        QCOMPARE(PasswordPolicy::check(QStringLiteral("ali"), QStringLiteral("short")),
                 Issue::TooShort);
        QCOMPARE(PasswordPolicy::check(QStringLiteral("ali"), QString(129, QLatin1Char('b'))),
                 Issue::TooLong);
        QCOMPARE(
            PasswordPolicy::check(QStringLiteral("sara_karimi"), QStringLiteral("Sara_Karimi")),
            Issue::SameAsUsername);
        QCOMPARE(PasswordPolicy::check(QStringLiteral("ali"), QStringLiteral("aaaaaaaaaa")),
                 Issue::SingleCharacter);
        QCOMPARE(PasswordPolicy::check(QStringLiteral("ali"), QStringLiteral("Admin123")),
                 Issue::TooCommon);
        QCOMPARE(PasswordPolicy::check(QStringLiteral("ali"), QStringLiteral("12345678")),
                 Issue::TooCommon);
        QCOMPARE(PasswordPolicy::check(QStringLiteral("ali"), QStringLiteral("saffron-rice-42")),
                 Issue::None);
        QVERIFY(PasswordPolicy::isAcceptable(QStringLiteral("ali"), QStringLiteral("چلوکباب۱۴۰۵")));

        // Every issue has a wire code and a Persian message; None has neither.
        for (const Issue issue : {Issue::TooShort, Issue::TooLong, Issue::SameAsUsername,
                                  Issue::SingleCharacter, Issue::TooCommon}) {
            QVERIFY(!PasswordPolicy::code(issue).isEmpty());
            QVERIFY(!PasswordPolicy::message(issue).isEmpty());
        }
        QVERIFY(PasswordPolicy::code(Issue::None).isEmpty());
    }
};

QTEST_MAIN(ValidationTests)
#include "validation_tests.moc"
