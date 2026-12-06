#include "server.h"
#include "connectionhandler.h"
#include "databasehandler.h"
#include "logger.h"

#include <QDateTime>
#include <QDebug>
#include <QFile>
#include <QSet>
#include <QSqlQuery>
#include <QSslCipher>
#include <QSslSocket>
#include <QTimer>

Server::Server(DataBaseHandler *dbHandler, QObject *parent)
    : QTcpServer(parent), m_dbHandler(dbHandler)
{
    m_stats.startedAtMs = QDateTime::currentMSecsSinceEpoch();

    // Reap expired sessions every minute so abandoned logins cannot
    // accumulate even when no request ever touches them again.  v2.18:
    // the login throttle is pruned on the same tick - every username an
    // attacker tried used to stay in its table for the process lifetime.
    auto *sweeper = new QTimer(this);
    connect(sweeper, &QTimer::timeout, this, [this] {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        m_sessions.sweep(now);
        m_loginThrottle.prune(now);
    });
    sweeper->start(60 * 1000);
}

bool Server::enableTls(const QString &certPath, const QString &keyPath)
{
    const QList<QSslCertificate> chain = QSslCertificate::fromPath(certPath);
    if (chain.isEmpty() || chain.first().isNull()) {
        qCritical() << "TLS: could not parse a certificate from" << certPath;
        return false;
    }

    QFile keyFile(keyPath);
    if (!keyFile.open(QIODevice::ReadOnly)) {
        qCritical() << "TLS: cannot open the private key file:" << keyPath;
        return false;
    }
    // The PEM container type is not announced anywhere, so try the two
    // common ones; demo certificates are usually RSA, modern ones often EC.
    QSslKey key(&keyFile, QSsl::Rsa, QSsl::Pem);
    if (key.isNull()) {
        keyFile.reset();
        key = QSslKey(&keyFile, QSsl::Ec, QSsl::Pem);
    }
    if (key.isNull()) {
        qCritical() << "TLS: could not parse the private key from" << keyPath;
        return false;
    }

    m_tlsChain = chain;
    m_tlsKey = key;
    m_tlsEnabled = true;
    return true;
}

void Server::incomingConnection(qintptr socketDescriptor)
{
    m_stats.connectionsAccepted.fetch_add(1, std::memory_order_relaxed);

    if (m_tlsEnabled) {
        auto *socket = new QSslSocket(this);
        if (!socket->setSocketDescriptor(socketDescriptor)) {
            delete socket;
            return;
        }
        socket->setLocalCertificateChain(m_tlsChain);
        socket->setPrivateKey(m_tlsKey);
        // No client certificates are requested, so nothing on the server
        // side is worth aborting over - log whatever the peer objects to.
        connect(socket, &QSslSocket::sslErrors, this, [socket](const QList<QSslError> &errors) {
            for (const QSslError &error : errors)
                qWarning() << "TLS server-side error:" << error.errorString();
            socket->ignoreSslErrors();
        });
        // A peer that vanishes before the handshake finishes must not leak.
        connect(socket, &QSslSocket::disconnected, socket, &QSslSocket::deleteLater);
        connect(socket, &QSslSocket::encrypted, this, [this, socket] {
            m_stats.tlsConnections.fetch_add(1, std::memory_order_relaxed);
            LOG_INFO("tls",
                     QString("handshake complete: %1 | %2")
                         .arg(socket->peerAddress().toString(), socket->sessionCipher().name()));
            spawnHandler(socket);
        });
        socket->startServerEncryption();
        return;
    }

    auto *socket = new QTcpSocket(this);
    if (!socket->setSocketDescriptor(socketDescriptor)) {
        delete socket;
        return;
    }
    spawnHandler(socket);
}

