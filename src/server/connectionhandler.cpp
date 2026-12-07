#include "connectionhandler.h"
#include "databasehandler.h"
#include "auditlog.h"
#include "logger.h"
#include "loginthrottle.h"
#include "mealplan.h"
#include "orderstatus.h"
#include "passwordpolicy.h"
#include "reservation.h"
#include "server.h"
#include "version.h"

#include <QDebug>
#include <QDateTime>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QSqlRecord>

ConnectionHandler::ConnectionHandler(QTcpSocket *socket, DataBaseHandler *dbHandler,
                                     SessionManager *sessions, ServerStats *stats,
                                     LoginThrottle *loginThrottle, QObject *parent)
    : QObject(parent), m_dbHandler(dbHandler), m_sessions(sessions), m_stats(stats),
      m_loginThrottle(loginThrottle)
{
    m_socket = socket;
    m_socket->setParent(this);

    connect(m_socket, &QTcpSocket::readyRead, this, &ConnectionHandler::onReadyRead);
    connect(m_socket, &QTcpSocket::disconnected, this, &ConnectionHandler::onDisconnected);

    LOG_DEBUG("conn", QString("new connection from %1").arg(m_socket->peerAddress().toString()));
}

ConnectionHandler::~ConnectionHandler()
{
    LOG_DEBUG("conn", "handler destroyed");
}

void ConnectionHandler::sendJson(const QJsonObject &obj)
{
    if (!m_socket || m_socket->state() != QAbstractSocket::ConnectedState)
        return;
    const QByteArray payload = QJsonDocument(obj).toJson(QJsonDocument::Compact) + '\n';
    m_socket->write(payload);
    m_socket->flush();
}

void ConnectionHandler::closeConnection()
{
    if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState)
        m_socket->disconnectFromHost(); // flushes the goodbye first
}

void ConnectionHandler::endSession(const QJsonObject &notice)
{
    sendJson(notice);
    m_loggedUserId = -1;
    closeConnection();
}

void ConnectionHandler::onReadyRead()
{
    // Guard 1: a single message that never terminates is dropped before it
    // can grow the buffer without bound.
    if (m_socket->bytesAvailable() > MaxMessageBytes && !m_socket->canReadLine()) {
        rejectAbuse("Message too large");
        return;
    }

    while (m_socket->canReadLine()) {
        const QByteArray line = m_socket->readLine().trimmed();
        if (line.isEmpty())
            continue;

        // Guard 2: oversize line (even after a terminating newline arrived).
        if (line.size() > MaxMessageBytes) {
            rejectAbuse("Message too large");
            return;
        }

        // Guard 3: per-connection request budget (token bucket).  Flooding
        // connections get one explanatory reply and are disconnected.
        if (!m_limiter.allow(QDateTime::currentMSecsSinceEpoch())) {
            rejectAbuse("Too many requests");
            return;
        }

        const QJsonDocument doc = QJsonDocument::fromJson(line);
        if (!doc.isObject()) {
            qDebug() << "Invalid JSON from client.";
            continue;
        }
        processCommand(doc.object());
    }
}

void ConnectionHandler::rejectAbuse(const char *message)
{
    LOG_WARNING("guard",
                QString("rejecting client %1: %2")
                    .arg(m_socket->peerAddress().toString(), QString::fromLatin1(message)));
    if (m_stats)
        m_stats->requestsRejected.fetch_add(1, std::memory_order_relaxed);
    QJsonObject err;
    err[QLatin1String("type")] = QLatin1String("rate_limit_error");
    err[QLatin1String("message")] = QString::fromLatin1(message);
    sendJson(err);
    m_socket->disconnectFromHost();
}

void ConnectionHandler::onDisconnected()
{
    emit disconnected(this);
    m_socket->deleteLater();
}

// =======================================================================
// Authentication helpers (v2.2).
// =======================================================================
bool ConnectionHandler::authenticate(const QJsonObject &request, QJsonObject &response,
                                     SessionManager::Session &session)
{
    const QString token = request.value(QLatin1String("token")).toString();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (token.isEmpty() || !m_sessions || !m_sessions->resolve(token, &session, now)) {
        response[QLatin1String("success")] = false;
        response[QLatin1String("error")] = QLatin1String("unauthorized");
        response[QLatin1String("message")] =
            QStringLiteral("Authentication required: send the session token "
                           "returned by a successful login.");
        if (m_stats)
            m_stats->authFailures.fetch_add(1, std::memory_order_relaxed);
        sendJson(response);
        return false;
    }

    // v2.18: a valid token is not enough - the account behind it must
    // still be allowed to act.  Before this, blocking, deleting or
    // disapproving an account left every token it already held working
    // for the rest of its sliding lifetime, i.e. indefinitely while the
    // client kept talking.  One primary-key lookup per request also
    // covers changes written out-of-band by another process sharing the
    // database file.
    if (!m_dbHandler->isAccountActive(session.userId)) {
        m_sessions->revokeUser(session.userId);
        if (m_loggedUserId == session.userId)
            m_loggedUserId = -1; // stop routing order pushes to it
        response[QLatin1String("success")] = false;
        response[QLatin1String("error")] = QLatin1String("account_inactive");
        response[QLatin1String("message")] =
            QStringLiteral("This account has been blocked, removed or is awaiting approval.");
        if (m_stats)
            m_stats->authFailures.fetch_add(1, std::memory_order_relaxed);
        AUDIT(QStringLiteral("session_rejected_inactive"), session.username,
              QJsonObject({{QStringLiteral("ip"), peerAddress()}}));
        sendJson(response);
        return false;
    }
    return true;
}

void ConnectionHandler::forbid(QJsonObject &response, const char *message)
{
    response[QLatin1String("success")] = false;
    response[QLatin1String("error")] = QLatin1String("forbidden");
    response[QLatin1String("message")] = QString::fromLatin1(message);
    if (m_stats)
        m_stats->authFailures.fetch_add(1, std::memory_order_relaxed);
    sendJson(response);
}

bool ConnectionHandler::orderBelongsToRestaurant(int orderId, int restaurantId)
{
    QSqlQuery details = m_dbHandler->getOrderDetails(orderId);
    return details.next() && details.value(QStringLiteral("restaurant_id")).toInt() == restaurantId;
}

// =======================================================================
// Command dispatch.  Every request has a "command" field; every answer
// echoes "type": "response" + "command" + result fields, so clients can
// correlate replies.  See docs/PROTOCOL.md for the full reference.
//
// Auth model (v2.2): `login` is the only unauthenticated command.  It
// mints a session token; everything else must present it.  Admin-only
// management commands, restaurant ownership and per-user wallet access
// are enforced here - a client-sent user_id is never trusted on its own.
// =======================================================================

//! v2.7 version-handshake helper.  True when the reported client major
//! version is older than the server's - the only crossing that has ever
//! meant "protocol changed under you" in this project (v2.2 auth, v2.5
//! audit).  Minor-version drift is tolerated on both sides.
static bool isOutdatedClient(const QString &clientVersion)
{
    const QStringList parts = clientVersion.split(QLatin1Char('.'));
    bool ok = false;
    const int clientMajor = parts.value(0).toInt(&ok);
    if (!ok || clientMajor < 0)
        return false; // garbage in the field - assume capable, don't nag
    bool serverOk = false;
    const int serverMajor =
        QString::fromLatin1(IUT_FOOD_VERSION).section(QLatin1Char('.'), 0, 0).toInt(&serverOk);
    return serverOk && clientMajor < serverMajor;
}

