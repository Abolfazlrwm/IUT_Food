#include <QCoreApplication>
#include <QCommandLineParser>
#include <QDeadlineTimer>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpSocket>
#include <QSslSocket>
#include <QTimer>
#include <QDebug>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <memory>

#include "databasehandler.h"
#include "demodata.h"
#include "auditlog.h"
#include "backupmanager.h"
#include "logger.h"
#include "metricsserver.h"
#include "passwordpolicy.h"
#include "server.h"
#include "version.h"

namespace {

std::atomic<bool> g_stopRequested{false};

//! v2.18: strict TCP port parsing.  The old `quint16(qMax(1, toInt()))`
//! turned "abc" into port 1 and 70000 into 4464 without a word.
bool parsePort(const QString &text, quint16 *port)
{
    bool ok = false;
    const int value = text.trimmed().toInt(&ok);
    if (!ok || value < 1 || value > 65535)
        return false;
    *port = quint16(value);
    return true;
}

//! v2.18: first-admin bootstrap for production databases started with
//! --no-demo-data.  The password comes from the environment
//! (IUT_FOOD_BOOTSTRAP_ADMIN_PASSWORD, optional ..._USER, default
//! "admin") so it never appears in the process list or shell history,
//! and it is only used while the database has no admin at all - a
//! restart with the variable still set changes nothing.
bool bootstrapAdmin(DataBaseHandler &db)
{
    const QString password = qEnvironmentVariable("IUT_FOOD_BOOTSTRAP_ADMIN_PASSWORD");
    if (password.isEmpty())
        return true; // nothing requested
    const QString user =
        qEnvironmentVariable("IUT_FOOD_BOOTSTRAP_ADMIN_USER", QStringLiteral("admin")).trimmed();
    if (db.countUsersWithRole(QStringLiteral("admin")) > 0) {
        LOG_INFO("bootstrap", "an admin account already exists - "
                              "IUT_FOOD_BOOTSTRAP_ADMIN_PASSWORD is ignored");
        return true;
    }
    const PasswordPolicy::Issue issue = PasswordPolicy::check(user, password);
    if (user.isEmpty() || issue != PasswordPolicy::Issue::None) {
        LOG_ERROR("bootstrap", QString("refusing to create the first admin: the password fails "
                                       "the policy (%1); use at least %2 characters")
                                   .arg(user.isEmpty() ? QStringLiteral("empty username")
                                                       : PasswordPolicy::code(issue))
                                   .arg(PasswordPolicy::MinLength));
        return false;
    }
    if (!db.registerUser(user, password, QStringLiteral("admin"))) {
        LOG_ERROR("bootstrap", QString("could not create the admin account '%1'").arg(user));
        return false;
    }
    LOG_INFO("bootstrap", QString("created the first admin account '%1'").arg(user));
    AUDIT(QStringLiteral("admin_bootstrapped"), user, QJsonObject());
    return true;
}

//! v2.18: a server that still accepts the published demo credential is
//! an open admin console for anyone who can reach the port.  Checked
//! once at startup (one PBKDF2 run) and reported loudly; nothing is
//! changed automatically, so the demo keeps working.
void warnAboutDemoCredentials(DataBaseHandler &db)
{
    QString role;
    int userId = -1;
    if (db.loginUser(QStringLiteral("admin"), QStringLiteral("admin123"), role, userId) &&
        role == QLatin1String("admin")) {
        LOG_WARNING("security",
                    "the published demo admin login admin/admin123 is ACTIVE on this database. "
                    "Change it (client: profile -> change password, or the change_password "
                    "command) before exposing this server, or start production from a fresh "
                    "database with --no-demo-data and IUT_FOOD_BOOTSTRAP_ADMIN_PASSWORD.");
    }
}

#ifndef _WIN32
//! POSIX signal path: only an async-signal-safe atomic store happens
//! here; the event loop polls the flag and performs the real shutdown.
//! (Only compiled where it is used - Windows has its console handler.)
void requestStop(int)
{
    g_stopRequested.store(true);
}
#endif

#ifdef _WIN32
#include <windows.h>

BOOL WINAPI consoleCtrlHandler(DWORD)
{
    g_stopRequested.store(true);
    return TRUE; // let the event loop do the shutdown work
}
void installStopHandlers()
{
    SetConsoleCtrlHandler(consoleCtrlHandler, TRUE);
}
#else
void installStopHandlers()
{
    std::signal(SIGINT, requestStop);
    std::signal(SIGTERM, requestStop);
    // A client vanishing mid-write must never kill the process.
    std::signal(SIGPIPE, SIG_IGN);
}
#endif

//! v2.7: the self-probe behind --healthcheck.  Connects like a mini
//! client, sends the unauthenticated ping command and waits for a pong
//! that names the server release.  Deliberately runs BEFORE the data-
//! base is opened: the probe binary is the same executable, but a
//! health check must never touch (or lock) the SQLite file of the
//! process it is probing - and inside the container the probe runs
//! while the real server already owns the database.
//!
//! v2.16.1: TLS-aware.  Passing the server's own --tls-cert/--tls-key
//! pair makes the probe wrap the ping in TLS, exactly like a real
//! client would - before this, scripts/run_demo.sh --tls could never
//! see its own server become healthy because the plain probe cannot
//! speak to a TLS listener.  The demo certificate is self-signed, so
//! the probe verifies nothing about the identity - it only wants the
//! encrypted transport the ping needs.
bool runHealthCheck(const QString &host, quint16 port, bool useTls, int timeoutMs = 5000)
{
    std::unique_ptr<QAbstractSocket> socket;
    if (useTls) {
        auto *ssl = new QSslSocket;
        socket.reset(ssl);
        ssl->setPeerVerifyMode(QSslSocket::VerifyNone); // self-signed demo cert
        ssl->connectToHostEncrypted(host, port);
        if (!ssl->waitForEncrypted(timeoutMs)) {
            std::fprintf(stderr, "unhealthy: TLS handshake failed: %s\n",
                         qPrintable(ssl->errorString()));
            return false;
        }
    } else {
        socket = std::make_unique<QTcpSocket>();
        socket->connectToHost(host, port);
        if (!socket->waitForConnected(timeoutMs)) {
            std::fputs("unhealthy: cannot connect\n", stderr);
            return false;
        }
    }
    socket->write(QByteArrayLiteral("{\"command\":\"ping\"}\n"));
    socket->flush();
    const QDeadlineTimer deadline(timeoutMs);
    while (!deadline.hasExpired()) {
        if (!socket->waitForReadyRead(qMax(1, int(deadline.remainingTime()))))
            break;
        while (socket->canReadLine()) {
            const QJsonObject obj = QJsonDocument::fromJson(socket->readLine().trimmed()).object();
            if (obj.value(QLatin1String("type")).toString() == QLatin1String("pong")) {
                std::printf("healthy: server version %s%s\n",
                            qPrintable(obj.value(QLatin1String("server_version")).toString()),
                            useTls ? " (TLS)" : "");
                return true;
            }
        }
    }
    std::fputs("unhealthy: no pong within the timeout\n", stderr);
    return false;
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("IUT-Food Server"));
    // v2.7: this used to be a hand-synced QStringLiteral("2.5.0") that
    // drifted while the changelog claimed one version header - it now
    // reads the same macro as CMake and the client About dialog.
    QCoreApplication::setApplicationVersion(QString::fromLatin1(IUT_FOOD_VERSION));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("TCP server for the IUT-Food ordering system (newline-delimited JSON)."));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption portOption({QStringLiteral("p"), QStringLiteral("port")},
                                  QStringLiteral("TCP port to listen on."), QStringLiteral("port"),
                                  QStringLiteral("1234"));
    // Default: the SAME iut_food.db the client uses next to the binary, so
    // a same-machine demo (server + client) sees one consistent database.
    // The --db flag still allows split deployments.
    QCommandLineOption dbOption({QStringLiteral("d"), QStringLiteral("db")},
                                QStringLiteral("Path of the SQLite file."), QStringLiteral("file"),
                                QString());
    // v2.3: pass both flags to wrap every connection in TLS.  Self-signed
    // certificates are fine for a demo - scripts/generate_certs.sh creates one.
    QCommandLineOption tlsCertOption(QStringLiteral("tls-cert"),
                                     QStringLiteral("PEM certificate chain; enables TLS mode."),
                                     QStringLiteral("file"));
    QCommandLineOption tlsKeyOption(QStringLiteral("tls-key"),
                                    QStringLiteral("PEM private key matching --tls-cert."),
                                    QStringLiteral("file"));
    // v2.4: persistent, size-rotated log file + minimum severity.
    QCommandLineOption logFileOption(QStringLiteral("log-file"),
                                     QStringLiteral("Append logs to this file (rotated at 5 MiB, "
                                                    "3 generations kept). Without it, logs go "
                                                    "to stderr only."),
                                     QStringLiteral("file"));
    QCommandLineOption logLevelOption(QStringLiteral("log-level"),
                                      QStringLiteral("Minimum severity: debug, info, warning "
                                                     "or error."),
                                      QStringLiteral("level"), QStringLiteral("info"));
    // v2.5: rolling SQLite snapshots + a machine-readable audit trail.
    QCommandLineOption backupDirOption(QStringLiteral("backup-dir"),
                                       QStringLiteral("Directory for rolling SQLite "
                                                      "snapshots (VACUUM INTO). Without "
                                                      "it, backups stay disabled."),
                                       QStringLiteral("dir"));
    QCommandLineOption backupIntervalOption(QStringLiteral("backup-interval"),
                                            QStringLiteral("Minutes between snapshots "
                                                           "(default 60)."),
                                            QStringLiteral("minutes"), QStringLiteral("60"));
    QCommandLineOption backupKeepOption(QStringLiteral("backup-keep"),
                                        QStringLiteral("How many snapshot generations to "
                                                       "keep (default 5)."),
                                        QStringLiteral("count"), QStringLiteral("5"));
    QCommandLineOption auditFileOption(QStringLiteral("audit-file"),
                                       QStringLiteral("Append one JSON object per security-"
                                                      "relevant event (logins, admin "
                                                      "moderation, wallet moves) to this "
                                                      "JSONL file (rotated at 5 MiB)."),
                                       QStringLiteral("file"));
    // v2.7: Prometheus scrape endpoint + the container health check.
    QCommandLineOption metricsPortOption(QStringLiteral("metrics-port"),
                                         QStringLiteral("Serve Prometheus metrics (GET "
                                                        "/metrics, plain HTTP) on this "
                                                        "port. Without it, metrics stay "
                                                        "disabled."),
                                         QStringLiteral("port"));
    QCommandLineOption healthCheckOption(QStringLiteral("healthcheck"),
                                         QStringLiteral("Probe a running server (send "
                                                        "ping, expect pong) and exit "
                                                        "0/1 instead of serving.  Used "
                                                        "by Docker HEALTHCHECK."));
    QCommandLineOption hostOption(QStringLiteral("host"),
                                  QStringLiteral("Host for --healthcheck (default "
                                                 "127.0.0.1)."),
                                  QStringLiteral("host"), QStringLiteral("127.0.0.1"));
    // v2.18: documented since v2.6 ("production start") but never parsed,
    // so the documented command failed with "Unknown option" and every
    // fresh server - the published container included - seeded the
    // demo accounts, admin/admin123 among them.
    QCommandLineOption noDemoDataOption(
        QStringLiteral("no-demo-data"),
        QStringLiteral("Do not seed the demo restaurants, accounts and coupons into a fresh "
                       "database (production). Create the first admin by setting "
                       "IUT_FOOD_BOOTSTRAP_ADMIN_PASSWORD (and optionally "
                       "IUT_FOOD_BOOTSTRAP_ADMIN_USER) in the environment."));
    QCommandLineOption verifyBackupOption(
        QStringLiteral("verify-backup"),
        QStringLiteral(
            "Check a closed, standalone IUT-Food snapshot and exit without starting the server."),
        QStringLiteral("file"));
    parser.addOptions({verifyBackupOption, portOption, dbOption, tlsCertOption, tlsKeyOption,
                       logFileOption, logLevelOption, backupDirOption, backupIntervalOption,
                       backupKeepOption, auditFileOption, metricsPortOption, healthCheckOption,
                       hostOption, noDemoDataOption});
    parser.process(app);

    if (parser.isSet(verifyBackupOption)) {
        if (parser.optionNames().size() != 1) {
            std::fputs("--verify-backup must be used on its own\n", stderr);
            return 2;
        }
        const QString error = BackupManager::verifySnapshot(parser.value(verifyBackupOption));
        if (!error.isEmpty()) {
            std::fprintf(stderr, "backup verification failed: %s\n", qPrintable(error));
            return 1;
        }
        std::puts("backup verified: SQLite quick_check, required tables and foreign keys OK");
        return 0;
    }

    quint16 port = 0;
    if (!parsePort(parser.value(portOption), &port)) {
        std::fprintf(stderr, "invalid --port '%s': expected a number between 1 and 65535\n",
                     qPrintable(parser.value(portOption)));
        return 2;
    }

    // v2.7: the health check must run before any database is touched -
    // it probes a REMOTE server, and inside the container the real
    // server already owns the SQLite file.
    if (parser.isSet(healthCheckOption)) {
        const bool probeTls = parser.isSet(tlsCertOption) && parser.isSet(tlsKeyOption);
        return runHealthCheck(parser.value(hostOption), port, probeTls) ? 0 : 1;
    }

    // Invalid retention must not silently prune to a single generation.
    bool keepOk = false, intervalOk = false;
    const int keep = parser.value(backupKeepOption).toInt(&keepOk);
    const int minutes = parser.value(backupIntervalOption).toInt(&intervalOk);
    if (!keepOk || keep < 1 || !intervalOk || minutes < 1 ||
        minutes > BackupManager::MaxIntervalMinutes) {
        std::fprintf(
            stderr,
            "invalid backup options: --backup-keep must be positive; --backup-interval must be 1..%d minutes\n",
            BackupManager::MaxIntervalMinutes);
        return 2;
    }
    Logger::instance().configure(parser.value(logFileOption),
                                 Logger::levelFromString(parser.value(logLevelOption)));
    AuditLog::instance().configure(parser.value(auditFileOption));

    DataBaseHandler &db = DataBaseHandler::instance();
    const QString dbPath = parser.isSet(dbOption) ? parser.value(dbOption)
                                                  : QCoreApplication::applicationDirPath() +
                                                        QStringLiteral("/iut_food.db");
    if (!db.openDataBase(dbPath)) {
        LOG_ERROR("server", QString("failed to open database: %1").arg(dbPath));
        return 1;
    }
    if (!db.createTables()) {
        LOG_ERROR("server", "failed to create tables");
        return 1;
    }
    if (parser.isSet(noDemoDataOption))
        LOG_INFO("server", "--no-demo-data: a fresh database stays empty");
    else
        seedDemoData(db); // no-op unless the database is fresh
    if (!bootstrapAdmin(db))
        return 1;
    warnAboutDemoCredentials(db);

    Server server(&db);
    const bool tlsRequested = parser.isSet(tlsCertOption) || parser.isSet(tlsKeyOption);
    if (tlsRequested) {
        if (!parser.isSet(tlsCertOption) || !parser.isSet(tlsKeyOption)) {
            LOG_ERROR("server", "--tls-cert and --tls-key must be used together.");
            return 1;
        }
        if (!server.enableTls(parser.value(tlsCertOption), parser.value(tlsKeyOption))) {
            LOG_ERROR("server", "failed to load the TLS certificate and key - aborting.");
            return 1;
        }
    } else {
        LOG_WARNING("server", "TLS is OFF: passwords and session tokens cross the network "
                              "in cleartext. Generate a certificate with "
                              "scripts/generate_certs.sh and pass --tls-cert/--tls-key; "
                              "the desktop client connects with TLS by default.");
    }
    if (!server.listen(QHostAddress::Any, port)) {
        LOG_ERROR("server",
                  QString("failed to start on port %1: %2").arg(port).arg(server.errorString()));
        return 1;
    }

    LOG_INFO("server", QString("listening on port %1 %2 | database: %3")
                           .arg(port)
                           .arg(server.isTlsEnabled() ? QStringLiteral("(TLS enabled)")
                                                      : QStringLiteral("(plain TCP)"),
                                dbPath));
    if (parser.isSet(logFileOption))
        LOG_INFO("server", QString("log file: %1").arg(parser.value(logFileOption)));
    if (parser.isSet(auditFileOption))
        LOG_INFO("server", QString("audit file: %1").arg(parser.value(auditFileOption)));

    // v2.7: optional Prometheus scrape endpoint.  Plain HTTP on purpose
    // (scraping runs on an internal network); see docs/METRICS.md.
    MetricsServer metrics(&server);
    if (parser.isSet(metricsPortOption)) {
        quint16 metricsPort = 0;
        if (!parsePort(parser.value(metricsPortOption), &metricsPort)) {
            LOG_ERROR("server", QString("invalid --metrics-port '%1': expected 1..65535")
                                    .arg(parser.value(metricsPortOption)));
            return 2;
        }
        if (!metrics.listen(QHostAddress::Any, metricsPort)) {
            LOG_ERROR("server", QString("failed to open the metrics port %1: %2")
                                    .arg(metricsPort)
                                    .arg(metrics.errorString()));
            return 1;
        }
        LOG_INFO("server",
                 QString("Prometheus metrics on http://0.0.0.0:%1/metrics").arg(metricsPort));
    }

    // v2.5: rolling backups.  The manager owns a QTimer on this event
    // loop; it takes a baseline snapshot right away and then one every
    // --backup-interval minutes, keeping --backup-keep generations.
    BackupManager backups(&app);
    if (parser.isSet(backupDirOption)) {
        backups.configure(dbPath, parser.value(backupDirOption), minutes, keep);
        QObject::connect(&backups, &BackupManager::backupFinished,
                         [](bool ok, const QString &message) {
                             if (ok)
                                 LOG_INFO("backup", QString("snapshot written: %1").arg(message));
                             else
                                 LOG_WARNING("backup", QString("snapshot failed: %1").arg(message));
                         });
        backups.start();
    }

    // v2.4: graceful shutdown.  Ctrl+C / SIGTERM / docker stop flip an
    // atomic flag; this watcher performs the real work on the event
    // loop - stop accepting, say goodbye to the clients, flush, exit.
    installStopHandlers();
    QTimer stopWatcher;
    QObject::connect(&stopWatcher, &QTimer::timeout, [&app, &server, &stopWatcher, &backups] {
        if (!g_stopRequested.load())
            return;
        stopWatcher.stop();
        LOG_INFO("server", "shutdown signal received - closing listener");
        server.close();                                  // stop accepting new connections
        server.disconnectClients();                      // polite goodbye to the connected ones
        QTimer::singleShot(150, &app, [&app, &backups] { // let the goodbye bytes flush
            // v2.5: one final snapshot so the backup trail ends on a
            // fresh copy even when the server is stopped early.  A
            // no-op (false) when backups were never configured.
            backups.backupNow();
            LOG_INFO("server", "shutdown complete");
            app.quit();
        });
    });
    stopWatcher.start(200);

    return app.exec();
}
