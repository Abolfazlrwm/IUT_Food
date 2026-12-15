//! Unit tests for the order pipeline: creation, item persistence with
//! denormalised names, the canonical status machine and its Persian labels.
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>

#include "databasehandler.h"
#include "orderstatus.h"
#include "reservation.h"

class OrdersTests : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    int restaurantId()
    {
        const int id = DataBaseHandler::instance().getUserId(QStringLiteral("pizza_place"));
        if (id <= 0)
            QTest::qFail("pizza_place must be registered in initTestCase", __FILE__, __LINE__);
        return id;
    }

    int customerId()
    {
        const int id = DataBaseHandler::instance().getUserId(QStringLiteral("orderer"));
        if (id <= 0)
            QTest::qFail("orderer must be registered in initTestCase", __FILE__, __LINE__);
        return id;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.openDataBase(m_dir.filePath(QStringLiteral("orders_test.db"))));
        QVERIFY(db.createTables());
        QVERIFY(db.registerRestaurant(QStringLiteral("pizza_place"), QStringLiteral("pw"),
                                      QStringLiteral("Pizza Place"), QStringLiteral("fast food"),
                                      QStringLiteral("Tehran"), 2));
        QVERIFY(db.approveRestaurant(db.getUserId(QStringLiteral("pizza_place"))));
        QVERIFY(db.registerUser(QStringLiteral("orderer"), QStringLiteral("pw"),
                                QStringLiteral("customer")));
        QVERIFY(db.addFoodItem(restaurantId(), QStringLiteral("Pepperoni"), 250'000.0,
                               QStringLiteral("classic")));
        QVERIFY(db.addFoodItem(restaurantId(), QStringLiteral("Margherita"), 200'000.0,
                               QStringLiteral("vegetarian")));
    }

    //! Every canonical status maps to its Persian label; unknown values
    //! pass through unchanged (and are rejected by isValid()).
    void statusVocabularyIsCanonical()
    {
        QCOMPARE(OrderStatus::toPersian(QString(OrderStatus::Pending)),
                 QStringLiteral("در انتظار تأیید"));
        QCOMPARE(OrderStatus::toPersian(QString(OrderStatus::Confirmed)),
                 QStringLiteral("تأیید شده"));
        QCOMPARE(OrderStatus::toPersian(QString(OrderStatus::Shipped)),
                 QStringLiteral("در حال ارسال"));
        QCOMPARE(OrderStatus::toPersian(QString(OrderStatus::Delivered)),
                 QStringLiteral("تحویل شده"));
        QCOMPARE(OrderStatus::toPersian(QString(OrderStatus::Cancelled)),
                 QStringLiteral("لغو شده"));

        QVERIFY(OrderStatus::isValid(QStringLiteral("pending")));
        QVERIFY(OrderStatus::isValid(QStringLiteral("delivered")));
        QVERIFY(!OrderStatus::isValid(QStringLiteral("delivered ")));
        QVERIFY(!OrderStatus::isValid(QStringLiteral("Unknown")));
        QCOMPARE(OrderStatus::toPersian(QStringLiteral("mystery")), QStringLiteral("mystery"));

        QVERIFY(OrderStatus::isAllowedTransition(
            QStringLiteral("restaurant"), QStringLiteral("pending"), QStringLiteral("confirmed")));
        QVERIFY(OrderStatus::isAllowedTransition(
            QStringLiteral("restaurant"), QStringLiteral("confirmed"), QStringLiteral("shipped")));
        QVERIFY(!OrderStatus::isAllowedTransition(
            QStringLiteral("customer"), QStringLiteral("pending"), QStringLiteral("delivered")));
        QVERIFY(OrderStatus::isAllowedTransition(
            QStringLiteral("customer"), QStringLiteral("shipped"), QStringLiteral("delivered")));
        QVERIFY(!OrderStatus::isAllowedTransition(
            QStringLiteral("restaurant"), QStringLiteral("shipped"), QStringLiteral("delivered")));
    }

    //! The happy path: order + items are stored, names are snapshotted
    //! from the menu so later menu edits cannot corrupt history.
    void orderWithItemsRoundTrip()
    {
        auto &db = DataBaseHandler::instance();
        const QVector<FoodItem> menu = db.getMenuForRestaurant(restaurantId());
        QCOMPARE(menu.size(), 2);

        QJsonObject orderData;
        orderData[QLatin1String("restaurant_id")] = restaurantId();
        orderData[QLatin1String("customer_id")] = customerId();
        orderData[QLatin1String("total_price")] = 700'000.0;
        orderData[QLatin1String("status")] = QString(OrderStatus::Pending);
        orderData[QLatin1String("created_at")] = QStringLiteral("2026-11-05 12:00:00");
        const int orderId = db.createNewOrder(orderData);
        QVERIFY(orderId > 0);

        QMap<int, CartItem> items;
        CartItem pizza;
        pizza.foodData = QJsonObject{
            {"id", menu.at(0).id}, {"name", menu.at(0).name}, {"price", menu.at(0).price}};
        pizza.quantity = 2;
        items.insert(menu.at(0).id, pizza);
        CartItem drink;
        drink.foodData = QJsonObject{
            {"id", menu.at(1).id}, {"name", menu.at(1).name}, {"price", menu.at(1).price}};
        drink.quantity = 1;
        items.insert(menu.at(1).id, drink);
        QVERIFY(db.addOrderItems(orderId, items));

        // The customer's history shows the order exactly once.
        QSqlQuery history = db.getOrdersForCustomer(customerId());
        int seen = 0;
        while (history.next())
            ++seen;
        QCOMPARE(seen, 1);

        QSqlQuery saved = db.getOrderItems(orderId);
        double total = 0.0;
        while (saved.next()) {
            total += saved.value(QStringLiteral("price_per_item")).toDouble() *
                     saved.value(QStringLiteral("quantity")).toInt();
        }
        QCOMPARE(total, 700'000.0);
    }

    //! Item names and prices supplied by the cart are not authoritative.
    void orderItemsUseAuthoritativeMenuPrices()
    {
        auto &db = DataBaseHandler::instance();
        const QVector<FoodItem> menu = db.getMenuForRestaurant(restaurantId());
        QVERIFY(!menu.isEmpty());

        QJsonObject orderData;
        orderData[QLatin1String("restaurant_id")] = restaurantId();
        orderData[QLatin1String("customer_id")] = customerId();
        orderData[QLatin1String("total_price")] = 1.0; // deliberately forged
        orderData[QLatin1String("status")] = QString(OrderStatus::Pending);
        const int orderId = db.createNewOrder(orderData);
        QVERIFY(orderId > 0);

        CartItem forged;
        forged.foodData = QJsonObject{
            {"id", menu.first().id}, {"name", QStringLiteral("Free food")}, {"price", 0.01}};
        forged.quantity = 2;
        QMap<int, CartItem> items;
        items.insert(menu.first().id, forged);
        QVERIFY(db.addOrderItems(orderId, items));

        QSqlQuery saved = db.getOrderItems(orderId);
        QVERIFY(saved.next());
        QCOMPARE(saved.value(QStringLiteral("food_name")).toString(), menu.first().name);
        QCOMPARE(saved.value(QStringLiteral("price_per_item")).toDouble(), menu.first().price);

        QSqlQuery details = db.getOrderDetails(orderId);
        QVERIFY(details.next());
        QCOMPARE(details.value(QStringLiteral("total_price")).toDouble(), menu.first().price * 2);
    }

    //! The network checkout ignores client prices, commits atomically and
    //! returns the original order when the same request id is retried.
    void atomicCheckoutIsAuthoritativeAndIdempotent()
    {
        auto &db = DataBaseHandler::instance();
        const QVector<FoodItem> menu = db.getMenuForRestaurant(restaurantId());
        QVERIFY(!menu.isEmpty());

        CartItem forged;
        forged.foodData = QJsonObject{
            {"id", menu.first().id}, {"name", QStringLiteral("forged free dish")}, {"price", 0.01}};
        forged.quantity = 2;
        QMap<int, CartItem> items;
        items.insert(menu.first().id, forged);

        QJsonObject orderData;
        orderData[QLatin1String("restaurant_id")] = restaurantId();
        orderData[QLatin1String("payment_method")] = QStringLiteral("cash");

        int firstId = -1;
        double firstTotal = 0.0;
        QString error;
        QVERIFY2(db.placeOrderAtomically(orderData, items, customerId(),
                                         QStringLiteral("test-request-atomic-1"), &firstId,
                                         &firstTotal, &error),
                 qPrintable(error));
        QVERIFY(firstId > 0);
        QCOMPARE(firstTotal, menu.first().price * 2);

        QSqlQuery saved = db.getOrderItems(firstId);
        QVERIFY(saved.next());
        QCOMPARE(saved.value(QStringLiteral("food_name")).toString(), menu.first().name);
        QCOMPARE(saved.value(QStringLiteral("price_per_item")).toDouble(), menu.first().price);
        saved.finish();

        int retryId = -1;
        double retryTotal = 0.0;
        QVERIFY2(db.placeOrderAtomically(orderData, items, customerId(),
                                         QStringLiteral("test-request-atomic-1"), &retryId,
                                         &retryTotal, &error),
                 qPrintable(error));
        QCOMPARE(retryId, firstId);
        QCOMPARE(retryTotal, firstTotal);

        QJsonObject walletOrder = orderData;
        walletOrder[QLatin1String("payment_method")] = QStringLiteral("wallet");
        const int beforeFailedPayment = [&db, this]() {
            QSqlQuery q = db.getOrdersForCustomer(customerId());
            int count = 0;
            while (q.next())
                ++count;
            return count;
        }();
        int failedId = -1;
        double failedTotal = 0.0;
        QVERIFY(!db.placeOrderAtomically(walletOrder, items, customerId(),
                                         QStringLiteral("test-request-wallet-fail"), &failedId,
                                         &failedTotal, &error));
        QCOMPARE(db.getWalletBalance(customerId()), 0.0);
        QSqlQuery after = db.getOrdersForCustomer(customerId());
        int afterCount = 0;
        while (after.next())
            ++afterCount;
        QCOMPARE(afterCount, beforeFailedPayment);
    }

    //! Driving an order through the whole pipeline — every step must be a
    //! canonical status, and anything else is rejected.
    void statusTransitions()
    {
        auto &db = DataBaseHandler::instance();
        QJsonObject orderData;
        orderData[QLatin1String("restaurant_id")] = restaurantId();
        orderData[QLatin1String("customer_id")] = customerId();
        orderData[QLatin1String("total_price")] = 250'000.0;
        orderData[QLatin1String("status")] = QString(OrderStatus::Pending);
        const int orderId = db.createNewOrder(orderData);
        QVERIFY(orderId > 0);

        // (QSqlQuery::size() is -1 for SQLite, so verify rows manually.)
        QSqlQuery exists = db.getOrderDetails(orderId);
        QVERIFY(exists.next());
        QVERIFY(db.updateOrderStatus(orderId, QString(OrderStatus::Confirmed)));
        QVERIFY(db.updateOrderStatus(orderId, QString(OrderStatus::Shipped)));
        QVERIFY(db.updateOrderStatus(orderId, QString(OrderStatus::Delivered)));

        QSqlQuery details = db.getOrderDetails(orderId);
        QVERIFY(details.next());
        QCOMPARE(details.value(QStringLiteral("status")).toString(),
                 QString(OrderStatus::Delivered));

        QVERIFY(!db.updateOrderStatus(orderId, QStringLiteral("flying")));
        QVERIFY(!db.updateOrderStatus(orderId, QStringLiteral("")));
        QVERIFY(!db.updateOrderStatus(-1, QString(OrderStatus::Pending)));
        // The status was NOT corrupted by the invalid attempts.
        QSqlQuery after = db.getOrderDetails(orderId);
        QVERIFY(after.next());
        QCOMPARE(after.value(QStringLiteral("status")).toString(), QString(OrderStatus::Delivered));
    }

    //! A cancelled order is a legal terminal state, not an error.
    void cancelPath()
    {
        auto &db = DataBaseHandler::instance();
        QJsonObject orderData;
        orderData[QLatin1String("restaurant_id")] = restaurantId();
        orderData[QLatin1String("customer_id")] = customerId();
        orderData[QLatin1String("total_price")] = 100'000.0;
        orderData[QLatin1String("status")] = QString(OrderStatus::Pending);
        const int orderId = db.createNewOrder(orderData);
        QVERIFY(db.updateOrderStatus(orderId, QString(OrderStatus::Cancelled)));

        QSqlQuery restaurantOrders = db.getOrdersForRestaurant(restaurantId());
        bool found = false;
        while (restaurantOrders.next())
            found |= restaurantOrders.value(QStringLiteral("id")).toInt() == orderId;
        QVERIFY(found);
    }

    //! Reviews are accepted only after delivery and only once per order.
    void reviewRequiresDeliveredOrder()
    {
        auto &db = DataBaseHandler::instance();
        QJsonObject orderData;
        orderData[QLatin1String("restaurant_id")] = restaurantId();
        orderData[QLatin1String("customer_id")] = customerId();
        orderData[QLatin1String("total_price")] = 250'000.0;
        orderData[QLatin1String("status")] = QString(OrderStatus::Pending);
        const int orderId = db.createNewOrder(orderData);
        QVERIFY(orderId > 0);

        QVERIFY(!db.submitReview(orderId, restaurantId(), customerId(), 5,
                                 QStringLiteral("too early")));
        QVERIFY(db.updateOrderStatus(orderId, QString(OrderStatus::Delivered)));
        QVERIFY(db.submitReview(orderId, restaurantId(), customerId(), 5,
                                QStringLiteral("delivered successfully")));
        QVERIFY(!db.submitReview(orderId, restaurantId(), customerId(), 4,
                                 QStringLiteral("duplicate")));
    }

    //! v2.4: every freshly opened database runs in WAL mode so readers
    //! never block writers.  WAL is recorded in the file header, so it
    //! also holds for databases created by an older release and opened
    //! by the upgraded server.
    void walJournalMode()
    {
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.isOpen());
        QSqlQuery pragma;
        QVERIFY(pragma.exec(QStringLiteral("PRAGMA journal_mode")));
        QVERIFY(pragma.next());
        QCOMPARE(pragma.value(0).toString().toLower(), QStringLiteral("wal"));
        QVERIFY(pragma.exec(QStringLiteral("PRAGMA synchronous")));
        QVERIFY(pragma.next());
        // synchronous=NORMAL (1) - FULL (2) is only for the rollback journal.
        QCOMPARE(pragma.value(0).toInt(), 1);
    }

    //! v2.11: the reservation rules a protocol client runs into -
    //! malformed input, the 30-minute lead, the one-week horizon and
    //! the canonical form everything downstream stores.
    void reservationRulesAreEnforced()
    {
        const QDateTime now(QDate(2026, 12, 1), QTime(18, 0));

        ReservationCheck check = validateReservation(now, QStringLiteral("tomorrow noon"));
        QVERIFY(!check.ok);
        QVERIFY(!check.message.isEmpty());

        // under the 30-minute lead
        check = validateReservation(now, QStringLiteral("2026-12-01T18:10"));
        QVERIFY(!check.ok);
        check = validateReservation(now, QStringLiteral("2026-12-01T18:29"));
        QVERIFY(!check.ok);

        // exactly on the lead: accepted - the rule is "at least 30
        // minutes", so minute 30 itself is inside the window
        check = validateReservation(now, QStringLiteral("2026-12-01T18:30"));
        QVERIFY(check.ok);

        // the sweet spot: two hours ahead, normalized to minutes
        check = validateReservation(now, QStringLiteral("2026-12-01T20:00"));
        QVERIFY(check.ok);
        QCOMPARE(check.normalized, QStringLiteral("2026-12-01T20:00"));

        // the space-separated form is accepted too and normalized to ISO
        check = validateReservation(now, QStringLiteral("2026-12-05 13:45"));
        QVERIFY(check.ok);
        QCOMPARE(check.normalized, QStringLiteral("2026-12-05T13:45"));

        // beyond the one-week horizon
        check = validateReservation(now, QStringLiteral("2026-12-12T12:00"));
        QVERIFY(!check.ok);
        check = validateReservation(now, QStringLiteral("2026-12-08T12:00"));
        QVERIFY(check.ok);
    }

    void reservationLeadUsesTheStoredMinute()
    {
        const QDateTime now(QDate(2026, 12, 1), QTime(18, 0, 15, 250));

        // The submitted instant is 30 minutes away, but the stored 18:30
        // would be only 29 minutes and 44.750 seconds away.
        auto check = validateReservation(now, QStringLiteral("2026-12-01T18:30:15.250"));
        QVERIFY(!check.ok);
        QVERIFY(check.normalized.isEmpty());
        QVERIFY(!check.message.isEmpty());

        check = validateReservation(now, QStringLiteral("2026-12-01T18:31:59.999"));
        QVERIFY(check.ok);
        QCOMPARE(check.normalized, QStringLiteral("2026-12-01T18:31"));
        QVERIFY(validateReservation(now, check.normalized).ok);

        // Still reject the original instant if it exceeds the upper bound.
        check = validateReservation(now, QStringLiteral("2026-12-08T18:00:15.251"));
        QVERIFY(!check.ok);
    }

    //! v2.11: the pickup slot rides on the order row and comes back in
    //! the customer history; ordinary orders keep it empty.
    void scheduledOrderRoundTrip()
    {
        auto &db = DataBaseHandler::instance();
        QJsonObject orderData;
        orderData[QLatin1String("restaurant_id")] = restaurantId();
        orderData[QLatin1String("customer_id")] = customerId();
        orderData[QLatin1String("total_price")] = 120'000.0;
        orderData[QLatin1String("status")] = QString(OrderStatus::Pending);
        orderData[QLatin1String("created_at")] = QStringLiteral("2026-12-01 18:00:00");
        orderData[QLatin1String("scheduled_for")] = QStringLiteral("2026-12-03T12:30");
        const int scheduledId = db.createNewOrder(orderData);
        QVERIFY(scheduledId > 0);

        QSqlQuery history = db.getOrdersForCustomer(customerId());
        bool seenScheduled = false;
        while (history.next()) {
            if (history.value(QStringLiteral("id")).toInt() != scheduledId)
                continue;
            QCOMPARE(history.value(QStringLiteral("scheduled_for")).toString(),
                     QStringLiteral("2026-12-03T12:30"));
            seenScheduled = true;
        }
        QVERIFY(seenScheduled);
    }

    //! v2.18: the order-history reply reads every item of every order in
    //! one query (it used to run one query per order).  The batched rows
    //! must be exactly what the per-order reads return, and order_items
    //! must carry the index that makes the lookup cheap.
    void batchedHistoryItemsMatchPerOrderReads()
    {
        auto &db = DataBaseHandler::instance();
        QMap<int, QStringList> perOrder;
        QSqlQuery orders = db.getOrdersForCustomer(customerId());
        QList<int> orderIds;
        while (orders.next())
            orderIds << orders.value(QStringLiteral("id")).toInt();
        QVERIFY(!orderIds.isEmpty());
        for (const int orderId : std::as_const(orderIds)) {
            QSqlQuery items = db.getOrderItems(orderId);
            while (items.next())
                perOrder[orderId]
                    << QStringLiteral("%1x%2@%3")
                           .arg(items.value(QStringLiteral("food_name")).toString())
                           .arg(items.value(QStringLiteral("quantity")).toInt())
                           .arg(items.value(QStringLiteral("price_per_item")).toDouble());
        }

        QMap<int, QStringList> batched;
        QSqlQuery all = db.getOrderItemsForCustomer(customerId());
        while (all.next())
            batched[all.value(0).toInt()] << QStringLiteral("%1x%2@%3")
                                                 .arg(all.value(2).toString())
                                                 .arg(all.value(3).toInt())
                                                 .arg(all.value(4).toDouble());
        QVERIFY(!batched.isEmpty());
        QCOMPARE(batched, perOrder);

        // Nobody else's items leak in: the restaurant has no orders as a buyer.
        QVERIFY(!db.getOrderItemsForCustomer(restaurantId()).next());

        QSqlQuery indexes(QSqlDatabase::database());
        QVERIFY(indexes.exec(QStringLiteral("PRAGMA index_list(order_items)")));
        QStringList names;
        while (indexes.next())
            names << indexes.value(QStringLiteral("name")).toString();
        QVERIFY2(names.contains(QStringLiteral("idx_order_items_order")),
                 qPrintable(names.join(QLatin1Char(','))));
    }
};

QTEST_MAIN(OrdersTests)
#include "orders_tests.moc"