//! v2.18: chat lines are relayed verbatim to the other party; bound them
//! like any other user-supplied text (the 64 KiB frame cap was the only
//! limit, and blank lines were relayed too).
static constexpr int MaxChatMessageLength = 1000;
//! v2.18: the login name a profile edit may set.  It was stored as sent -
//! empty, padded with spaces or kilobytes long.
static constexpr int MinUsernameLength = 3;
static constexpr int MaxUsernameLength = 32;

static bool isAcceptableUsername(const QString &name)
{
    if (name.size() < MinUsernameLength || name.size() > MaxUsernameLength ||
        name != name.trimmed())
        return false;
    for (const QChar ch : name) {
        if (ch.isSpace() || ch.category() == QChar::Other_Control ||
            ch.category() == QChar::Other_Format)
            return false; // no blanks, control or invisible formatting characters
    }
    return true;
}

void ConnectionHandler::processCommand(const QJsonObject &request)
{
    QElapsedTimer requestTimer;
    requestTimer.start();
    dispatchCommand(request);
    LOG_DEBUG("req", QStringLiteral("%1 %2 %3ms")
                         .arg(m_socket ? m_socket->peerAddress().toString() : QStringLiteral("?"),
                              request.value(QLatin1String("command")).toString().left(48))
                         .arg(requestTimer.elapsed()));
}

