#include "databasehandler.h"
#include "orderstatus.h"
#include "passwordhasher.h"

#include <QDebug>
#include <QDir>
#include <QDateTime>
#include <QJsonArray>
#include <QSqlError>
#include <QCoreApplication>

#include <algorithm>

namespace {

//! "همه" / "All" / empty mean "no filtering".
bool wantsFilter(const QString &value)
{
    const QString v = value.trimmed();
    return !v.isEmpty() && v.compare(QStringLiteral("همه"), Qt::CaseInsensitive) != 0 &&
           v.compare(QLatin1String("All"), Qt::CaseInsensitive) != 0;
}

//! v2.18: a real PBKDF2 string with the production iteration count.
//! loginUser() verifies the submitted password against it whenever the
//! username is unknown, blocked or unapproved, so every failed login
//! costs the same full key derivation.  Before this, a miss returned
//! in microseconds while a known account took a whole PBKDF2 run - the
//! response time alone told an attacker which usernames exist, even
//! though the replies themselves were identical.  Computed once, lazily
//! (thread-safe function-local static).
const QString &timingEqualizerHash()
{
    static const QString hash = PasswordHasher::hash(QStringLiteral("iut-food/timing-equalizer"));
    return hash;
}

//! v2.18: one rule for every menu write.  updateFoodItem() used to store
//! anything - an empty name, a zero or negative price - which then made
//! every checkout containing that dish fail with invalid_menu_price.
constexpr int MaxFoodNameLength = 100;
constexpr int MaxFoodDescriptionLength = 1000;
constexpr double MaxFoodPrice = 1.0e12; // the checkout's own sanity bound

bool isValidMenuEntry(const QString &name, double price, const QString &description)
{
    const QString trimmed = name.trimmed();
    return !trimmed.isEmpty() && trimmed.size() <= MaxFoodNameLength && price > 0.0 &&
           price <= MaxFoodPrice && description.size() <= MaxFoodDescriptionLength;
}

//! v2.18: coupon expiry accepts "" (never), "yyyy-MM-dd" (valid through
//! the end of that day) or "yyyy-MM-dd HH:mm:ss"; the stored form is
//! always the full timestamp, which is what validateCoupon() and the
//! consume guard compare against as text.  Returns false for anything
//! else (the old code stored arbitrary text, and a date-only value
//! expired at 00:00 of the very day it named).
bool normalizeExpiry(const QString &raw, QString *normalized)
{
    const QString text = raw.trimmed();
    if (text.isEmpty()) {
        normalized->clear();
        return true;
    }
    const QDate day = QDate::fromString(text, QStringLiteral("yyyy-MM-dd"));
    if (day.isValid()) {
        *normalized = day.toString(QStringLiteral("yyyy-MM-dd")) + QStringLiteral(" 23:59:59");
        return true;
    }
    const QDateTime stamp = QDateTime::fromString(text, QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    if (stamp.isValid()) {
        *normalized = stamp.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        return true;
    }
    return false;
}

} // namespace

DataBaseHandler &DataBaseHandler::instance()
{
    static DataBaseHandler instance;
    return instance;
}

bool DataBaseHandler::openDataBase(const QString &path)
{
    // Cached statements belong to the connection they were prepared on;
    // a reopen (tests, --db switch) must start from a clean slate.
    m_statements.clear();

    if (m_db.isValid())
        m_db.close();
    else
        m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"));

    m_db.setDatabaseName(path);
    if (!m_db.open()) {
        qWarning() << "Cannot open database" << path << ":" << m_db.lastError().text();
        return false;
    }

    QSqlQuery pragmaQuery(m_db);
    pragmaQuery.exec(QStringLiteral("PRAGMA foreign_keys = ON"));
    // v2.4 performance profile: WAL keeps readers and writers from
    // blocking each other, synchronous=NORMAL trims the fsync count
    // inside WAL mode, and a busy timeout turns rare contention into a
    // short wait instead of a "database is locked" error.
    pragmaQuery.exec(QStringLiteral("PRAGMA journal_mode = WAL"));
    pragmaQuery.exec(QStringLiteral("PRAGMA synchronous = NORMAL"));
    pragmaQuery.exec(QStringLiteral("PRAGMA busy_timeout = 5000"));
    qDebug() << "Database opened:" << path;
    return true;
}

QSqlQuery &DataBaseHandler::statement(const QString &sql)
{
    auto it = m_statements.find(sql);
    if (it == m_statements.end()) {
        it = m_statements.insert(sql, QSqlQuery(m_db));
        it->setForwardOnly(true); // fastest result cursor for SQLite
        it->prepare(sql);
    }
    return it.value();
}

bool DataBaseHandler::isOpen() const
{
    return m_db.isValid() && m_db.isOpen();
}

bool DataBaseHandler::createTables()
{
    QSqlQuery q(m_db);
    const QStringList statements = {
        "CREATE TABLE IF NOT EXISTS users ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " username TEXT UNIQUE NOT NULL,"
        " password TEXT NOT NULL,"
        " name TEXT DEFAULT '',"
        " role TEXT NOT NULL,"
        " is_active INTEGER DEFAULT 1,"
        " is_approved INTEGER DEFAULT 0,"
        " restaurant_type TEXT DEFAULT '',"
        " location TEXT DEFAULT '',"
        " price_range INTEGER DEFAULT 1,"
        " address TEXT DEFAULT '')",

        "CREATE TABLE IF NOT EXISTS restaurants ("
        " id INTEGER PRIMARY KEY,"
        " name TEXT,"
        " type TEXT,"
        " location TEXT,"
        " price_range INTEGER)",

        "CREATE TABLE IF NOT EXISTS foods ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " restaurant_id INTEGER NOT NULL,"
        " name TEXT NOT NULL,"
        " price REAL NOT NULL,"
        " description TEXT DEFAULT '',"
        " FOREIGN KEY(restaurant_id) REFERENCES users(id) ON DELETE CASCADE)",

        "CREATE TABLE IF NOT EXISTS orders ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " restaurant_id INTEGER NOT NULL,"
        " customer_id INTEGER NOT NULL,"
        " total_price REAL DEFAULT 0,"
        " status TEXT NOT NULL DEFAULT 'pending',"
        " created_at TEXT,"
        " scheduled_for TEXT DEFAULT '',"
        " client_request_id TEXT DEFAULT '',"
        " review_submitted INTEGER DEFAULT 0,"
        " FOREIGN KEY(restaurant_id) REFERENCES users(id) ON DELETE CASCADE,"
        " FOREIGN KEY(customer_id)  REFERENCES users(id) ON DELETE CASCADE)",

        "CREATE TABLE IF NOT EXISTS order_items ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " order_id INTEGER NOT NULL,"
        " food_id INTEGER,"
        " food_name TEXT,"
        " quantity INTEGER DEFAULT 1,"
        " price_per_item REAL DEFAULT 0,"
        " FOREIGN KEY(order_id) REFERENCES orders(id) ON DELETE CASCADE)",

        "CREATE TABLE IF NOT EXISTS reviews ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " order_id INTEGER NOT NULL UNIQUE,"
        " restaurant_id INTEGER NOT NULL,"
        " customer_id INTEGER NOT NULL,"
        " rating INTEGER NOT NULL CHECK(rating BETWEEN 1 AND 5),"
        " comment TEXT DEFAULT '',"
        " created_at TEXT,"
        " FOREIGN KEY(order_id) REFERENCES orders(id) ON DELETE CASCADE)",

        // ---- schema v3: wallet, coupons, favorites --------------------------
        "CREATE TABLE IF NOT EXISTS wallet_transactions ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " user_id INTEGER NOT NULL,"
        " amount REAL NOT NULL,"
        " kind TEXT NOT NULL,"
        " note TEXT DEFAULT '',"
        " order_id INTEGER,"
        " created_at TEXT,"
        " FOREIGN KEY(user_id) REFERENCES users(id) ON DELETE CASCADE)",

        "CREATE TABLE IF NOT EXISTS coupons ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " code TEXT UNIQUE NOT NULL,"
        " kind TEXT NOT NULL DEFAULT 'percent',"
        " value REAL NOT NULL,"
        " min_order REAL DEFAULT 0,"
        " max_uses INTEGER DEFAULT 0,"
        " used_count INTEGER DEFAULT 0,"
        " is_active INTEGER DEFAULT 1,"
        " expires_at TEXT)",

        "CREATE TABLE IF NOT EXISTS favorites ("
        " user_id INTEGER NOT NULL,"
        " restaurant_id INTEGER NOT NULL,"
        " created_at TEXT,"
        " PRIMARY KEY(user_id, restaurant_id),"
        " FOREIGN KEY(user_id) REFERENCES users(id) ON DELETE CASCADE)",

        // ---- schema v5 (v2.12): the weekly meal plan ------------------------
        // One row per (restaurant, weekday, dish); Friday rows are simply
        // absent when a kitchen does not serve that day.
        "CREATE TABLE IF NOT EXISTS meal_plans ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " restaurant_id INTEGER NOT NULL,"
        " food_id INTEGER NOT NULL,"
        " weekday INTEGER NOT NULL CHECK(weekday BETWEEN 0 AND 6),"
        " UNIQUE(restaurant_id, weekday, food_id),"
        " FOREIGN KEY(restaurant_id) REFERENCES users(id) ON DELETE CASCADE,"
        " FOREIGN KEY(food_id) REFERENCES foods(id) ON DELETE CASCADE)",

        // Hot lookup paths used by every screen.
        "CREATE INDEX IF NOT EXISTS idx_orders_restaurant ON orders(restaurant_id)",
        "CREATE INDEX IF NOT EXISTS idx_orders_customer   ON orders(customer_id)",
        "CREATE INDEX IF NOT EXISTS idx_foods_restaurant  ON foods(restaurant_id)",
        "CREATE INDEX IF NOT EXISTS idx_reviews_restaurant ON reviews(restaurant_id)",
        "CREATE INDEX IF NOT EXISTS idx_wallet_user ON wallet_transactions(user_id)",
        "CREATE INDEX IF NOT EXISTS idx_mealplan_restaurant ON meal_plans(restaurant_id)",
        // v2.18: every order-detail, history and receipt read looks items
        // up by order_id, which had no index - each lookup scanned the
        // whole order_items table.
        "CREATE INDEX IF NOT EXISTS idx_order_items_order ON order_items(order_id)",
    };

    for (const QString &statement : statements) {
        if (!q.exec(statement)) {
            qWarning() << "createTables failed:" << q.lastError().text()
                       << "\n statement:" << statement;
            return false;
        }
    }

    // Schema v3 migrations: columns added after the first release.  The
    // ALTERs fail harmlessly on a fresh (already v3) database.
    addColumnIfMissing(QStringLiteral("users"), QStringLiteral("balance REAL NOT NULL DEFAULT 0"));
    addColumnIfMissing(QStringLiteral("orders"),
                       QStringLiteral("discount REAL NOT NULL DEFAULT 0"));
    addColumnIfMissing(QStringLiteral("orders"), QStringLiteral("coupon_code TEXT DEFAULT ''"));
    addColumnIfMissing(QStringLiteral("orders"),
                       QStringLiteral("payment_method TEXT NOT NULL DEFAULT 'cash'"));
    // Schema v4 (v2.11): scheduled reservations carry their pickup slot
    // on the order row itself; empty string = the ordinary order-now flow.
    addColumnIfMissing(QStringLiteral("orders"), QStringLiteral("scheduled_for TEXT DEFAULT ''"));
    addColumnIfMissing(QStringLiteral("orders"),
                       QStringLiteral("client_request_id TEXT DEFAULT ''"));
    if (!q.exec(QStringLiteral(
            "CREATE UNIQUE INDEX IF NOT EXISTS idx_orders_client_request "
            "ON orders(customer_id, client_request_id) WHERE client_request_id <> ''"))) {
        qWarning() << "createTables: cannot create idempotency index:" << q.lastError().text();
        return false;
    }
    return true;
}

bool DataBaseHandler::addColumnIfMissing(const QString &table, const QString &definition)
{
    QSqlQuery pragma(m_db);
    pragma.prepare(QStringLiteral("PRAGMA table_info(%1)").arg(table));
    const QString column = definition.section(QLatin1Char(' '), 0, 0);
    if (pragma.exec()) {
        while (pragma.next()) {
            if (pragma.value(1).toString().compare(column, Qt::CaseInsensitive) == 0)
                return true; // already there
        }
    }
    QSqlQuery alter(m_db);
    const bool ok =
        alter.exec(QStringLiteral("ALTER TABLE %1 ADD COLUMN %2").arg(table, definition));
    if (!ok)
        qWarning() << "migration failed for" << table << ":" << alter.lastError().text();
    return ok;
}

// ===========================================================================
// Users
// ===========================================================================

bool DataBaseHandler::registerUser(const QString &userName, const QString &password,
                                   const QString &role)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("INSERT INTO users (username, password, role, is_active, is_approved) "
                             "VALUES (:u, :p, :r, 1, :a)"));
    q.bindValue(QStringLiteral(":u"), userName);
    q.bindValue(QStringLiteral(":p"), PasswordHasher::hash(password));
    q.bindValue(QStringLiteral(":r"), role);
    q.bindValue(QStringLiteral(":a"), role == QLatin1String("restaurant") ? 0 : 1);
    if (!q.exec()) {
        qWarning() << "registerUser failed:" << q.lastError().text();
        return false;
    }
    return true;
}

