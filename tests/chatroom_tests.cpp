//! v2.13 chat rooms: the wire's privacy model, exercised against a
//! real Server in-process on an ephemeral plain-TCP port (the same
//! harness the handshake and TLS suites use).  Three sessions take
//! part - the order's customer, its restaurant and an unrelated third
//! party - and the suite checks who may speak into the order's room
//! and who actually hears the traffic:
//!
//!   - chat needs an existing order and a party of that order
//!   - only the customer and the restaurant receive the message push,
//!     and the sender name on the wire is stamped by the server, not
//!     taken from the client's payload
//!   - a new-order announcement is validated against the database row
//!     and reaches only the kitchen
//!   - a status change reaches only the order's two parties
#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

#include "databasehandler.h"
#include "demodata.h"
#include "orderstatus.h"
#include "server.h"

class ChatroomTests : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    Server *m_server = nullptr;
    quint16 m_port = 0;
    int m_orderId = -1; //!< the kebab order every test speaks about
    int m_customerId = -1;
    int m_kebabId = -1;
    int m_burgerId = -1; //!< the intruder's restaurant (not a party)

    //! Sends one request line and collects the matching reply, matched
    //! by the echoed "command" field (push notifications never carry one).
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
            QTest::qWait(25);
        }
        return {};
    }

    //! Logs a socket in; returns false (and fills \p tokenOut empty)
    //! when the login fails - safe to QVERIFY from void test bodies.
    bool login(QTcpSocket *sock, const QString &user, const QString &pass, QString &tokenOut)
    {
        const QJsonObject reply =
            roundTrip(sock, QJsonObject{{QStringLiteral("command"), QStringLiteral("login")},
                                        {QStringLiteral("username"), user},
                                        {QStringLiteral("password"), pass}});
        if (!reply.value(QLatin1String("success")).toBool()) {
            tokenOut.clear();
            return false;
        }
        tokenOut = reply.value(QLatin1String("session_token")).toString();
        return !tokenOut.isEmpty();
    }

    //! Every line that has already arrived on the socket.
    QList<QJsonObject> drain(QTcpSocket *sock)
    {
        QList<QJsonObject> lines;
        while (sock->canReadLine())
            lines << QJsonDocument::fromJson(sock->readLine()).object();
        return lines;
    }

    //! Waits for a push of the given type; an empty object means none came.
    QJsonObject waitForNotification(QTcpSocket *sock, const QString &type, int ms = 3000)
    {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < ms) {
            const QList<QJsonObject> lines = drain(sock);
            for (const QJsonObject &obj : lines) {
                if (obj.value(QLatin1String("type")).toString() == type)
                    return obj;
            }
            QTest::qWait(25);
        }
        return {};
    }

    //! Proves the opposite of waitForNotification: nothing of that type
    //! shows up within the window.
    bool nothingArrives(QTcpSocket *sock, const QString &type, int ms = 1500)
    {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < ms) {
            const QList<QJsonObject> lines = drain(sock);
            for (const QJsonObject &obj : lines) {
                if (obj.value(QLatin1String("type")).toString() == type)
                    return false;
            }
            QTest::qWait(25);
        }
        return true;
    }

    QJsonObject sendChat(QTcpSocket *sock, const QString &token, int orderId, const QString &text)
    {
        QJsonObject req;
        req[QLatin1String("command")] = QLatin1String("send_chat_message");
        if (orderId > 0)
            req[QLatin1String("order_id")] = orderId;
        req[QLatin1String("message_text")] = text;
        if (!token.isEmpty())
            req[QLatin1String("token")] = token;
        return roundTrip(sock, req);
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.openDataBase(m_dir.filePath(QStringLiteral("chatroom_test.db"))));
        QVERIFY(db.createTables());
        seedDemoData(db); // demo_customer / 123456, admin / admin123

        m_customerId = db.getUserId(QStringLiteral("demo_customer"));
        m_kebabId = db.getUserId(QStringLiteral("kebab_hafez"));
        m_burgerId = db.getUserId(QStringLiteral("burger_bam"));
        QVERIFY(m_customerId > 0 && m_kebabId > 0 && m_burgerId > 0);

        // The order under test: the customer bought from kebab_hafez.
        QJsonObject orderData;
        orderData[QLatin1String("restaurant_id")] = m_kebabId;
        orderData[QLatin1String("customer_id")] = m_customerId;
        orderData[QLatin1String("total_price")] = 180000.0;
        orderData[QLatin1String("status")] = OrderStatus::Pending;
        orderData[QLatin1String("created_at")] = QDateTime::currentDateTime().toString(Qt::ISODate);
        m_orderId = db.createNewOrder(orderData);
        QVERIFY(m_orderId > 0);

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

    //! Chat needs an order that actually exists - a made-up id answers
    //! order_not_found instead of silently swallowing the message.
    void chatWithUnknownOrderIsRefused()
    {
        QTcpSocket customer;
        customer.connectToHost(QHostAddress::LocalHost, m_port);
        QVERIFY(customer.waitForConnected(3000));
        QString token;
        QVERIFY(login(&customer, QStringLiteral("demo_customer"), QStringLiteral("123456"), token));

        const QJsonObject reply = sendChat(&customer, token, 99999, QStringLiteral("سلام"));
        QCOMPARE(reply.value(QLatin1String("success")).toBool(), false);
        QCOMPARE(reply.value(QLatin1String("error")).toString(), QStringLiteral("order_not_found"));
    }

    //! v2.18: a blank line or a wall of text is refused before anything is
    //! relayed; the limit itself (1000 characters) still goes through.
    void blankAndOversizedMessagesAreRefused()
    {
        QTcpSocket customer;
        customer.connectToHost(QHostAddress::LocalHost, m_port);
        QVERIFY(customer.waitForConnected(3000));
        QString token;
        QVERIFY(login(&customer, QStringLiteral("demo_customer"), QStringLiteral("123456"), token));

        for (const QString &text : {QStringLiteral("   "), QString(1001, QLatin1Char('x'))}) {
            const QJsonObject reply = sendChat(&customer, token, m_orderId, text);
            QCOMPARE(reply.value(QLatin1String("success")).toBool(), false);
            QCOMPARE(reply.value(QLatin1String("error")).toString(),
                     QStringLiteral("invalid_message"));
        }
        const QJsonObject atLimit =
            sendChat(&customer, token, m_orderId, QString(1000, QLatin1Char('y')));
        QCOMPARE(atLimit.value(QLatin1String("success")).toBool(), true);
    }

    //! The kitchen next door is not a party of the kebab order and must
    //! neither speak into the room nor hear what the parties say.
    void outsiderCannotSpeakOrListen()
    {
        QTcpSocket customer, kebab, burger;
        customer.connectToHost(QHostAddress::LocalHost, m_port);
        kebab.connectToHost(QHostAddress::LocalHost, m_port);
        burger.connectToHost(QHostAddress::LocalHost, m_port);
        QVERIFY(customer.waitForConnected(3000));
        QVERIFY(kebab.waitForConnected(3000));
        QVERIFY(burger.waitForConnected(3000));
        QString customerToken;
        QVERIFY(login(&customer, QStringLiteral("demo_customer"), QStringLiteral("123456"),
                      customerToken));
        QString kebabToken;
        QVERIFY(login(&kebab, QStringLiteral("kebab_hafez"), QStringLiteral("123456"), kebabToken));
        QString burgerToken;
        QVERIFY(
            login(&burger, QStringLiteral("burger_bam"), QStringLiteral("123456"), burgerToken));
        drain(&customer);
        drain(&kebab);
        drain(&burger);

        // Speaking: burger_bam is neither the buyer nor the kitchen.
        const QJsonObject refused =
            sendChat(&burger, burgerToken, m_orderId, QStringLiteral("سلام، من مزاحمم"));
        QCOMPARE(refused.value(QLatin1String("success")).toBool(), false);
        QCOMPARE(refused.value(QLatin1String("error")).toString(), QStringLiteral("forbidden"));

        // Listening: the customer's message must reach the kitchen and
        // nobody else.
        const QJsonObject sent =
            sendChat(&customer, customerToken, m_orderId, QStringLiteral("سلام، سفارشم کجاست؟"));
        QCOMPARE(sent.value(QLatin1String("success")).toBool(), true);

        const QJsonObject heard =
            waitForNotification(&kebab, QLatin1String("new_chat_message_notification"));
        QVERIFY(!heard.isEmpty());
        const QJsonObject data = heard.value(QLatin1String("data")).toObject();
        QCOMPARE(data.value(QLatin1String("order_id")).toInt(), m_orderId);
        QCOMPARE(data.value(QLatin1String("sender")).toString(), QStringLiteral("demo_customer"));
        QCOMPARE(data.value(QLatin1String("message_text")).toString(),
                 QStringLiteral("سلام، سفارشم کجاست؟"));

        QVERIFY(nothingArrives(&burger, QLatin1String("new_chat_message_notification")));
    }

    //! The "sender" field of the request is ignored: the server names
    //! the speaker from the authenticated session, so a spoofed name
    //! never crosses the wire.
    void senderNameIsStampedByTheServer()
    {
        QTcpSocket customer, kebab;
        customer.connectToHost(QHostAddress::LocalHost, m_port);
        kebab.connectToHost(QHostAddress::LocalHost, m_port);
        QVERIFY(customer.waitForConnected(3000));
        QVERIFY(kebab.waitForConnected(3000));
        QString token;
        QVERIFY(login(&customer, QStringLiteral("demo_customer"), QStringLiteral("123456"), token));
        QString kebabTokenUnused;
        QVERIFY(login(&kebab, QStringLiteral("kebab_hafez"), QStringLiteral("123456"),
                      kebabTokenUnused));
        drain(&customer);
        drain(&kebab);

        QJsonObject spoofed;
        spoofed[QLatin1String("command")] = QLatin1String("send_chat_message");
        spoofed[QLatin1String("order_id")] = m_orderId;
        spoofed[QLatin1String("sender")] = QStringLiteral("admin");
        spoofed[QLatin1String("message_text")] = QStringLiteral("از طرف مدیریت");
        spoofed[QLatin1String("token")] = token;
        const QJsonObject reply = roundTrip(&customer, spoofed);
        QCOMPARE(reply.value(QLatin1String("success")).toBool(), true);

        const QJsonObject heard =
            waitForNotification(&kebab, QLatin1String("new_chat_message_notification"));
        QVERIFY(!heard.isEmpty());
        QCOMPARE(
            heard.value(QLatin1String("data")).toObject().value(QLatin1String("sender")).toString(),
            QStringLiteral("demo_customer"));
    }

    //! The new-order announcement is checked against the database row
    //! (only the buyer may announce, bogus ids fail) and reaches only
    //! the kitchen that owns the order.
    void orderAnnouncementIsPrivateAndValidated()
    {
        QTcpSocket customer, kebab, burger;
        customer.connectToHost(QHostAddress::LocalHost, m_port);
        kebab.connectToHost(QHostAddress::LocalHost, m_port);
        burger.connectToHost(QHostAddress::LocalHost, m_port);
        QVERIFY(customer.waitForConnected(3000));
        QVERIFY(kebab.waitForConnected(3000));
        QVERIFY(burger.waitForConnected(3000));
        QString customerToken;
        QVERIFY(login(&customer, QStringLiteral("demo_customer"), QStringLiteral("123456"),
                      customerToken));
        QString burgerToken;
        QVERIFY(
            login(&burger, QStringLiteral("burger_bam"), QStringLiteral("123456"), burgerToken));
        QString kebabTokenUnused;
        QVERIFY(login(&kebab, QStringLiteral("kebab_hafez"), QStringLiteral("123456"),
                      kebabTokenUnused));
        drain(&customer);
        drain(&kebab);
        drain(&burger);

        // A made-up order id fails before anything is pushed.
        QJsonObject bogus;
        bogus[QLatin1String("command")] = QLatin1String("notify_order_placed");
        bogus[QLatin1String("order_id")] = 987654;
        bogus[QLatin1String("token")] = customerToken;
        QJsonObject reply = roundTrip(&customer, bogus);
        QCOMPARE(reply.value(QLatin1String("success")).toBool(), false);
        QCOMPARE(reply.value(QLatin1String("error")).toString(), QStringLiteral("order_not_found"));

        // Another kitchen cannot announce the kebab order either.
        QJsonObject hijack;
        hijack[QLatin1String("command")] = QLatin1String("notify_order_placed");
        hijack[QLatin1String("order_id")] = m_orderId;
        hijack[QLatin1String("token")] = burgerToken;
        reply = roundTrip(&burger, hijack);
        QCOMPARE(reply.value(QLatin1String("success")).toBool(), false);
        QCOMPARE(reply.value(QLatin1String("error")).toString(), QStringLiteral("forbidden"));

        // The buyer announces it: success, and the kitchen gets the push
        // with the database's numbers (180000), not the caller's.
        QJsonObject announce;
        announce[QLatin1String("command")] = QLatin1String("notify_order_placed");
        announce[QLatin1String("order_id")] = m_orderId;
        announce[QLatin1String("restaurant_id")] = m_burgerId; // ignored by the server
        announce[QLatin1String("total_price")] = 1.0;          // ignored by the server
        announce[QLatin1String("token")] = customerToken;
        reply = roundTrip(&customer, announce);
        QCOMPARE(reply.value(QLatin1String("success")).toBool(), true);

        const QJsonObject note =
            waitForNotification(&kebab, QLatin1String("new_order_notification"));
        QVERIFY(!note.isEmpty());
        const QJsonObject data = note.value(QLatin1String("data")).toObject();
        QCOMPARE(data.value(QLatin1String("order_id")).toInt(), m_orderId);
        QCOMPARE(data.value(QLatin1String("restaurant_id")).toInt(), m_kebabId);
        QCOMPARE(data.value(QLatin1String("total_price")).toDouble(), 180000.0);
        QCOMPARE(data.value(QLatin1String("customer")).toString(), QStringLiteral("demo_customer"));

        QVERIFY(nothingArrives(&burger, QLatin1String("new_order_notification")));
    }

    //! Status changes stay inside the room: the kitchen's confirm push
    //! reaches the customer, the customer's delivery confirmation comes
    //! back, and a third party never sees either.
    void statusChangesReachOnlyTheParties()
    {
        QTcpSocket customer, kebab, burger;
        customer.connectToHost(QHostAddress::LocalHost, m_port);
        kebab.connectToHost(QHostAddress::LocalHost, m_port);
        burger.connectToHost(QHostAddress::LocalHost, m_port);
        QVERIFY(customer.waitForConnected(3000));
        QVERIFY(kebab.waitForConnected(3000));
        QVERIFY(burger.waitForConnected(3000));
        QString customerToken;
        QVERIFY(login(&customer, QStringLiteral("demo_customer"), QStringLiteral("123456"),
                      customerToken));
        QString kebabToken;
        QVERIFY(login(&kebab, QStringLiteral("kebab_hafez"), QStringLiteral("123456"), kebabToken));
        QString burgerTokenUnused;
        QVERIFY(login(&burger, QStringLiteral("burger_bam"), QStringLiteral("123456"),
                      burgerTokenUnused));
        drain(&customer);
        drain(&kebab);
        drain(&burger);

        // Kitchen confirms the order.
        const QJsonObject confirm = roundTrip(
            &kebab, QJsonObject{{QStringLiteral("command"), QStringLiteral("update_order_status")},
                                {QStringLiteral("order_id"), m_orderId},
                                {QStringLiteral("new_status"), OrderStatus::Confirmed},
                                {QStringLiteral("token"), kebabToken}});
        QCOMPARE(confirm.value(QLatin1String("success")).toBool(), true);

        const QJsonObject seen =
            waitForNotification(&customer, QLatin1String("order_status_update_notification"));
        QVERIFY(!seen.isEmpty());
        const QJsonObject data = seen.value(QLatin1String("data")).toObject();
        QCOMPARE(data.value(QLatin1String("order_id")).toInt(), m_orderId);
        QCOMPARE(data.value(QLatin1String("new_status")).toString(), OrderStatus::Confirmed);

        QVERIFY(nothingArrives(&burger, QLatin1String("order_status_update_notification")));

        // The kitchen marks the confirmed order as shipped before delivery.
        const QJsonObject ship = roundTrip(
            &kebab, QJsonObject{{QStringLiteral("command"), QStringLiteral("update_order_status")},
                                {QStringLiteral("order_id"), m_orderId},
                                {QStringLiteral("new_status"), OrderStatus::Shipped},
                                {QStringLiteral("token"), kebabToken}});
        QCOMPARE(ship.value(QLatin1String("success")).toBool(), true);

        const QJsonObject shipped =
            waitForNotification(&customer, QLatin1String("order_status_update_notification"));
        QVERIFY(!shipped.isEmpty());
        QCOMPARE(shipped.value(QLatin1String("data"))
                     .toObject()
                     .value(QLatin1String("new_status"))
                     .toString(),
                 OrderStatus::Shipped);
        QVERIFY(nothingArrives(&burger, QLatin1String("order_status_update_notification")));

        // Customer confirms receipt; the kitchen hears about it.
        drain(&customer);
        drain(&kebab);
        const QJsonObject deliver = roundTrip(
            &customer,
            QJsonObject{{QStringLiteral("command"), QStringLiteral("update_order_status")},
                        {QStringLiteral("order_id"), m_orderId},
                        {QStringLiteral("new_status"), OrderStatus::Delivered},
                        {QStringLiteral("token"), customerToken}});
        QCOMPARE(deliver.value(QLatin1String("success")).toBool(), true);

        const QJsonObject back =
            waitForNotification(&kebab, QLatin1String("order_status_update_notification"));
        QVERIFY(!back.isEmpty());
        QCOMPARE(back.value(QLatin1String("data"))
                     .toObject()
                     .value(QLatin1String("new_status"))
                     .toString(),
                 OrderStatus::Delivered);
        QVERIFY(nothingArrives(&burger, QLatin1String("order_status_update_notification")));
    }
};

QTEST_MAIN(ChatroomTests)
#include "chatroom_tests.moc"
