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
//!     throttle itself leaks nothing about which accounts exist;
//!   - v2.18: failures decay - a counter whose last failure is older
//!     than the cooldown starts over, so four typos spread over a month
//!     no longer turn the fifth into a lockout;
//!   - v2.18: the table is bounded.  Every distinct username an attacker
//!     tries used to leave an entry behind forever (unbounded memory
//!     growth on a long-running server).  Stale entries are pruned -
//!     periodically by the server and whenever the cap is reached - and
//!     an entry whose lock is still running is never evicted, so a flood
//!     of throwaway usernames cannot reset a victim's lockout.
class LoginThrottle
{
public:
    struct Verdict
    {
        bool blocked = false;    //!< deny the attempt before touching the db
        qint64 retryAfterMs = 0; //!< valid when blocked: remaining cooldown
    };

    explicit LoginThrottle(int maxFailures = 5, qint64 cooldownMs = 10 * 60 * 1000,
                           int maxTracked = 10000)
        : m_maxFailures(maxFailures), m_cooldownMs(cooldownMs),
          m_maxTracked(maxTracked > 0 ? maxTracked : 1)
    {
    }

    //! Should a login attempt for \p username be refused right now?
    Verdict verdict(const QString &username, qint64 nowMs) const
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
        if (!m_state.contains(username) && m_state.size() >= m_maxTracked) {
            prune(nowMs);
            // Still full: every entry is either locked or fresh.  Evict
            // the stalest unlocked one; when all of them are locked, the
            // new username simply goes untracked (the per-connection rate
            // limiter still applies) rather than freeing a running lock.
            if (m_state.size() >= m_maxTracked && !evictStalestUnlocked(nowMs))
                return;
        }
        Attempt &attempt = m_state[username];
        if (attempt.lockedUntilMs > nowMs)
            return; // failing while locked must not extend the lock
        if (attempt.failures > 0 && nowMs - attempt.lastFailureMs > m_cooldownMs)
            attempt.failures = 0; // the earlier failures are too old to count
        ++attempt.failures;
        attempt.lastFailureMs = nowMs;
        if (attempt.failures >= m_maxFailures) {
            attempt.lockedUntilMs = nowMs + m_cooldownMs;
            attempt.failures = 0; // after the cooldown the account starts clean
        }
    }

    //! Drops every entry that no longer influences a verdict: its lock
    //! (if any) has expired and its last failure is older than the
    //! cooldown, so the next attempt would start from zero anyway.
    //! Returns the number of entries removed.
    int prune(qint64 nowMs)
    {
        int removed = 0;
        for (auto it = m_state.begin(); it != m_state.end();) {
            if (isStale(*it, nowMs)) {
                it = m_state.erase(it);
                ++removed;
            } else {
                ++it;
            }
        }
        return removed;
    }

    //! Number of usernames currently tracked (tests and metrics).
    int trackedCount() const { return int(m_state.size()); }

private:
    struct Attempt
    {
        int failures = 0;
        qint64 lockedUntilMs = 0;
        qint64 lastFailureMs = 0;
    };

    bool isStale(const Attempt &attempt, qint64 nowMs) const
    {
        return attempt.lockedUntilMs <= nowMs && nowMs - attempt.lastFailureMs > m_cooldownMs;
    }

    bool evictStalestUnlocked(qint64 nowMs)
    {
        auto victim = m_state.end();
        for (auto it = m_state.begin(); it != m_state.end(); ++it) {
            if (it->lockedUntilMs > nowMs)
                continue; // never free a running lock
            if (victim == m_state.end() || it->lastFailureMs < victim->lastFailureMs)
                victim = it;
        }
        if (victim == m_state.end())
            return false;
        m_state.erase(victim);
        return true;
    }

    QHash<QString, Attempt> m_state;
    int m_maxFailures;
    qint64 m_cooldownMs;
    int m_maxTracked;
};

#endif // LOGINTHROTTLE_H