void Server::spawnHandler(QTcpSocket *socket)
{
    auto *handler =
        new ConnectionHandler(socket, m_dbHandler, &m_sessions, &m_stats, &m_loginThrottle, this);
    connect(handler, &ConnectionHandler::disconnected, this, &Server::onClientDisconnected);
    connect(handler, &ConnectionHandler::notificationForOrderParties, this,
            &Server::onOrderNotification);
    connect(handler, &ConnectionHandler::orderStatusChanged, this, &Server::onStatusBroadcast);
    connect(handler, &ConnectionHandler::accountDisabled, this, &Server::onAccountDisabled);
    connect(handler, &ConnectionHandler::otherSessionsRevoked, this,
            &Server::onOtherSessionsRevoked);

    m_clients.append(handler);
    LOG_INFO("server", QString("client connected (%1) | total clients: %2")
                           .arg(qobject_cast<QSslSocket *>(socket) ? QStringLiteral("tls")
                                                                   : QStringLiteral("plain"))
                           .arg(m_clients.size()));
}

void Server::disconnectClients()
{
    QJsonObject goodbye;
    goodbye[QLatin1String("type")] = QLatin1String("server_shutdown");
    // Iterate a snapshot: closing a plain socket whose write buffer is
    // already flushed emits disconnected() synchronously, which reaches
    // onClientDisconnected() and removeAll()s from m_clients while the
    // loop is still walking it.  The copy detaches on that write, and
    // the handlers themselves stay alive (deleteLater) for the loop.
    const QList<ConnectionHandler *> clients = m_clients;
    for (ConnectionHandler *client : clients) {
        client->sendJson(goodbye);
        client->closeConnection();
    }
    LOG_INFO("server", QString("said goodbye to %1 client(s)").arg(clients.size()));
}

void Server::onClientDisconnected(ConnectionHandler *handler)
{
    m_clients.removeAll(handler);
    handler->deleteLater();
    LOG_INFO("server", QString("client disconnected, remaining: %1").arg(m_clients.size()));
}

void Server::onOrderNotification(const QList<int> &userIds, const QJsonObject &message,
                                 ConnectionHandler *origin)
{
    deliverToUsers(userIds, message, origin);
}

void Server::onStatusBroadcast(int orderId, const QString &newStatus, double refunded,
                               ConnectionHandler *origin)
{
    QJsonObject notification;
    notification[QLatin1String("type")] = QLatin1String("order_status_update_notification");
    QJsonObject data{{QStringLiteral("order_id"), orderId},
                     {QStringLiteral("new_status"), newStatus}};
    if (refunded > 0.0)
        data[QLatin1String("refunded")] = refunded; // v2.18: cancellation refund
    notification[QLatin1String("data")] = data;
    // v2.13: only the order's customer and its restaurant stay in sync;
    // the rest of the campus has no business watching this order move.
    QSqlQuery order = m_dbHandler->getOrderDetails(orderId);
    if (order.next()) {
        deliverToUsers(QList<int>{order.value(QLatin1String("customer_id")).toInt(),
                                  order.value(QLatin1String("restaurant_id")).toInt()},
                       notification, origin);
    }
}

void Server::deliverToUsers(const QList<int> &userIds, const QJsonObject &message,
                            ConnectionHandler *origin)
{
    const QSet<int> targets(userIds.cbegin(), userIds.cend());
    for (ConnectionHandler *client : std::as_const(m_clients)) {
        if (client != origin && targets.contains(client->loggedUserId()))
            client->sendJson(message);
    }
}

void Server::onAccountDisabled(int userId, const QString &reason)
{
    closeSessionsOf(userId, reason, nullptr);
}

void Server::onOtherSessionsRevoked(int userId, const QString &reason)
{
    closeSessionsOf(userId, reason, qobject_cast<ConnectionHandler *>(sender()));
}

void Server::closeSessionsOf(int userId, const QString &reason, ConnectionHandler *except)
{
    QJsonObject notice;
    notice[QLatin1String("type")] = QLatin1String("session_revoked");
    notice[QLatin1String("reason")] = reason;
    // Snapshot for the same reason as disconnectClients(): endSession()
    // may remove the handler from m_clients synchronously.
    const QList<ConnectionHandler *> clients = m_clients;
    int closed = 0;
    for (ConnectionHandler *client : clients) {
        if (client != except && client->loggedUserId() == userId) {
            client->endSession(notice);
            ++closed;
        }
    }
    if (closed > 0)
        LOG_INFO("server", QString("closed %1 connection(s) of account %2 (%3)")
                               .arg(closed)
                               .arg(userId)
                               .arg(reason));
}
