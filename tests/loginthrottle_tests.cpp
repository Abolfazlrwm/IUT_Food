//! Unit tests for the account-level login throttle.
#include <QtTest>

#include "loginthrottle.h"

class LoginThrottleTests : public QObject
{
    Q_OBJECT

private slots:
    //! A handful of typos must never lock anybody out.
    void mistakesBelowThresholdAreFree()
    {
        LoginThrottle throttle(5, 10 * 60 * 1000);
        for (int i = 0; i < 4; ++i) {
            QVERIFY(!throttle.verdict("ali", 1000).blocked);
            throttle.recordResult("ali", false, 1000);
        }
        QVERIFY(!throttle.verdict("ali", 1000).blocked);
    }

    //! The maxFailures-th failure starts the cooldown; the very next
    //! attempt is refused with the remaining time.
    void thresholdFailureStartsTheLock()
    {
        LoginThrottle throttle(5, 10 * 60 * 1000);
        for (int i = 0; i < 5; ++i) {
            QVERIFY(!throttle.verdict("ali", 2000).blocked);
            throttle.recordResult("ali", false, 2000);
        }
        const LoginThrottle::Verdict verdict = throttle.verdict("ali", 3000);
        QVERIFY(verdict.blocked);
        QCOMPARE(verdict.retryAfterMs, 10 * 60 * 1000 - 1000);
    }

    //! A successful login wipes the counter - the realistic
    //! "typo, retyped, logged in" pattern.
    void successResetsTheCounter()
    {
        LoginThrottle throttle(5, 10 * 60 * 1000);
        for (int i = 0; i < 4; ++i)
            throttle.recordResult("ali", false, 1000);
        throttle.recordResult("ali", true, 2000);
        for (int i = 0; i < 4; ++i)
            throttle.recordResult("ali", false, 3000);
        QVERIFY(!throttle.verdict("ali", 3000).blocked); // 4 failures, not 8
    }

    //! The lock expires on its own and the account starts clean again.
    void cooldownExpires()
    {
        LoginThrottle throttle(3, 5 * 60 * 1000);
        for (int i = 0; i < 3; ++i)
            throttle.recordResult("ali", false, 0);
        QVERIFY(throttle.verdict("ali", 4 * 60 * 1000).blocked);
        QVERIFY(!throttle.verdict("ali", 5 * 60 * 1000).blocked);
    }

    //! Hammering the account while it is locked must not extend the
    //! lock - it always expires (no permanent denial of service).
    void failingWhileLockedDoesNotExtend()
    {
        LoginThrottle throttle(2, 60 * 1000);
        throttle.recordResult("ali", false, 0);
        throttle.recordResult("ali", false, 0);            // locked until 60'000
        for (qint64 t = 1000; t < 60'000; t += 1000)
            throttle.recordResult("ali", false, t);        // a patient flood
        QVERIFY(!throttle.verdict("ali", 60'000).blocked); // still expires
    }

    //! Lockouts are per username; one attacked account never blocks
    //! its neighbours.
    void accountsAreIndependent()
    {
        LoginThrottle throttle(2, 60 * 1000);
        throttle.recordResult("ali", false, 0);
        throttle.recordResult("ali", false, 0);
        QVERIFY(throttle.verdict("ali", 1000).blocked);
        QVERIFY(!throttle.verdict("mahsa", 1000).blocked);
        QVERIFY(!throttle.verdict("ali_reza", 1000).blocked);
    }

    //! Server defaults: five failures, ten minutes - the numbers the
    //! protocol documentation and the client message quote.
    void serverDefaultsMatchTheProtocolDoc()
    {
        LoginThrottle throttle;
        for (int i = 0; i < 5; ++i)
            throttle.recordResult("demo_customer", false, 0);
        const LoginThrottle::Verdict verdict = throttle.verdict("demo_customer", 1);
        QVERIFY(verdict.blocked);
        QCOMPARE(verdict.retryAfterMs, 10 * 60 * 1000 - 1);
    }
};

QTEST_MAIN(LoginThrottleTests)
#include "loginthrottle_tests.moc"
