//! Exercise the real checkout widgets against a small loopback peer. Replies
//! are delivered explicitly so pending, stale and disconnected states do not
//! depend on timing or an external server.
#include <QDialogButtonBox>
#include <QJsonDocument>
#include <QLineEdit>
#include <QPushButton>
#include <QTcpServer>
#include <QtTest>

#include "checkoutdialog.h"
#include "networkmanager.h"
#include "shoppingcart.h"

class CheckoutPreviewTests : public QObject
{
    Q_OBJECT

private slots:
    void waitForMatchingPreviewAndRecoverFromDisconnect()
    {
        QTcpServer peer;
        QVERIFY(peer.listen(QHostAddress::LocalHost));
        NetworkManager &net = NetworkManager::instance();
        net.connectToServer(QStringLiteral("127.0.0.1"), peer.serverPort(), false, false);
        net.authenticateWith(QStringLiteral("fixture"), QStringLiteral("fixture"));
        QTRY_VERIFY(peer.hasPendingConnections());
        auto *socket = peer.nextPendingConnection();
        QTRY_VERIFY(socket->canReadLine());
        socket->readLine();
        socket->write(
            R"({"type":"response","command":"login","success":true,"session_token":"fixture","checkout_price_guard":true})"
            "\n");
        QTRY_VERIFY(net.supportsCheckoutCeiling());

        auto *cart = ShoppingCart::getInstance();
        cart->addItem({{"id", 1}, {"price", 125}}, 2);
        CheckoutDialog dialog(cart, -1, nullptr);
        auto *edit = dialog.findChild<QLineEdit *>(QStringLiteral("couponEdit"));
        auto *apply = dialog.findChild<QPushButton *>(QStringLiteral("applyCouponButton"));
        auto *buttons = dialog.findChild<QDialogButtonBox *>();
        QVERIFY(edit && apply && buttons);
        auto *submit = buttons->button(QDialogButtonBox::Ok);
        QVERIFY(submit);
        edit->setText(QStringLiteral("MEAL"));
        apply->click();
        QVERIFY(!submit->isEnabled());
        QTRY_VERIFY(socket->canReadLine());
        const QJsonObject query = QJsonDocument::fromJson(socket->readLine()).object();
        const QString id = query.value("preview_id").toString();
        QVERIFY(!id.isEmpty());
        QJsonObject reply{{"type", "response"}, {"command", "validate_coupon"},
                          {"ok", true},         {"discount", 250},
                          {"coupon_id", 1},     {"preview_id", "previous"}};
        QSignalSpy received(&net, &NetworkManager::jsonReceived);
        socket->write(QJsonDocument(reply).toJson(QJsonDocument::Compact) + '\n');
        QTRY_COMPARE(received.count(), 1);
        QCOMPARE(dialog.discount(), 0.0);
        QVERIFY(!submit->isEnabled());
        reply["preview_id"] = id;
        socket->write(QJsonDocument(reply).toJson(QJsonDocument::Compact) + '\n');
        QTRY_VERIFY(submit->isEnabled());
        QCOMPARE(dialog.finalTotal(), 0.0);
        apply->click(); // remove the discount
        QCOMPARE(dialog.finalTotal(), 250.0);
        edit->setText(QStringLiteral("RETRY"));
        apply->click();
        QVERIFY(!submit->isEnabled());
        socket->disconnectFromHost();
        QTRY_VERIFY(apply->isEnabled());
        QVERIFY(edit->isEnabled());
        QCOMPARE(edit->text(), QStringLiteral("RETRY"));
        QVERIFY(dialog.couponCode().isEmpty());
        QCOMPARE(dialog.finalTotal(), 250.0);
        cart->clearCart();
    }
};

QTEST_MAIN(CheckoutPreviewTests)
#include "checkoutpreview_tests.moc"
