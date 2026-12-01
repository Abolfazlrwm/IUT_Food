#ifndef LOGINTHROTTLE_H
#define LOGINTHROTTLE_H

#include <QHash>
#include <QString>

//! Account-level login throttle: after \p maxFailures consecutive failed
//! logins for the same username, that account stops answering login
//! attempts for \p cooldownMs.  Complements the per-connection
//! RateLimiter (which sheds floods arriving over one socket) - this one
//! stops a patient attacker who hops between connections from grinding
//! away at one account, the way the university food-automation servers
//! have always done.
//!
//! The clock is injected (nowMs), so the behaviour is deterministic and
//! directly unit-testable like the rest of the small policy classes.
//!
//! Design notes:
//!   - a successful login resets the failure counter (people mistype);
//!   - attempts made DURING a cooldown do not extend it, so the lock
//!     always expires and nobody is locked out forever;
//!   - unknown usernames are counted exactly like known ones, so the
//!     throttle itself leaks nothing about which accounts exist.
class LoginThrottle
{
public:
    struct Verdict
    {
        bool blocked = false;    //!< deny the attempt before touching the db
        qint64 retryAfterMs = 0; //!< valid when blocked: remaining cooldown
    };

    explicit LoginThrottle(int maxFailures = 5, qint64 cooldownMs = 10 * 60 * 1000)
        : m_maxFailures(maxFailures), m_cooldownMs(cooldownMs)
    {
    }

    //! Should a login attempt for \p username be refused right now?
    Verdict verdict(const QString &username, qint64 nowMs)
    {
        const auto it = m_state.constFind(username);
        if (it == m_state.constEnd())
            return {};
        if (it->lockedUntilMs > nowMs)
            return {true, it->lockedUntilMs - nowMs};
        return {};
    }

    //! Bookkeeping after the login attempt has been evaluated.
    void recordResult(const QString &username, bool success, qint64 nowMs)
    {
        if (success) {
            m_state.remove(username); // a hit resets the count
            return;
        }
        Attempt &attempt = m_state[username];
        if (attempt.lockedUntilMs > nowMs)
            return; // failing while locked must not extend the lock
        ++attempt.failures;
        if (attempt.failures >= m_maxFailures) {
            attempt.lockedUntilMs = nowMs + m_cooldownMs;
            attempt.failures = 0; // after the cooldown the account starts clean
        }
    }

private:
    struct Attempt
    {
        int failures = 0;
        qint64 lockedUntilMs = 0;
    };
    QHash<QString, Attempt> m_state;
    int m_maxFailures;
    qint64 m_cooldownMs;
};

#endif // LOGINTHROTTLE_H