bool DataBaseHandler::registerCustomer(const QString &userName, const QString &password,
                                       const QString &name, const QString &address)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "INSERT INTO users (username, password, name, role, is_active, is_approved, address) "
        "VALUES (:u, :p, :n, 'customer', 1, 1, :a)"));
    q.bindValue(QStringLiteral(":u"), userName);
    q.bindValue(QStringLiteral(":p"), PasswordHasher::hash(password));
    q.bindValue(QStringLiteral(":n"), name);
    q.bindValue(QStringLiteral(":a"), address);
    if (!q.exec()) {
        qWarning() << "registerCustomer failed:" << q.lastError().text();
        return false;
    }
    return true;
}

bool DataBaseHandler::registerRestaurant(const QString &username, const QString &password,
                                         const QString &name, const QString &type,
                                         const QString &location, int priceRange)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("INSERT INTO users (username, password, role, name, is_approved, "
                             "restaurant_type, location, price_range) "
                             "VALUES (:u, :p, 'restaurant', :n, 0, :t, :l, :pr)"));
    q.bindValue(QStringLiteral(":u"), username);
    q.bindValue(QStringLiteral(":p"), PasswordHasher::hash(password));
    q.bindValue(QStringLiteral(":n"), name);
    q.bindValue(QStringLiteral(":t"), type);
    q.bindValue(QStringLiteral(":l"), location);
    q.bindValue(QStringLiteral(":pr"), priceRange);
    if (!q.exec()) {
        qWarning() << "registerRestaurant failed:" << q.lastError().text();
        return false;
    }
    return true;
}

QSqlQuery DataBaseHandler::readAllUsers()
{
    QSqlQuery q(m_db);
    q.exec(QStringLiteral("SELECT * FROM users ORDER BY id"));
    return q;
}

bool DataBaseHandler::deleteUser(int userId)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("DELETE FROM users WHERE id = :id"));
    q.bindValue(QStringLiteral(":id"), userId);
    // numRowsAffected(): an unknown id is a failure, not a silent success
    // (the admin panel used to report "done" for accounts that never existed).
    return q.exec() && q.numRowsAffected() > 0;
}

bool DataBaseHandler::blockUser(int userId)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE users SET is_active = 0 WHERE id = :id"));
    q.bindValue(QStringLiteral(":id"), userId);
    return q.exec() && q.numRowsAffected() > 0;
}

bool DataBaseHandler::unblockUser(int userId)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE users SET is_active = 1 WHERE id = :id"));
    q.bindValue(QStringLiteral(":id"), userId);
    return q.exec() && q.numRowsAffected() > 0;
}

bool DataBaseHandler::approveRestaurant(int userId)
{
    QSqlQuery q(m_db);
    q.prepare(
        QStringLiteral("UPDATE users SET is_approved = 1 WHERE id = :id AND role = 'restaurant'"));
    q.bindValue(QStringLiteral(":id"), userId);
    return q.exec() && q.numRowsAffected() > 0;
}

bool DataBaseHandler::disapproveRestaurant(int userId)
{
    QSqlQuery q(m_db);
    q.prepare(
        QStringLiteral("UPDATE users SET is_approved = 0 WHERE id = :id AND role = 'restaurant'"));
    q.bindValue(QStringLiteral(":id"), userId);
    return q.exec() && q.numRowsAffected() > 0;
}

bool DataBaseHandler::loginUser(const QString &userName, const QString &password, QString &role,
                                int &userId)
{
    QSqlQuery &q =
        statement(QStringLiteral("SELECT id, role, password FROM users "
                                 "WHERE username = :u AND is_active = 1 AND is_approved = 1"));
    q.bindValue(QStringLiteral(":u"), userName);

    if (!q.exec() || !q.next()) {
        q.finish();
        // Unknown, blocked or unapproved account: still pay for one full
        // key derivation so the timing matches a wrong password on a
        // real account (see timingEqualizerHash()).
        PasswordHasher::verify(password, timingEqualizerHash());
        return false;
    }
    const int id = q.value(QStringLiteral("id")).toInt();
    const QString storedRole = q.value(QStringLiteral("role")).toString();
    const QString stored = q.value(QStringLiteral("password")).toString();
    // Release the cached statement now: a stepped-but-unreset SELECT
    // keeps its read transaction (and WAL snapshot) open until the next
    // login, which blocks checkpoints from ever completing.
    q.finish();

    bool authenticated = PasswordHasher::verify(password, stored);

    // One-time upgrade: a pre-v2.1 database stores unsalted SHA-256
    // hex digests.  On the first successful legacy login the hash is
    // replaced with a salted PBKDF2 string, so the migration needs no
    // reset and completes per-user, lazily.
    if (!authenticated && PasswordHasher::verifyLegacySha256(password, stored)) {
        authenticated = true;
        QSqlQuery upgrade(m_db);
        upgrade.prepare(QStringLiteral("UPDATE users SET password = :p WHERE id = :id"));
        upgrade.bindValue(QStringLiteral(":p"), PasswordHasher::hash(password));
        upgrade.bindValue(QStringLiteral(":id"), id);
        if (!upgrade.exec())
            qWarning() << "password re-hash failed:" << upgrade.lastError().text();
    }

    if (!authenticated)
        return false;
    userId = id;
    role = storedRole;
    return true;
}

