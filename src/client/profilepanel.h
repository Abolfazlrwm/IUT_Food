#ifndef PROFILEPANEL_H
#define PROFILEPANEL_H

#include <QWidget>
#include <QJsonObject>
#include <QHash>

class QListWidget;
class QStackedWidget;
class QLineEdit;
class QLabel;
class QTextEdit;

class DataBaseHandler;

//! Customer profile: order history with one-click reorder, a wallet page
//! (balance, top-up, transaction log), order details with live chat,
//! delivery confirmation + review, and account settings.
class ProfilePanel : public QWidget
{
    Q_OBJECT
public:
    explicit ProfilePanel(DataBaseHandler *dbHandler, int userId, const QString &username,
                          QWidget *parent = nullptr);

    //! v2.13: the Server delivers chat lines only to the order's two
    //! parties, so whatever arrives here belongs to the order that is
    //! open on the detail page (other orders are ignored).
    void appendIncomingChat(int orderId, const QString &sender, const QString &message);

public slots:
    void refreshHistory();
    void refreshWallet();

private slots:
    void onServerJsonReceived(const QJsonObject &response);

signals:
    //! Emitted once per dish when the user hits "reorder"; Client pushes
    //! them into the shared shopping cart.
    void reorderRequested(const QJsonObject &foodData, int quantity);

private:
    void setupUi();
    QWidget *createHistoryPage();
    QWidget *createWalletPage();
    QWidget *createSettingsPage();
    QWidget *createOrderDetailPage();
    void loadOrderDetails(int orderId);
    void markOrderDelivered();
    //! v2.18: cancels the open order while it is still pending; the
    //! server refunds a wallet payment in the same transaction.
    void cancelCurrentOrder();
    //! Sends one update_order_status for the open order (shared by
    //! "received it" and "cancel").
    void requestStatusChange(const QString &newStatus);
    void reorderSelectedOrder();

    DataBaseHandler *m_dbHandler;
    int m_userId;
    QString m_username;

    QListWidget *m_historyList = nullptr;
    QStackedWidget *m_contentStack = nullptr;
    QListWidget *m_navigationList = nullptr;
    QLineEdit *m_nameEdit = nullptr;
    QLineEdit *m_addressEdit = nullptr;
    QLabel *m_walletBalanceLabel = nullptr;
    QListWidget *m_walletTxList = nullptr;

    int m_currentOrderId = -1;
    int m_currentRestaurantId = -1;
    int m_currentRating = 0;
    QHash<int, QJsonObject> m_remoteOrders;
    int m_pendingStatusOrderId = -1;
    QString m_pendingStatusValue; //!< the status requested by m_pendingStatusOrderId
    int m_pendingReviewOrderId = -1;
    int m_pendingReviewRating = 0;
    QString m_pendingReviewText;
    QTextEdit *m_trackerChatHistory = nullptr; //!< chat of the open order page
};

#endif // PROFILEPANEL_H
