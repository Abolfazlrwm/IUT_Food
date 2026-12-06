#ifndef DATABASEHANDLER_H
#define DATABASEHANDLER_H

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QVector>
#include <QJsonObject>
#include <QMap>
#include <QHash>
#include <QSet>

#include "datatypes.h"
#include "fooditem.h"

//! Result of validating a coupon code against an order total.
struct CouponResult
{
    bool ok = false;
    double discount = 0.0;
    int couponId = -1;
    QString message;
};

/*!
 * Central SQLite data-access layer, shared by the client and the server
 * build.  The class is a singleton because Qt keeps one named connection
 * per process and every screen is single-threaded.
 *
 * Schema (v3):
 *   users        - customers, restaurant owners and admins (role column),
 *                  plus a wallet `balance`
 *   restaurants  - client-side cache of restaurants served by the TCP server
 *   foods        - the authoritative menu of every restaurant
 *   orders       - order headers (canonical status, see orderstatus.h),
 *                  plus discount / coupon_code / payment_method
 *   order_items  - ordered dishes with a denormalised name snapshot
 *   reviews      - rating + comment, one per delivered order
 *   wallet_transactions - every wallet top-up and payment (audit trail)
 *   coupons      - discount codes managed by the admin
 *   favorites    - per-user bookmarked restaurants
 *   meal_plans   - the weekly plan (schema v5): which dish a kitchen
 *                  serves on which weekday (0=شنبه .. 6=جمعه)
 */
class DataBaseHandler
{
public:
    static DataBaseHandler &instance();

    bool openDataBase(const QString &path);
    bool isOpen() const;
    bool createTables();

    // ----- users ---------------------------------------------------------
    bool registerUser(const QString &userName, const QString &password, const QString &role);
    bool registerCustomer(const QString &userName, const QString &password, const QString &name,
                          const QString &address);
    bool registerRestaurant(const QString &username, const QString &password, const QString &name,
                            const QString &type, const QString &location, int priceRange);
    QSqlQuery readAllUsers();
    bool deleteUser(int userId);
    bool blockUser(int userId);
    bool unblockUser(int userId);
    bool approveRestaurant(int userId);
    bool disapproveRestaurant(int userId);
    bool loginUser(const QString &userName, const QString &password, QString &role, int &userId);
    //! v2.18: replaces the password of an active account after verifying
    //! \p currentPassword (PBKDF2, or a legacy SHA-256 row).  Policy checks
    //! on \p newPassword are the caller's job (PasswordPolicy).  False when
    //! the account is unknown/inactive or the current password is wrong.
    bool changePassword(int userId, const QString &currentPassword, const QString &newPassword);
    //! v2.18: true while \p userId may still act - the account exists, is
    //! not blocked and (for restaurants) is approved; exactly the rule
    //! loginUser() applies at sign-in.  The server re-checks it on every
    //! authenticated request, so blocking, deleting or disapproving an
    //! account takes effect on its live sessions immediately - even when
    //! the change was written by another process sharing the database.
    bool isAccountActive(int userId);
    QString getUserRole(const QString &username);
    QString getUserName(int userId);
    QSqlQuery getUserDetails(int userId);
    bool updateUserDetails(int userId, const QString &newUsername, const QString &newAddress);
    //! v2.18: edits what the customer settings page actually shows - the
    //! display name (`name`) and the delivery address - and never the
    //! login name.  The page used to call updateUserDetails(), so typing
    //! a new "display name" silently renamed the account's username.
    bool updateDisplayProfile(int userId, const QString &displayName, const QString &address);
    int getUserId(const QString &username);
    //! v2.18: number of accounts with \p role (the server's first-admin
    //! bootstrap only runs while no admin exists at all).
    int countUsersWithRole(const QString &role);

    // ----- restaurants ---------------------------------------------------
    QSqlQuery getAllRestaurants(const QString &typeFilter = QString(),
                                const QString &locationFilter = QString(),
                                const QString &nameFilter = QString(),
                                const QVector<int> &onlyIds = QVector<int>());
    QSqlQuery readRestaurantDetails(int restaurantId);
    bool updateRestaurantDetails(int restaurantId, const QString &name, const QString &type,
                                 const QString &location, int priceRange);
    int getOrderCountForRestaurant(int restaurantId);
    bool validateRestaurant(int restaurantId);

    // ----- client-side restaurant cache ----------------------------------
    bool clearRestaurantsTable();
    bool addRestaurant(const QJsonObject &restaurantData);
    QSqlQuery getCachedRestaurants(const QString &typeFilter = QString(),
                                   const QString &locationFilter = QString(),
                                   const QString &nameFilter = QString(),
                                   const QVector<int> &onlyIds = QVector<int>());

    // ----- menu (foods) ---------------------------------------------------
    bool addFoodItem(int restaurantId, const QString &name, double price,
                     const QString &description);
    bool updateFoodItem(int foodId, const QString &name, double price, const QString &description);
    bool deleteFoodItem(int foodId);
    QVector<FoodItem> getMenuForRestaurant(int restaurantId);
    //! v2.14: global dish search - one query answers "who serves X?"
    //! across every approved kitchen, and each row carries the kitchen's
    //! display name next to the dish.  A blank needle intentionally
    //! matches nothing (the wire layer refuses it as `empty_query`).
    QSqlQuery searchFoods(const QString &needle);