bool DataBaseHandler::isAccountActive(int userId)
{
    if (userId <= 0)
        return false;
    QSqlQuery &q = statement(
        QStringLiteral("SELECT 1 FROM users WHERE id = :id AND is_active = 1 AND is_approved = 1"));
    q.bindValue(QStringLiteral(":id"), userId);
    const bool active = q.exec() && q.next();
    q.finish();
    return active;
}

bool DataBaseHandler::changePassword(int userId, const QString &currentPassword,
                                     const QString &newPassword)
{
    if (userId <= 0 || newPassword.isEmpty())
        return false;
    QSqlQuery lookup(m_db);
    lookup.prepare(QStringLiteral(
        "SELECT password FROM users WHERE id = :id AND is_active = 1 AND is_approved = 1"));
    lookup.bindValue(QStringLiteral(":id"), userId);
    if (!lookup.exec() || !lookup.next()) {
        PasswordHasher::verify(currentPassword, timingEqualizerHash()); // same cost either way
        return false;
    }
    const QString stored = lookup.value(0).toString();
    lookup.finish();
    if (!PasswordHasher::verify(currentPassword, stored) &&
        !PasswordHasher::verifyLegacySha256(currentPassword, stored))
        return false;

    QSqlQuery update(m_db);
    update.prepare(QStringLiteral("UPDATE users SET password = :p WHERE id = :id"));
    update.bindValue(QStringLiteral(":p"), PasswordHasher::hash(newPassword));
    update.bindValue(QStringLiteral(":id"), userId);
    if (!update.exec() || update.numRowsAffected() != 1) {
        qWarning() << "changePassword failed:" << update.lastError().text();
        return false;
    }
    return true;
}

QString DataBaseHandler::getUserRole(const QString &username)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT role FROM users WHERE username = :u"));
    q.bindValue(QStringLiteral(":u"), username);
    if (q.exec() && q.next())
        return q.value(0).toString();
    return QString();
}

QString DataBaseHandler::getUserName(int userId)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT username FROM users WHERE id = :id"));
    q.bindValue(QStringLiteral(":id"), userId);
    if (q.exec() && q.next())
        return q.value(0).toString();
    return QString();
}

QSqlQuery DataBaseHandler::getUserDetails(int userId)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT username, name, address FROM users WHERE id = :id"));
    q.bindValue(QStringLiteral(":id"), userId);
    q.exec();
    return q;
}

bool DataBaseHandler::updateUserDetails(int userId, const QString &newUsername,
                                        const QString &newAddress)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE users SET username = :u, address = :a WHERE id = :id"));
    q.bindValue(QStringLiteral(":u"), newUsername);
    q.bindValue(QStringLiteral(":a"), newAddress);
    q.bindValue(QStringLiteral(":id"), userId);
    if (!q.exec()) {
        qWarning() << "updateUserDetails failed:" << q.lastError().text();
        return false;
    }
    return true;
}

bool DataBaseHandler::updateDisplayProfile(int userId, const QString &displayName,
                                           const QString &address)
{
    const QString name = displayName.trimmed();
    if (userId <= 0 || name.isEmpty() || name.size() > 60 || address.size() > 300)
        return false;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE users SET name = :n, address = :a WHERE id = :id"));
    q.bindValue(QStringLiteral(":n"), name);
    q.bindValue(QStringLiteral(":a"), address.trimmed());
    q.bindValue(QStringLiteral(":id"), userId);
    return q.exec() && q.numRowsAffected() == 1;
}

int DataBaseHandler::getUserId(const QString &username)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT id FROM users WHERE username = :u"));
    q.bindValue(QStringLiteral(":u"), username);
    return (q.exec() && q.next()) ? q.value(0).toInt() : -1;
}

int DataBaseHandler::countUsersWithRole(const QString &role)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT COUNT(*) FROM users WHERE role = :r"));
    q.bindValue(QStringLiteral(":r"), role);
    return (q.exec() && q.next()) ? q.value(0).toInt() : -1;
}

// ===========================================================================
// Restaurants
// ===========================================================================

//! The authoritative restaurant catalogue lives in `users` (role =
//! 'restaurant').  Querying it directly means restaurants registered on
//! this machine are browsable immediately, even without the TCP server.
QSqlQuery DataBaseHandler::getAllRestaurants(const QString &typeFilter,
                                             const QString &locationFilter,
                                             const QString &nameFilter, const QVector<int> &onlyIds)
{
    QString sql = QStringLiteral("SELECT id, name, restaurant_type AS type, location, price_range "
                                 "FROM users WHERE role = 'restaurant' AND is_approved = 1");
    if (wantsFilter(typeFilter))
        sql += QStringLiteral(" AND restaurant_type = :type");
    if (wantsFilter(locationFilter))
        sql += QStringLiteral(" AND location = :loc");
    if (wantsFilter(nameFilter))
        sql += QStringLiteral(" AND name LIKE :name");
    if (!onlyIds.isEmpty()) {
        QStringList placeholders;
        for (int i = 0; i < onlyIds.size(); ++i)
            placeholders << QStringLiteral(":fav%1").arg(i);
        sql += QStringLiteral(" AND id IN (%1)").arg(placeholders.join(QLatin1String(", ")));
    }
    sql += QStringLiteral(" ORDER BY name");

    QSqlQuery q(m_db);
    q.setForwardOnly(true);
    q.prepare(sql);
    if (wantsFilter(typeFilter))
        q.bindValue(QStringLiteral(":type"), typeFilter.trimmed());
    if (wantsFilter(locationFilter))
        q.bindValue(QStringLiteral(":loc"), locationFilter.trimmed());
    if (wantsFilter(nameFilter))
        q.bindValue(QStringLiteral(":name"), "%" + nameFilter.trimmed() + "%");
    for (int i = 0; i < onlyIds.size(); ++i)
        q.bindValue(QStringLiteral(":fav%1").arg(i), onlyIds.at(i));
    q.exec();
    return q;
}

QSqlQuery DataBaseHandler::readRestaurantDetails(int restaurantId)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "SELECT name, restaurant_type, location, price_range FROM users WHERE id = :id"));
    q.bindValue(QStringLiteral(":id"), restaurantId);
    q.exec();
    return q;
}

bool DataBaseHandler::updateRestaurantDetails(int restaurantId, const QString &name,
                                              const QString &type, const QString &location,
                                              int priceRange)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "UPDATE users SET name = :n, restaurant_type = :t, location = :l, price_range = :p "
        "WHERE id = :id"));
    q.bindValue(QStringLiteral(":n"), name);
    q.bindValue(QStringLiteral(":t"), type);
    q.bindValue(QStringLiteral(":l"), location);
    q.bindValue(QStringLiteral(":p"), priceRange);
    q.bindValue(QStringLiteral(":id"), restaurantId);
    if (!q.exec()) {
        qWarning() << "updateRestaurantDetails failed:" << q.lastError().text();
        return false;
    }
    return true;
}

int DataBaseHandler::getOrderCountForRestaurant(int restaurantId)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT COUNT(*) FROM orders WHERE restaurant_id = :id"));
    q.bindValue(QStringLiteral(":id"), restaurantId);
    return (q.exec() && q.next()) ? q.value(0).toInt() : -1;
}

bool DataBaseHandler::validateRestaurant(int restaurantId)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "SELECT id FROM users WHERE id = :id AND role = 'restaurant' AND is_approved = 1"));
    q.bindValue(QStringLiteral(":id"), restaurantId);
    return q.exec() && q.next();
}

// ===========================================================================
// Client-side restaurant cache (filled from the TCP server)
// ===========================================================================

bool DataBaseHandler::clearRestaurantsTable()
{
    QSqlQuery q(m_db);
    return q.exec(QStringLiteral("DELETE FROM restaurants"));
}

bool DataBaseHandler::addRestaurant(const QJsonObject &restaurantData)
{
    QSqlQuery q(m_db);
    q.prepare(
        QStringLiteral("INSERT OR REPLACE INTO restaurants (id, name, type, location, price_range) "
                       "VALUES (:id, :n, :t, :l, :p)"));
    q.bindValue(QStringLiteral(":id"), restaurantData[QLatin1String("id")].toInt());
    q.bindValue(QStringLiteral(":n"), restaurantData[QLatin1String("name")].toString());
    q.bindValue(QStringLiteral(":t"), restaurantData[QLatin1String("type")].toString());
    q.bindValue(QStringLiteral(":l"), restaurantData[QLatin1String("location")].toString());
    q.bindValue(QStringLiteral(":p"), restaurantData[QLatin1String("price_range")].toInt());
    if (!q.exec()) {
        qWarning() << "addRestaurant failed:" << q.lastError().text();
        return false;
    }
    return true;
}

