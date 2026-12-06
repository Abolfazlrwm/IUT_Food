#ifndef CONNECTIONHANDLER_H
#define CONNECTIONHANDLER_H

#include <QObject>
#include <QJsonObject>
#include <QTcpSocket>

#include "ratelimiter.h"
#include "sessionmanager.h"

class DataBaseHandler;
class LoginThrottle;
struct ServerStats;

//! One instance per connected client: parses newline-delimited JSON
//! requests and dispatches them to the shared DataBaseHandler.
//!
//! Since v2.2 every command except `login` must carry the session
//! token returned by a successful login; requests without a valid
//! token are answered with an "unauthorized" error, and commands that
//! do not match the session's role (or try to touch another user's
//! data) are answered with "forbidden".  See docs/PROTOCOL.md.
class ConnectionHandler : public QObject
{
    Q_OBJECT
public:
    //! v2.13: the user id this connection logged in as (-1 before the
    //! first successful login).  The Server reads it to route per-order
    //! notifications to exactly the sessions that may see them.
    int loggedUserId() const { return m_loggedUserId; }

    //! Requests larger than this are dropped and the connection closed;
    //! the newline-delimited protocol never legitimately needs them.
    static constexpr int MaxMessageBytes = 64 * 1024;

    //! Takes ownership of an already-accepted socket.  For TLS mode the
    //! server hands over a QSslSocket whose handshake has completed
    //! (Server::spawnHandler), so every byte this class writes is
    //! encrypted transparently - the framing stays identical.
    explicit ConnectionHandler(QTcpSocket *socket, DataBaseHandler *dbHandler,
                               SessionManager *sessions, ServerStats *stats,
                               LoginThrottle *loginThrottle, QObject *parent = nullptr);
    ~ConnectionHandler() override;

    void sendJson(const QJsonObject &response);

    //! v2.4: graceful-shutdown helper - flushes whatever is queued and
    //! starts a clean TCP disconnect (the goodbye bytes written just
    //! before still reach the peer).
    void closeConnection();

    //! v2.18: ends this connection's identity - sends \p notice (e.g. a
    //! session_revoked push), forgets the logged-in user so no further
    //! order traffic is routed here, and closes the socket.
    void endSession(const QJsonObject &notice);

signals:
    void disconnected(ConnectionHandler *handler);
    //! v2.13: a notification that must reach only the sessions of the
    //! listed user ids - the parties of an order.  The Server does the
    //! fan-out; \p origin is skipped because it already knows.
    void notificationForOrderParties(const QList<int> &userIds, const QJsonObject &message,
                                     ConnectionHandler *origin);
    //! Emitted after update_order_status; the Server delivers it to the
    //! order's parties only (customer + restaurant).  \p refunded is the
    //! wallet amount a cancellation credited back (v2.18; 0 otherwise).
    void orderStatusChanged(int orderId, const QString &newStatus, double refunded,
                            ConnectionHandler *origin);
    //! v2.18: an admin blocked, deleted or disapproved \p userId.  The
    //! sessions are already revoked; the Server tells that user's open
    //! connections why (\p reason is the moderation command) and closes them.
    void accountDisabled(int userId, const QString &reason);
    //! v2.18: \p userId changed its password from THIS connection; every
    //! other connection of the account is told and closed (this one stays).
    void otherSessionsRevoked(int userId, const QString &reason);

private slots:
    void onReadyRead();
    void onDisconnected();

private:
    //! Times the dispatch and writes a debug request line, then hands
    //! over to the real dispatcher (v2.4 request logging).
    void processCommand(const QJsonObject &request);
    void dispatchCommand(const QJsonObject &request);
    void rejectAbuse(const char *message);

    //! Resolves the request's "token" field to an authenticated
    //! session.  On failure it fills \p response with the proper
    //! unauthorized error, sends it and returns false.
    bool authenticate(const QJsonObject &request, QJsonObject &response,
                      SessionManager::Session &session);
    //! Adds a "forbidden" error to \p response and sends it - used when
    //! the session's role does not match the command.
    void forbid(QJsonObject &response, const char *message);
    //! True when \p orderId belongs to the session's restaurant.
    bool orderBelongsToRestaurant(int orderId, int restaurantId);

    //! Peer address as text, for audit lines ("?" before the socket
    //! exists).  v2.5 audit trails record who did what from where.
    QString peerAddress() const
    {
        return m_socket ? m_socket->peerAddress().toString() : QStringLiteral("?");
    }

    QTcpSocket *m_socket;
    DataBaseHandler *m_dbHandler;
    SessionManager *m_sessions;     //!< shared across all connections
    ServerStats *m_stats;           //!< shared across all connections
    LoginThrottle *m_loginThrottle; //!< v2.10: shared account lockout
    RateLimiter m_limiter;          //!< per-connection request budget
    int m_loggedUserId = -1;        //!< v2.13: identity used for targeted routing
};

#endif // CONNECTIONHANDLER_H
