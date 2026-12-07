# Security Policy

## Supported versions

| Version | Support |
|---|---|
| 2.19.x | current — fixes and security patches |
| 2.18.x | does not enforce a client-approved checkout total; upgrade the server and clients for that guarantee |
| 2.17.x | security fixes only — upgrade: blocked accounts keep working sessions and cancelled wallet orders are not refunded before 2.18 |
| ≤ 2.16.x | unsupported — upgrade; the pre-2.4 wire protocol is fine, but releases before 2.4 lack the tuned/audited data layer and releases before 2.2 have **no session authentication at all** |

## Security posture (what actually ships)

These are real, tested properties — see `tests/` and `scripts/smoke_test.py`
for the verification:

- **Session-token authentication** (v2.2): every protocol command except
  `login` requires a server-minted 256-bit token (OS CSPRNG) with a
  30-minute sliding idle lifetime; `logout` revokes it. Roles and
  ownership are enforced per command — a client-sent `user_id` is never
  trusted.
- **Sessions end with the account** (v2.18): the account behind a token
  is re-checked on every request; blocking, deleting or disapproving an
  account revokes its tokens and closes its open connections, and a
  password change signs the account's other devices out.
- **Password changes** (v2.18): `change_password` requires the current
  password, counts failures toward the login lockout and applies one
  policy to every new password (8–128 characters, not the username, not
  a single repeated character, not a top-of-the-list password).
- **No account enumeration by timing** (v2.18): a login for an unknown,
  blocked or unapproved username costs the same PBKDF2 run as a wrong
  password on a real account.
- **Bounded abuse bookkeeping** (v2.18): the account lockout table decays
  and is capped without ever evicting a running lock; the metrics
  listener caps request heads at 8 KiB and drops idle connections.
- **Hardened password storage** (v2.1): PBKDF2-HMAC-SHA256 with a 16-byte
  random salt per user and 30,000 iterations, constant-time comparison,
  and a transparent in-place upgrade of the pre-2.1 unsalted hashes.
- **Transport encryption, opt-in** (v2.3): start the server with
  `--tls-cert/--tls-key` and the whole protocol travels inside
  TLS 1.2/1.3; plain-text clients are rejected during the handshake, and
  CI runs the full smoke suite a second time over TLS.
- **Protocol guards**: per-connection token-bucket rate limiting, a
  64 KiB frame cap, prepared statements for every query.
- **Audit trail** (v2.5): `--audit-file` appends one JSON object per
  security-relevant event (logins and failures, moderation, wallet
  movements, placed orders) — `jq` is already a working report.
- **Backups**: scheduled `VACUUM INTO` snapshots with retention, plus a final
  snapshot on graceful shutdown. On `main`, each staged snapshot passes SQLite
  page, application-table and foreign-key checks before publication and pruning.
  Limit write access to the backup directory to the server account; keep a
  separate directory per database and a restricted off-host copy.

## Deployment checklist

Before a server is reachable by anyone but you:

1. **Start from an empty database without demo data** —
   `--no-demo-data`, with the first admin created from the environment:
   `IUT_FOOD_BOOTSTRAP_ADMIN_PASSWORD` (optionally
   `IUT_FOOD_BOOTSTRAP_ADMIN_USER`). A fresh database started *without*
   that flag contains the published `admin/admin123` account; the server
   logs a warning on every start while it still works. If you started
   from demo data, change every demo password (Settings → تغییر رمز عبور,
   or the `change_password` command) or delete the demo accounts.
2. **Turn TLS on** (`--tls-cert/--tls-key`) with a certificate your
   clients can verify; leave the self-signed consent switch off.
3. **Keep `--metrics-port` internal** — it is plain HTTP by design.
4. **Enable `--audit-file` and `--backup-dir`**, and keep both outside
   the container's writable layer (the compose file mounts volumes).

## Known limitations

- **Without `--tls-cert/--tls-key`, credentials travel in the clear** —
  the wire protocol is newline-delimited JSON over plain TCP, so run TLS
  for anything beyond a localhost demo.
- The TLS story assumes a **self-signed or private PKI demo**; there is
  no certificate pinning on the client beyond the explicit "I trust this
  self-signed certificate" consent switch.
- **Accounts are created in the client's local database.** Registration
  has no wire command: a new account exists on the server only when the
  client and the server share the database file (the same-machine demo).
  Checkout, order status changes, reviews and password changes do go
  through the server.
- **PBKDF2 runs 30,000 iterations**, below current OWASP guidance for
  PBKDF2-HMAC-SHA256 (600,000). The stored format records the count, so
  it can be raised with a rehash-on-login; the cost is that the server is
  single-threaded and every login's derivation runs on its event loop.
- `delete_user` cascades through the account's orders, reviews, menu and
  wallet history and cannot be undone (the admin console asks first);
  block the account instead when the history matters.
- Admin endpoints return unbounded lists (no pagination) — fine for a
  campus, not for ten-thousand-row tables.
- The repository carries a self-signed **localhost certificate
  fixture** under `tests/certs/` (cert + key).  It exists so the TLS
  test suite and the CI smoke-over-TLS leg are reproducible without
  generating anything; it protects loopback test traffic only and is
  not a secret.  For any real run, mint fresh demo certificates with
  `sh scripts/generate_certs.sh`.

## Reporting a vulnerability

This is a student project, but real bugs deserve real reports. If you find a
security-relevant issue (SQL injection, authentication bypass, wallet
overdraw, protocol abuse…), please open a
[private security advisory](https://github.com/Abolfazlrwm/IUT_Food/security/advisories/new)
or email the address on the [GitHub profile](https://github.com/Abolfazlrwm) —
please **do not** open a public issue for exploitable problems.

If you want a fix acknowledged, include the protocol exchange that
triggers the issue (`scripts/smoke_test.py` is a good template for
crafting one).