QSqlQuery DataBaseHandler::getCachedRestaurants(const QString &typeFilter,
                                                const QString &locationFilter,
                                                const QString &nameFilter,
                                                const QVector<int> &onlyIds)
{
    QString sql =
        QStringLiteral("SELECT id, name, type, location, price_range FROM restaurants WHERE 1=1");
    if (wantsFilter(typeFilter))
        sql += QStringLiteral(" AND type = :type");
    if (wantsFilter(locationFilter))
        sql += QStringLiteral(" AND location = :loc");
    if (wantsFilter(nameFilter))
        sql += QStringLiteral(" AND name LIKE :name");
    if (!onlyIds.isEmpty()) {
        QStringList placeholders;
        for (int i = 0; i < onlyIds.size(); ++i)
            placeholders << QStringLiteral(":fav%1").arg(i);
        sql += QStringLiteral(" AND id IN (%1)").arg(placeholders.join(QLatin1String(", ")));
    }

    QSqlQuery q(m_db);
    q.prepare(sql);
    if (wantsFilter(typeFilter))
        q.bindValue(QStringLiteral(":type"), typeFilter.trimmed());
    if (wantsFilter(locationFilter))
        q.bindValue(QStringLiteral(":loc"), locationFilter.trimmed());
    if (wantsFilter(nameFilter))
        q.bindValue(QStringLiteral(":name"), "%" + nameFilter.trimmed() + "%");
    for (int i = 0; i < onlyIds.size(); ++i)
        q.bindValue(QStringLiteral(":fav%1").arg(i), onlyIds.at(i));
    q.exec();
    return q;
}

// ===========================================================================
// Menu (foods)
// ===========================================================================

bool DataBaseHandler::addFoodItem(int restaurantId, const QString &name, double price,
                                  const QString &description)
{
    if (!isValidMenuEntry(name, price, description) || !validateRestaurant(restaurantId)) {
        qWarning() << "addFoodItem rejected (bad input or unapproved restaurant)";
        return false;
    }
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("INSERT INTO foods (restaurant_id, name, price, description) "
                             "VALUES (:r, :n, :p, :d)"));
    q.bindValue(QStringLiteral(":r"), restaurantId);
    q.bindValue(QStringLiteral(":n"), name.trimmed());
    q.bindValue(QStringLiteral(":p"), price);
    q.bindValue(QStringLiteral(":d"), description);
    if (!q.exec()) {
        qWarning() << "addFoodItem failed:" << q.lastError().text();
        return false;
    }
    return true;
}

bool DataBaseHandler::updateFoodItem(int foodId, const QString &name, double price,
                                     const QString &description)
{
    if (!isValidMenuEntry(name, price, description)) {
        qWarning() << "updateFoodItem rejected (empty name or price out of range)";
        return false;
    }
    QSqlQuery q(m_db);
    q.prepare(
        QStringLiteral("UPDATE foods SET name = :n, price = :p, description = :d WHERE id = :id"));
    q.bindValue(QStringLiteral(":n"), name.trimmed());
    q.bindValue(QStringLiteral(":p"), price);
    q.bindValue(QStringLiteral(":d"), description);
    q.bindValue(QStringLiteral(":id"), foodId);
    return q.exec() && q.numRowsAffected() > 0;
}

bool DataBaseHandler::deleteFoodItem(int foodId)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("DELETE FROM foods WHERE id = :id"));
    q.bindValue(QStringLiteral(":id"), foodId);
    return q.exec() && q.numRowsAffected() > 0;
}

QVector<FoodItem> DataBaseHandler::getMenuForRestaurant(int restaurantId)
{
    QVector<FoodItem> menu;
    QSqlQuery &q = statement(QStringLiteral(
        "SELECT id, name, price, description FROM foods WHERE restaurant_id = :r ORDER BY id"));
    q.bindValue(QStringLiteral(":r"), restaurantId);
    if (q.exec()) {
        while (q.next()) {
            FoodItem item;
            item.id = q.value(QStringLiteral("id")).toInt();
            item.restaurantId = restaurantId;
            item.name = q.value(QStringLiteral("name")).toString();
            item.price = q.value(QStringLiteral("price")).toDouble();
            item.description = q.value(QStringLiteral("description")).toString();
            menu.append(item);
        }
    }
    return menu;
}

QSqlQuery DataBaseHandler::searchFoods(const QString &needle)
{
    // Same visibility rule as the restaurant list: approved kitchens
    // only.  The join brings the kitchen's display name along so a
    // cross-restaurant answer can be rendered without extra lookups,
    // and rows come back grouped per kitchen, dishes alphabetical
    // inside it.  The :blank flag keeps an empty needle from turning
    // into LIKE '%%' - "match the whole menu" is never what a search
    // means, so the empty case answers nothing at all.
    QSqlQuery q(m_db);
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT f.id, f.restaurant_id, f.name, f.price, f.description, "
                             "u.name AS restaurant_name FROM foods f "
                             "JOIN users u ON u.id = f.restaurant_id "
                             "WHERE u.role = 'restaurant' AND u.is_approved = 1 "
                             "AND :blank = 0 AND f.name LIKE :needle "
                             "ORDER BY u.name, f.name"));
    q.bindValue(QStringLiteral(":blank"), needle.trimmed().isEmpty() ? 1 : 0);
    q.bindValue(QStringLiteral(":needle"), "%" + needle.trimmed() + "%");
    q.exec();
    return q;
}

//! v2.16: dish and kitchen display names for the voice-search decoder
//! bias.  The UNION deduplicates shared names in SQL, so the caller
//! gets one clean list per query.
QStringList DataBaseHandler::vocabularyNames() const
{
    QStringList names;
    QSqlQuery q(m_db);
    if (q.exec(QStringLiteral("SELECT name FROM foods "
                              "UNION SELECT name FROM users WHERE role = 'restaurant' "
                              "ORDER BY name"))) {
        while (q.next())
            names << q.value(0).toString();
    }
    return names;
}

// ===========================================================================
// Orders
// ===========================================================================

QSqlQuery DataBaseHandler::readAllOrders()
{
    QSqlQuery q(m_db);
    q.exec(QStringLiteral("SELECT * FROM orders ORDER BY id DESC"));
    return q;
}

QSqlQuery DataBaseHandler::getOrdersForRestaurant(int restaurantId)
{
    QSqlQuery q(m_db);
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT o.id, o.restaurant_id, o.status, o.total_price, o.created_at, "
                             "o.scheduled_for, u.username "
                             "FROM orders o JOIN users u ON o.customer_id = u.id "
                             "WHERE o.restaurant_id = :r ORDER BY o.id DESC"));
    q.bindValue(QStringLiteral(":r"), restaurantId);
    q.exec();
    return q;
}

QSqlQuery DataBaseHandler::getOrdersForCustomer(int customerId)
{
    QSqlQuery q(m_db);
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT o.id, o.restaurant_id, o.status, o.total_price, o.created_at, "
                             "o.review_submitted, o.discount, o.coupon_code, o.payment_method, "
                             "o.scheduled_for, u.name AS restaurant_name "
                             "FROM orders o JOIN users u ON o.restaurant_id = u.id "
                             "WHERE o.customer_id = :c ORDER BY o.id DESC"));
    q.bindValue(QStringLiteral(":c"), customerId);
    q.exec();
    return q;
}

QSqlQuery DataBaseHandler::getOrderDetails(int orderId)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT * FROM orders WHERE id = :id"));
    q.bindValue(QStringLiteral(":id"), orderId);
    q.exec();
    return q;
}

//! Uses the denormalised food_name snapshot so history stays readable
//! even after a dish is removed from the menu.
QSqlQuery DataBaseHandler::getOrderByRequestId(int customerId, const QString &requestId)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT id, total_price, status, scheduled_for FROM orders "
                             "WHERE customer_id = :customer AND client_request_id = :request_id"));
    q.bindValue(QStringLiteral(":customer"), customerId);
    q.bindValue(QStringLiteral(":request_id"), requestId);
    q.exec();
    return q;
}

QSqlQuery DataBaseHandler::getOrderItems(int orderId)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT food_id, food_name, quantity, price_per_item "
                             "FROM order_items WHERE order_id = :id ORDER BY id"));
    q.bindValue(QStringLiteral(":id"), orderId);
    q.exec();
    return q;
}

QSqlQuery DataBaseHandler::getOrderItemsForCustomer(int customerId)
{
    QSqlQuery q(m_db);
    q.setForwardOnly(true);
    q.prepare(QStringLiteral("SELECT oi.order_id, oi.food_id, oi.food_name, oi.quantity, "
                             "oi.price_per_item FROM order_items oi "
                             "JOIN orders o ON o.id = oi.order_id "
                             "WHERE o.customer_id = :c ORDER BY oi.order_id, oi.id"));
    q.bindValue(QStringLiteral(":c"), customerId);
    q.exec();
    return q;
}

