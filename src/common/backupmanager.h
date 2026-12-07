#ifndef BACKUPMANAGER_H
#define BACKUPMANAGER_H

#include <QObject>
#include <QString>
#include <QTimer>
#include <limits>

//! Rolling SQLite snapshots for a long-running server (v2.5).  Every
//! interval the manager runs SQLite's `VACUUM INTO` against the live
//! database - the statement takes a consistent read snapshot, so the
//! backup is always a valid, fully compacted database even while
//! orders are being written in WAL mode.
//!
//! Files land in the configured directory as
//!   iut_food-backup-YYYYMMDD-HHMMSS-zzz.db
//! and only the newest \p keepFiles generations survive; pruning runs
//! after every successful snapshot, so the directory size is bounded.
//!
//! The manager opens its own short-lived SQLite connection per backup
//! instead of touching DataBaseHandler's connection, which keeps the
//! unit tests free of global state.  A backup that fails (unwritable
//! directory, missing file) is logged and simply skipped - a failed
//! backup must never take the food server down.
class BackupManager : public QObject
{
    Q_OBJECT

public:
    explicit BackupManager(QObject *parent = nullptr) : QObject(parent) {}

    static constexpr int MaxIntervalMinutes = (std::numeric_limits<int>::max)() / 60000;

    //! \p dbPath may be empty (backups disabled).  \p keepFiles has a
    //! floor of 1 so a bad value can never wipe the directory.
    void configure(const QString &dbPath, const QString &directory, int intervalMinutes,
                   int keepFiles)
    {
        m_dbPath = dbPath;
        m_dir = directory;
        m_intervalMinutes = qBound(1, intervalMinutes, MaxIntervalMinutes);
        m_keepFiles = qMax(1, keepFiles);
    }

    //! Writes one snapshot and prunes old generations.  Returns false
    //! (with \p error filled in) when backups are disabled or the
    //! VACUUM failed; the destination path is returned via \p outPath.
    //! Every failure also lands in lastError(), so the backupFinished
    //! signal never carries an empty message.
    bool backupNow(QString *outPath = nullptr, QString *error = nullptr);

    //! Inspect a completed standalone snapshot, never the running database.
    //! Returns an empty string on success, otherwise a diagnostic without row data.
    static QString verifySnapshot(const QString &path);

    //! Starts the periodic timer on the server's event loop.  One
    //! snapshot is taken immediately so a fresh deployment starts with
    //! a baseline instead of waiting a full interval.
    void start()
    {
        auto *timer = new QTimer(this);
        timer->setInterval(m_intervalMinutes * 60 * 1000);
        connect(timer, &QTimer::timeout, this, &BackupManager::backupDue);
        timer->start();
        const bool ok = backupNow(); // baseline snapshot for fresh deploys
        emit backupFinished(ok, ok ? m_lastPath : m_lastError);
    }

    QString lastPath() const { return m_lastPath; }
    QString lastError() const { return m_lastError; }

signals:
    //! Emitted after every snapshot attempt; \p ok is false on failure
    //! and \p message carries either the new path or the error text.
    void backupFinished(bool ok, const QString &message);

private slots:
    void backupDue()
    {
        const bool ok = backupNow();
        emit backupFinished(ok, ok ? m_lastPath : m_lastError);
    }

private:
    void pruneOldGenerations(const QString &publishedPath);

    QString m_dbPath;
    QString m_dir;
    int m_intervalMinutes = 60;
    int m_keepFiles = 5;
    QString m_lastPath;
    QString m_lastError;
};

#endif // BACKUPMANAGER_H
