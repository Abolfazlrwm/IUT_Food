#ifndef SERVER_H
#define SERVER_H

#include <QTcpServer>
#include <QJsonObject>
#include <QList>
#include <QSslCertificate>
#include <QSslKey>

#include "sessionmanager.h"
#include "loginthrottle.h"

class ConnectionHandler;
class DataBaseHandler;
class QTcpSocket;

//! Process-wide operational counters, rendered by the admin-only
//! `get_server_stats` command (and handy for the benchmark log).
struct ServerStats
{
    qint64 startedAtMs = 0; //!< QDateTime::currentMSecsSinceEpoch() at startup
    std::atomic<quint64> connectionsAccepted{0};
    std::atomic<quint64> tlsConnections{0};   //!< connections that completed a TLS handshake
    std::atomic<quint64> requestsServed{0};   //!< commands that reached the dispatcher
    std::atomic<quint64> requestsRejected{0}; //!< rate-limit / frame-cap rejections
    std::atomic<quint64> authFailures{0};     //!< missing, expired or low-role tokens
};

//! Listens on TCP and spawns one ConnectionHandler per client.  Since
//! v2.13 the server routes order events to exactly the sessions that
//! may see them: a chat message, a status change or a new-order push
//! travels only between the order's customer and its restaurant -
//! other connected clients never see the traffic.
//! Since v2.2 the server also owns the SessionManager: every command
//! except `login` must present a token minted by it.
//!
//! Since v2.3 the listener can be switched into TLS mode with
//! enableTls(): every incoming connection then performs a standard
//! TLS handshake (QSslSocket::startServerEncryption) before the
//! ConnectionHandler is attached, so the JSON lines of the protocol
//! never travel in clear text.  The framing is byte-identical in both
//! modes; see docs/PROTOCOL.md §12.
class Server : public QTcpServer
{
    Q_OBJECT
public:
    explicit Server(DataBaseHandler *dbHandler, QObject *parent = nullptr);

    SessionManager &sessions() { return m_sessions; }
    ServerStats &stats() { return m_stats; }

    //! Loads the PEM certificate chain + private key used for new
    //! connections.  Call before listen(); returns false (and keeps the
    //! server in plain mode) when either file cannot be parsed.
    bool enableTls(const QString &certPath, const QString &keyPath);
    bool isTlsEnabled() const { return m_tlsEnabled; }

    //! v2.4: graceful shutdown - answers every connected client with a
    //! final "server_shutdown" notification and closes the sockets, so
    //! `docker stop` / Ctrl+C end the process cleanly instead of
    //! dropping connections on the floor.
    void disconnectClients();

protected:
    void incomingConnection(qintptr socketDescriptor) override;

private slots:
    void onClientDisconnected(ConnectionHandler *handler);
    void onOrderNotification(const QList<int> &userIds, const QJsonObject &message,
                             ConnectionHandler *origin);
    void onStatusBroadcast(int orderId, const QString &newStatus, double refunded,
                           ConnectionHandler *origin);
    //! v2.18: closes every connection logged in as \p userId after
    //! telling it that its session was revoked (and why).
    void onAccountDisabled(int userId, const QString &reason);
    //! v2.18: the same for every connection of \p userId except the one
    //! that asked (a password change keeps the device that made it).
    void onOtherSessionsRevoked(int userId, const QString &reason);

private:
    //! Wraps an accepted socket (plain or already encrypted) into a
    //! ConnectionHandler and registers it for broadcasts.
    void spawnHandler(QTcpSocket *socket);
    //! Shared by the two slots above: session_revoked + close for every
    //! connection of \p userId, skipping \p except (may be null).
    void closeSessionsOf(int userId, const QString &reason, ConnectionHandler *except);
    //! v2.13: delivers a notification only to the connections that
    //! logged in as one of \p userIds (the origin - which already knows
    //! - is skipped, but a second window of the same user still gets it).
    void deliverToUsers(const QList<int> &userIds, const QJsonObject &message,
                        ConnectionHandler *origin);

    QList<ConnectionHandler *> m_clients;
    DataBaseHandler *m_dbHandler;
    SessionManager m_sessions;
    LoginThrottle m_loginThrottle; //!< v2.10: failed-login lockout, shared by all handlers
    ServerStats m_stats;

    // TLS mode (v2.3): empty chain = plain TCP.
    bool m_tlsEnabled = false;
    QList<QSslCertificate> m_tlsChain;
    QSslKey m_tlsKey;
};

#endif // SERVER_H