int DataBaseHandler::createNewOrder(const QJsonObject &orderData)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "INSERT INTO orders (restaurant_id, customer_id, total_price, status, created_at, "
        "discount, coupon_code, payment_method, scheduled_for) "
        "VALUES (:r, :c, :t, :s, :a, :d, :cc, :pm, :sf)"));
    q.bindValue(QStringLiteral(":r"), orderData[QLatin1String("restaurant_id")].toInt());
    q.bindValue(QStringLiteral(":c"), orderData[QLatin1String("customer_id")].toInt());
    q.bindValue(QStringLiteral(":t"), orderData[QLatin1String("total_price")].toDouble());
    q.bindValue(QStringLiteral(":s"), orderData[QLatin1String("status")].toString());
    q.bindValue(QStringLiteral(":a"), orderData[QLatin1String("created_at")].toString());
    q.bindValue(QStringLiteral(":d"), orderData[QLatin1String("discount")].toDouble());
    q.bindValue(QStringLiteral(":cc"), orderData[QLatin1String("coupon_code")].toString());
    const QString pm = orderData[QLatin1String("payment_method")].toString();
    q.bindValue(QStringLiteral(":pm"), pm.isEmpty() ? QStringLiteral("cash") : pm);
    q.bindValue(QStringLiteral(":sf"), orderData[QLatin1String("scheduled_for")].toString());
    if (!q.exec()) {
        qWarning() << "createNewOrder failed:" << q.lastError().text();
        return -1;
    }
    return q.lastInsertId().toInt();
}

bool DataBaseHandler::addOrderItems(int orderId, const QMap<int, CartItem> &items)
{
    if (orderId <= 0 || items.isEmpty() || items.size() > 50 || !m_db.transaction())
        return false;

    QSqlQuery order(m_db);
    order.prepare(QStringLiteral("SELECT restaurant_id, coupon_code FROM orders WHERE id = :id"));
    order.bindValue(QStringLiteral(":id"), orderId);
    if (!order.exec() || !order.next()) {
        m_db.rollback();
        return false;
    }
    const int restaurantId = order.value(QStringLiteral("restaurant_id")).toInt();
    const QString couponCode = order.value(QStringLiteral("coupon_code")).toString().trimmed();
    order.finish();
    if (restaurantId <= 0) {
        m_db.rollback();
        return false;
    }

    QSqlQuery menu(m_db);
    menu.prepare(QStringLiteral(
        "SELECT name, price FROM foods WHERE id = :food AND restaurant_id = :restaurant"));
    QSqlQuery insert(m_db);
    insert.prepare(QStringLiteral(
        "INSERT INTO order_items (order_id, food_id, food_name, quantity, price_per_item) "
        "VALUES (:o, :f, :n, :q, :p)"));

    double subtotal = 0.0;
    for (auto it = items.constBegin(); it != items.constEnd(); ++it) {
        const int foodId = it.key();
        const int quantity = it.value().quantity;
        if (foodId <= 0 || quantity < 1 || quantity > 99) {
            m_db.rollback();
            return false;
        }

        menu.bindValue(QStringLiteral(":food"), foodId);
        menu.bindValue(QStringLiteral(":restaurant"), restaurantId);
        if (!menu.exec() || !menu.next()) {
            m_db.rollback(); // unknown dish or dish owned by another restaurant
            return false;
        }

        const QString name = menu.value(QStringLiteral("name")).toString();
        const double price = menu.value(QStringLiteral("price")).toDouble();
        menu.finish();
        if (price <= 0.0 || price > 1.0e12 || price != price) {
            m_db.rollback();
            return false;
        }
        subtotal += price * quantity;
        if (subtotal > 1.0e14) {
            m_db.rollback();
            return false;
        }

        insert.bindValue(QStringLiteral(":o"), orderId);
        insert.bindValue(QStringLiteral(":f"), foodId);
        insert.bindValue(QStringLiteral(":n"), name);
        insert.bindValue(QStringLiteral(":q"), quantity);
        insert.bindValue(QStringLiteral(":p"), price);
        if (!insert.exec()) {
            qWarning() << "addOrderItems failed:" << insert.lastError().text();
            m_db.rollback();
            return false;
        }
    }

    double discount = 0.0;
    if (!couponCode.isEmpty()) {
        const CouponResult coupon = validateCoupon(couponCode, subtotal);
        if (!coupon.ok) {
            m_db.rollback();
            return false;
        }
        discount = coupon.discount;
    }

    insert.finish();

    QSqlQuery updateTotal(m_db);
    updateTotal.prepare(QStringLiteral(
        "UPDATE orders SET total_price = :total, discount = :discount WHERE id = :id"));
    updateTotal.bindValue(QStringLiteral(":total"), subtotal - discount);
    updateTotal.bindValue(QStringLiteral(":discount"), discount);
    updateTotal.bindValue(QStringLiteral(":id"), orderId);
    if (!updateTotal.exec() || updateTotal.numRowsAffected() != 1) {
        m_db.rollback();
        return false;
    }
    updateTotal.finish();

    return m_db.commit();
}

