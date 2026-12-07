//! v2.18: cancelling an order settles its money.  Before v2.18 a wallet
//! payment simply vanished when the kitchen rejected the order (or the
//! customer cancelled it): updateOrderStatus() flipped the status and
//! nothing else, and the coupon use it consumed was never returned.
//!
//! Orders are created through placeOrderAtomically() - the exact server
//! checkout path - so the ledger rows under test are the real ones.
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>

#include "databasehandler.h"
#include "orderstatus.h"

class RefundTests : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    int m_kitchen = -1;
    int m_customer = -1;
    int m_dish = -1; //!< 200'000 per portion

    //! Places a 2-portion order the way the server does; returns its id.
    int placeOrder(const QString &payment, const QString &coupon = QString(),
                   double *total = nullptr)
    {
        QJsonObject orderData{{QStringLiteral("restaurant_id"), m_kitchen},
                              {QStringLiteral("payment_method"), payment},
                              {QStringLiteral("coupon_code"), coupon}};
        CartItem item;
        item.quantity = 2;
        QMap<int, CartItem> items;
        items.insert(m_dish, item);
        int orderId = -1;
        double finalTotal = 0.0;
        QString error;
        const bool ok = DataBaseHandler::instance().placeOrderAtomically(
            orderData, items, m_customer, QString(), &orderId, &finalTotal, &error);
        if (!ok)
            qWarning() << "placeOrderAtomically failed:" << error;
        if (total)
            *total = finalTotal;
        return ok ? orderId : -1;
    }

    static int countRows(const QString &sql)
    {
        QSqlQuery q(QSqlDatabase::database());
        return (q.exec(sql) && q.next()) ? q.value(0).toInt() : -1;
    }

    static int couponUses(const QString &code)
    {
        return countRows(
            QStringLiteral("SELECT used_count FROM coupons WHERE code = '%1'").arg(code));
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        auto &db = DataBaseHandler::instance();
        QVERIFY(db.openDataBase(m_dir.filePath(QStringLiteral("refund_test.db"))));
        QVERIFY(db.createTables());
        QVERIFY(db.registerRestaurant(QStringLiteral("refund_kitchen"),
                                      QStringLiteral("pw-kitchen"),
                                      QStringLiteral("Refund Kitchen"), QStringLiteral("fast food"),
                                      QStringLiteral("zone 1"), 1));
        m_kitchen = db.getUserId(QStringLiteral("refund_kitchen"));
        QVERIFY(db.approveRestaurant(m_kitchen));
        QVERIFY(db.registerCustomer(QStringLiteral("refund_buyer"), QStringLiteral("pw-buyer"),
                                    QStringLiteral("Buyer"), QString()));
        m_customer = db.getUserId(QStringLiteral("refund_buyer"));
        QVERIFY(db.addFoodItem(m_kitchen, QStringLiteral("Burger"), 200'000.0, QString()));
        m_dish = db.getMenuForRestaurant(m_kitchen).value(0).id;
        QVERIFY(m_dish > 0);
        QVERIFY(db.createCoupon(QStringLiteral("ONCE"), QStringLiteral("percent"), 25.0, 0.0,
                                QString(), 1));
    }

    void init()
    {
        // Every test starts with exactly one million on the wallet.
        QSqlQuery q(QSqlDatabase::database());
        QVERIFY(q.exec(QStringLiteral("DELETE FROM wallet_transactions")));
        QVERIFY(q.exec(QStringLiteral("UPDATE users SET balance = 0")));
        QVERIFY(DataBaseHandler::instance().chargeWallet(m_customer, 1'000'000.0));
    }

    void reviewedPriceProtectsCheckout()
    {
        auto &db = DataBaseHandler::instance();
        QMap<int, CartItem> cart;
        cart[m_dish].quantity = 1;
        QVERIFY(
            db.createCoupon(QStringLiteral("COVER"), QStringLiteral("percent"), 100.0, 0.0, {}, 1));
        QJsonObject order{{QStringLiteral("restaurant_id"), m_kitchen},
                          {QStringLiteral("payment_method"), QStringLiteral("wallet")}};
        int id = -1;
        double total = -1;
        QString error;
        const auto submit = [&] {
            return db.placeOrderAtomically(order, cart, m_customer, QStringLiteral("reviewed"), &id,
                                           &total, &error);
        };
        const int before = countRows(QStringLiteral("SELECT COUNT(*) FROM orders"));
        order[QStringLiteral("max_total")] = 199999;
        QVERIFY(!submit());
        QCOMPARE(error, QStringLiteral("price_changed"));
        order[QStringLiteral("max_total")] = QStringLiteral("200000");
        QVERIFY(!submit());
        QCOMPARE(error, QStringLiteral("invalid_max_total"));
        QCOMPARE(countRows(QStringLiteral("SELECT COUNT(*) FROM orders")), before);
        QCOMPARE(db.getWalletBalance(m_customer), 1'000'000.0);

        order[QStringLiteral("coupon_code")] = QStringLiteral("COVER");
        order.remove(QStringLiteral("max_total"));
        QVERIFY(!submit()); // clients predating zero-total receipts
        QCOMPARE(couponUses(QStringLiteral("COVER")), 0);
        order[QStringLiteral("max_total")] = 0;
        QVERIFY(submit());
        QCOMPARE(total, 0.0);
        const int originalId = id;
        QVERIFY(submit()); // retry must consume neither a second order nor a second coupon
        QCOMPARE(id, originalId);
        QCOMPARE(countRows(QStringLiteral("SELECT COUNT(*) FROM orders")), before + 1);
        QCOMPARE(couponUses(QStringLiteral("COVER")), 1);
        QCOMPARE(db.getWalletBalance(m_customer), 1'000'000.0);
        double refunded = -1;
        QVERIFY(db.updateOrderStatus(id, QString(OrderStatus::Cancelled), &refunded));
        QCOMPARE(refunded, 0.0);
        QCOMPARE(couponUses(QStringLiteral("COVER")), 0);
        QCOMPARE(
            countRows(QStringLiteral("SELECT COUNT(*) FROM wallet_transactions WHERE order_id = %1")
                          .arg(id)),
            0);
    }

    //! The core regression: the kitchen rejects a wallet-paid order and
    //! the customer gets every toman back, with a ledger row saying why.
    void rejectingAWalletOrderRefundsIt()
    {
        auto &db = DataBaseHandler::instance();
        double total = 0.0;
        const int orderId = placeOrder(QStringLiteral("wallet"), QString(), &total);
        QVERIFY(orderId > 0);
        QCOMPARE(total, 400'000.0);
        QCOMPARE(db.getWalletBalance(m_customer), 600'000.0);

        double refunded = -1.0;
        QVERIFY(db.updateOrderStatus(orderId, QString(OrderStatus::Cancelled), &refunded));
        QCOMPARE(refunded, 400'000.0);
        QCOMPARE(db.getWalletBalance(m_customer), 1'000'000.0);
        QCOMPARE(
            countRows(QStringLiteral("SELECT COUNT(*) FROM wallet_transactions "
                                     "WHERE kind = 'refund' AND order_id = %1 AND amount = 400000")
                          .arg(orderId)),
            1);
    }

    //! Repeating the cancellation (a retried request, a local-first
    //! mirror) must never pay out a second time.
    void refundIsPaidExactlyOnce()
    {
        auto &db = DataBaseHandler::instance();
        const int orderId = placeOrder(QStringLiteral("wallet"));
        QVERIFY(orderId > 0);
        QVERIFY(db.updateOrderStatus(orderId, QString(OrderStatus::Cancelled)));
        QCOMPARE(db.getWalletBalance(m_customer), 1'000'000.0);

        double refunded = -1.0;
        QVERIFY(db.updateOrderStatus(orderId, QString(OrderStatus::Cancelled), &refunded));
        QCOMPARE(refunded, 0.0);
        QCOMPARE(db.getWalletBalance(m_customer), 1'000'000.0);
        QCOMPARE(countRows(QStringLiteral("SELECT COUNT(*) FROM wallet_transactions "
                                          "WHERE kind = 'refund' AND order_id = %1")
                               .arg(orderId)),
                 1);
    }

    //! Cash never touched the wallet, so cancelling it moves no money.
    void cancellingACashOrderMovesNoMoney()
    {
        auto &db = DataBaseHandler::instance();
        const int orderId = placeOrder(QStringLiteral("cash"));
        QVERIFY(orderId > 0);
        double refunded = -1.0;
        QVERIFY(db.updateOrderStatus(orderId, QString(OrderStatus::Cancelled), &refunded));
        QCOMPARE(refunded, 0.0);
        QCOMPARE(db.getWalletBalance(m_customer), 1'000'000.0);
        QCOMPARE(countRows(QStringLiteral("SELECT COUNT(*) FROM wallet_transactions "
                                          "WHERE order_id = %1")
                               .arg(orderId)),
                 0);
    }

    //! A cancelled order gives its coupon use back: a single-use code is
    //! usable again instead of being burnt by an order that never happened.
    void cancellationReleasesTheCouponUse()
    {
        auto &db = DataBaseHandler::instance();
        QCOMPARE(couponUses(QStringLiteral("ONCE")), 0);
        double total = 0.0;
        const int first = placeOrder(QStringLiteral("wallet"), QStringLiteral("ONCE"), &total);
        QVERIFY(first > 0);
        QCOMPARE(total, 300'000.0); // 25 % off 400'000
        QCOMPARE(couponUses(QStringLiteral("ONCE")), 1);
        QCOMPARE(placeOrder(QStringLiteral("cash"), QStringLiteral("ONCE")), -1); // exhausted

        double refunded = 0.0;
        QVERIFY(db.updateOrderStatus(first, QString(OrderStatus::Cancelled), &refunded));
        QCOMPARE(refunded, 300'000.0); // what was actually paid, not the list price
        QCOMPARE(couponUses(QStringLiteral("ONCE")), 0);
        QVERIFY(placeOrder(QStringLiteral("cash"), QStringLiteral("ONCE")) > 0); // usable again
    }

    //! Ordinary progress never moves money; only the cancellation does -
    //! which is also how an admin refunds a delivered order.
    void onlyCancellationSettles()
    {
        auto &db = DataBaseHandler::instance();
        const int orderId = placeOrder(QStringLiteral("wallet"));
        QVERIFY(orderId > 0);
        for (const QLatin1String status :
             {OrderStatus::Confirmed, OrderStatus::Shipped, OrderStatus::Delivered}) {
            double refunded = -1.0;
            QVERIFY(db.updateOrderStatus(orderId, QString(status), &refunded));
            QCOMPARE(refunded, 0.0);
        }
        QCOMPARE(db.getWalletBalance(m_customer), 600'000.0);

        double refunded = 0.0;
        QVERIFY(db.updateOrderStatus(orderId, QString(OrderStatus::Cancelled), &refunded));
        QCOMPARE(refunded, 400'000.0);
        QCOMPARE(db.getWalletBalance(m_customer), 1'000'000.0);
    }

    //! Unknown orders and unknown statuses fail without side effects.
    void invalidRequestsChangeNothing()
    {
        auto &db = DataBaseHandler::instance();
        double refunded = -1.0;
        QVERIFY(!db.updateOrderStatus(999'999, QString(OrderStatus::Cancelled), &refunded));
        QCOMPARE(refunded, 0.0);
        const int orderId = placeOrder(QStringLiteral("wallet"));
        QVERIFY(!db.updateOrderStatus(orderId, QStringLiteral("refunded"), &refunded));
        QCOMPARE(db.getWalletBalance(m_customer), 600'000.0);
    }

    //! The v2.18 lifecycle: `cancelled` is terminal for everyone (its
    //! money is settled), a delivered order can only be cancelled - by an
    //! admin, as a refund - and the customer/restaurant rules are unchanged.
    void cancelledIsTerminal()
    {
        using OrderStatus::isAllowedTransition;
        const QString admin = QStringLiteral("admin");
        const QString kitchen = QStringLiteral("restaurant");
        const QString customer = QStringLiteral("customer");

        QVERIFY(
            !isAllowedTransition(admin, QStringLiteral("cancelled"), QStringLiteral("pending")));
        QVERIFY(
            !isAllowedTransition(admin, QStringLiteral("cancelled"), QStringLiteral("delivered")));
        QVERIFY(isAllowedTransition(admin, QStringLiteral("cancelled"),
                                    QStringLiteral("cancelled"))); // idempotent mirror
        QVERIFY(
            isAllowedTransition(admin, QStringLiteral("delivered"), QStringLiteral("cancelled")));
        QVERIFY(
            !isAllowedTransition(admin, QStringLiteral("delivered"), QStringLiteral("pending")));
        QVERIFY(isAllowedTransition(admin, QStringLiteral("pending"), QStringLiteral("shipped")));

        QVERIFY(
            isAllowedTransition(kitchen, QStringLiteral("pending"), QStringLiteral("cancelled")));
        QVERIFY(!isAllowedTransition(kitchen, QStringLiteral("cancelled"),
                                     QStringLiteral("confirmed")));
        QVERIFY(
            isAllowedTransition(customer, QStringLiteral("pending"), QStringLiteral("cancelled")));
        QVERIFY(!isAllowedTransition(customer, QStringLiteral("confirmed"),
                                     QStringLiteral("cancelled")));
    }
};

QTEST_MAIN(RefundTests)
#include "refund_tests.moc"
