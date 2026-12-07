# IUT-Food architecture

A map of how the two applications are built, how a request travels from
a button click to a database row, and which security boundaries sit in
between.  The wire itself is specified in [PROTOCOL.md](PROTOCOL.md);
this document explains the *why* behind the modules.

## Bird's-eye view

```mermaid
flowchart TB
    subgraph client["iut-food-client — one process, three roles"]
        LAUNCH["MainWindow launcher\nroutes by role"]
        CUST["Client workspace\ncustomer"]
        REST["RestaurantWindow\nowner"]
        ADM["AdminPanel\nadmin"]
        CART["ShoppingCart +\nCheckoutDialog"]
        UI["menu / list dialogs,\ntracker, profile"]
        LAUNCH --> CUST & REST & ADM
        CUST --> CART --> UI
    end

    subgraph core["iutfood_core (static lib, shared)"]
        DBH["DataBaseHandler\nSQLite + prepared stmts"]
        SEED["DemoData seeder"]
        HASH["PasswordHasher\nPBKDF2-HMAC-SHA256"]
        VER["version.h\nsingle release string"]
    end

    subgraph net["NetworkManager (singleton)"]
        SOCK["QTcpSocket / QSslSocket"]
        TOKEN["session token +\nrequest parking queue"]
    end

    subgraph server["iut-food-server — QCoreApplication"]
        LISTEN["Server (QTcpServer)"]
        CH["ConnectionHandler\nnewline-framed JSON"]
        SESS["SessionManager\n256-bit sliding tokens"]
        RL["RateLimiter\ntoken bucket / socket"]
        DIS["command dispatch\n(role + ownership checks)"]
        MET["MetricsServer\nPrometheus /metrics"]
        BK["BackupManager\nVACUUM INTO snapshots"]
        AUD["AuditLog\nJSONL trail"]
        LOG["Logger\nrotating file"]
        SDB[("SQLite server.db")]
        LISTEN --> CH --> DIS --> SDB
        CH --> SESS & RL
        DIS --> MET & AUD
        BK --> SDB
        LOG --> CH
    end

    SOCK -- "JSON lines · port 1234 · TLS 1.2/1.3 optional" --> LISTEN
    CUST & REST & ADM --> NETVIEW["NetworkManager"]
    NETVIEW --> SOCK
    core --> client
    core --> server
```

## Modules and responsibilities

| Module | Lives in | Responsibility |
|---|---|---|
| `DataBaseHandler` | `src/common` | The only place that speaks SQL. Owns the SQLite connection, schema creation and in-place migrations (v1/v2), prepared-statement cache, WAL tuning. |
| `DemoData` | `src/common` | Seeds restaurants, menus, wallet balances, coupons and the three demo accounts — only when the database is fresh; `--no-demo-data` skips it. |
| `PasswordHasher` | `src/common` | Salted PBKDF2-HMAC-SHA256; transparent one-time upgrade of legacy unsalted hashes at login. |
| `version.h` | `src/common` | The single release string; CMake parses it, every binary and the About dialog read it — one line to bump a release. |
| `NetworkManager` | `src/client` | Singleton TCP client. Newline-delimited JSON, TLS option, session-token attachment, and a parking queue so panels can fire queries before the login round-trip finishes. Since v2.8 it also exposes the server-announced release. |
| `Server` / `ConnectionHandler` | `src/server` | `QTcpServer` accepts; one handler per connection reads frames, rate-limits, enforces the session, dispatches commands and routes per-order notifications. Since v2.13 the routing is targeted: chat and order events travel only between the order's customer and its restaurant (server-wide pushes remain for `server_shutdown`). |
| `SessionManager` | `src/common` | 256-bit random tokens, 30-minute sliding idle lifetime, role per session, store cap; revocation on logout, per account (moderation, password change) and rename propagation (v2.18). |
| `LoginThrottle` | `src/common` | Five-strikes account lockout shared by every connection; failures decay, the table is bounded and pruned every minute (v2.18). |
| `PasswordPolicy` | `src/common` | The one rule for every new password (registration, `change_password`, the first-admin bootstrap) - v2.18. |
| `RateLimiter` | `src/server` | Token bucket per connection; bursts shed with a `rate_limited` error before they reach the dispatch. |
| `MetricsServer` | `src/server` | One-shot HTTP/1.0 responder on `--metrics-port`; the same counters the admin health tab reads. |
| `BackupManager` / `AuditLog` / `Logger` | `src/server` | Rolling `VACUUM INTO` snapshots, JSONL security trail, size-rotated log file — all owned by the server event loop. |
| GUI windows | `src/client` | Launcher, customer workspace, restaurant dashboard, admin console. The client is offline-first: every mutation hits the local SQLite first and the server is informed / queried opportunistically. |