bool DataBaseHandler::placeOrderAtomically(const QJsonObject &orderData,
                                           const QMap<int, CartItem> &items, int customerId,
                                           const QString &requestId, int *orderId,
                                           double *finalTotal, QString *errorMessage)
{
    if (orderId)
        *orderId = -1;
    if (finalTotal)
        *finalTotal = 0.0;
    auto fail = [this, errorMessage](const QString &message) {
        m_db.rollback();
        if (errorMessage)
            *errorMessage = message;
        return false;
    };

    const int restaurantId = orderData.value(QLatin1String("restaurant_id")).toInt();
    const QString paymentMethod =
        orderData.value(QLatin1String("payment_method")).toString().trimmed();
    const QString couponCode = orderData.value(QLatin1String("coupon_code")).toString().trimmed();
    if (requestId.size() > 64 || customerId <= 0 || restaurantId <= 0 || items.isEmpty() ||
        items.size() > 50 ||
        (paymentMethod != QLatin1String("cash") && paymentMethod != QLatin1String("wallet"))) {
        if (errorMessage)
            *errorMessage = QStringLiteral("اطلاعات سفارش معتبر نیست.");
        return false;
    }
    if (!m_db.transaction()) {
        if (errorMessage)
            *errorMessage = QStringLiteral("شروع تراکنش سفارش ناموفق بود.");
        return false;
    }

    QSqlQuery customer(m_db);
    customer.prepare(QStringLiteral(
        "SELECT 1 FROM users WHERE id = :id AND role = 'customer' AND is_active = 1"));
    customer.bindValue(QStringLiteral(":id"), customerId);
    if (!customer.exec() || !customer.next())
        return fail(QStringLiteral("حساب مشتری معتبر یا فعال نیست."));
    customer.finish();

    QSqlQuery restaurant(m_db);
    restaurant.prepare(QStringLiteral("SELECT 1 FROM users WHERE id = :id AND role = 'restaurant' "
                                      "AND is_active = 1 AND is_approved = 1"));
    restaurant.bindValue(QStringLiteral(":id"), restaurantId);
    if (!restaurant.exec() || !restaurant.next())
        return fail(QStringLiteral("رستوران معتبر یا فعال نیست."));
    restaurant.finish();

    if (!requestId.isEmpty()) {
        QSqlQuery previous(m_db);
        previous.prepare(
            QStringLiteral("SELECT id, total_price FROM orders WHERE customer_id = :customer "
                           "AND client_request_id = :request_id"));
        previous.bindValue(QStringLiteral(":customer"), customerId);
        previous.bindValue(QStringLiteral(":request_id"), requestId);
        if (!previous.exec())
            return fail(QStringLiteral("بررسی شناسه درخواست ناموفق بود."));
        if (previous.next()) {
            const int previousId = previous.value(QStringLiteral("id")).toInt();
            const double previousTotal = previous.value(QStringLiteral("total_price")).toDouble();
            previous.finish();
            if (!m_db.commit()) {
                m_db.rollback();
                if (errorMessage)
                    *errorMessage = QStringLiteral("بازیابی سفارش قبلی ناموفق بود.");
                return false;
            }
            if (orderId)
                *orderId = previousId;
            if (finalTotal)
                *finalTotal = previousTotal;
            if (errorMessage)
                errorMessage->clear();
            return true;
        }
    }

    QSqlQuery menu(m_db);
    menu.prepare(QStringLiteral(
        "SELECT name, price FROM foods WHERE id = :food AND restaurant_id = :restaurant"));
    QSqlQuery insertItem(m_db);
    insertItem.prepare(QStringLiteral(
        "INSERT INTO order_items (order_id, food_id, food_name, quantity, price_per_item) "
        "VALUES (:order_id, :food_id, :name, :quantity, :price)"));

    double subtotal = 0.0;
    for (auto it = items.constBegin(); it != items.constEnd(); ++it) {
        const int foodId = it.key();
        const int quantity = it.value().quantity;
        if (foodId <= 0 || quantity < 1 || quantity > 99)
            return fail(QStringLiteral("تعداد یا شناسه یکی از غذاها معتبر نیست."));

        menu.bindValue(QStringLiteral(":food"), foodId);
        menu.bindValue(QStringLiteral(":restaurant"), restaurantId);
        if (!menu.exec() || !menu.next())
            return fail(QStringLiteral("یکی از غذاها متعلق به این رستوران نیست یا حذف شده است."));

        const QString name = menu.value(QStringLiteral("name")).toString();
        const double price = menu.value(QStringLiteral("price")).toDouble();
        if (name.trimmed().isEmpty() || !(price > 0.0) || price > 1.0e12)
            return fail(QStringLiteral("قیمت یا نام یکی از غذاها معتبر نیست."));

        subtotal += price * quantity;
        if (!(subtotal > 0.0) || subtotal > 1.0e14)
            return fail(QStringLiteral("مبلغ سفارش خارج از محدوده مجاز است."));
    }
    menu.finish();

    double discount = 0.0;
    int couponId = -1;
    if (!couponCode.isEmpty()) {
        const CouponResult coupon = validateCoupon(couponCode, subtotal);
        if (!coupon.ok)
            return fail(coupon.message);
        discount = coupon.discount;
        couponId = coupon.couponId;
    }
    const double total = subtotal - discount;
    // Old clients cannot recognise a successful zero-total order. Keep their
    // previous rejection; sending max_total opts into the reviewed-price contract.
    const QJsonValue ceiling = orderData.value(QLatin1String("max_total"));
    if (!ceiling.isUndefined()) {
        if (!ceiling.isDouble() || !(ceiling.toDouble() >= 0 && ceiling.toDouble() <= 1.0e14))
            return fail(QStringLiteral("invalid_max_total"));
        if (total > ceiling.toDouble())
            return fail(QStringLiteral("price_changed"));
    }
    if (!(total >= 0.0) || total > 1.0e14 ||
        (total == 0.0 && (couponId <= 0 || ceiling.isUndefined())))
        return fail(QStringLiteral("مبلغ نهایی سفارش معتبر نیست."));

    QSqlQuery insertOrder(m_db);
    insertOrder.prepare(QStringLiteral(
        "INSERT INTO orders (restaurant_id, customer_id, total_price, status, created_at, "
        "discount, coupon_code, payment_method, scheduled_for, client_request_id) "
        "VALUES (:restaurant, :customer, :total, 'pending', datetime('now','localtime'), "
        ":discount, :coupon, :payment, :scheduled, :request_id)"));
    insertOrder.bindValue(QStringLiteral(":restaurant"), restaurantId);
    insertOrder.bindValue(QStringLiteral(":customer"), customerId);
    insertOrder.bindValue(QStringLiteral(":total"), total);
    insertOrder.bindValue(QStringLiteral(":discount"), discount);
    insertOrder.bindValue(QStringLiteral(":coupon"), couponCode.toUpper());
    insertOrder.bindValue(QStringLiteral(":payment"), paymentMethod);
    insertOrder.bindValue(QStringLiteral(":scheduled"),
                          orderData.value(QLatin1String("scheduled_for")).toString());
    insertOrder.bindValue(QStringLiteral(":request_id"), requestId);
    if (!insertOrder.exec())
        return fail(QStringLiteral("ثبت اطلاعات سفارش در پایگاه داده ناموفق بود."));
    const int newOrderId = insertOrder.lastInsertId().toInt();
    insertOrder.finish();
    if (newOrderId <= 0)
        return fail(QStringLiteral("شناسه سفارش ایجاد نشد."));

    for (auto it = items.constBegin(); it != items.constEnd(); ++it) {
        menu.bindValue(QStringLiteral(":food"), it.key());
        menu.bindValue(QStringLiteral(":restaurant"), restaurantId);
        if (!menu.exec() || !menu.next())
            return fail(QStringLiteral("منوی رستوران هنگام ثبت سفارش تغییر کرده است."));
        insertItem.bindValue(QStringLiteral(":order_id"), newOrderId);
        insertItem.bindValue(QStringLiteral(":food_id"), it.key());
        insertItem.bindValue(QStringLiteral(":name"), menu.value(0).toString());
        insertItem.bindValue(QStringLiteral(":quantity"), it.value().quantity);
        insertItem.bindValue(QStringLiteral(":price"), menu.value(1).toDouble());
        if (!insertItem.exec())
            return fail(QStringLiteral("ذخیره اقلام سفارش ناموفق بود."));
    }
    menu.finish();
    insertItem.finish();

    if (paymentMethod == QLatin1String("wallet") && total > 0.0) {
        QSqlQuery debit(m_db);
        debit.prepare(
            QStringLiteral("UPDATE users SET balance = balance - :amount "
                           "WHERE id = :customer AND role = 'customer' AND balance >= :minimum"));
        debit.bindValue(QStringLiteral(":amount"), total);
        debit.bindValue(QStringLiteral(":minimum"), total);
        debit.bindValue(QStringLiteral(":customer"), customerId);
        if (!debit.exec() || debit.numRowsAffected() != 1)
            return fail(QStringLiteral("موجودی کیف پول برای مبلغ نهایی سفارش کافی نیست."));
        debit.finish();

        QSqlQuery walletTx(m_db);
        walletTx.prepare(QStringLiteral(
            "INSERT INTO wallet_transactions (user_id, amount, kind, order_id, created_at) "
            "VALUES (:user, :amount, 'payment', :order, datetime('now','localtime'))"));
        walletTx.bindValue(QStringLiteral(":user"), customerId);
        walletTx.bindValue(QStringLiteral(":amount"), total);
        walletTx.bindValue(QStringLiteral(":order"), newOrderId);
        if (!walletTx.exec())
            return fail(QStringLiteral("ثبت تراکنش کیف پول ناموفق بود."));
        walletTx.finish();
    }

    if (couponId > 0) {
        QSqlQuery consume(m_db);
        consume.prepare(QStringLiteral("UPDATE coupons SET used_count = used_count + 1 "
                                       "WHERE id = :id AND is_active = 1 "
                                       "AND (max_uses = 0 OR used_count < max_uses) "
                                       "AND (expires_at IS NULL OR expires_at = '' "
                                       "OR expires_at >= datetime('now','localtime'))"));
        consume.bindValue(QStringLiteral(":id"), couponId);
        if (!consume.exec() || consume.numRowsAffected() != 1)
            return fail(QStringLiteral("ظرفیت یا اعتبار کد تخفیف در همین لحظه تغییر کرده است."));
        consume.finish();
    }

    if (!m_db.commit()) {
        m_db.rollback();
        if (errorMessage)
            *errorMessage = QStringLiteral("ثبت نهایی سفارش ناموفق بود.");
        return false;
    }
    if (orderId)
        *orderId = newOrderId;
    if (finalTotal)
        *finalTotal = total;
    if (errorMessage)
        errorMessage->clear();
    return true;
}

bool DataBaseHandler::deleteOrder(int orderId)
{
    if (orderId <= 0)
        return false;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("DELETE FROM orders WHERE id = :id"));
    q.bindValue(QStringLiteral(":id"), orderId);
    return q.exec() && q.numRowsAffected() == 1;
}

bool DataBaseHandler::updateOrderStatus(int orderId, const QString &newStatus, double *refunded)
{
    if (refunded)
        *refunded = 0.0;
    if (!OrderStatus::isValid(newStatus)) {
        qWarning() << "updateOrderStatus: unknown status" << newStatus;
        return false;
    }
    if (orderId <= 0 || !m_db.transaction())
        return false;
    const auto fail = [this]() {
        m_db.rollback();
        return false;
    };

    QSqlQuery current(m_db);
    current.prepare(QStringLiteral("SELECT status, customer_id, payment_method, coupon_code "
                                   "FROM orders WHERE id = :id"));
    current.bindValue(QStringLiteral(":id"), orderId);
    // An unknown/deleted order id is a failure, not a silent "success".
    if (!current.exec() || !current.next())
        return fail();
    const QString previousStatus = current.value(0).toString();
    const int customerId = current.value(1).toInt();
    const QString paymentMethod = current.value(2).toString();
    const QString couponCode = current.value(3).toString().trimmed();
    current.finish();

    QSqlQuery update(m_db);
    update.prepare(QStringLiteral("UPDATE orders SET status = :s WHERE id = :id"));
    update.bindValue(QStringLiteral(":s"), newStatus);
    update.bindValue(QStringLiteral(":id"), orderId);
    if (!update.exec() || update.numRowsAffected() != 1)
        return fail();

    double credited = 0.0;
    if (newStatus == OrderStatus::Cancelled && previousStatus != OrderStatus::Cancelled) {
        // ---- wallet refund: whatever this order debited and has not
        // already returned.  Reading the ledger (instead of trusting
        // total_price) refunds exactly what moved and is idempotent.
        if (paymentMethod == QLatin1String("wallet") && customerId > 0) {
            QSqlQuery ledger(m_db);
            ledger.prepare(QStringLiteral(
                "SELECT COALESCE(SUM(CASE WHEN kind = 'payment' THEN amount ELSE 0 END), 0) - "
                "COALESCE(SUM(CASE WHEN kind = 'refund' THEN amount ELSE 0 END), 0) "
                "FROM wallet_transactions WHERE order_id = :o AND user_id = :u"));
            ledger.bindValue(QStringLiteral(":o"), orderId);
            ledger.bindValue(QStringLiteral(":u"), customerId);
            if (!ledger.exec() || !ledger.next())
                return fail();
            const double due = ledger.value(0).toDouble();
            ledger.finish();

            if (due > 0.0) {
                QSqlQuery credit(m_db);
                credit.prepare(
                    QStringLiteral("UPDATE users SET balance = balance + :a WHERE id = :u"));
                credit.bindValue(QStringLiteral(":a"), due);
                credit.bindValue(QStringLiteral(":u"), customerId);
                if (!credit.exec() || credit.numRowsAffected() != 1)
                    return fail();

                QSqlQuery entry(m_db);
                entry.prepare(QStringLiteral(
                    "INSERT INTO wallet_transactions (user_id, amount, kind, note, order_id, "
                    "created_at) VALUES (:u, :a, 'refund', :n, :o, datetime('now','localtime'))"));
                entry.bindValue(QStringLiteral(":u"), customerId);
                entry.bindValue(QStringLiteral(":a"), due);
                entry.bindValue(QStringLiteral(":n"),
                                QStringLiteral("order #%1 cancelled").arg(orderId));
                entry.bindValue(QStringLiteral(":o"), orderId);
                if (!entry.exec())
                    return fail();
                credited = due;
            }
        }

        // ---- coupon: the order never happened, so the use it consumed
        // goes back to the pool (limited-use codes stay fair).
        if (!couponCode.isEmpty()) {
            QSqlQuery release(m_db);
            release.prepare(QStringLiteral("UPDATE coupons SET used_count = used_count - 1 "
                                           "WHERE code = :c AND used_count > 0"));
            release.bindValue(QStringLiteral(":c"), couponCode.toUpper());
            if (!release.exec())
                return fail();
        }
    }

    if (!m_db.commit())
        return fail();
    if (refunded)
        *refunded = credited;
    return true;
}