void ConnectionHandler::dispatchCommand(const QJsonObject &request)
{
    if (!request.contains(QLatin1String("command"))) {
        LOG_WARNING("req", "message without a command field");
        return;
    }

    if (m_stats)
        m_stats->requestsServed.fetch_add(1, std::memory_order_relaxed);

    const QString command = request.value(QLatin1String("command")).toString();
    QJsonObject response;
    response[QLatin1String("type")] = QLatin1String("response");
    response[QLatin1String("command")] = command;

    // ---------------------- liveness probe (v2.7) ----------------------
    // The only other unauthenticated command: a zero-argument ping so
    // `--healthcheck`, load balancers and orchestrators can verify the
    // listener without credentials.  Carries the release version so a
    // plain probe doubles as a compatibility check.
    if (command == QLatin1String("ping")) {
        response[QLatin1String("type")] = QLatin1String("pong");
        response[QLatin1String("server_version")] = QString::fromLatin1(IUT_FOOD_VERSION);
        response[QLatin1String("server_time")] = qlonglong(QDateTime::currentMSecsSinceEpoch());
        sendJson(response);
        return;
    }

    // ------------------------------ login ------------------------------
    if (command == QLatin1String("login")) {
        const QString username = request.value(QLatin1String("username")).toString();
        const QString password = request.value(QLatin1String("password")).toString();

        // v2.10: an account that just collected five consecutive failed
        // logins answers with "account_locked" instead of another guess
        // window.  The throttle is shared by every connection, so the
        // attacker cannot reset the count by reconnecting.
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        if (m_loginThrottle) {
            const LoginThrottle::Verdict verdict = m_loginThrottle->verdict(username, nowMs);
            if (verdict.blocked) {
                response[QLatin1String("success")] = false;
                response[QLatin1String("error")] = QLatin1String("account_locked");
                response[QLatin1String("retry_after_seconds")] =
                    int((verdict.retryAfterMs + 999) / 1000);
                AUDIT(QStringLiteral("login_throttled"),
                      username.isEmpty() ? QStringLiteral("?") : username,
                      QJsonObject({{QStringLiteral("ip"), peerAddress()}}));
                sendJson(response);
                return;
            }
        }

        QString role;
        int userId = -1;
        const bool success = m_dbHandler->loginUser(username, password, role, userId);
        if (m_loginThrottle)
            m_loginThrottle->recordResult(username, success, nowMs);
        response[QLatin1String("success")] = success;
        response[QLatin1String("role")] = role;
        response[QLatin1String("user_id")] = userId;
        // v2.7: version handshake.  Every login reply names the release,
        // and an optional client_version gets a compatibility verdict so
        // an outdated client can warn its user instead of failing in
        // confusing ways later.  Purely additive: older clients simply
        // ignore the new fields.
        response[QLatin1String("server_version")] = QString::fromLatin1(IUT_FOOD_VERSION);
        const QString clientVersion = request.value(QLatin1String("client_version")).toString();
        if (!clientVersion.isEmpty() && isOutdatedClient(clientVersion))
            response[QLatin1String("warning")] = QLatin1String("outdated_client");
        if (success && m_sessions) {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            const QString token = m_sessions->openSession(username, role, userId, now);
            response[QLatin1String("session_token")] = token;
            response[QLatin1String("checkout_price_guard")] = true;
            response[QLatin1String("expires_in")] = int(m_sessions->lifetimeMs() / 1000);
        }
        // v2.13: remember who this connection belongs to - the Server
        // routes per-order notifications by it, so a chat message or an
        // order event reaches exactly the parties that may see it.
        if (success)
            m_loggedUserId = userId;
        // v2.5: both login outcomes hit the audit trail - the failed
        // ones are the interesting half for a security reviewer.
        AUDIT(success ? QStringLiteral("login_ok") : QStringLiteral("login_failed"),
              username.isEmpty() ? QStringLiteral("?") : username,
              QJsonObject({{QStringLiteral("ip"), peerAddress()}}));
        sendJson(response);
        return;
    }

    // Everything below this line is authenticated territory.
    SessionManager::Session session;
    if (!authenticate(request, response, session))
        return; // response already sent

    // ------------------------------ logout -----------------------------
    if (command == QLatin1String("logout")) {
        response[QLatin1String("success")] =
            m_sessions->revoke(request.value(QLatin1String("token")).toString());
        m_loggedUserId = -1; // the connection is anonymous again
        AUDIT(QStringLiteral("logout"), session.username,
              QJsonObject({{QStringLiteral("ip"), peerAddress()}}));
        sendJson(response);
        return;
    }

    // ----------------------- admin-only commands ------------------------
    const bool isAdmin = session.role == QLatin1String("admin");

    if (command == QLatin1String("get_server_stats")) {
        if (!isAdmin) {
            forbid(response, "Admin role required.");
            return;
        }
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        response[QLatin1String("uptime_seconds")] = int((now - m_stats->startedAtMs) / 1000);
        response[QLatin1String("active_sessions")] = m_sessions->activeCount(now);
        response[QLatin1String("sessions_opened_total")] = qlonglong(m_sessions->totalOpened());
        response[QLatin1String("connections_accepted")] =
            qlonglong(m_stats->connectionsAccepted.load());
        response[QLatin1String("tls_connections")] = qlonglong(m_stats->tlsConnections.load());
        response[QLatin1String("requests_served")] = qlonglong(m_stats->requestsServed.load());
        response[QLatin1String("requests_rejected")] = qlonglong(m_stats->requestsRejected.load());
        response[QLatin1String("auth_failures")] = qlonglong(m_stats->authFailures.load());
        response[QLatin1String("success")] = true;
        sendJson(response);
    } else if (command == QLatin1String("get_users")) {
        if (!isAdmin) {
            forbid(response, "Admin role required.");
            return;
        }
        QJsonArray arr;
        QSqlQuery q = m_dbHandler->readAllUsers();
        while (q.next()) {
            QJsonObject u;
            u[QLatin1String("id")] = q.value(QStringLiteral("id")).toInt();
            u[QLatin1String("username")] = q.value(QStringLiteral("username")).toString();
            u[QLatin1String("role")] = q.value(QStringLiteral("role")).toString();
            u[QLatin1String("is_active")] = q.value(QStringLiteral("is_active")).toBool();
            u[QLatin1String("is_approved")] = q.value(QStringLiteral("is_approved")).toBool();
            arr.append(u);
        }
        response[QLatin1String("data")] = arr;
        sendJson(response);
    } else if (command == QLatin1String("block_user") || command == QLatin1String("unblock_user") ||
               command == QLatin1String("delete_user") ||
               command == QLatin1String("approve_restaurant") ||
               command == QLatin1String("disapprove_restaurant")) {
        if (!isAdmin) {
            forbid(response, "Admin role required.");
            return;
        }
        const int userId = request.value(QLatin1String("user_id")).toInt();
        // v2.18: the three commands that take an account out of service.
        // An admin turning one of them on themselves would lock the only
        // console that can undo it, so self-targeting is refused.
        const bool disablesAccount = command == QLatin1String("block_user") ||
                                     command == QLatin1String("delete_user") ||
                                     command == QLatin1String("disapprove_restaurant");
        if (disablesAccount && userId == session.userId) {
            forbid(response, "Admins cannot block, delete or disapprove their own account.");
            return;
        }
        bool ok = false;
        if (command == QLatin1String("block_user"))
            ok = m_dbHandler->blockUser(userId);
        else if (command == QLatin1String("unblock_user"))
            ok = m_dbHandler->unblockUser(userId);
        else if (command == QLatin1String("delete_user"))
            ok = m_dbHandler->deleteUser(userId);
        else if (command == QLatin1String("approve_restaurant"))
            ok = m_dbHandler->approveRestaurant(userId);
        else
            ok = m_dbHandler->disapproveRestaurant(userId);
        response[QLatin1String("success")] = ok;
        // v2.5: moderation decisions are exactly what an audit trail
        // exists for - record who changed which account.
        if (ok)
            AUDIT(QStringLiteral("moderation"), session.username,
                  QJsonObject({{QStringLiteral("action"), command},
                               {QStringLiteral("target_id"), userId},
                               {QStringLiteral("ip"), peerAddress()}}));
        sendJson(response);
        // v2.18: the moderated account loses its sessions right away and
        // its open connections are told why before they are closed.
        if (ok && disablesAccount) {
            m_sessions->revokeUser(userId);
            emit accountDisabled(userId, command);
        }
    } else if (command == QLatin1String("get_audit_log")) {
        // v2.16: the audit trail is written for exactly one reader - the
        // admin.  Instead of forcing `docker compose exec` or SSH around,
        // the panel pulls the newest records over the same authenticated
        // channel as every other admin command.  Optional "limit" caps
        // the reply (default 200, hard cap 1000).
        if (!isAdmin) {
            forbid(response, "Admin role required.");
            return;
        }
        int limit = request.value(QLatin1String("limit")).toInt(200);
        limit = qBound(1, limit, 1000);
        response[QLatin1String("data")] = AuditLog::instance().recentEvents(limit);
        response[QLatin1String("success")] = true;
        sendJson(response);
    } else if (command == QLatin1String("get_orders")) {
        if (!isAdmin) {
            forbid(response, "Admin role required.");
            return;
        }
        QJsonArray arr;
        QSqlQuery q;
        if (request.contains(QLatin1String("restaurant_id"))) {
            // The restaurant_id filter was silently ignored before.
            q = m_dbHandler->getOrdersForRestaurant(
                request.value(QLatin1String("restaurant_id")).toInt());
        } else {
            q = m_dbHandler->readAllOrders();
        }
        while (q.next()) {
            QJsonObject o;
            o[QLatin1String("id")] = q.value(QStringLiteral("id")).toInt();
            if (q.record().indexOf(QStringLiteral("customer_id")) >= 0)
                o[QLatin1String("customer_id")] = q.value(QStringLiteral("customer_id")).toInt();
            o[QLatin1String("restaurant_id")] = q.value(QStringLiteral("restaurant_id")).toInt();
            o[QLatin1String("status")] = q.value(QStringLiteral("status")).toString();
            o[QLatin1String("total_price")] = q.value(QStringLiteral("total_price")).toDouble();
            o[QLatin1String("created_at")] = q.value(QStringLiteral("created_at")).toString();
            if (q.record().indexOf(QStringLiteral("scheduled_for")) >= 0) {
                const QString scheduledFor = q.value(QStringLiteral("scheduled_for")).toString();
                if (!scheduledFor.isEmpty())
                    o[QLatin1String("scheduled_for")] = scheduledFor;
            }
            arr.append(o);
        }
        response[QLatin1String("data")] = arr;
        sendJson(response);
    } else if (command == QLatin1String("get_reviews")) {
        if (!isAdmin) {
            forbid(response, "Admin role required.");
            return;
        }
        QJsonArray arr;
        QSqlQuery q = m_dbHandler->getReviews();
        while (q.next()) {
            QJsonObject r;
            r[QLatin1String("order_id")] = q.value(QStringLiteral("order_id")).toInt();
            r[QLatin1String("restaurant_id")] = q.value(QStringLiteral("restaurant_id")).toInt();
            r[QLatin1String("restaurant_name")] =
                q.value(QStringLiteral("restaurant_name")).toString();
            r[QLatin1String("customer_name")] = q.value(QStringLiteral("customer_name")).toString();
            r[QLatin1String("rating")] = q.value(QStringLiteral("rating")).toInt();
            r[QLatin1String("comment")] = q.value(QStringLiteral("comment")).toString();
            r[QLatin1String("created_at")] = q.value(QStringLiteral("created_at")).toString();
            arr.append(r);
        }
        response[QLatin1String("data")] = arr;
        sendJson(response);
    }

    // ----------------------------- coupons ------------------------------
    else if (command == QLatin1String("get_coupons") || command == QLatin1String("create_coupon") ||
             command == QLatin1String("toggle_coupon")) {
        if (!isAdmin) {
            forbid(response, "Admin role required.");
            return;
        }
        if (command == QLatin1String("get_coupons")) {
            QJsonArray arr;
            QSqlQuery q = m_dbHandler->getAllCoupons();
            while (q.next()) {
                QJsonObject c;
                c[QLatin1String("id")] = q.value(QStringLiteral("id")).toInt();
                c[QLatin1String("code")] = q.value(QStringLiteral("code")).toString();
                c[QLatin1String("kind")] = q.value(QStringLiteral("kind")).toString();
                c[QLatin1String("value")] = q.value(QStringLiteral("value")).toDouble();
                c[QLatin1String("min_order")] = q.value(QStringLiteral("min_order")).toDouble();
                c[QLatin1String("max_uses")] = q.value(QStringLiteral("max_uses")).toInt();
                c[QLatin1String("used_count")] = q.value(QStringLiteral("used_count")).toInt();
                c[QLatin1String("is_active")] = q.value(QStringLiteral("is_active")).toInt() == 1;
                c[QLatin1String("expires_at")] = q.value(QStringLiteral("expires_at")).toString();
                arr.append(c);
            }
            response[QLatin1String("data")] = arr;
        } else if (command == QLatin1String("create_coupon")) {
            response[QLatin1String("success")] =
                m_dbHandler->createCoupon(request.value(QLatin1String("code")).toString(),
                                          request.value(QLatin1String("kind")).toString(),
                                          request.value(QLatin1String("value")).toDouble(),
                                          request.value(QLatin1String("min_order")).toDouble(),
                                          request.value(QLatin1String("expires_at")).toString(),
                                          request.value(QLatin1String("max_uses")).toInt());
            if (response.value(QLatin1String("success")).toBool())
                AUDIT(QStringLiteral("coupon_created"), session.username,
                      QJsonObject({{QStringLiteral("code"),
                                    request.value(QLatin1String("code")).toString()},
                                   {QStringLiteral("ip"), peerAddress()}}));
        } else {
            const int couponId = request.value(QLatin1String("coupon_id")).toInt();
            const bool active = request.value(QLatin1String("active")).toBool();
            response[QLatin1String("success")] = m_dbHandler->setCouponActive(couponId, active);
            if (response.value(QLatin1String("success")).toBool())
                AUDIT(QStringLiteral("coupon_toggled"), session.username,
                      QJsonObject({{QStringLiteral("coupon_id"), couponId},
                                   {QStringLiteral("active"), active},
                                   {QStringLiteral("ip"), peerAddress()}}));
        }
        sendJson(response);
    }

    // Read-only coupon check (checkout dialog) - any authenticated session.
    else if (command == QLatin1String("validate_coupon")) {
        if (request.contains(QLatin1String("preview_id")))
            response[QLatin1String("preview_id")] =
                request.value(QLatin1String("preview_id")).toString().left(64);
        const CouponResult r =
            m_dbHandler->validateCoupon(request.value(QLatin1String("code")).toString(),
                                        request.value(QLatin1String("total")).toDouble());
        response[QLatin1String("ok")] = r.ok;
        response[QLatin1String("discount")] = r.discount;
        response[QLatin1String("coupon_id")] = r.couponId;
        response[QLatin1String("message")] = r.message;
        sendJson(response);
    }

    // ------------------------ restaurant commands -----------------------
    else if (command == QLatin1String("add_menu_item")) {
        const int restaurantId = request.value(QLatin1String("restaurant_id")).toInt();
        if (session.role != QLatin1String("restaurant") || restaurantId != session.userId) {
            forbid(response, "You can only manage your own restaurant's menu.");
            return;
        }
        response[QLatin1String("success")] =
            m_dbHandler->addFoodItem(restaurantId, request.value(QLatin1String("name")).toString(),
                                     request.value(QLatin1String("price")).toDouble(),
                                     request.value(QLatin1String("description")).toString());
        sendJson(response);
    } else if (command == QLatin1String("update_menu_item") ||
               command == QLatin1String("delete_menu_item")) {
        if (session.role != QLatin1String("restaurant")) {
            forbid(response, "Restaurant role required.");
            return;
        }
        const int foodId = request.value(QLatin1String("id")).toInt();
        bool owned = false;
        const QVector<FoodItem> menu = m_dbHandler->getMenuForRestaurant(session.userId);
        for (const FoodItem &item : menu)
            if (item.id == foodId) {
                owned = true;
                break;
            }
        if (!owned) {
            forbid(response, "This menu item does not belong to your restaurant.");
            return;
        }
        if (command == QLatin1String("update_menu_item"))
            response[QLatin1String("success")] =
                m_dbHandler->updateFoodItem(foodId, request.value(QLatin1String("name")).toString(),
                                            request.value(QLatin1String("price")).toDouble(),
                                            request.value(QLatin1String("description")).toString());
        else
            response[QLatin1String("success")] = m_dbHandler->deleteFoodItem(foodId);
        sendJson(response);
    } else if (command == QLatin1String("get_orders_for_restaurant")) {
        if (session.role != QLatin1String("restaurant")) {
            forbid(response, "Restaurant role required.");
            return;
        }
        const int restaurantId = session.userId;
        QJsonArray data;
        QSqlQuery query = m_dbHandler->getOrdersForRestaurant(restaurantId);
        while (query.next()) {
            QJsonObject order;
            order[QLatin1String("id")] = query.value(QStringLiteral("id")).toInt();
            order[QLatin1String("customer_username")] =
                query.value(QStringLiteral("username")).toString();
            order[QLatin1String("status")] = query.value(QStringLiteral("status")).toString();
            order[QLatin1String("total_price")] =
                query.value(QStringLiteral("total_price")).toDouble();
            order[QLatin1String("created_at")] =
                query.value(QStringLiteral("created_at")).toString();
            const QString scheduledFor = query.value(QStringLiteral("scheduled_for")).toString();
            if (!scheduledFor.isEmpty())
                order[QLatin1String("scheduled_for")] = scheduledFor;
            data.append(order);
        }
        response[QLatin1String("success")] = true;
        response[QLatin1String("data")] = data;
        sendJson(response);
    } else if (command == QLatin1String("update_order_status")) {
        const int orderId = request.value(QLatin1String("order_id")).toInt();
        const QString newStatus = request.value(QLatin1String("new_status")).toString();
        QSqlQuery details = m_dbHandler->getOrderDetails(orderId);
        if (!details.next()) {
            response[QLatin1String("success")] = false;
            response[QLatin1String("error")] = QLatin1String("order_not_found");
            sendJson(response);
            return;
        }

        const int ownerId = session.role == QLatin1String("restaurant")
                                ? details.value(QStringLiteral("restaurant_id")).toInt()
                                : details.value(QStringLiteral("customer_id")).toInt();
        if (!isAdmin && ownerId != session.userId) {
            forbid(response, "This order does not belong to your session.");
            return;
        }

        const QString currentStatus = details.value(QStringLiteral("status")).toString();
        details.finish();
        if (!OrderStatus::isAllowedTransition(session.role, currentStatus, newStatus)) {
            response[QLatin1String("success")] = false;
            response[QLatin1String("error")] = QLatin1String("invalid_status_transition");
            sendJson(response);
            return;
        }

        // Local-first clients may already have written the same status to
        // their shared DB. Treat that exact state as an idempotent mirror.
        // v2.18: a cancellation settles the order inside the same
        // transaction (wallet refund + coupon release); the reply and the
        // push name the refunded amount so both parties see where the
        // money went.
        double refunded = 0.0;
        const bool ok = (currentStatus == newStatus) ||
                        m_dbHandler->updateOrderStatus(orderId, newStatus, &refunded);
        response[QLatin1String("success")] = ok;
        if (refunded > 0.0)
            response[QLatin1String("refunded")] = refunded;
        sendJson(response);
        if (ok && currentStatus != newStatus && newStatus == OrderStatus::Cancelled)
            AUDIT(QStringLiteral("order_cancelled"), session.username,
                  QJsonObject({{QStringLiteral("order_id"), orderId},
                               {QStringLiteral("from"), currentStatus},
                               {QStringLiteral("refunded"), refunded},
                               {QStringLiteral("ip"), peerAddress()}}));
        if (ok)
            emit orderStatusChanged(orderId, newStatus, refunded, this);
    }

    // ------------------------- customer commands ------------------------
    else if (command == QLatin1String("get_wallet_balance") ||
             command == QLatin1String("get_wallet_transactions") ||
             command == QLatin1String("charge_wallet") ||
             command == QLatin1String("pay_from_wallet")) {
        // Derive the wallet owner exclusively from the authenticated session.
        const int userId = session.userId;
        if (command == QLatin1String("get_wallet_balance")) {
            response[QLatin1String("balance")] = m_dbHandler->getWalletBalance(userId);
        } else if (command == QLatin1String("get_wallet_transactions")) {
            QJsonArray transactions;
            QSqlQuery query = m_dbHandler->getWalletTransactions(userId);
            while (query.next()) {
                transactions.append(QJsonObject{
                    {QStringLiteral("amount"), query.value(QStringLiteral("amount")).toDouble()},
                    {QStringLiteral("kind"), query.value(QStringLiteral("kind")).toString()},
                    {QStringLiteral("order_id"), query.value(QStringLiteral("order_id")).toInt()},
                    {QStringLiteral("created_at"),
                     query.value(QStringLiteral("created_at")).toString()}});
            }
            response[QLatin1String("success")] = true;
            response[QLatin1String("data")] = transactions;
        } else if (command == QLatin1String("charge_wallet")) {
            // A client cannot mint wallet credit. Top-ups need a verified
            // payment-provider callback; the old command accepted any amount.
            response[QLatin1String("success")] = false;
            response[QLatin1String("error")] = QLatin1String("verified_payment_required");
            response[QLatin1String("message")] =
                QLatin1String("Wallet top-ups require a verified payment.");
        } else {
            // Wallet debits are coupled to order creation below so the amount,
            // owner and order id cannot be chosen independently by a client.
            response[QLatin1String("success")] = false;
            response[QLatin1String("error")] = QLatin1String("order_payment_required");
            response[QLatin1String("message")] =
                QLatin1String("Wallet payment must be part of a validated order.");
        }
        sendJson(response);
    } else if (command == QLatin1String("get_my_orders")) {
        if (session.role != QLatin1String("customer")) {
            forbid(response, "Customer role required.");
            return;
        }
        QJsonArray orders;
        // v2.18: one query for all items of all orders, grouped here -
        // the old loop ran one item query per order (N+1), each a full
        // scan of order_items until v2.18 indexed order_id.
        QHash<int, QJsonArray> itemsByOrder;
        QSqlQuery itemRows = m_dbHandler->getOrderItemsForCustomer(session.userId);
        while (itemRows.next()) {
            itemsByOrder[itemRows.value(0).toInt()].append(
                QJsonObject{{QStringLiteral("food_id"), itemRows.value(1).toInt()},
                            {QStringLiteral("food_name"), itemRows.value(2).toString()},
                            {QStringLiteral("quantity"), itemRows.value(3).toInt()},
                            {QStringLiteral("price_per_item"), itemRows.value(4).toDouble()}});
        }
        QSqlQuery query = m_dbHandler->getOrdersForCustomer(session.userId);
        while (query.next()) {
            const int orderId = query.value(QStringLiteral("id")).toInt();
            QJsonObject order;
            order[QLatin1String("id")] = orderId;
            order[QLatin1String("restaurant_id")] =
                query.value(QStringLiteral("restaurant_id")).toInt();
            order[QLatin1String("restaurant_name")] =
                query.value(QStringLiteral("restaurant_name")).toString();
            order[QLatin1String("status")] = query.value(QStringLiteral("status")).toString();
            order[QLatin1String("total_price")] =
                query.value(QStringLiteral("total_price")).toDouble();
            order[QLatin1String("created_at")] =
                query.value(QStringLiteral("created_at")).toString();
            order[QLatin1String("review_submitted")] =
                query.value(QStringLiteral("review_submitted")).toInt() == 1;
            order[QLatin1String("discount")] = query.value(QStringLiteral("discount")).toDouble();
            order[QLatin1String("coupon_code")] =
                query.value(QStringLiteral("coupon_code")).toString();
            order[QLatin1String("payment_method")] =
                query.value(QStringLiteral("payment_method")).toString();
            order[QLatin1String("scheduled_for")] =
                query.value(QStringLiteral("scheduled_for")).toString();
            order[QLatin1String("items")] = itemsByOrder.value(orderId);
            orders.append(order);
        }
        response[QLatin1String("success")] = true;
        response[QLatin1String("data")] = orders;
        sendJson(response);
    } else if (command == QLatin1String("place_order")) {
        // Only a customer session may place an order. Never trust a client-supplied
        // customer id, price, food name or payment method.
        if (session.role != QLatin1String("customer")) {
            forbid(response, "Only the signed-in customer can place an order.");
            return;
        }

        const QString requestId = request.value(QLatin1String("request_id")).toString().trimmed();
        if (!requestId.isEmpty()) {
            QSqlQuery previous = m_dbHandler->getOrderByRequestId(session.userId, requestId);
            if (!previous.isActive()) {
                response[QLatin1String("success")] = false;
                response[QLatin1String("error")] = QLatin1String("idempotency_lookup_failed");
                sendJson(response);
                return;
            }
            if (previous.next()) {
                response[QLatin1String("success")] = true;
                response[QLatin1String("order_id")] = previous.value(QStringLiteral("id")).toInt();
                response[QLatin1String("total_price")] =
                    previous.value(QStringLiteral("total_price")).toDouble();
                response[QLatin1String("status")] =
                    previous.value(QStringLiteral("status")).toString();
                const QString previousSchedule =
                    previous.value(QStringLiteral("scheduled_for")).toString();
                if (!previousSchedule.isEmpty())
                    response[QLatin1String("scheduled_for")] = previousSchedule;
                previous.finish();
                sendJson(response);
                return;
            }
            previous.finish();
        }

        const int restaurantId = request.value(QLatin1String("restaurant_id")).toInt();
        if (!m_dbHandler->validateRestaurant(restaurantId)) {
            response[QLatin1String("success")] = false;
            response[QLatin1String("error")] = QLatin1String("invalid_restaurant");
            sendJson(response);
            return;
        }

        QString paymentMethod = request.value(QLatin1String("payment_method")).toString().trimmed();
        if (paymentMethod.isEmpty())
            paymentMethod = QStringLiteral("cash");
        if (paymentMethod != QLatin1String("cash") && paymentMethod != QLatin1String("wallet")) {
            response[QLatin1String("success")] = false;
            response[QLatin1String("error")] = QLatin1String("invalid_payment_method");
            sendJson(response);
            return;
        }

        // Rebuild the cart from the authoritative menu. The client's totals,
        // names and unit prices are display data only and are never persisted.
        const QJsonArray requestedItems = request.value(QLatin1String("items")).toArray();
        if (requestedItems.isEmpty() || requestedItems.size() > 50) {
            response[QLatin1String("success")] = false;
            response[QLatin1String("error")] = QLatin1String("invalid_items");
            sendJson(response);
            return;
        }

        QHash<int, FoodItem> menuById;
        for (const FoodItem &food : m_dbHandler->getMenuForRestaurant(restaurantId))
            menuById.insert(food.id, food);

        QJsonArray itemsJson;
        QMap<int, CartItem> items;
        QSet<int> seenFoodIds;
        double total = 0.0;
        for (const QJsonValue &value : requestedItems) {
            if (!value.isObject()) {
                response[QLatin1String("success")] = false;
                response[QLatin1String("error")] = QLatin1String("invalid_items");
                sendJson(response);
                return;
            }
            const QJsonObject submitted = value.toObject();
            const int foodId = submitted.value(QLatin1String("id")).toInt();
            const int quantity = submitted.value(QLatin1String("quantity")).toInt();
            if (foodId <= 0 || quantity < 1 || quantity > 99 || seenFoodIds.contains(foodId) ||
                !menuById.contains(foodId)) {
                response[QLatin1String("success")] = false;
                response[QLatin1String("error")] = QLatin1String("invalid_items");
                sendJson(response);
                return;
            }

            seenFoodIds.insert(foodId);
            const FoodItem food = menuById.value(foodId);
            if (food.price <= 0 || food.price > 1.0e12) {
                response[QLatin1String("success")] = false;
                response[QLatin1String("error")] = QLatin1String("invalid_menu_price");
                sendJson(response);
                return;
            }
            total += food.price * quantity;
            QJsonObject canonicalItem{{QStringLiteral("id"), food.id},
                                      {QStringLiteral("name"), food.name},
                                      {QStringLiteral("price"), food.price},
                                      {QStringLiteral("quantity"), quantity}};
            itemsJson.append(canonicalItem);
            CartItem item;
            item.foodData = canonicalItem;
            item.quantity = quantity;
            items.insert(food.id, item);
        }
        if (!(total > 0.0) || total > 1.0e14) {
            response[QLatin1String("success")] = false;
            response[QLatin1String("error")] = QLatin1String("invalid_total");
            sendJson(response);
            return;
        }

        // The server (not the client) assigns all authoritative order fields.
        QJsonObject orderData;
        orderData[QLatin1String("restaurant_id")] = restaurantId;
        orderData[QLatin1String("customer_id")] = session.userId;
        orderData[QLatin1String("payment_method")] = paymentMethod;
        orderData[QLatin1String("status")] = QString(OrderStatus::Pending);
        orderData[QLatin1String("created_at")] =
            QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss"));

        // v2.11: optional scheduled reservation.  The server decides what
        // counts as a valid pickup slot - at least half an hour ahead,
        // within the coming week - and stores the canonical form, so
        // every dashboard renders the same string.
        QString scheduledFor;
        const QString rawSchedule =
            request.value(QLatin1String("scheduled_for")).toString().trimmed();
        // itemsJson already contains the server-validated, canonical cart.
        if (!rawSchedule.isEmpty()) {
            const ReservationCheck reservation =
                validateReservation(QDateTime::currentDateTime(), rawSchedule);
            if (!reservation.ok) {
                response[QLatin1String("success")] = false;
                response[QLatin1String("error")] = QLatin1String("invalid_schedule");
                response[QLatin1String("message")] = reservation.message;
                sendJson(response);
                return;
            }
            scheduledFor = reservation.normalized;
            orderData.remove(QLatin1String("scheduled_for"));
            orderData[QLatin1String("scheduled_for")] = scheduledFor;

            // v2.12: a scheduled order is a reservation against the
            // restaurant's weekly plan.  A kitchen that never published
            // a plan serves whatever its menu has; one that did, only
            // serves the dishes it ticks for that weekday.
            const QDate planDay = QDateTime::fromString(scheduledFor, Qt::ISODate).date();
            if (m_dbHandler->hasMealPlan(orderData.value(QLatin1String("restaurant_id")).toInt())) {
                const int weekday = MealPlan::weekdayOf(planDay);
                const QSet<int> served = m_dbHandler->planFoodIds(
                    orderData.value(QLatin1String("restaurant_id")).toInt(), weekday);
                QStringList offPlan;
                for (const QJsonValue &val : itemsJson) {
                    const int foodId = val.toObject().value(QLatin1String("id")).toInt();
                    if (!served.contains(foodId))
                        offPlan.append(val.toObject().value(QLatin1String("name")).toString());
                }
                if (!offPlan.isEmpty()) {
                    response[QLatin1String("success")] = false;
                    response[QLatin1String("error")] = QLatin1String("off_plan");
                    response[QLatin1String("message")] =
                        QStringLiteral(
                            "برنامه هفتگی این رستوران برای روز %1 این غذاها را ندارد: %2.")
                            .arg(MealPlan::dayName(weekday), offPlan.join(QStringLiteral("، ")));
                    sendJson(response);
                    return;
                }
            }
        }

        // Coupon validation, canonical pricing, order creation, item snapshots,
        // wallet debit and coupon consumption are committed as one DB transaction.
        const QString couponCode = request.value(QLatin1String("coupon_code")).toString().trimmed();
        orderData[QLatin1String("coupon_code")] = couponCode;
        if (request.contains(QLatin1String("max_total")))
            orderData[QLatin1String("max_total")] = request.value(QLatin1String("max_total"));

        int orderId = -1;
        double finalTotal = 0.0;
        QString checkoutError;
        const bool committed = m_dbHandler->placeOrderAtomically(
            orderData, items, session.userId, requestId, &orderId, &finalTotal, &checkoutError);

        response[QLatin1String("success")] = committed;
        response[QLatin1String("order_id")] = committed ? orderId : -1;
        if (committed) {
            response[QLatin1String("total_price")] = finalTotal;
            QSqlQuery savedOrder = m_dbHandler->getOrderDetails(orderId);
            if (savedOrder.next())
                response[QLatin1String("status")] =
                    savedOrder.value(QStringLiteral("status")).toString();
            savedOrder.finish();
            if (!scheduledFor.isEmpty())
                response[QLatin1String("scheduled_for")] = scheduledFor;

            QJsonObject auditExtra{{QStringLiteral("order_id"), orderId},
                                   {QStringLiteral("total"), finalTotal},
                                   {QStringLiteral("ip"), peerAddress()}};
            if (!couponCode.isEmpty())
                auditExtra[QStringLiteral("coupon")] = couponCode;
            if (!scheduledFor.isEmpty())
                auditExtra[QStringLiteral("scheduled_for")] = scheduledFor;
            AUDIT(QStringLiteral("order_placed"), session.username, auditExtra);
        } else {
            response[QLatin1String("error")] = checkoutError;
            response[QLatin1String("message")] =
                checkoutError == QLatin1String("price_changed")
                    ? QStringLiteral(
                          "مبلغ سفارش بیشتر از رسید تأییدشده است. سفارش ثبت نشد؛ منو و سبد خرید را دوباره بررسی کنید.")
                    : checkoutError;
        }
        sendJson(response);
    } else if (command == QLatin1String("submit_review")) {
        const int orderId = request.value(QLatin1String("order_id")).toInt();

        // Only the customer who received the order may review it.
        QSqlQuery details = m_dbHandler->getOrderDetails(orderId);
        if (!details.next() ||
            details.value(QStringLiteral("customer_id")).toInt() != session.userId) {
            forbid(response, "You can only review your own orders.");
            return;
        }

        int restaurantId = details.value(QStringLiteral("restaurant_id")).toInt();
        details.finish();
        const int customerId = session.userId;

        const bool ok =
            m_dbHandler->submitReview(orderId, restaurantId, customerId,
                                      qBound(1, request.value(QLatin1String("rating")).toInt(), 5),
                                      request.value(QLatin1String("review_text")).toString());
        response[QLatin1String("success")] = ok;
        sendJson(response);
    }

    // --------------------------- password (v2.18) ------------------------
    else if (command == QLatin1String("change_password")) {
        // The published demo passwords could never be rotated: no command
        // and no screen existed for it.  The current password is required
        // (a hijacked session alone cannot take the account over), a wrong
        // one counts toward the same lockout as a failed login, and every
        // OTHER session of the account is signed out on success.
        const QString current = request.value(QLatin1String("current_password")).toString();
        const QString next = request.value(QLatin1String("new_password")).toString();
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        if (m_loginThrottle) {
            const LoginThrottle::Verdict verdict =
                m_loginThrottle->verdict(session.username, nowMs);
            if (verdict.blocked) {
                response[QLatin1String("success")] = false;
                response[QLatin1String("error")] = QLatin1String("account_locked");
                response[QLatin1String("retry_after_seconds")] =
                    int((verdict.retryAfterMs + 999) / 1000);
                sendJson(response);
                return;
            }
        }
        const PasswordPolicy::Issue issue = PasswordPolicy::check(session.username, next);
        if (issue != PasswordPolicy::Issue::None) {
            response[QLatin1String("success")] = false;
            response[QLatin1String("error")] = QLatin1String("weak_password");
            response[QLatin1String("reason")] = PasswordPolicy::code(issue);
            response[QLatin1String("message")] = PasswordPolicy::message(issue);
            sendJson(response);
            return;
        }
        if (!m_dbHandler->changePassword(session.userId, current, next)) {
            if (m_loginThrottle)
                m_loginThrottle->recordResult(session.username, false, nowMs);
            if (m_stats)
                m_stats->authFailures.fetch_add(1, std::memory_order_relaxed);
            AUDIT(QStringLiteral("password_change_failed"), session.username,
                  QJsonObject({{QStringLiteral("ip"), peerAddress()}}));
            response[QLatin1String("success")] = false;
            response[QLatin1String("error")] = QLatin1String("wrong_password");
            response[QLatin1String("message")] = QStringLiteral("رمز عبور فعلی درست نیست.");
            sendJson(response);
            return;
        }
        if (m_loginThrottle)
            m_loginThrottle->recordResult(session.username, true, nowMs);
        const QString token = request.value(QLatin1String("token")).toString();
        const int revoked = m_sessions->revokeUser(session.userId, token);
        AUDIT(QStringLiteral("password_changed"), session.username,
              QJsonObject({{QStringLiteral("other_sessions_revoked"), revoked},
                           {QStringLiteral("ip"), peerAddress()}}));
        response[QLatin1String("success")] = true;
        response[QLatin1String("other_sessions_revoked")] = revoked;
        sendJson(response);
        emit otherSessionsRevoked(session.userId, QStringLiteral("password_changed"));
    }

    // ---------------------- shared / profile commands --------------------
    else if (command == QLatin1String("get_restaurants")) {
        const QString name = request.value(QLatin1String("name")).toString();
        const QString type = request.value(QLatin1String("type")).toString();
        const QString location = request.value(QLatin1String("location")).toString();

        QJsonArray data;
        QSqlQuery query = m_dbHandler->getAllRestaurants(type, location, name);
        while (query.next()) {
            QJsonObject obj;
            obj[QLatin1String("id")] = query.value(QStringLiteral("id")).toInt();
            obj[QLatin1String("name")] = query.value(QStringLiteral("name")).toString();
            obj[QLatin1String("type")] = query.value(QStringLiteral("type")).toString();
            obj[QLatin1String("location")] = query.value(QStringLiteral("location")).toString();
            obj[QLatin1String("price_range")] = query.value(QStringLiteral("price_range")).toInt();
            data.append(obj);
        }

        response[QLatin1String("type")] = QLatin1String("restaurant_list_response");
        response[QLatin1String("data")] = data;
        sendJson(response);
    } else if (command == QLatin1String("get_menu_items_for_restaurant")) {
        const int restaurantId = request.value(QLatin1String("restaurant_id")).toInt();
        // Admins browse every menu; restaurants only their own; customers
        // may read menus to fill their cart.
        const bool allowed =
            isAdmin || session.role == QLatin1String("customer") || restaurantId == session.userId;
        if (!allowed) {
            forbid(response, "You can only read your own restaurant's menu.");
            return;
        }
        QJsonArray data;
        const QVector<FoodItem> menu = m_dbHandler->getMenuForRestaurant(restaurantId);
        for (const FoodItem &item : menu) {
            QJsonObject obj;
            obj[QLatin1String("id")] = item.id;
            obj[QLatin1String("name")] = item.name;
            obj[QLatin1String("price")] = item.price;
            obj[QLatin1String("description")] = item.description;
            data.append(obj);
        }
        response[QLatin1String("success")] = true;
        response[QLatin1String("data")] = data;
        sendJson(response);
    } else if (command == QLatin1String("search_foods")) {
        // v2.14: global dish search - "who serves X?" answered across
        // every approved kitchen in one command.  A read, so any
        // signed-in role may ask; each row travels with its kitchen's
        // id and display name so the client can fill the cart straight
        // from the results.
        const QString needle = request.value(QLatin1String("query")).toString().trimmed();
        if (needle.isEmpty()) {
            response[QLatin1String("success")] = false;
            response[QLatin1String("error")] = QLatin1String("empty_query");
            response[QLatin1String("message")] = QStringLiteral("Type something to search for.");
            sendJson(response);
            return;
        }
        QJsonArray foods;
        QSqlQuery rows = m_dbHandler->searchFoods(needle);
        while (rows.next()) {
            QJsonObject food;
            food[QLatin1String("id")] = rows.value(QStringLiteral("id")).toInt();
            food[QLatin1String("restaurant_id")] =
                rows.value(QStringLiteral("restaurant_id")).toInt();
            food[QLatin1String("restaurant_name")] =
                rows.value(QStringLiteral("restaurant_name")).toString();
            food[QLatin1String("name")] = rows.value(QStringLiteral("name")).toString();
            food[QLatin1String("price")] = rows.value(QStringLiteral("price")).toDouble();
            food[QLatin1String("description")] =
                rows.value(QStringLiteral("description")).toString();
            foods.append(food);
        }
        response[QLatin1String("success")] = true;
        response[QLatin1String("foods")] = foods;
        sendJson(response);
    } else if (command == QLatin1String("set_meal_plan")) {
        // v2.12: the weekly plan belongs to the restaurant itself.  The
        // session decides whose plan is edited - a customer or another
        // restaurant can never rewrite someone else's kitchen week.
        const int restaurantId = request.value(QLatin1String("restaurant_id")).toInt();
        // v2.18: the role is checked explicitly too; before, a customer
        // "publishing" a plan under their own id was only stopped deep in
        // the data layer, with a plain success:false instead of forbidden.
        if (session.role != QLatin1String("restaurant") || restaurantId != session.userId) {
            forbid(response, "Restaurants can only publish their own weekly plan.");
            return;
        }
        QHash<int, QList<int>> plan;
        const QJsonArray days = request.value(QLatin1String("plan")).toArray();
        for (const QJsonValue &day : days) {
            const QJsonObject row = day.toObject();
            plan[row.value(QLatin1String("weekday")).toInt()].append(
                row.value(QLatin1String("food_id")).toInt());
        }
        response[QLatin1String("success")] = m_dbHandler->replaceMealPlan(restaurantId, plan);
        if (response.value(QLatin1String("success")).toBool())
            AUDIT(QStringLiteral("meal_plan_updated"), session.username,
                  QJsonObject({{QStringLiteral("restaurant_id"), restaurantId},
                               {QStringLiteral("days"), static_cast<int>(plan.size())},
                               {QStringLiteral("ip"), peerAddress()}}));
        sendJson(response);
    } else if (command == QLatin1String("get_meal_plan")) {
        // Every signed-in session may read a plan: customers pick their
        // reservation days from it, admins audit it.
        const int restaurantId = request.value(QLatin1String("restaurant_id")).toInt();
        QJsonArray data;
        QSqlQuery plan = m_dbHandler->getMealPlan(restaurantId);
        while (plan.next()) {
            QJsonObject row;
            row[QLatin1String("weekday")] = plan.value(QStringLiteral("weekday")).toInt();
            row[QLatin1String("food_id")] = plan.value(QStringLiteral("food_id")).toInt();
            row[QLatin1String("name")] = plan.value(QStringLiteral("name")).toString();
            row[QLatin1String("price")] = plan.value(QStringLiteral("price")).toDouble();
            data.append(row);
        }
        response[QLatin1String("success")] = true;
        response[QLatin1String("published")] = m_dbHandler->hasMealPlan(restaurantId);
        response[QLatin1String("data")] = data;
        sendJson(response);
    } else if (command == QLatin1String("update_profile")) {
        const int userId = request.value(QLatin1String("user_id")).toInt();
        if (userId != session.userId) {
            forbid(response, "Profiles can only be edited by their owner.");
            return;
        }
        const QJsonObject data = request.value(QLatin1String("data")).toObject();
        const QString newUsername = data.value(QLatin1String("username")).toString();
        const QString address = data.value(QLatin1String("address")).toString();
        if (!isAcceptableUsername(newUsername) || address.size() > 300) {
            response[QLatin1String("success")] = false;
            response[QLatin1String("error")] = QLatin1String("invalid_profile");
            response[QLatin1String("message")] =
                QStringLiteral("نام کاربری باید %1 تا %2 نویسه و بدون فاصله باشد.")
                    .arg(MinUsernameLength)
                    .arg(MaxUsernameLength);
            sendJson(response);
            return;
        }
        const bool ok = m_dbHandler->updateUserDetails(userId, newUsername, address);
        // Live sessions quote the username in audit lines and as the
        // server-stamped chat sender: keep them in step with the rename.
        if (ok && newUsername != session.username)
            m_sessions->renameUser(userId, newUsername);
        response[QLatin1String("success")] = ok;
        sendJson(response);
    }

    // ------------------- per-order rooms (v2.13) -------------------------
    else if (command == QLatin1String("notify_order_placed")) {
        // Clients write the order to the shared database themselves; this
        // command only tells the restaurant about it.  (The old flow
        // re-inserted the order through place_order and duplicated rows.)
        // v2.13: the push goes to the restaurant that owns the order and
        // to nobody else, and every field is read back from the row the
        // client just wrote - the caller's copy of the numbers is never
        // trusted, so a forged announcement cannot reach other users.
        const int orderId = request.value(QLatin1String("order_id")).toInt();
        if (orderId <= 0) {
            response[QLatin1String("success")] = false;
            response[QLatin1String("error")] = QLatin1String("order_not_found");
            sendJson(response);
            return;
        }
        QSqlQuery order = m_dbHandler->getOrderDetails(orderId);
        if (!order.next()) {
            response[QLatin1String("success")] = false;
            response[QLatin1String("error")] = QLatin1String("order_not_found");
            sendJson(response);
            return;
        }
        const int customerId = order.value(QLatin1String("customer_id")).toInt();
        const int restaurantId = order.value(QLatin1String("restaurant_id")).toInt();
        if (customerId != session.userId) {
            forbid(response, "Only the order's own customer can announce it.");
            return;
        }
        QJsonObject note;
        note[QLatin1String("type")] = QLatin1String("new_order_notification");
        note[QLatin1String("data")] = QJsonObject{
            {QStringLiteral("order_id"), orderId},
            {QStringLiteral("restaurant_id"), restaurantId},
            {QStringLiteral("total_price"), order.value(QLatin1String("total_price")).toDouble()},
            // Stamped by the server from the authenticated session - clients
            // cannot spoof someone else's name into restaurant dashboards.
            {QStringLiteral("customer"), session.username}};
        response[QLatin1String("success")] = true;
        sendJson(response);
        emit notificationForOrderParties(QList<int>{restaurantId}, note, this);
    }

    else if (command == QLatin1String("send_chat_message")) {
        // v2.13: chat is a per-order room.  The order has to exist, the
        // sender has to be its customer or its restaurant, and the
        // server - never the client - names the sender on the wire.
        const int orderId = request.value(QLatin1String("order_id")).toInt();
        if (orderId <= 0) {
            response[QLatin1String("success")] = false;
            response[QLatin1String("error")] = QLatin1String("order_not_found");
            sendJson(response);
            return;
        }
        QSqlQuery order = m_dbHandler->getOrderDetails(orderId);
        if (!order.next()) {
            response[QLatin1String("success")] = false;
            response[QLatin1String("error")] = QLatin1String("order_not_found");
            sendJson(response);
            return;
        }
        const int customerId = order.value(QLatin1String("customer_id")).toInt();
        const int restaurantId = order.value(QLatin1String("restaurant_id")).toInt();
        if (session.userId != customerId && session.userId != restaurantId) {
            forbid(response, "Chat is private to the order's customer and restaurant.");
            return;
        }
        const QString text = request.value(QLatin1String("message_text")).toString().trimmed();
        if (text.isEmpty() || text.size() > MaxChatMessageLength) {
            response[QLatin1String("success")] = false;
            response[QLatin1String("error")] = QLatin1String("invalid_message");
            response[QLatin1String("message")] =
                QStringLiteral("پیام باید بین ۱ تا %1 نویسه باشد.").arg(MaxChatMessageLength);
            sendJson(response);
            return;
        }
        QJsonObject chatMsg;
        chatMsg[QLatin1String("type")] = QLatin1String("new_chat_message_notification");
        chatMsg[QLatin1String("data")] = QJsonObject{{QStringLiteral("order_id"), orderId},
                                                     {QStringLiteral("sender"), session.username},
                                                     {QStringLiteral("message_text"), text}};
        response[QLatin1String("success")] = true;
        sendJson(response);
        emit notificationForOrderParties(QList<int>{customerId, restaurantId}, chatMsg, this);
    }

    // --------------------------- unknown command -------------------------
    else {
        response[QLatin1String("error")] = QStringLiteral("Unknown command");
        sendJson(response);
    }
}
