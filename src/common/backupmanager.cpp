#include "backupmanager.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>
#include <QUrl>
#include <QVariant>

#include <algorithm>
#include <cstdio>

namespace {

// Queries and database handles must both die before removeDatabase().
template <typename Operation>
QString readDatabase(const QString &path, const QString &options, Operation operation)
{
    const QString name = QStringLiteral("iut-food-backup-") + QUuid::createUuid().toString();
    QString failure;
    {
        auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
        db.setDatabaseName(path);
        db.setConnectOptions(options);
        failure = db.open() ? operation(db) : db.lastError().text();
    }
    QSqlDatabase::removeDatabase(name);
    return failure;
}

// Stage on the same filesystem and use rename, never a copy fallback. The
// directory lock serializes destination allocation, publication and pruning.
bool publish(const QString &from, const QString &to)
{
#ifdef Q_OS_WIN
    return _wrename(from.toStdWString().c_str(), to.toStdWString().c_str()) == 0;
#else
    return std::rename(QFile::encodeName(from).constData(), QFile::encodeName(to).constData()) == 0;
#endif
}

} // namespace

QString BackupManager::verifySnapshot(const QString &path)
{
    const QFileInfo file(path);
    if (!file.isFile() || file.size() == 0)
        return QStringLiteral("snapshot is missing or empty");
    for (const char *suffix : {"-wal", "-shm", "-journal"}) {
        if (QFileInfo::exists(file.canonicalFilePath() + QLatin1String(suffix)))
            return QStringLiteral("expected a closed, standalone snapshot, not a live database");
    }
    // immutable is appropriate only for a completed snapshot: SQLite must not
    // read a changing file this way. It avoids creating even journal sidecars.
    const QString uri =
        QString::fromLatin1(QUrl::fromLocalFile(file.canonicalFilePath()).toEncoded()) +
        QStringLiteral("?immutable=1");
    return readDatabase(
        uri, QStringLiteral("QSQLITE_OPEN_READONLY;QSQLITE_OPEN_URI"),
        [](QSqlDatabase &db) -> QString {
            QSqlQuery q(db);
            if (!q.exec(QStringLiteral("PRAGMA quick_check(1)")) || !q.next() ||
                q.value(0).toString() != QLatin1String("ok"))
                return QStringLiteral("SQLite page integrity check failed");
            if (!q.exec(QStringLiteral(
                    "SELECT count(*) FROM sqlite_master WHERE type='table' AND name IN "
                    "('users','restaurants','foods','orders','order_items','reviews',"
                    "'wallet_transactions','coupons','favorites','meal_plans')")) ||
                !q.next() || q.value(0).toInt() != 10)
                return QStringLiteral("snapshot is missing required IUT-Food tables");
            if (!q.exec(QStringLiteral("PRAGMA foreign_key_check")) || q.next() ||
                q.lastError().isValid())
                return QStringLiteral("foreign key check failed");
            return {};
        });
}

bool BackupManager::backupNow(QString *outPath, QString *error)
{
    if (outPath)
        outPath->clear();
    if (error)
        error->clear();
    const auto fail = [this, error](const QString &message) {
        m_lastError = message;
        if (error)
            *error = message;
        return false;
    };
    if (m_dbPath.isEmpty() || m_dir.isEmpty())
        return fail(QStringLiteral("backups disabled: no database or directory"));
    if (!QFileInfo(m_dbPath).isFile())
        return fail(QStringLiteral("source database does not exist: %1").arg(m_dbPath));
    QDir dir(m_dir);
    if (!dir.mkpath(QStringLiteral(".")))
        return fail(QStringLiteral("cannot create backup directory: %1").arg(m_dir));
    QLockFile lock(dir.filePath(QStringLiteral(".iut-food-backup.lock")));
    lock.setStaleLockTime(0); // a large snapshot is not a stale owner
    if (!lock.tryLock(0))
        return fail(QStringLiteral("backup directory is busy or not writable: %1").arg(m_dir));

    QTemporaryDir staging(dir.filePath(QStringLiteral(".iut-food-staging-XXXXXX")));
    if (!staging.isValid())
        return fail(QStringLiteral("cannot create a staging directory in %1").arg(m_dir));
    const QString staged = staging.filePath(QStringLiteral("snapshot.db"));
    const QString failure = readDatabase(
        m_dbPath, QStringLiteral("QSQLITE_OPEN_READONLY"), [&staged](QSqlDatabase &db) -> QString {
            QSqlQuery q(db);
            if (!q.prepare(QStringLiteral("VACUUM INTO :dest")))
                return q.lastError().text();
            q.bindValue(QStringLiteral(":dest"), QFileInfo(staged).absoluteFilePath());
            return q.exec() ? QString() : q.lastError().text();
        });
    if (!failure.isEmpty())
        return fail(QStringLiteral("snapshot creation failed: %1").arg(failure));
    const QString problem = verifySnapshot(staged);
    if (!problem.isEmpty())
        return fail(problem);

    const QString base =
        QStringLiteral("iut_food-backup-") +
        QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"));
    for (int serial = 1; serial <= 999; ++serial) {
        const QString suffix =
            serial == 1 ? QString() : QStringLiteral("-%1").arg(serial, 3, 10, QLatin1Char('0'));
        const QString dest = dir.absoluteFilePath(base + suffix + QStringLiteral(".db"));
        const QFileInfo candidate(dest);
        if (candidate.exists() || candidate.isSymLink())
            continue;
        if (!publish(staged, dest))
            return fail(QStringLiteral("cannot publish snapshot: %1").arg(dest));
        m_lastPath = dest;
        m_lastError.clear();
        if (outPath)
            *outPath = dest;
        pruneOldGenerations(dest);
        return true;
    }
    return fail(QStringLiteral("no unused generation name available"));
}

void BackupManager::pruneOldGenerations(const QString &publishedPath)
{
    // Also recognise the old second-resolution names. Do not count hand-named
    // copies, links, the running database, or the generation just published.
    static const QRegularExpression generation(
        QStringLiteral(R"(^iut_food-backup-[0-9]{8}-[0-9]{6}(?:-[0-9]{3}(?:-[0-9]{3})?)?\.db\z)"));
    const QFileInfo source(QFileInfo(m_dbPath).canonicalFilePath());
    const auto entries = QDir(m_dir).entryInfoList({QStringLiteral("iut_food-backup-*.db")},
                                                   QDir::Files | QDir::NoSymLinks, QDir::Unsorted);
    QFileInfoList older;
    for (const QFileInfo &entry : entries) {
        if (generation.match(entry.fileName()).hasMatch() && entry != source &&
            entry != QFileInfo(publishedPath))
            older.append(entry);
    }
    std::sort(older.begin(), older.end(), [](const QFileInfo &a, const QFileInfo &b) {
        return a.completeBaseName() < b.completeBaseName();
    });
    const int excess = int(older.size()) - (m_keepFiles - 1);
    for (int i = 0; i < excess; ++i) {
        if (!QFile::remove(older.at(i).absoluteFilePath()))
            qWarning() << "Could not prune backup:" << older.at(i).absoluteFilePath();
    }
}