// ===========================================================================
// Reviews
// ===========================================================================

bool DataBaseHandler::submitReview(int orderId, int restaurantId, int customerId, int rating,
                                   const QString &comment)
{
    if (orderId <= 0 || restaurantId <= 0 || customerId <= 0 || rating < 1 || rating > 5 ||
        comment.size() > 2000 || !m_db.transaction())
        return false;

    // Enforce delivery and ownership in the data layer too, because reviews
    // can be submitted by local clients without going through the TCP server.
    QSqlQuery eligible(m_db);
    eligible.prepare(QStringLiteral(
        "SELECT 1 FROM orders WHERE id = :o AND restaurant_id = :r AND customer_id = :c "
        "AND status = 'delivered' AND COALESCE(review_submitted, 0) = 0"));
    eligible.bindValue(QStringLiteral(":o"), orderId);
    eligible.bindValue(QStringLiteral(":r"), restaurantId);
    eligible.bindValue(QStringLiteral(":c"), customerId);
    if (!eligible.exec() || !eligible.next()) {
        m_db.rollback();
        return false;
    }
    eligible.finish();

    QSqlQuery insert(m_db);
    insert.prepare(QStringLiteral(
        "INSERT INTO reviews (order_id, restaurant_id, customer_id, rating, comment, created_at) "
        "VALUES (:o, :r, :c, :rt, :cm, datetime('now','localtime'))"));
    insert.bindValue(QStringLiteral(":o"), orderId);
    insert.bindValue(QStringLiteral(":r"), restaurantId);
    insert.bindValue(QStringLiteral(":c"), customerId);
    insert.bindValue(QStringLiteral(":rt"), rating);
    insert.bindValue(QStringLiteral(":cm"), comment);
    if (!insert.exec()) {
        qWarning() << "submitReview failed:" << insert.lastError().text();
        m_db.rollback();
        return false;
    }
    insert.finish();

    QSqlQuery flag(m_db);
    flag.prepare(QStringLiteral("UPDATE orders SET review_submitted = 1 WHERE id = :id"));
    flag.bindValue(QStringLiteral(":id"), orderId);
    if (!flag.exec() || flag.numRowsAffected() != 1) {
        m_db.rollback();
        return false;
    }
    flag.finish();

    return m_db.commit();
}

QHash<int, QPair<double, int>> DataBaseHandler::restaurantRatings()
{
    QHash<int, QPair<double, int>> ratings;
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("SELECT restaurant_id, AVG(rating), COUNT(*) FROM reviews "
                               "GROUP BY restaurant_id")))
        return ratings;
    while (q.next())
        ratings.insert(q.value(0).toInt(), qMakePair(q.value(1).toDouble(), q.value(2).toInt()));
    return ratings;
}

QSqlQuery DataBaseHandler::getReviews()
{
    QSqlQuery q(m_db);
    q.exec(QStringLiteral("SELECT r.order_id, r.restaurant_id, r.rating, r.comment, r.created_at, "
                          "u.username AS customer_name, rest.name AS restaurant_name "
                          "FROM reviews r "
                          "JOIN users u ON r.customer_id = u.id "
                          "JOIN users rest ON r.restaurant_id = rest.id "
                          "ORDER BY r.id DESC"));
    return q;
}

// ===========================================================================
// Wallet (schema v3)
// ===========================================================================

double DataBaseHandler::getWalletBalance(int userId)
{
    QSqlQuery &q = statement(QStringLiteral("SELECT balance FROM users WHERE id = :id"));
    q.bindValue(QStringLiteral(":id"), userId);
    const double balance = (q.exec() && q.next()) ? q.value(0).toDouble() : 0.0;
    q.finish(); // a stepped, unreset statement pins a WAL read snapshot
    return balance;
}

bool DataBaseHandler::chargeWallet(int userId, double amount, const QString &note)
{
    if (userId <= 0 || amount <= 0)
        return false;
    if (!m_db.transaction())
        return false;

    QSqlQuery upd(m_db);
    upd.prepare(QStringLiteral("UPDATE users SET balance = balance + :a WHERE id = :id"));
    upd.bindValue(QStringLiteral(":a"), amount);
    upd.bindValue(QStringLiteral(":id"), userId);
    if (!upd.exec() || upd.numRowsAffected() != 1) {
        qWarning() << "chargeWallet update failed:" << upd.lastError().text();
        m_db.rollback();
        return false;
    }
    upd.finish();

    QSqlQuery tx(m_db);
    tx.prepare(
        QStringLiteral("INSERT INTO wallet_transactions (user_id, amount, kind, note, created_at) "
                       "VALUES (:u, :a, 'topup', :n, datetime('now','localtime'))"));
    tx.bindValue(QStringLiteral(":u"), userId);
    tx.bindValue(QStringLiteral(":a"), amount);
    tx.bindValue(QStringLiteral(":n"), note);
    if (!tx.exec()) {
        m_db.rollback();
        return false;
    }
    tx.finish();
    return m_db.commit();
}

bool DataBaseHandler::payFromWallet(int userId, double amount, int orderId)
{
    if (userId <= 0 || amount <= 0)
        return false;
    if (!m_db.transaction())
        return false;

    // The balance guard lives in the WHERE clause, so two concurrent
    // payments can never overdraw the wallet.
    QSqlQuery upd(m_db);
    upd.prepare(QStringLiteral(
        "UPDATE users SET balance = balance - :a WHERE id = :id AND balance >= :a2"));
    upd.bindValue(QStringLiteral(":a"), amount);
    upd.bindValue(QStringLiteral(":a2"), amount);
    upd.bindValue(QStringLiteral(":id"), userId);
    if (!upd.exec() || upd.numRowsAffected() != 1) {
        m_db.rollback(); // insufficient funds (or unknown user)
        return false;
    }
    upd.finish();

    QSqlQuery tx(m_db);
    tx.prepare(QStringLiteral(
        "INSERT INTO wallet_transactions (user_id, amount, kind, order_id, created_at) "
        "VALUES (:u, :a, 'payment', :o, datetime('now','localtime'))"));
    tx.bindValue(QStringLiteral(":u"), userId);
    tx.bindValue(QStringLiteral(":a"), amount);
    tx.bindValue(QStringLiteral(":o"), orderId);
    if (!tx.exec()) {
        m_db.rollback();
        return false;
    }
    tx.finish();
    return m_db.commit();
}

QSqlQuery DataBaseHandler::getWalletTransactions(int userId)
{
    QSqlQuery q(m_db);
    q.setForwardOnly(true);
    q.prepare(
        QStringLiteral("SELECT amount, kind, note, order_id, created_at FROM wallet_transactions "
                       "WHERE user_id = :u ORDER BY id DESC LIMIT 20"));
    q.bindValue(QStringLiteral(":u"), userId);
    q.exec();
    return q;
}

// ===========================================================================
// Coupons (schema v3)
// ===========================================================================

bool DataBaseHandler::createCoupon(const QString &code, const QString &kind, double value,
                                   double minOrder, const QString &expiresAt, int maxUses)
{
    const QString normalized = code.trimmed().toUpper();
    if (normalized.isEmpty() || normalized.size() > 64 || !(value > 0) || !(minOrder >= 0) ||
        maxUses < 0)
        return false;
    if (kind != QLatin1String("percent") && kind != QLatin1String("amount"))
        return false;
    if (kind == QLatin1String("percent") && value > 100.0)
        return false;
    QString expiry;
    if (!normalizeExpiry(expiresAt, &expiry))
        return false;

    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "INSERT INTO coupons (code, kind, value, min_order, max_uses, is_active, expires_at) "
        "VALUES (:c, :k, :v, :m, :x, 1, :e)"));
    q.bindValue(QStringLiteral(":c"), normalized);
    q.bindValue(QStringLiteral(":k"), kind);
    q.bindValue(QStringLiteral(":v"), value);
    q.bindValue(QStringLiteral(":m"), minOrder);
    q.bindValue(QStringLiteral(":x"), maxUses);
    q.bindValue(QStringLiteral(":e"), expiry);
    if (!q.exec()) {
        qWarning() << "createCoupon failed:" << q.lastError().text();
        return false;
    }
    return true;
}

