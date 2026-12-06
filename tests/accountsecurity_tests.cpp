//! v2.18 account-state enforcement, exercised against a real Server
//! in-process on an ephemeral plain-TCP port (the chatroom/handshake
//! harness).  Before v2.18 a session token outlived the account behind
//! it: blocking, deleting or disapproving a user left every token it
//! already held working for the rest of its sliding 30-minute lifetime
//! - i.e. indefinitely while the client kept talking.  The suite pins:
//!
//!   - moderation revokes the target's tokens and closes its open
//!     connections with a session_revoked notice naming the reason
//!   - an account disabled out-of-band (another process writing the
//!     shared database) is refused on its very next request
//!   - an admin cannot block, delete or disapprove their own account
//!   - moderating an account that does not exist reports failure
#include <QDateTime>
#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlQuery>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

#include "databasehandler.h"
#include "demodata.h"
#include "server.h"

class AccountSecurityTests : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Server *m_server = nullptr;
    quint16 m_port = 0;

    //! Sends one request line and returns the reply whose echoed
    //! "command" matches; push notifications are left unread only when
    //! they arrive after the reply.
    QJsonObject roundTrip(QTcpSocket *sock, const QJsonObject &request, int ms = 5000)
    {
        sock->write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
        sock->flush();
        QElapsedTimer timer;
        timer.start();
        const QString wantCommand = request.value(QLatin1String("command")).toString();
        while (timer.elapsed() < ms) {
            while (sock->canReadLine()) {
                const QJsonObject obj = QJsonDocument::fromJson(sock->readLine()).object();
                if (obj.value(QLatin1String("command")).toString() == wantCommand)
                    return obj;
            }
            QTest::qWait(20);
        }
        return {};
    }

    QJsonObject command(QTcpSocket *sock, const QString &token, const QString &name,
                        QJsonObject fields = {})
    {
        fields[QLatin1String("command")] = name;
        if (!token.isEmpty())
            fields[QLatin1String("token")] = token;
        return roundTrip(sock, fields);
    }

    //! Connects a fresh socket; QVERIFY-friendly through the bool.
    bool connectSocket(QTcpSocket &sock)
    {
        sock.connectToHost(QHostAddress::LocalHost, m_port);
        return sock.waitForConnected(3000);
    }

    QString login(QTcpSocket *sock, const QString &user, const QString &pass)
    {
        const QJsonObject reply =
            roundTrip(sock, QJsonObject{{QStringLiteral("command"), QStringLiteral("login")},
                                        {QStringLiteral("username"), user},
                                        {QStringLiteral("password"), pass}});
        return reply.value(QLatin1String("success")).toBool()
                   ? reply.value(QLatin1String("session_token")).toString()
                   : QString();
    }

    //! Waits for a push of \p type; an empty object means none arrived.
    QJsonObject waitForPush(QTcpSocket *sock, const QString &type, int ms = 3000)
    {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < ms) {
            while (sock->canReadLine()) {
                const QJsonObject obj = QJsonDocument::fromJson(sock->readLine()).object();
                if (obj.value(QLatin1String("type")).toString() == type)
                    return obj;
            }
            QTest::qWait(20);
        }
        return {};
    }

    int userId(const QString &username) { return DataBaseHandler::instance().getUserId(username); }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.openDataBase(m_dir.filePath(QStringLiteral("account_security_test.db"))));
        QVERIFY(db.createTables());
        seedDemoData(db); // admin / admin123, demo_customer / 123456, kebab_hafez / 123456

        m_server = new Server(&db, this);
        QVERIFY(m_server->listen(QHostAddress::LocalHost, 0));
        m_port = m_server->serverPort();
        QVERIFY(m_port > 0);
    }

    void cleanupTestCase()
    {
        if (m_server)
            m_server->close();
    }

    //! The core regression: a blocked customer's live connection is told
    //! why and closed, and the token it held is dead everywhere.
    void blockRevokesLiveSessionsAndClosesConnections()
    {
        QTcpSocket customer, admin, replay;
        QVERIFY(connectSocket(customer));
        QVERIFY(connectSocket(admin));
        const QString customerToken =
            login(&customer, QStringLiteral("demo_customer"), QStringLiteral("123456"));
        const QString adminToken =
            login(&admin, QStringLiteral("admin"), QStringLiteral("admin123"));
        QVERIFY(!customerToken.isEmpty());
        QVERIFY(!adminToken.isEmpty());

        // Sanity: the customer's token works before the block.
        QVERIFY(command(&customer, customerToken, QStringLiteral("get_wallet_balance"))
                    .contains(QLatin1String("balance")));

        const int customerId = userId(QStringLiteral("demo_customer"));
        const QJsonObject blocked = command(&admin, adminToken, QStringLiteral("block_user"),
                                            {{QStringLiteral("user_id"), customerId}});
        QCOMPARE(blocked.value(QLatin1String("success")).toBool(), true);

        const QJsonObject notice = waitForPush(&customer, QStringLiteral("session_revoked"));
        QVERIFY2(!notice.isEmpty(), "the blocked user's connection was not told");
        QCOMPARE(notice.value(QLatin1String("reason")).toString(), QStringLiteral("block_user"));
        QTRY_VERIFY_WITH_TIMEOUT(customer.state() == QAbstractSocket::UnconnectedState, 3000);

        // Replaying the old token from a brand-new connection fails too.
        QVERIFY(connectSocket(replay));
        const QJsonObject replayed =
            command(&replay, customerToken, QStringLiteral("get_wallet_balance"));
        QCOMPARE(replayed.value(QLatin1String("success")).toBool(), false);
        QCOMPARE(replayed.value(QLatin1String("error")).toString(), QStringLiteral("unauthorized"));

        // A blocked account cannot mint a new session either...
        QVERIFY(
            login(&replay, QStringLiteral("demo_customer"), QStringLiteral("123456")).isEmpty());

        // ...until the admin lifts the block.
        QCOMPARE(command(&admin, adminToken, QStringLiteral("unblock_user"),
                         {{QStringLiteral("user_id"), customerId}})
                     .value(QLatin1String("success"))
                     .toBool(),
                 true);
        QVERIFY(
            !login(&replay, QStringLiteral("demo_customer"), QStringLiteral("123456")).isEmpty());
    }

    //! A block written straight into the shared database by another
    //! process (no moderation command ever reached this server) still
    //! stops the session on its next request.
    void outOfBandBlockIsEnforcedOnTheNextRequest()
    {
        auto &db = DataBaseHandler::instance();
        QTcpSocket customer;
        QVERIFY(connectSocket(customer));
        const QString token =
            login(&customer, QStringLiteral("demo_customer"), QStringLiteral("123456"));
        QVERIFY(!token.isEmpty());

        const int customerId = userId(QStringLiteral("demo_customer"));
        QVERIFY(db.blockUser(customerId));

        const QJsonObject refused = command(&customer, token, QStringLiteral("get_my_orders"));
        QCOMPARE(refused.value(QLatin1String("success")).toBool(), false);
        QCOMPARE(refused.value(QLatin1String("error")).toString(),
                 QStringLiteral("account_inactive"));

        // The token was revoked on the spot, so even after the account is
        // reactivated the old token stays dead - a fresh login is needed.
        QVERIFY(db.unblockUser(customerId));
        const QJsonObject stale = command(&customer, token, QStringLiteral("get_my_orders"));
        QCOMPARE(stale.value(QLatin1String("error")).toString(), QStringLiteral("unauthorized"));
        QVERIFY(
            !login(&customer, QStringLiteral("demo_customer"), QStringLiteral("123456")).isEmpty());
    }

    //! Self-moderation would lock the admin out of the only console that
    //! can undo it.
    void adminCannotDisableOwnAccount()
    {
        QTcpSocket admin;
        QVERIFY(connectSocket(admin));
        const QString token = login(&admin, QStringLiteral("admin"), QStringLiteral("admin123"));
        QVERIFY(!token.isEmpty());
        const int adminId = userId(QStringLiteral("admin"));

        for (const QString &verb : {QStringLiteral("block_user"), QStringLiteral("delete_user"),
                                    QStringLiteral("disapprove_restaurant")}) {
            const QJsonObject reply =
                command(&admin, token, verb, {{QStringLiteral("user_id"), adminId}});
            QCOMPARE(reply.value(QLatin1String("success")).toBool(), false);
            QCOMPARE(reply.value(QLatin1String("error")).toString(), QStringLiteral("forbidden"));
        }
        // The account and its session are untouched.
        QVERIFY(DataBaseHandler::instance().isAccountActive(adminId));
        QCOMPARE(command(&admin, token, QStringLiteral("get_users"))
                     .value(QLatin1String("data"))
                     .toArray()
                     .isEmpty(),
                 false);
    }

    //! Moderating an id that does not exist used to answer success:true.
    void moderatingAnUnknownAccountFails()
    {
        QTcpSocket admin;
        QVERIFY(connectSocket(admin));
        const QString token = login(&admin, QStringLiteral("admin"), QStringLiteral("admin123"));
        QVERIFY(!token.isEmpty());
        for (const QString &verb :
             {QStringLiteral("block_user"), QStringLiteral("unblock_user"),
              QStringLiteral("delete_user"), QStringLiteral("approve_restaurant")}) {
            const QJsonObject reply =
                command(&admin, token, verb, {{QStringLiteral("user_id"), 987654}});
            QVERIFY2(!reply.isEmpty(), qPrintable(verb));
            QCOMPARE(reply.value(QLatin1String("success")).toBool(), false);
        }
    }

    //! Disapproving a restaurant takes its dashboard offline immediately.
    void disapprovedRestaurantLosesItsSession()
    {
        QTcpSocket kitchen, admin;
        QVERIFY(connectSocket(kitchen));
        QVERIFY(connectSocket(admin));
        const QString kitchenToken =
            login(&kitchen, QStringLiteral("kebab_hafez"), QStringLiteral("123456"));
        const QString adminToken =
            login(&admin, QStringLiteral("admin"), QStringLiteral("admin123"));
        QVERIFY(!kitchenToken.isEmpty());
        QVERIFY(!adminToken.isEmpty());

        const int kitchenId = userId(QStringLiteral("kebab_hafez"));
        QCOMPARE(command(&admin, adminToken, QStringLiteral("disapprove_restaurant"),
                         {{QStringLiteral("user_id"), kitchenId}})
                     .value(QLatin1String("success"))
                     .toBool(),
                 true);
        const QJsonObject notice = waitForPush(&kitchen, QStringLiteral("session_revoked"));
        QCOMPARE(notice.value(QLatin1String("reason")).toString(),
                 QStringLiteral("disapprove_restaurant"));
        QTRY_VERIFY_WITH_TIMEOUT(kitchen.state() == QAbstractSocket::UnconnectedState, 3000);

        // Restore the demo kitchen for any later test.
        QVERIFY(DataBaseHandler::instance().approveRestaurant(kitchenId));
    }

    //! Deleting an account kills its sessions; nothing dangles.
    void deletedAccountLosesItsSession()
    {
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.registerCustomer(QStringLiteral("short_lived"), QStringLiteral("s3cret-pass"),
                                    QStringLiteral("Short Lived"), QString()));
        QTcpSocket victim, admin, replay;
        QVERIFY(connectSocket(victim));
        QVERIFY(connectSocket(admin));
        const QString victimToken =
            login(&victim, QStringLiteral("short_lived"), QStringLiteral("s3cret-pass"));
        const QString adminToken =
            login(&admin, QStringLiteral("admin"), QStringLiteral("admin123"));
        QVERIFY(!victimToken.isEmpty());
        QVERIFY(!adminToken.isEmpty());

        QCOMPARE(command(&admin, adminToken, QStringLiteral("delete_user"),
                         {{QStringLiteral("user_id"), userId(QStringLiteral("short_lived"))}})
                     .value(QLatin1String("success"))
                     .toBool(),
                 true);
        QCOMPARE(waitForPush(&victim, QStringLiteral("session_revoked"))
                     .value(QLatin1String("reason"))
                     .toString(),
                 QStringLiteral("delete_user"));
        QVERIFY(connectSocket(replay));
        QCOMPARE(command(&replay, victimToken, QStringLiteral("get_wallet_balance"))
                     .value(QLatin1String("error"))
                     .toString(),
                 QStringLiteral("unauthorized"));
        QCOMPARE(db.getUserId(QStringLiteral("short_lived")), -1);
    }

    //! v2.18: update_profile used to store any login name - empty, padded
    //! or kilobytes long - and live sessions kept quoting the old one.
    void profileRenameIsValidatedAndFollowedBySessions()
    {
        QTcpSocket customer;
        QVERIFY(connectSocket(customer));
        const QString token =
            login(&customer, QStringLiteral("demo_customer"), QStringLiteral("123456"));
        QVERIFY(!token.isEmpty());
        const int id = userId(QStringLiteral("demo_customer"));

        const QStringList rejected = {QString(), QStringLiteral("ab"), QStringLiteral(" padded"),
                                      QStringLiteral("has space"), QString(33, QLatin1Char('x'))};
        for (const QString &name : rejected) {
            const QJsonObject reply = command(
                &customer, token, QStringLiteral("update_profile"),
                {{QStringLiteral("user_id"), id},
                 {QStringLiteral("data"), QJsonObject{{QStringLiteral("username"), name},
                                                      {QStringLiteral("address"), QString()}}}});
            QVERIFY2(reply.value(QLatin1String("error")).toString() ==
                         QLatin1String("invalid_profile"),
                     qPrintable(QStringLiteral("accepted username '%1'").arg(name)));
        }
        QCOMPARE(DataBaseHandler::instance().getUserName(id), QStringLiteral("demo_customer"));

        const auto rename = [&](const QString &name) {
            return command(
                &customer, token, QStringLiteral("update_profile"),
                {{QStringLiteral("user_id"), id},
                 {QStringLiteral("data"), QJsonObject{{QStringLiteral("username"), name},
                                                      {QStringLiteral("address"), QString()}}}});
        };
        QCOMPARE(rename(QStringLiteral("renamed_cust")).value(QLatin1String("success")).toBool(),
                 true);
        SessionManager::Session session;
        QVERIFY(m_server->sessions().resolve(token, &session, QDateTime::currentMSecsSinceEpoch()));
        QCOMPARE(session.username, QStringLiteral("renamed_cust"));
        QCOMPARE(rename(QStringLiteral("demo_customer")).value(QLatin1String("success")).toBool(),
                 true);
    }

    //! v2.18: only a restaurant may publish a weekly plan - a customer
    //! is refused with forbidden instead of a vague data-layer failure.
    void customerCannotPublishAMealPlan()
    {
        QTcpSocket customer;
        QVERIFY(connectSocket(customer));
        const QString token =
            login(&customer, QStringLiteral("demo_customer"), QStringLiteral("123456"));
        QVERIFY(!token.isEmpty());
        const QJsonObject reply =
            command(&customer, token, QStringLiteral("set_meal_plan"),
                    {{QStringLiteral("restaurant_id"), userId(QStringLiteral("demo_customer"))},
                     {QStringLiteral("plan"), QJsonArray()}});
        QCOMPARE(reply.value(QLatin1String("error")).toString(), QStringLiteral("forbidden"));
    }

    //! v2.18: change_password - policy first, the current password always,
    //! and every other device of the account is signed out on success.
    void passwordChangeSignsOutOtherDevices()
    {
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.registerCustomer(QStringLiteral("pw_changer"), QStringLiteral("first-pass-123"),
                                    QStringLiteral("PW"), QString()));
        QTcpSocket phone, laptop;
        QVERIFY(connectSocket(phone));
        QVERIFY(connectSocket(laptop));
        const QString phoneToken =
            login(&phone, QStringLiteral("pw_changer"), QStringLiteral("first-pass-123"));
        const QString laptopToken =
            login(&laptop, QStringLiteral("pw_changer"), QStringLiteral("first-pass-123"));
        QVERIFY(!phoneToken.isEmpty());
        QVERIFY(!laptopToken.isEmpty());

        const auto change = [&](const QString &current, const QString &next) {
            return command(&phone, phoneToken, QStringLiteral("change_password"),
                           {{QStringLiteral("current_password"), current},
                            {QStringLiteral("new_password"), next}});
        };
        QJsonObject reply = change(QStringLiteral("first-pass-123"), QStringLiteral("short"));
        QCOMPARE(reply.value(QLatin1String("error")).toString(), QStringLiteral("weak_password"));
        QCOMPARE(reply.value(QLatin1String("reason")).toString(), QStringLiteral("too_short"));

        reply = change(QStringLiteral("not-my-password"), QStringLiteral("second-pass-456"));
        QCOMPARE(reply.value(QLatin1String("error")).toString(), QStringLiteral("wrong_password"));

        reply = change(QStringLiteral("first-pass-123"), QStringLiteral("second-pass-456"));
        QCOMPARE(reply.value(QLatin1String("success")).toBool(), true);
        QCOMPARE(reply.value(QLatin1String("other_sessions_revoked")).toInt(), 1);

        // The other device is told and disconnected; this one carries on.
        QCOMPARE(waitForPush(&laptop, QStringLiteral("session_revoked"))
                     .value(QLatin1String("reason"))
                     .toString(),
                 QStringLiteral("password_changed"));
        QTRY_VERIFY_WITH_TIMEOUT(laptop.state() == QAbstractSocket::UnconnectedState, 3000);
        QVERIFY(command(&phone, phoneToken, QStringLiteral("get_wallet_balance"))
                    .contains(QLatin1String("balance")));

        QTcpSocket fresh;
        QVERIFY(connectSocket(fresh));
        QVERIFY(login(&fresh, QStringLiteral("pw_changer"), QStringLiteral("first-pass-123"))
                    .isEmpty());
        QVERIFY(!login(&fresh, QStringLiteral("pw_changer"), QStringLiteral("second-pass-456"))
                     .isEmpty());
    }
};

QTEST_MAIN(AccountSecurityTests)
#include "accountsecurity_tests.moc"
