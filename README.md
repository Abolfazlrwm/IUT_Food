<div align="center">

<img src="docs/images/hero.webp" alt="IUT-Food" width="220"/>

# IUT-Food

**A campus food-ordering system built with Qt / C++17 — client, TCP server and SQLite, working end-to-end.**

[![CI](https://github.com/Abolfazlrwm/IUT_Food/actions/workflows/ci.yml/badge.svg)](https://github.com/Abolfazlrwm/IUT_Food/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/Abolfazlrwm/IUT_Food?include_prereleases&logo=github)](https://github.com/Abolfazlrwm/IUT_Food/releases)
[![Docker image](https://img.shields.io/badge/container-ghcr.io%2Fabolfazlrwm%2Fiut--food--server-2496ED?logo=docker&logoColor=white)](https://github.com/Abolfazlrwm/IUT_Food/pkgs/container/iut-food-server)
![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C?logo=cplusplus&logoColor=white)
![Qt](https://img.shields.io/badge/Qt-%E2%89%A55.15%20%7C%206.x-41CD52?logo=qt&logoColor=white)
![License](https://img.shields.io/badge/License-MIT-green.svg)
![Platform](https://img.shields.io/badge/platform-Linux%20%7C%20Windows%20%7C%20macOS-lightgrey)

*The UI is Persian, the docs are in English. A short فارسی summary lives at the bottom.*

> A standalone landing page lives at [site/index.html](site/index.html), and it
> is deployed: **[iut-food.vercel.app](https://iut-food.vercel.app)** — the same
> static files, served with the [`vercel.json`](vercel.json) at the root of this
> repository (rewrite `/` to the page, cache the typeface, no tracking, no
> third-party assets). Every asset it references is in this repository.

</div>

---

## What is this?

IUT-Food is a food-ordering platform for university students (built as a software-engineering
course project at Isfahan University of Technology). It ships as two Qt applications:

| App | What it does |
|---|---|
| **`iut-food-client`** (GUI) | Customers browse restaurants, order food, pay from a wallet, redeem coupons, track orders live and chat per order. Restaurant owners manage their profile, menu, weekly plan and incoming orders. Admins watch over users, coupons, orders and live reports. |
| **`iut-food-server`** (console) | A TCP server (newline-delimited JSON) that owns the remote database, authenticates logins, and routes order events to exactly the sessions involved: status changes, chat messages and new-order pushes travel between the order's customer and its restaurant — no one else. |

The client is offline-first: it keeps a local SQLite cache and degrades gracefully when the
server is not running, then syncs through the server whenever it is available.

**One checkout edge case:** applying a coupon starts a server-side preview.
A reply to an older preview cannot change the current total or enable checkout.
If the connection drops, the code stays available to edit and the unconfirmed
discount is not applied. The [Qt widget test](tests/checkoutpreview_tests.cpp)
replays stale, matching and interrupted responses using a local peer.
[Why keep a local cache?](docs/adr/0001-tls-and-offline-first-client.md)

## Try it in 60 seconds

```bash
git clone https://github.com/Abolfazlrwm/IUT_Food.git
cd IUT_Food
scripts/run_demo.sh # builds if needed, seeds a fresh demo DB, starts server + client
```

The script parks your real database aside, waits for the server's built-in
`--healthcheck` probe to say *healthy* and puts the launcher on screen —
closing the client stops the demo and restores your data. Variants:
`--tls` (encrypted session), `--metrics` (Prometheus on :9101),
`--no-client` (headless). The full click-by-click tour lives in
[docs/DEMO.md](docs/DEMO.md):

![demo](docs/images/demo.gif)

## Screenshots

| Launcher | Customer workspace |
|---|---|
| ![launcher](docs/screenshots/01_launcher.webp) | ![client](docs/screenshots/03_client.webp) |

| Menu with favorites | Checkout with coupon + wallet |
|---|---|
| ![menu](docs/screenshots/05_menu.webp) | ![checkout](docs/screenshots/06_checkout.webp) |

| Dark mode | Live order tracking |
|---|---|
| ![dark](docs/screenshots/11_client_dark.webp) | ![tracking](docs/screenshots/08_tracking.webp) |

| Wallet page | Admin panel with coupon manager |
|---|---|
| ![wallet](docs/screenshots/07_profile_wallet.webp) | ![admin](docs/screenshots/09_admin.webp) |

| Voice search (desktop, offline) | Admin audit trail tab |
|---|---|
| ![voice search](docs/screenshots/14_voice_search.webp) | ![audit tab](docs/screenshots/15_admin_audit.webp) |

| Admin server-health tab | Editable cart (v2.18) |
|---|---|
| ![server health](docs/screenshots/13_admin_server.webp) | ![cart](docs/screenshots/16_cart_popup.webp) |

## Features

**Ordering.** Customers search and filter restaurants (instant, ZWNJ-tolerant
search inside the list and inside every menu), manage a cart, pay from a wallet
or cash, redeem percent/fixed coupons, track orders through the live
`placed → confirmed → shipped → delivered` pipeline, chat inside the order's
private room, rate and reorder. Checkout can also target a future pickup slot:
at least 30 minutes ahead, at most a week out, validated by the server and shown
on every dashboard. Since v2.12 the reservation is checked against the
restaurant's weekly meal plan — the campus suites' signature idea: a dish the
kitchen does not serve that weekday is refused with the day's Persian name, and
the plan itself is published and read inside the app.

**Pay no more than the receipt.** Since 2.19, checkout compares the price you
confirmed with the server's current total before writing the order. A price
increase asks you to review the cart again; a lower price is charged as usual.
A coupon covering the entire meal now produces a zero-total receipt, not an
error or a wallet debit. Update the **server first** to enable the price limit.

**Cancellations that give the money back.** Since v2.18 a kitchen can reject a
pending order and a customer can cancel one that has not been accepted yet,
both behind a confirmation. The cancellation settles the order in the same
database transaction: a wallet payment is refunded (exactly what was debited,
never twice — it is computed from the order's own ledger), the coupon use is
released, the refund shows up in the wallet history, and both parties are told
the amount. `cancelled` is terminal, so refunded money can never be "un-refunded".

**Accounts you can actually secure.** Since v2.18 every role can change its
password (Settings → تغییر رمز عبور): the server requires the current password,
applies one shared policy to every new password, counts wrong attempts toward the
login lockout and signs the account's other devices out. Blocking, deleting or
disapproving an account ends its live sessions immediately, and the server warns
at every start while the published demo admin password still works.

**Push notifications that make a sound.** Since v2.15 the client stops being
silent about the events it already receives: the kitchen's dashboard — which
used to drop the server's validated `new_order_notification` push on the
floor — refreshes itself, names the buyer on the status bar and rings a
rising three-note chime, while the customer's status updates and chat replies
ring a softer two-note figure. The server never echoes a session's own action
back, so a chime always means somebody else did something you care about. A
settings-menu switch mutes the chimes (remembered across runs), the WAV
assets are synthesized by `scripts/make_sounds.py`, and Qt Multimedia stays
an optional link — the server-only container builds without it.

**Kitchen voice search, all offline.** Since v2.16 the search field carries a
mic button (desktop builds): speak the dish, and the clip is transcribed
locally by whisper.cpp (pinned v1.9.6, statically linked) into the exact
search the keyboard would have run — the audio never leaves the machine. The
decoder is biased with the menu itself: dish and kitchen names ride along as
the ASR initial prompt, and a one-letter miss is snapped to the closest menu
word ("فیتزا" searches as "پیتزا"), while unrelated speech stays raw in the
field. The one-time ~75 MiB model download happens on first use (or point the
dialog at a local `.bin` for a fully offline install); larger models improve
Persian accuracy without a rebuild. The Android build and the server-only
container compile the feature out — those pipelines ship exactly what 2.15
shipped.

**Private order rooms.** Since v2.13 every order has exactly one chat room and
its members are fixed: the buyer and the kitchen. The server refuses outsiders
with `forbidden`, names the sender itself (a client-supplied `sender` field is
ignored), validates the new-order announcement against the database row before
pushing it, and delivers status changes only to the two parties involved — in a
multi-restaurant deployment, one cafeteria's traffic never reaches another.

**Roles.** Restaurant owners edit profile and menu, publish their weekly plan
(a dishes × weekdays grid, closed days simply stay unticked) and work a
confirm → ship dashboard with the reserved pickup column. Admins manage users
(block / unblock / delete), approve restaurants, run the coupon manager, read
four live Qt Charts reports and export any of them plus the order browser to
CSV (RFC 4180, UTF-8 BOM so Persian survives Excel). Since v2.16 the audit
trail the server writes since v2.5 is a first-class admin tab — newest-first,
50/200/1000-record limits, CSV export — and the users/orders tables narrow
instantly as the admin types, with a live n-of-m counter. A server-health tab
reads uptime, sessions, connections, TLS usage, served / rate-limited requests
and auth failures live, with an opt-in 5-second auto-refresh.

**Platform.** Real-time push over the TCP wire; offline-first local SQLite;
dark and light themes switched live; bundled Vazirmatn typeface and a
fully right-to-left UI. The client connects with TLS out of the box —
certificate errors stay fatal unless the demo self-signed consent box is
explicitly ticked. Passwords are salted PBKDF2-HMAC-SHA256 (pre-v2.1 hashes
migrate transparently); sessions are 256-bit tokens with a 30-minute sliding
idle lifetime; per-connection rate limiting, account lockout after five
consecutive failed logins, rotating file logs, graceful shutdown, rolling
`VACUUM INTO` backups and a JSONL audit trail of every security-relevant
event. `--metrics-port` serves Prometheus counters and the Docker image
ships a `HEALTHCHECK` driven by the `ping` probe.

**Deployment.** One tag builds native artifacts for four platforms — Windows
zip, Linux tarball + self-contained deb, macOS dmg, Android APK — each
checksummed, icon-embedded and carrying a bilingual START-HERE. The same
sources also build a Docker image.

## Architecture

```mermaid
flowchart LR
    subgraph client["iut-food-client (Qt Widgets)"]
        UI["GUI windows\n(customer / restaurant / admin)"]
        NM["NetworkManager\nsingleton TCP client"]
        DB[("local SQLite cache\niut_food.db")]
        UI --> NM
        UI --> DB
    end

    subgraph server["iut-food-server (QCoreApplication)"]
        SRV["Server (QTcpServer)\nnotification router"]
        CH["ConnectionHandler\n1 per client"]
        SM["SessionManager\n256-bit tokens"]
        SDB[("server.db")]
        SRV --> CH
        CH --> SM
        CH --> SDB
    end

    NM -- "newline-delimited JSON\nport 1234\nsession token" --> SRV
    SRV -- "responses + push notifications" --> NM
```

**Order lifecycle** (canonical states, shown in Persian in the UI):

```mermaid
stateDiagram-v2
    [*] --> pending : customer checks out
    pending --> confirmed : restaurant accepts
    confirmed --> shipped : restaurant ships
    shipped --> delivered : customer confirms receipt
    delivered --> [*] : rating + review
    pending --> cancelled : rejected / insufficient wallet
```

The full JSON command reference lives in [`docs/PROTOCOL.md`](docs/PROTOCOL.md).
How this stacks up against the campus food-automation suites and the delivery
apps is written down honestly in [`docs/COMPARISON.md`](docs/COMPARISON.md) —
what they do better, what this project does better, and what was borrowed.

## Database

Ten tables — `users` (customers, restaurants and admins in one table with a `role`
column + wallet `balance`), `foods`, `orders` (with discount/coupon/payment and
the reserved pickup slot), `order_items` (with a denormalised food-name snapshot
so history survives menu edits), `restaurants` (server-sync cache), `reviews`,
`wallet_transactions`, `coupons`, `favorites` and `meal_plans` (schema v5):

```mermaid
erDiagram
    users ||--o{ foods : "owns menu"
    users ||--o{ orders : "places / receives"
    orders ||--|{ order_items : "contains"
    orders ||--o| reviews : "rated by"
    users ||--o{ wallet_transactions : "wallet log"
    users ||--o{ favorites : "bookmarks"
    users ||--o{ meal_plans : "weekly plan"
    coupons ||..o{ orders : "discounts"
```

## Build

### Prerequisites

- **Qt 5.15+ or Qt 6.2+** with the modules `Widgets`, `Network`, `Sql`, `Charts`
  - WebP icons require the **Qt Image Formats** module (bundled in standard Qt installs)
- **CMake ≥ 3.16** (recommended) *or* qmake (any Qt Creator version)

### Option A — CMake (recommended)

```bash
git clone https://github.com/Abolfazlrwm/IUT_Food.git
cd IUT_Food
cmake --preset linux-release # windows-release on Windows; plain
                                      # "cmake -B build" also works
cmake --build build/linux-release -j

# run the server (terminal 1)
./build/linux-release/iut-food-server
# run the client (terminal 2)
./build/linux-release/iut-food-client
```

### Option B — qmake / Qt Creator

Open `IUT-Food.pro` in Qt Creator *Configure Project* build & run. It builds both
`src/client/client.pro` and `src/server/server.pro`.

> **Windows:** run the server from a terminal (`iut-food-server.exe`), then the client.
> Both executables must be able to reach `127.0.0.1:1234`.

### Option C — Docker (server)

Pull the image CI already builds, healthchecks and publishes:

```bash
docker pull ghcr.io/abolfazlrwm/iut-food-server:v2.19.0 # or :latest
docker run -d -p 1234:1234 -v iut-food-data:/data \
  ghcr.io/abolfazlrwm/iut-food-server:v2.19.0
```

Or build it yourself from these sources:

```bash
docker compose up # builds the image and serves on 1234 with a named volume
```

The compose stack also bind-mounts `./audit` into the container (v2.14), so the
server admin reads the JSONL audit trail right on the host — `./audit/audit.jsonl`,
with any tool, no `docker compose exec` detour.

The image is a two-stage build (distro Qt 6 toolchain slim runtime with only the
server and its Qt libraries) and is built *and* smoke-tested inside CI on every push.
The [`publish-ghcr.yml`](.github/workflows/publish-ghcr.yml) workflow healthchecks
the container once more and publishes it as
[ghcr.io/abolfazlrwm/iut-food-server](https://github.com/Abolfazlrwm/IUT_Food/pkgs/container/iut-food-server)
as a manifest list carrying **linux/amd64 and linux/arm64** (built on native
runners, no emulation) with the version tag and `latest`.

You can audit what you pulled *without* Docker or a registry login:
`scripts/verify_image.py` walks the OCI index anonymously, checks both
architectures' config blobs against the expected version label, and
confirms the entrypoint runs the server on port 1234 and exposes it:

```bash
python3 scripts/verify_image.py v2.19.0 v2.19.0
```

### Option D — ready-made builds (Windows, Linux, macOS, Android)

Every release ships native artifacts built by CI from the tagged sources,
each with a SHA-256 checksum. Grab them from
[Releases](https://github.com/Abolfazlrwm/IUT_Food/releases/latest):

| Platform | Artifact | What's inside |
|---|---|---|
| Windows 10/11 x64 | `IUT-Food-<v>-windows-x64.zip` | one folder: `IUT-Food Client.cmd` + `IUT-Food Server.cmd` launchers on top, `runtime/` with the binaries + Qt DLLs, `docs/`, `licenses/`, bilingual `START-HERE.txt` |
| Linux x64 | `IUT-Food-<v>-linux-x64.tar.gz` | one folder: `iut-food-client` + `iut-food-server` on top, `docs/`, `licenses/`, optional `desktop/` menu-entry installer, `START-HERE.txt` (needs the distro Qt 6 runtime) |
| Linux x64, Debian/Ubuntu | `iut-food_<v>_amd64.deb` | client + server with bundled Qt under `/opt/iut-food`, menu entry and icon — **no system Qt needed** |
| macOS | `IUT-Food-<v>-macos.dmg` | the client `.app` carrying the brand icon (unsigned: right-click → *Open* on first launch) |
| Android 8.0+ (arm64) | `IUT-Food-<v>-android-arm64.apk` | the client with the branded launcher icon, release-signed since 2.13.1 (debug-signed on older tags — uninstall before upgrading); install + server connection in `docs/ANDROID.md` |

Every desktop archive extracts into one folder that explains itself:
the two executables on top, documentation and licenses in their own
folders, and a bilingual `START-HERE.txt` (English + فارسی) that walks
through the two-command demo — server first, client second, log in with
`admin / admin123`. On Windows the top level shows only the two
double-click launchers; the Qt runtime they point at lives in `runtime/`.
The Windows executables, the macOS bundle, the deb and the APK all carry
the same brand icon (regenerate the set with
`scripts/make_brand_assets.py`).

The Android client and the macOS bundle store their SQLite database in the
per-user app-data directory; Windows and Linux stay portable
(database next to the binary) so `run_demo.sh` keeps working unchanged.

## Quick tour (2 minutes)

1. Start `iut-food-server` (keeps running — it prints every connection).
2. Start `iut-food-client`.
3. **سفارش غذا** → log in with `demo_customer` / `123456`.
4. Show restaurants → pick **پیتزا پاردیس** → add dishes → cart → checkout.
5. At checkout type coupon **`WELCOME20`** → watch 20 % come off, then pay from the wallet.
6. A live **tracking window** opens — start a **second** client instance →
   **پنل رستوران** → log in with `pizza_pardis` / `123456` → confirm & ship the order →
   watch the tracker jump steps in the first window instantly. Open the order in
   the profile and say hi — the kitchen sees it in its own گفت‌وگو tab, and a
   third client logged in as another restaurant sees neither side.
7. Profile → **کیف پول** → top up, check the transaction log; open an old order → **سفارش دوباره**.
8. **پنل مدیریت** (any client) → manage users, create coupons, render the live charts.
9. In a restaurant panel, open **برنامه هفتگی منو** and tick the dishes each
   weekday serves; then in checkout tick **رزرو برای زمان دیگر** and pick a
   day the plan does not serve — the order is refused with the day's name.

### Demo accounts (seeded automatically on first run)

| Role | Username | Password | Extra |
|---|---|---|---|
| Admin | `admin` | `admin123` | coupon manager |
| Customer | `demo_customer` | `123456` | wallet pre-charged with 200,000 تومان |
| Restaurants | `kebab_hafez`, `pizza_pardis`, `burger_bam` | `123456` | the first two publish a weekly plan |

Demo coupons: `WELCOME20` (20 % off, min 100,000) and `IUT50` (50,000 تومان off, min 250,000).

### Server options

```
iut-food-server [--port 1234] [--db server.db]
iut-food-server --tls-cert certs/server.crt --tls-key certs/server.key # TLS mode
iut-food-server --log-file logs/server.log --log-level info # rotating logs
iut-food-server --backup-dir backups --backup-interval 60 # snapshots
iut-food-server --audit-file audit/audit.jsonl # audit trail
IUT_FOOD_BOOTSTRAP_ADMIN_PASSWORD='…' iut-food-server --no-demo-data # production start
```

**Production start (v2.18).** A fresh database is seeded with the demo
accounts above — `admin/admin123` included — unless the server runs with
`--no-demo-data`. On such an empty database the first admin is created from
the environment: `IUT_FOOD_BOOTSTRAP_ADMIN_PASSWORD` (and optionally
`IUT_FOOD_BOOTSTRAP_ADMIN_USER`, default `admin`). The variable is only used
while the database has no admin at all, and a password that fails the policy
(8+ characters, not the username, not a common password) stops the server
with an explanation. Every start that still finds `admin/admin123` working
logs a security warning. In Docker:

```bash
docker run -d -p 1234:1234 -v iut-food-data:/data \
  -e IUT_FOOD_BOOTSTRAP_ADMIN_PASSWORD='choose-a-long-one' \
  ghcr.io/abolfazlrwm/iut-food-server:latest \
  --port 1234 --db /data/iut_food.db --no-demo-data --tls-cert … --tls-key …
```

See [SECURITY.md](SECURITY.md#deployment-checklist) for the full checklist.

TLS demo in one line: `sh scripts/generate_certs.sh` creates a self-signed
localhost certificate, the server then accepts encrypted connections on the
same port, and the client login dialog gets a **رمزگذاری TLS** switch
(see [PROTOCOL.md §12](docs/PROTOCOL.md)).

Logging: without a `--log-file` the server logs to stderr as before;
with one, every line is mirrored into a size-rotated file (5 MiB per generation, 3 generations kept as `server.log.1`, `server.log.2`). Levels:
`debug` (per-request lines with durations), `info` (connections, handshakes,
shutdown), `warning` (rate-limit rejections, oversize frames), `error`. A
`SIGTERM` / Ctrl+C / `docker stop` ends the process gracefully: the
listener closes, connected clients receive a final `server_shutdown`
note, and the exit code stays 0.

Operations: `--backup-dir <dir>` turns on rolling snapshots — a
`VACUUM INTO` baseline at start-up, one every `--backup-interval` minutes
(default 60), and a final one during shutdown, with the newest
`--backup-keep` (default 5) generations kept as
`iut_food-backup-YYYYMMDD-HHMMSS-zzz.db`. The server builds each snapshot
in a private staging directory, checks it and only then publishes its name
and rotates older generations. A failed copy or check leaves previous backups
in place. Use a dedicated writable directory **per database**; do not put
unrelated databases under automatically generated backup names. Invalid
retention or interval values stop startup instead of silently pruning to one file.

**Checking a backup before a server upgrade** (current source; not in the
v2.19.0 binaries): run `iut-food-server --verify-backup /path/to/snapshot.db`
on a completed, standalone snapshot. It exits 0 only when SQLite's `quick_check`
passes, the ten application tables are present, and no foreign-key violations
are found. It neither starts a listener nor migrates, seeds or repairs the file.
A missing, empty, corrupt or sidecar-dependent file exits 1. Never use this mode
on a live database; **do not delete sidecars** to make a check pass.

For a recovery rehearsal, copy a verified snapshot to a **new, isolated path**
and check known orders and wallet balances there before a real cutover. Do not
replace a running database. A structural check does not prove that a snapshot
is recent or that its business data matches expectations. Keep an off-host copy
with restricted access: backups contain the same personal data as the server.

The companion `--audit-file <file>` appends one compact JSON object per
security-relevant event — logins (successes **and** failures), admin
moderation, coupon management, wallet movements and placed orders — each
with the actor, the peer address and the amounts or ids involved
([PROTOCOL.md §14](docs/PROTOCOL.md) lists the full record set); the file
is plain JSON Lines, rotated at 5 MiB with 3 generations kept.  In the
docker-compose stack the trail lands on the host in `./audit/audit.jsonl`
(v2.14 bind mount), so the admin can read or ship it without entering the
container.

Observability: `--metrics-port <port>` serves the same counters in
the [Prometheus text format](docs/METRICS.md) — build info, uptime,
sessions, connections, TLS usage, served / rejected requests and auth
failures — so Grafana, alert rules and capacity dashboards read the
server without an admin login. The Docker image ships a `HEALTHCHECK`
driven by the `--healthcheck` probe (a `ping` round trip), so
`docker ps` reports a green `healthy` state.

## Tests

### Unit tests — Qt Test suites

The business rules are covered by Qt Test suites that run against a scratch SQLite
database (and one suite against the official RFC vectors):

| Suite | Covers |
|---|---|
| `passwordhasher_tests` | PBKDF2-HMAC-SHA256 against the **official RFC vectors**, salt uniqueness, tampering rejection |
| `ratelimiter_tests` | token-bucket burst, refill, cap and flood shedding |
| `loginthrottle_tests` | five-failure lockout, cooldown expiry, per-account isolation, no lock extension under flood; failure decay, bounded table, a flood cannot evict a running lock |
| `session_tests` | 256-bit token minting, sliding expiry, logout revocation, sweeping, store cap, per-account revocation and rename |
| `wallet_tests` | atomic payment, overdraw rejection, transaction audit log |
| `coupon_tests` | percent/amount math, min-order, expiry, usage limits |
| `orders_tests` | canonical status machine, item snapshots, cancel path, reservation rules + scheduled-order round trip, the batched history query + its index |
| `checkoutpreview_tests` | checkout controls during coupon preview, delayed replies and disconnection (real widgets, offscreen) |
| `refund_tests` | cancellation refunds exactly what was paid, exactly once; cash moves nothing; the coupon use is released; `cancelled` is terminal |
| `mealplan_tests` | Saturday-based weekday mapping, plan replacement, per-day lookup, malformed-plan rejection, cascade cleanup |
| `users_tests` | registration/login, blocking, transparent legacy-hash migration, account state, password change, login timing parity for unknown users |
| `validation_tests` | menu/coupon/profile input rules, coupon expiry normalization, reservation time zones, the password policy |
| `tls_tests` | TLS handshake against the bundled certificate, encrypted login/wallet round-trip, a chat room round-trip over TLS, plain-text clients rejected |
| `logger_tests` | level filtering, size-based rotation generations, stderr-only fallback, level parser |
| `backup_tests` | verified snapshots, safe retention, lock contention, refusal of invalid copies, preservation of the running database and last good generation |
| `audit_tests` | JSONL record shape, rotation generations, disabled mode |
| `metrics_tests` | Prometheus text format shape, live gauges, real HTTP 200/404/405/431 round trips, abandoned-request cleanup, idle timeout |
| `csv_tests` | RFC 4180 quoting, CRLF rows, UTF-8 BOM (and the Qt BOM-decoder gotcha), Persian text |
| `handshake_tests` | ping/pong with version, login version fields, outdated-client warning (real server) |
| `chatroom_tests` | per-order chat rooms against a real server: outsiders refused and hearing nothing, server-stamped sender names, validated + targeted order announcements, private status pushes, message length rules |
| `accountsecurity_tests` | against a real server: moderation revokes live sessions and closes connections, out-of-band blocks bite on the next request, no self-moderation, profile rename rules, password change signs other devices out |

`server_cli_tests` (ctest, needs Python 3) drives the real server binary through its
command line: port validation, `--no-demo-data`, the first-admin bootstrap and the
demo-credential warning.

```bash
ctest --test-dir build --output-on-failure
# or, with the presets:
ctest --preset linux-release
```

### End-to-end smoke test — wire protocol and checkout regressions

`scripts/smoke_test.py` speaks the wire protocol against a running server and exercises
**all 36 server commands** — login and session tokens, filters, menu, ordering, the weekly
plan, status pushes, the per-order chat rooms, reviews, wallet, coupons and user
administration, cancellation refunds and password changes — **plus a dedicated security
section**: unauthenticated/forged tokens, revoked sessions of blocked accounts,
foreign wallets and profiles, the admin role matrix, server stats and logout revocation,
connection-flood and oversize-frame guards. When the server runs with `--audit-file`,
the suite also asserts the audit trail itself: real records arrive newest-first, this
run's money and moderation events are all present, and `get_audit_log` honors and clamps
its limit.

```bash
./build/iut-food-server --audit-file audit.jsonl & # audit trail on: the suite asserts real records
python3 scripts/smoke_test.py

# the same suite over an encrypted channel:
./build/iut-food-server --tls-cert certs/server.crt --tls-key certs/server.key \
  --audit-file audit-tls.jsonl &
python3 scripts/smoke_test.py --tls
```

### Test coverage — 85% of the server and data layer

`gcovr` measures `src/common` + `src/server` under a Release build with
`--coverage`, and the measurement deliberately includes the wire paths:
the Qt Test suites and the command-line suite run first, then the full
smoke suite speaks TCP *and* TLS to the instrumented server, so the
connection handler counts what the network actually exercises (89% of
`connectionhandler.cpp`; `databasehandler.cpp` 79%; total **85%** line
coverage, 2517 of 2939 lines, as measured by CI for v2.18).  Release, not Debug: the Debug build
asserts mid-shutdown, which would lose the counters of exactly the
graceful-goodbye path the probe measures.

Reproduce it locally in three commands:

```bash
cmake -B build-coverage -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_FLAGS=--coverage -DCMAKE_EXE_LINKER_FLAGS=--coverage
cmake --build build-coverage -j"$(nproc)" && ctest --test-dir build-coverage
# ... start the server from build-coverage and run scripts/smoke_test.py
# against it (plain + TLS), then:
gcovr --root . --filter 'src/common/' --filter 'src/server/' --txt-summary
```

CI re-measures on every push — the `coverage` job publishes the total
into the run summary and uploads the full HTML + Cobertura report as
the `coverage-report` artifact.

### Performance

`scripts/benchmark.py` drives 50 concurrent client connections and records every
round trip (scratch database, read-mostly workload). The record of the previous
measurement era is kept in `docs/benchmark-results-baseline.json`, and the
current record in `docs/benchmark-results.json`, so the chart always compares
two honestly labeled snapshots instead of a single one:

| Record | Measured | Throughput | p50 | p90 | p95 | p99 |
|---|---|---|---|---|---|---|
| `v2.13.0` | CI runner, `workflow_dispatch` run 46841149478 (2026-12-02) | 367 req/s | 3.5 ms | 7.6 ms | 9.7 ms | 13.2 ms |
| `v2.4.0 — WAL + prepared-statement reuse` | its own measurement era | 407 req/s | 1.1 ms | 1.6 ms | 1.9 ms | 2.8 ms |

![benchmark](docs/images/benchmark.webp)

The two rows are read side by side, not pitted against each other: the v2.4.0
record was measured on its own sandbox, the v2.13.0 record on the shared CI
runner, and the server has since grown per-order rooms, meal-plan checks and
wider audit work on the hot paths. Both live in the same 2-core event-loop
ceiling; the honest conclusion is that none of the added features pushed the
data layer out of shape. The numbers can be regenerated at any tag — the
`benchmark` workflow job measures the checked-out tree and uploads the raw
JSON with the version it actually measured.

Logins intentionally cost one PBKDF2 derivation on the server (~30 ms each); the
`max` tail in the chart is the initial 50-client login stampede draining the
single-threaded event loop.

The GitHub Actions workflow builds both targets on **Ubuntu and Windows** on every push,
runs `ctest` and the smoke test on both, runs the **whole smoke suite a second time over
TLS** on Ubuntu, and builds + smoke-tests the Docker image in its own job. A separate
release workflow attaches portable Windows and Linux artifacts to every `v*` tag.

## Project structure

```
IUT-Food/
├── src/
│ ├── common/ # shared data layer (SQLite, models, status machine, demo seed, version.h)
│ ├── client/ # Qt Widgets GUI (customer, restaurant, admin) + TCP client
│ └── server/ # console TCP server (per-order notification routing + JSON dispatch)
├── resources/ # qrc: WebP icons + bundled Vazirmatn fonts
├── fonts/ # Vazirmatn (SIL OFL 1.1)
├── docs/
│ ├── PROTOCOL.md # full JSON protocol reference
│ ├── ARCHITECTURE.md # module map, request lifecycle, security model
│ ├── DEMO.md # the 60-second demo tour
│ ├── COMPARISON.md # field notes against the campus suites and delivery apps
│ ├── METRICS.md # Prometheus scrape config + PromQL recipes
│ ├── images/ # hero banner + demo animation (WebP/GIF)
│ └── screenshots/ # real app screenshots (WebP)
├── scripts/
│ ├── run_demo.sh # one-command demo: build + seed + server + client
│ ├── smoke_test.py # end-to-end protocol test
│ ├── server_cli_test.py # the server's command line (run by ctest)
│ ├── benchmark.py # latency / throughput harness
│ ├── bench_order_history.py # focused get_my_orders latency probe
│ ├── screenshot_driver.cpp # offscreen capture driver for the docs
│ └── convert_screenshots.py # PNG → WebP for the gallery
├── tests/ # Qt Test suites (run with ctest)
├── Dockerfile # two-stage server image (+ docker-compose.yml)
├── CMakePresets.json # linux-release / linux-debug / linux-asan / windows-release
├── .clang-format # style + tidy baseline
├── .github/workflows/ # CI (Ubuntu + Windows build, sanitizers, docker) + release pipeline
└── CMakeLists.txt # two targets: iut-food-client, iut-food-server
```

## Roadmap

- [x] Wallet & coupon system, live order tracking, dark/light themes (v2.0)
- [x] Salted password hashing with transparent legacy migration (v2.1)
- [x] Session-token authentication with role & ownership enforcement (v2.2)
- [x] TLS transport for remote deployments (v2.3)
- [x] Rotating file logger, graceful shutdown, WAL-based database tuning (v2.4)
- [x] Rolling SQLite backups and a JSONL audit trail (v2.5)
- [x] Live server-health tab, CMake presets (v2.6; `--no-demo-data` was documented here but only implemented in v2.18)
- [x] Prometheus /metrics endpoint and the Docker HEALTHCHECK (v2.7)
- [x] One-command demo and the desktop UX polish (v2.8)
- [x] Windows zip, Linux tarball + deb, macOS DMG and Android APK from one tag (v2.9)
- [x] Account lockout + instant search, borrowed from the campus comparison pass (v2.10)
- [x] Scheduled reservations with pickup slots (v2.11)
- [x] Weekly meal plans the reservations aim at (v2.12)
- [x] Per-order chat rooms and targeted order notifications (v2.13)
- [x] The Android emulator E2E: the client boots, renders and logs the admin in on a real device in CI (v2.17)
- [x] Production hardening: session revocation, password change, cancellation refunds, `--no-demo-data` + admin bootstrap, bounded throttles (v2.18)
- [ ] WebSocket transport option
- [ ] Telegram bot for order notifications

## Contributing

Issues and PRs are welcome — this is a student project that is meant to be poked at.
See [CONTRIBUTING.md](CONTRIBUTING.md); please keep the build green (CI runs the smoke
test) and match the existing code style (4 spaces, `QStringLiteral`, documented classes).

## License

- Project code: **MIT** — see [LICENSE](LICENSE).
- [Vazirmatn font](https://github.com/rastikerdar/vazirmatn): SIL Open Font License 1.1.

---

<div align="center">

## پروژه

**IUT-Food** یک سامانه سفارش غذای دانشگاهی است که با Qt و C++17 ساخته شده:
کلاینت گرافیکی برای مشتری، رستوران و مدیر + سرور TCP با ارسال لحظه‌ای وضعیت سفارش‌ها و چت.
کیف پول و کد تخفیف و رهگیری زندهٔ سفارش از نسخهٔ ۲ اضافه شده‌اند؛ بعداً لاگ چرخشی،
پشتیبان‌گیری و گزارش حسابرسی، معیارهای Prometheus، بسته‌های بومی برای ویندوز/لینوکس/مک/اندروید،
قفل حساب پس از ورودهای ناموفق، جستجوی زنده و رزرو سفارش برای زمان آینده به آن اضافه شدند.
از نسخهٔ ۲.۱۲ هر رستوران «برنامه هفتگی» خود را منتشر می‌کند و رزروها با همان برنامه کنترل می‌شوند.
از نسخهٔ ۲.۱۳ گفت‌وگوی هر سفارش یک اتاق خصوصی است: پیام‌ها و رویدادهای سفارش فقط بین مشتری و رستوران
همان سفارش رد و بدل می‌شود، نام فرستنده را سرور ثبت می‌کند و هیچ نفر سومی پیام‌ها را نمی‌بیند.
از نسخهٔ ۲.۱۴ جست‌وجوی غذا سراسری روی سیم است و از نسخهٔ ۲.۱۵ اعلان‌ها صدا دارند: آشپزخانه با زنگ
رسیدن سفارش، مشتری با زنگ تغییر وضعیت و پیام — با یک کلید ساده برای بی‌صدا کردن.
رابط کاربری کاملاً فارسی و راست‌به‌چپ است و داده‌های نمونه در اولین اجرا ساخته می‌شوند.

 اگر این پروژه برایتان مفید بود، یک ستاره بزنید!

</div>