bool DataBaseHandler::setCouponActive(int couponId, bool active)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE coupons SET is_active = :a WHERE id = :id"));
    q.bindValue(QStringLiteral(":a"), active ? 1 : 0);
    q.bindValue(QStringLiteral(":id"), couponId);
    return q.exec() && q.numRowsAffected() > 0;
}

bool DataBaseHandler::consumeCoupon(int couponId)
{
    if (couponId <= 0)
        return false;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("UPDATE coupons SET used_count = used_count + 1 "
                             "WHERE id = :id AND is_active = 1 "
                             "AND (max_uses = 0 OR used_count < max_uses) "
                             "AND (expires_at IS NULL OR expires_at = '' "
                             "OR expires_at >= datetime('now','localtime'))"));
    q.bindValue(QStringLiteral(":id"), couponId);
    return q.exec() && q.numRowsAffected() > 0;
}

int DataBaseHandler::findCouponId(const QString &code)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT id FROM coupons WHERE code = :c"));
    q.bindValue(QStringLiteral(":c"), code.trimmed().toUpper());
    return (q.exec() && q.next()) ? q.value(0).toInt() : -1;
}

QSqlQuery DataBaseHandler::getAllCoupons()
{
    QSqlQuery q(m_db);
    q.exec(QStringLiteral("SELECT * FROM coupons ORDER BY id DESC"));
    return q;
}

CouponResult DataBaseHandler::validateCoupon(const QString &code, double orderTotal)
{
    CouponResult result;
    const QString normalized = code.trimmed().toUpper();
    if (normalized.isEmpty()) {
        result.message = QStringLiteral("کد تخفیف را وارد کنید.");
        return result;
    }

    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT * FROM coupons WHERE code = :c"));
    q.bindValue(QStringLiteral(":c"), normalized);
    if (!q.exec() || !q.next()) {
        result.message = QStringLiteral("کد تخفیف یافت نشد.");
        return result;
    }

    result.couponId = q.value(QStringLiteral("id")).toInt();
    const QString kind = q.value(QStringLiteral("kind")).toString();
    const double value = q.value(QStringLiteral("value")).toDouble();
    const double minOrder = q.value(QStringLiteral("min_order")).toDouble();
    const int maxUses = q.value(QStringLiteral("max_uses")).toInt();
    const int usedCount = q.value(QStringLiteral("used_count")).toInt();
    const bool active = q.value(QStringLiteral("is_active")).toInt() == 1;
    const QString expiresAt = q.value(QStringLiteral("expires_at")).toString();

    if (!active) {
        result.message = QStringLiteral("این کد تخفیف غیرفعال است.");
        return result;
    }
    if (!expiresAt.isEmpty() &&
        expiresAt < QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss"))) {
        result.message = QStringLiteral("این کد تخفیف منقضی شده است.");
        return result;
    }
    if (maxUses > 0 && usedCount >= maxUses) {
        result.message = QStringLiteral("ظرفیت استفاده از این کد تکمیل شده است.");
        return result;
    }
    if (orderTotal < minOrder) {
        // 'f', 0: QString::arg(double) printed large amounts as "1e+06".
        result.message = QStringLiteral("حداقل مبلغ سفارش برای این کد %1 تومان است.")
                             .arg(QString::number(minOrder, 'f', 0));
        return result;
    }

    result.ok = true;
    result.discount = (kind == QLatin1String("percent")) ? orderTotal * value / 100.0 : value;
    result.discount = qMin(result.discount, orderTotal);
    result.message = QStringLiteral("کد تخفیف اعمال شد");
    return result;
}

// ===========================================================================
// Weekly meal plan (schema v5)
// ===========================================================================

bool DataBaseHandler::replaceMealPlan(int restaurantId, const QHash<int, QList<int>> &plan)
{
    if (restaurantId <= 0)
        return false;

    // Drop the ids nobody serves any more before comparing anything.
    for (auto it = plan.begin(); it != plan.end(); ++it) {
        if (it.key() < 0 || it.key() > 6)
            return false;
        QList<int> foods = it.value();
        std::sort(foods.begin(), foods.end());
        if (std::adjacent_find(foods.begin(), foods.end()) != foods.end())
            return false; // the same dish twice on one day
    }

    if (!validateRestaurant(restaurantId) || !m_db.transaction())
        return false;

    // A meal plan may only reference dishes belonging to this restaurant.
    // Validate before deleting the currently published plan.
    QSqlQuery belongsToRestaurant(m_db);
    belongsToRestaurant.prepare(
        QStringLiteral("SELECT 1 FROM foods WHERE id = :food AND restaurant_id = :restaurant"));
    for (auto it = plan.constBegin(); it != plan.constEnd(); ++it) {
        for (const int foodId : it.value()) {
            if (foodId <= 0) {
                m_db.rollback();
                return false;
            }
            belongsToRestaurant.bindValue(QStringLiteral(":food"), foodId);
            belongsToRestaurant.bindValue(QStringLiteral(":restaurant"), restaurantId);
            if (!belongsToRestaurant.exec() || !belongsToRestaurant.next()) {
                m_db.rollback();
                return false;
            }
            belongsToRestaurant.finish();
        }
    }

    QSqlQuery clear(m_db);
    clear.prepare(QStringLiteral("DELETE FROM meal_plans WHERE restaurant_id = :r"));
    clear.bindValue(QStringLiteral(":r"), restaurantId);
    if (!clear.exec()) {
        qWarning() << "replaceMealPlan clear failed:" << clear.lastError().text();
        m_db.rollback();
        return false;
    }
    clear.finish();

    QSqlQuery insert(m_db);
    insert.prepare(QStringLiteral("INSERT INTO meal_plans (restaurant_id, food_id, weekday) "
                                  "VALUES (:r, :f, :d)"));
    for (auto it = plan.constBegin(); it != plan.constEnd(); ++it) {
        for (const int foodId : it.value()) {
            insert.bindValue(QStringLiteral(":r"), restaurantId);
            insert.bindValue(QStringLiteral(":f"), foodId);
            insert.bindValue(QStringLiteral(":d"), it.key());
            if (!insert.exec()) {
                qWarning() << "replaceMealPlan insert failed:" << insert.lastError().text();
                m_db.rollback();
                return false;
            }
        }
    }
    insert.finish();

    if (!m_db.commit()) {
        m_db.rollback();
        return false;
    }
    return true;
}

QSqlQuery DataBaseHandler::getMealPlan(int restaurantId)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT mp.weekday, mp.food_id, f.name, f.price "
                             "FROM meal_plans mp JOIN foods f ON f.id = mp.food_id "
                             "WHERE mp.restaurant_id = :r "
                             "ORDER BY mp.weekday, f.name COLLATE NOCASE"));
    q.bindValue(QStringLiteral(":r"), restaurantId);
    q.exec();
    return q;
}

bool DataBaseHandler::hasMealPlan(int restaurantId)
{
    QSqlQuery &q =
        statement(QStringLiteral("SELECT 1 FROM meal_plans WHERE restaurant_id = :r LIMIT 1"));
    q.bindValue(QStringLiteral(":r"), restaurantId);
    const bool published = q.exec() && q.next();
    q.finish();
    return published;
}

QSet<int> DataBaseHandler::planFoodIds(int restaurantId, int weekday)
{
    QSet<int> ids;
    if (weekday < 0 || weekday > 6)
        return ids;
    QSqlQuery &q = statement(
        QStringLiteral("SELECT food_id FROM meal_plans WHERE restaurant_id = :r AND weekday = :d"));
    q.bindValue(QStringLiteral(":r"), restaurantId);
    q.bindValue(QStringLiteral(":d"), weekday);
    if (q.exec()) {
        while (q.next())
            ids.insert(q.value(0).toInt());
    }
    return ids;
}

// ===========================================================================
// Favorites (schema v3)
// ===========================================================================

bool DataBaseHandler::isFavorite(int userId, int restaurantId)
{
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("SELECT 1 FROM favorites WHERE user_id = :u AND restaurant_id = :r"));
    q.bindValue(QStringLiteral(":u"), userId);
    q.bindValue(QStringLiteral(":r"), restaurantId);
    return q.exec() && q.next();
}

bool DataBaseHandler::setFavorite(int userId, int restaurantId, bool favorite)
{
    QSqlQuery q(m_db);
    if (favorite) {
        q.prepare(
            QStringLiteral("INSERT OR IGNORE INTO favorites (user_id, restaurant_id, created_at) "
                           "VALUES (:u, :r, datetime('now','localtime'))"));
        q.bindValue(QStringLiteral(":u"), userId);
        q.bindValue(QStringLiteral(":r"), restaurantId);
        return q.exec();
    }
    q.prepare(QStringLiteral("DELETE FROM favorites WHERE user_id = :u AND restaurant_id = :r"));
    q.bindValue(QStringLiteral(":u"), userId);
    q.bindValue(QStringLiteral(":r"), restaurantId);
    return q.exec();
}

QVector<int> DataBaseHandler::getFavoriteRestaurantIds(int userId)
{
    QVector<int> ids;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "SELECT restaurant_id FROM favorites WHERE user_id = :u ORDER BY created_at DESC"));
    q.bindValue(QStringLiteral(":u"), userId);
    if (q.exec()) {
        while (q.next())
            ids.append(q.value(0).toInt());
    }
    return ids;
}
