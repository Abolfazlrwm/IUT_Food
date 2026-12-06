//! Unit tests for user accounts: registration, login, blocking and the
//! transparent legacy-SHA-256 -> PBKDF2 password migration.
#include <QElapsedTimer>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <vector>

#include "databasehandler.h"
#include "passwordhasher.h"

class UsersTests : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    //! Median wall time of \p runs loginUser() calls, in nanoseconds.
    static qint64 medianLoginNs(const QString &user, const QString &password, int runs = 5)
    {
        auto &db = DataBaseHandler::instance();
        std::vector<qint64> samples;
        QString role;
        int id = -1;
        for (int i = 0; i < runs; ++i) {
            QElapsedTimer timer;
            timer.start();
            db.loginUser(user, password, role, id);
            samples.push_back(timer.nsecsElapsed());
        }
        std::sort(samples.begin(), samples.end());
        return samples[samples.size() / 2];
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.openDataBase(m_dir.filePath(QStringLiteral("users_test.db"))));
        QVERIFY(db.createTables());
    }

    void registrationAndLogin()
    {
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.registerUser(QStringLiteral("alice"), QStringLiteral("wonderland"),
                                QStringLiteral("customer")));
        QVERIFY(!db.registerUser(QStringLiteral("alice"), QStringLiteral("other"),
                                 QStringLiteral("customer"))); // duplicate

        QString role;
        int id = -1;
        QVERIFY(db.loginUser(QStringLiteral("alice"), QStringLiteral("wonderland"), role, id));
        QCOMPARE(role, QStringLiteral("customer"));
        QCOMPARE(id, db.getUserId(QStringLiteral("alice")));
        QCOMPARE(db.getUserRole(QStringLiteral("alice")), QStringLiteral("customer"));

        QVERIFY(!db.loginUser(QStringLiteral("alice"), QStringLiteral("wrong-pw"), role, id));
        QVERIFY(!db.loginUser(QStringLiteral("ghost"), QStringLiteral("whatever"), role, id));
    }

    //! Registered passwords are stored salted — never in plain text and
    //! never as a bare unsalted digest.
    void storedHashIsPbkdf2()
    {
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.registerUser(QStringLiteral("bob"), QStringLiteral("builder"),
                                QStringLiteral("customer")));
        QSqlQuery q(QSqlDatabase::database());
        q.prepare(QStringLiteral("SELECT password FROM users WHERE username = :u"));
        q.bindValue(QStringLiteral(":u"), QStringLiteral("bob"));
        QVERIFY(q.exec() && q.next());
        const QString stored = q.value(0).toString();
        QVERIFY(PasswordHasher::isPbkdf2(stored));
        QVERIFY(!stored.contains(QStringLiteral("builder")));
    }

    //! The v2.0 -> v2.1 story: a row carrying a bare SHA-256 digest logs in
    //! fine and is transparently re-hashed to PBKDF2 on that first login.
    void legacyHashIsMigratedOnLogin()
    {
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.registerUser(QStringLiteral("carol"), QStringLiteral("temp-pw"),
                                QStringLiteral("customer")));

        // Simulate a pre-v2.1 row.
        QSqlQuery q(QSqlDatabase::database());
        q.prepare(QStringLiteral("UPDATE users SET password = :p WHERE username = :u"));
        q.bindValue(QStringLiteral(":p"), PasswordHasher::legacySha256(QStringLiteral("temp-pw")));
        q.bindValue(QStringLiteral(":u"), QStringLiteral("carol"));
        QVERIFY(q.exec());

        QString role;
        int id = -1;
        QVERIFY(db.loginUser(QStringLiteral("carol"), QStringLiteral("temp-pw"), role, id));
        QVERIFY(id > 0);

        // The stored hash has been upgraded in place.
        QVERIFY(
            q.exec(QStringLiteral("SELECT password FROM users WHERE id = ") + QString::number(id)));
        QVERIFY(q.next());
        QVERIFY2(PasswordHasher::isPbkdf2(q.value(0).toString()),
                 "legacy hash must be replaced by PBKDF2 after first login");

        // And the account keeps working with the same password.
        QVERIFY(db.loginUser(QStringLiteral("carol"), QStringLiteral("temp-pw"), role, id));
        QVERIFY(!db.loginUser(QStringLiteral("carol"), QStringLiteral("temp-p"), role, id));
    }

    void blockUnblockCycle()
    {
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.registerUser(QStringLiteral("dave"), QStringLiteral("pw"),
                                QStringLiteral("customer")));
        int id = db.getUserId(QStringLiteral("dave"));

        QString role;
        QVERIFY(db.loginUser(QStringLiteral("dave"), QStringLiteral("pw"), role, id));
        QVERIFY(db.blockUser(id));
        QVERIFY(!db.loginUser(QStringLiteral("dave"), QStringLiteral("pw"), role, id));
        QVERIFY(db.unblockUser(id));
        QVERIFY(db.loginUser(QStringLiteral("dave"), QStringLiteral("pw"), role, id));
    }

    void customerProfileFields()
    {
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.registerCustomer(QStringLiteral("erin"), QStringLiteral("pw"),
                                    QStringLiteral("Erin E."), QStringLiteral("Tehran, Vanak")));
        QSqlQuery details = db.getUserDetails(db.getUserId(QStringLiteral("erin")));
        QVERIFY(details.next());
        QCOMPARE(details.value(QStringLiteral("name")).toString(), QStringLiteral("Erin E."));
        QCOMPARE(details.value(QStringLiteral("address")).toString(),
                 QStringLiteral("Tehran, Vanak"));

        QVERIFY(db.updateUserDetails(db.getUserId(QStringLiteral("erin")),
                                     QStringLiteral("erin_updated"),
                                     QStringLiteral("Tehran, Niavaran")));
        // updateUserDetails renames the login name; the display name the
        // profile dialog shows is carried in `name` and survives the edit.
        QCOMPARE(db.getUserName(db.getUserId(QStringLiteral("erin_updated"))),
                 QStringLiteral("erin_updated"));
        QSqlQuery renamed(QSqlDatabase::database());
        QVERIFY(
            renamed.exec(QStringLiteral("SELECT name FROM users WHERE username = 'erin_updated'")));
        QVERIFY(renamed.next());
        QCOMPARE(renamed.value(0).toString(), QStringLiteral("Erin E."));
        QCOMPARE(db.getUserName(db.getUserId(QStringLiteral("ghost_username"))),
                 QString()); // unknown id resolves to an empty name
    }

    //! v2.18: isAccountActive() applies exactly the sign-in rule - the
    //! row exists, is not blocked and (for restaurants) is approved.
    void accountActivityFollowsModeration()
    {
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.registerUser(QStringLiteral("frank"), QStringLiteral("pw-frank"),
                                QStringLiteral("customer")));
        const int frank = db.getUserId(QStringLiteral("frank"));
        QVERIFY(db.isAccountActive(frank));
        QVERIFY(db.blockUser(frank));
        QVERIFY(!db.isAccountActive(frank));
        QVERIFY(db.unblockUser(frank));
        QVERIFY(db.isAccountActive(frank));

        // A restaurant is inactive until an admin approves it.
        QVERIFY(db.registerRestaurant(QStringLiteral("grill"), QStringLiteral("pw-grill"),
                                      QStringLiteral("Grill"), QStringLiteral("fast food"),
                                      QStringLiteral("zone 1"), 1));
        const int grill = db.getUserId(QStringLiteral("grill"));
        QVERIFY(!db.isAccountActive(grill));
        QVERIFY(db.approveRestaurant(grill));
        QVERIFY(db.isAccountActive(grill));
        QVERIFY(db.disapproveRestaurant(grill));
        QVERIFY(!db.isAccountActive(grill));

        QVERIFY(db.deleteUser(frank));
        QVERIFY(!db.isAccountActive(frank));
        QVERIFY(!db.isAccountActive(-1));
    }

    //! v2.18: moderation reports what actually happened - an unknown id,
    //! or approving a non-restaurant, is a failure, not a silent success.
    void moderationOfMissingAccountsFails()
    {
        auto &db = DataBaseHandler::instance();
        QVERIFY(!db.blockUser(424242));
        QVERIFY(!db.unblockUser(424242));
        QVERIFY(!db.deleteUser(424242));
        QVERIFY(!db.approveRestaurant(424242));
        QVERIFY(!db.disapproveRestaurant(424242));
        QVERIFY(db.registerUser(QStringLiteral("gina"), QStringLiteral("pw-gina"),
                                QStringLiteral("customer")));
        QVERIFY(!db.approveRestaurant(db.getUserId(QStringLiteral("gina")))); // not a restaurant
    }

    //! v2.18: a login for an unknown (or blocked) username costs a full
    //! PBKDF2 run just like a wrong password on a real account.  Before,
    //! the miss returned in microseconds, so response timing alone told
    //! an attacker which usernames exist.  The bound is deliberately
    //! loose (half the known-account time) so scheduler noise and
    //! sanitizer builds cannot flake it; the regression it guards is a
    //! factor of ~1000.
    void unknownUsernameCostsAFullKeyDerivation()
    {
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.registerUser(QStringLiteral("henry"), QStringLiteral("correct-horse"),
                                QStringLiteral("customer")));
        // Warm-up: the equalizer hash is derived lazily on first use.
        medianLoginNs(QStringLiteral("nobody_here"), QStringLiteral("x"), 1);

        const qint64 known = medianLoginNs(QStringLiteral("henry"), QStringLiteral("wrong"));
        const qint64 unknown =
            medianLoginNs(QStringLiteral("nobody_here"), QStringLiteral("wrong"));
        QVERIFY2(unknown * 2 >= known,
                 qPrintable(QStringLiteral("unknown-user login %1 us vs known-user %2 us")
                                .arg(unknown / 1000)
                                .arg(known / 1000)));

        // Blocked accounts are indistinguishable from unknown ones too.
        const int henry = db.getUserId(QStringLiteral("henry"));
        QVERIFY(db.blockUser(henry));
        const qint64 blocked = medianLoginNs(QStringLiteral("henry"), QStringLiteral("wrong"));
        QVERIFY2(blocked * 2 >= known,
                 qPrintable(QStringLiteral("blocked-user login %1 us vs known-user %2 us")
                                .arg(blocked / 1000)
                                .arg(known / 1000)));
        QVERIFY(db.unblockUser(henry));
    }

    //! v2.18: a password can be changed - only with the current one, only
    //! for an active account, and legacy SHA-256 rows qualify too.
    void passwordChangeNeedsTheCurrentPassword()
    {
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.registerUser(QStringLiteral("ivy"), QStringLiteral("old-password-1"),
                                QStringLiteral("customer")));
        const int ivy = db.getUserId(QStringLiteral("ivy"));
        QString role;
        int id = -1;

        QVERIFY(!db.changePassword(ivy, QStringLiteral("not-it"), QStringLiteral("new-pass-22")));
        QVERIFY(db.loginUser(QStringLiteral("ivy"), QStringLiteral("old-password-1"), role, id));

        QVERIFY(db.changePassword(ivy, QStringLiteral("old-password-1"),
                                  QStringLiteral("new-pass-22")));
        QVERIFY(db.loginUser(QStringLiteral("ivy"), QStringLiteral("new-pass-22"), role, id));
        QVERIFY(!db.loginUser(QStringLiteral("ivy"), QStringLiteral("old-password-1"), role, id));

        // A pre-v2.1 row (bare SHA-256) can be changed with its password too.
        QSqlQuery q(QSqlDatabase::database());
        q.prepare(QStringLiteral("UPDATE users SET password = :p WHERE id = :id"));
        q.bindValue(QStringLiteral(":p"),
                    PasswordHasher::legacySha256(QStringLiteral("legacy-pw")));
        q.bindValue(QStringLiteral(":id"), ivy);
        QVERIFY(q.exec());
        QVERIFY(
            db.changePassword(ivy, QStringLiteral("legacy-pw"), QStringLiteral("fresh-pass-33")));
        QVERIFY(db.loginUser(QStringLiteral("ivy"), QStringLiteral("fresh-pass-33"), role, id));

        // A blocked (or unknown) account cannot change anything.
        QVERIFY(db.blockUser(ivy));
        QVERIFY(!db.changePassword(ivy, QStringLiteral("fresh-pass-33"),
                                   QStringLiteral("blocked-pass-44")));
        QVERIFY(db.unblockUser(ivy));
        QVERIFY(!db.changePassword(424242, QStringLiteral("x"), QStringLiteral("whatever-55")));
    }
};

QTEST_MAIN(UsersTests)
#include "users_tests.moc"
