#ifndef RESTAURANTWINDOW_H
#define RESTAURANTWINDOW_H

#include <QMainWindow>
#include <QJsonObject>
#include <QList>

class QLineEdit;
class QComboBox;
class QPushButton;
class QTableWidget;
class QTextEdit;
class Restaurant;

//! Dashboard for a signed-in restaurant: profile, menu management,
//! incoming orders and the per-order chat rooms.
class RestaurantWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit RestaurantWindow(Restaurant *restaurant, QWidget *parent = nullptr);
    ~RestaurantWindow() override;

private slots:
    void onServerJsonReceived(const QJsonObject &response);
    void on_saveProfileButton_clicked();
    void on_addFoodButton_clicked();
    void on_editFoodButton_clicked();
    void on_deleteFoodButton_clicked();
    void on_confirmOrderButton_clicked();
    void on_shipOrderButton_clicked();
    //! v2.18: rejects the selected pending order (pending -> cancelled);
    //! the server refunds a wallet payment in the same transaction.
    void on_rejectOrderButton_clicked();

private:
    void setupUi();
    void setupConnections();
    void updateProfileView();
    void updateMenuView();
    void updateOrdersView();
    void refreshOrdersFromServer();
    //! Rebuilds the chat tab's order picker from the current order list
    //! (v2.13: chat speaks per order, so a target has to be picked).
    void refreshChatOrders();

    Restaurant *m_restaurant;

    // profile tab
    QLineEdit *m_nameEdit = nullptr;
    QLineEdit *m_typeEdit = nullptr;
    QLineEdit *m_locationEdit = nullptr;
    QComboBox *m_priceRangeCombo = nullptr;
    QPushButton *m_saveProfileButton = nullptr;

    // menu tab
    QLineEdit *m_foodNameEdit = nullptr;
    QLineEdit *m_foodPriceEdit = nullptr;
    class QTextEdit *m_foodDescEdit = nullptr;
    QPushButton *m_addFoodButton = nullptr;
    QPushButton *m_editFoodButton = nullptr;
    QPushButton *m_deleteFoodButton = nullptr;
    QPushButton *m_mealPlanButton = nullptr;
    QTableWidget *m_menuTable = nullptr;

    // orders tab
    QTableWidget *m_ordersTable = nullptr;
    QList<QJsonObject> m_remoteOrders;
    bool m_remoteOrdersLoaded = false;
    int m_pendingStatusOrderId = -1;
    QString m_pendingStatusValue;
    QPushButton *m_confirmOrderButton = nullptr;
    QPushButton *m_shipOrderButton = nullptr;
    QPushButton *m_rejectOrderButton = nullptr;

    // chat panel
    QComboBox *m_chatOrderCombo = nullptr;
    QTextEdit *m_chatHistory = nullptr;
    QLineEdit *m_chatInput = nullptr;
    QPushButton *m_chatSendButton = nullptr;
};

#endif // RESTAURANTWINDOW_H