    //! v2.16: every dish name plus every approved kitchen's display
    //! name - the vocabulary bias for the voice-search decoder.  One
    //! string list, alphabetical, deduplicated by the SQL UNION.
    QStringList vocabularyNames() const;

    // ----- orders ----------------------------------------------------------
    QSqlQuery readAllOrders();
    QSqlQuery getOrdersForRestaurant(int restaurantId);
    QSqlQuery getOrdersForCustomer(int customerId);
    QSqlQuery getOrderDetails(int orderId);
    QSqlQuery getOrderItems(int orderId);
    //! v2.18: every item of every order of \p customerId in ONE query
    //! (order_id, food_id, food_name, quantity, price_per_item), ordered
    //! by order and then item - replaces one getOrderItems() call per
    //! order in the order-history reply (the N+1 pattern).
    QSqlQuery getOrderItemsForCustomer(int customerId);
    QSqlQuery getOrderByRequestId(int customerId, const QString &requestId);
    //! Legacy/local helper; returns the new row id.
    int createNewOrder(const QJsonObject &orderData);
    bool addOrderItems(int orderId, const QMap<int, CartItem> &items);
    //! Server-side checkout: validates menu/coupon/wallet and commits order,
    //! items, coupon use and wallet debit as one SQLite transaction.
    bool placeOrderAtomically(const QJsonObject &orderData, const QMap<int, CartItem> &items,
                              int customerId, const QString &requestId, int *orderId,
                              double *finalTotal, QString *errorMessage = nullptr);
    bool deleteOrder(int orderId);
    //! Moves an order to \p newStatus.  v2.18: entering `cancelled`
    //! settles the order in the same transaction - a wallet payment is
    //! refunded to the customer (wallet_transactions kind 'refund') and
    //! the coupon use it consumed is released.  The refund is computed
    //! from the order's own wallet ledger (paid minus already refunded),
    //! so it can never pay out twice.  \p refunded (optional) receives the
    //! amount credited back by this call (0 when nothing was due).
    bool updateOrderStatus(int orderId, const QString &newStatus, double *refunded = nullptr);

    // ----- wallet -------------------------------------------------------
    double getWalletBalance(int userId);
    bool chargeWallet(int userId, double amount, const QString &note = QString());
    //! Transactional deduction; fails when the balance is insufficient.
    bool payFromWallet(int userId, double amount, int orderId);
    QSqlQuery getWalletTransactions(int userId);

    // ----- coupons --------------------------------------------------------
    bool createCoupon(const QString &code, const QString &kind, double value, double minOrder,
                      const QString &expiresAt, int maxUses);
    bool setCouponActive(int couponId, bool active);
    bool consumeCoupon(int couponId);
    int findCouponId(const QString &code);
    QSqlQuery getAllCoupons();
    CouponResult validateCoupon(const QString &code, double orderTotal);

    // ----- weekly meal plan (schema v5) -------------------------------------
    //! Replaces the whole plan of one restaurant in a single transaction;
    //! an empty map clears it.
    bool replaceMealPlan(int restaurantId, const QHash<int, QList<int>> &plan);
    //! Rows joined with foods (weekday, id, name, price), ordered by day.
    QSqlQuery getMealPlan(int restaurantId);
    //! False when the restaurant never published a plan at all.
    bool hasMealPlan(int restaurantId);
    //! The dish ids one weekday is serving; empty for an unpublished day.
    QSet<int> planFoodIds(int restaurantId, int weekday);

    // ----- favorites --------------------------------------------------------
    bool isFavorite(int userId, int restaurantId);
    bool setFavorite(int userId, int restaurantId, bool favorite);
    QVector<int> getFavoriteRestaurantIds(int userId);

    // ----- reviews ----------------------------------------------------------
    bool submitReview(int orderId, int restaurantId, int customerId, int rating,
                      const QString &comment);
    //! v2.18: average rating and review count per restaurant id - the
    //! "★ 4.5 (12)" line on the customer's restaurant cards.
    QHash<int, QPair<double, int>> restaurantRatings();
    QSqlQuery getReviews();

private:
    DataBaseHandler() = default;
    DataBaseHandler(const DataBaseHandler &) = delete;
    DataBaseHandler &operator=(const DataBaseHandler &) = delete;

    //! Schema migration helper: adds a column when it does not exist yet
    //! so a v1/v2 iut_food.db keeps working after the upgrade.
    bool addColumnIfMissing(const QString &table, const QString &definition);

    //! v2.4: prepared-statement reuse.  Returns a long-lived query that
    //! has already compiled \p sql; later calls just re-bind and exec,
    //! so the hot read paths skip the per-request parse/plan work.
    //! v2.18: only for reads consumed INSIDE this class (and finish()ed
    //! there).  Functions that hand a QSqlQuery to their caller prepare a
    //! fresh one instead: returning the cached object meant copying it -
    //! a deprecated operation since Qt 6.10 - and every copy shared one
    //! cursor, so a second call re-executed the statement under a caller
    //! that was still iterating the first result.  The cache is dropped
    //! whenever the database is reopened (statements belong to their
    //! connection).
    QSqlQuery &statement(const QString &sql);

    QSqlDatabase m_db;
    QHash<QString, QSqlQuery> m_statements;
};

#endif // DATABASEHANDLER_H
