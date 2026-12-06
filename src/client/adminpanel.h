#ifndef ADMINPANEL_H
#define ADMINPANEL_H

#include <QJsonObject>
#include <QJsonArray>
#include <QMainWindow>

class QTimer;
class QTableWidget;
class QPushButton;
class QTabWidget;
class QComboBox;
class QChartView;
class QCheckBox;
class QLabel;
class QLineEdit;

class NetworkManager;

//! Networked administration console.  Every operation goes through the
//! TCP server (users/orders/reviews live in the server database).
class AdminPanel : public QMainWindow
{
    Q_OBJECT
public:
    explicit AdminPanel(QWidget *parent = nullptr);
    ~AdminPanel() override;

    //! v2.18: the signed-in admin (set by the launcher right after the
    //! login dialog); the console's "change password" entry acts on it.
    void setAccount(int userId, const QString &username);

private slots:
    void loadUsers();
    void loadOrders();
    void loadReviews();
    void loadCoupons();
    void loadServerStats();
    //! v2.16: pulls the newest audit records through the admin-only
    //! `get_audit_log` command - the trail the server already writes.
    void loadAuditLog();
    void addCoupon();
    void toggleSelectedCoupon();
    void blockSelectedUser();
    void unblockSelectedUser();
    void deleteSelectedUser();
    void approveSelectedRestaurant();
    void disapproveSelectedRestaurant();
    void generateChart();
    //! v2.7: one-click CSV exports (reports + order browser).
    void exportReportCsv();
    void exportOrdersCsv();
    //! v2.16: CSV dump of the audit tab, same path as the other exports.
    void exportAuditCsv();
    void onServerResponse(const QJsonObject &response);

private:
    void setupUI();
    void setupUserTab();
    void setupOrdersTab();
    void setupCouponsTab();
    void setupReportsTab();
    void setupServerTab();
    void setupAuditTab();
    void setupConnections();
    int getSelectedUserId() const;
    int getSelectedCouponId() const;
    //! v2.7: saves a headers/rows table next to the dialogs, shared by
    //! every export button; returns false when the user cancels.
    bool saveCsvFile(const QString &suggestedName, const QStringList &headers,
                     const QList<QStringList> &rows);
    //! v2.16: hides every row whose any column misses the needle (the
    //! same forgiving matching the dish list applies: ZWNJ/RLM stripped,
    //! case-insensitive "contains").  Returns the visible row count.
    static int applyTableFilter(QTableWidget *table, const QString &needle);

    void showOrdersByStatusChart();
    void showRestaurantRevenueChart();
    void showActiveRestaurantsChart();
    void showAverageRatingChart();

    QJsonObject m_lastUsers;
    QJsonObject m_lastOrders;
    QJsonObject m_lastReviews;
    QJsonObject m_lastCoupons;

    //! v2.7: the table behind the currently displayed report, captured
    //! by every show*Chart() so "خروجی CSV" exports what is on screen.
    QStringList m_reportHeaders;
    QList<QStringList> m_reportRows;

    QTabWidget *tabWidget;
    QWidget *userTab;
    QWidget *ordersTab;
    QWidget *couponsTab;
    QWidget *reportsTab;
    QWidget *serverTab;

    QTableWidget *tableUsers;
    QPushButton *btnBlock;
    QPushButton *btnUnblock;
    QPushButton *btnDelete;
    QPushButton *btnApprove;
    QPushButton *btnDisapprove;
    QPushButton *btnRefreshUsers;
    QLineEdit *userFilterEdit; //!< v2.16: instant narrowing of the table

    // v2.16: the audit trail becomes a first-class admin surface.
    QWidget *auditTab;
    QTableWidget *tableAudit;
    QPushButton *btnRefreshAudit;
    QPushButton *btnExportAudit;
    QComboBox *comboAuditLimit;
    QStringList m_auditHeaders;
    QList<QStringList> m_auditRows;

    QTableWidget *tableOrders;
    QPushButton *btnRefreshOrders;
    QPushButton *btnExportOrders; //!< v2.7: CSV dump of the order browser
    QLineEdit *orderFilterEdit;   //!< v2.16: instant narrowing of the table
    QLabel *orderFilterCount;     //!< v2.16: "n of m orders" live label

    QTableWidget *tableCoupons;
    QPushButton *btnAddCoupon;
    QPushButton *btnToggleCoupon;
    QPushButton *btnRefreshCoupons;

    QComboBox *comboChartType;
    QPushButton *btnGenerateChart;
    QPushButton *btnExportCsv; //!< v2.7: CSV dump of the shown report
    QChartView *chartView;

    // v2.6: live server-health tab (get_server_stats, admin only).
    QLabel *statUptime;
    QLabel *statSessions;
    QLabel *statSessionsTotal;
    QLabel *statConnections;
    QLabel *statTlsConnections;
    QLabel *statRequestsServed;
    QLabel *statRequestsRejected;
    QLabel *statAuthFailures;
    QPushButton *btnRefreshStats;
    QCheckBox *autoRefreshCheck; //!< v2.16: optional 5s health auto-refresh
    QTimer *autoRefreshTimer;

    QLabel *m_connectionLabel = nullptr;
    NetworkManager *m_network = nullptr;
    int m_accountId = -1;
    QString m_accountUsername;
};

#endif // ADMINPANEL_H