## Life of a request

1. **Click** — a dialog calls `NetworkManager::sendJson({"command": "get_menu", ...})`.
2. **Session** — the manager appends the session token (or parks the
   request in `m_pendingBeforeSession` if the login round-trip is still
   in flight; the queue is flushed the moment the token arrives).
3. **Wire** — compact JSON + `\n` over `QTcpSocket`, or `QSslSocket`
   when the login dialog's TLS switch was ticked.
4. **Gate** — the server's `ConnectionHandler` reads a frame, applies
   the rate limiter and the 64 KiB cap, checks the session token and
   its role, re-checks that the account behind the token is still
   active (v2.18), then dispatches. Ownership is checked server-side: a
   client-sent `user_id` is never trusted.
5. **Data** — `DataBaseHandler` runs a prepared statement; wallet moves
   run inside a transaction (payment → order row, or nothing; since
   v2.18 a cancellation refunds the payment and releases the coupon in
   the same transaction as the status change).
6. **Answer + push** — the reply goes back on the same socket;
   order events are additionally delivered to exactly the sessions
   involved (v2.13): `order_status_update_notification` and
   `new_chat_message_notification` reach the order's customer and its
   restaurant, which is what makes the live tracker move in the
   customer's window while the rest of the campus stays oblivious.
7. **Client lands** — `NetworkManager` re-emits typed signals
   (`restaurantsReceived`, `orderStatusUpdated`, `operationResult`,
   `serverVersionReceived`); windows update in place, no polling.

## Security model

| Boundary | Mechanism |
|---|---|
| Passwords at rest | salted PBKDF2-HMAC-SHA256 (RFC-vector-tested), transparent legacy migration |
| Passwords in use | `change_password` (current password required, shared lockout, other devices signed out); policy for every new password; unknown usernames pay the same PBKDF2 cost as real ones (no timing oracle) - v2.18 |
| Sessions | 256-bit tokens, sliding 30-min expiry; revoked on logout, on block/delete/disapproval and on a password change from another device (a disconnect alone does not revoke) |
| Authorization | role per session + ownership checks in every command; admin commands gated separately; the account behind a token is re-checked on every request (v2.18) |
| Transport | plaintext TCP for the trusted campus LAN, opt-in TLS 1.2/1.3 (`--tls-cert/--tls-key`), self-signed consent only for demos |
| Abuse | per-connection token-bucket rate limiting, 64 KiB frame cap, bounded account lockout, login audit failures; the metrics listener caps request heads (8 KiB) and drops idle sockets (v2.18) |
| Bootstrap | a fresh database gets the demo data unless the server runs with `--no-demo-data`; production creates its first admin from `IUT_FOOD_BOOTSTRAP_ADMIN_PASSWORD`; every start warns while `admin/admin123` still works (v2.18) |
| Forensics | JSONL audit trail of logins, moderation, wallet moves and placed orders |
| Ops | parameterised SQL only; canonical order-state machine; WAL + `synchronous=NORMAL` |

## Threading model

Deliberately single-threaded: one Qt event loop per process, all I/O
asynchronous (sockets, `QTimer`-driven backups).  No locks exist in the
codebase because no state is shared across threads; the ~400 req/s
ceiling of the 2-core benchmark is the cost of that simplicity, and the
PBKDF2 logins (~30 ms each) are the intentional slow path.  The
database is opened in `WAL` mode so the demo's two processes (client
cache + server) never block each other.

## Build layout

- `CMakeLists.txt` builds `iutfood_core` (static), `iutfood_client`
  (GUI app) and `iut-food-server` (console app); `CMakePresets.json`
  adds `linux-release`, `linux-debug`, `linux-asan` (ASan+UBSan, the CI
  sanitizer leg) and `windows-release`.
- `IUT-Food.pro` / `client.pro` / `server.pro` keep the qmake/Qt Creator
  path alive for students on course machines.
- `scripts/smoke_test.py` (wire protocol in plain mode with a shutdown
  probe, and over TLS), `tests/` (Qt Test suites, including the headless
  checkout widget test), `scripts/server_cli_test.py` (the server's command line,
  run by ctest) and the Docker image healthcheck all verify the same
  contract from different directions — CI runs all of them on every push.
- `scripts/run_demo.sh` is the fastest loop: build-if-needed, seed,
  healthcheck-wait, launch — see [DEMO.md](DEMO.md).
