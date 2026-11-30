<div align="center">

<img src="docs/images/hero.webp" alt="IUT-Food" width="220"/>

# 🍔 IUT-Food

**A campus food-ordering system built with Qt / C++17 — client, TCP server and SQLite, fully working end-to-end.**

[![CI](https://github.com/Abolfazlrwm/IUT_Food/actions/workflows/ci.yml/badge.svg)](https://github.com/Abolfazlrwm/IUT_Food/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/Abolfazlrwm/IUT_Food?include_prereleases&logo=github)](https://github.com/Abolfazlrwm/IUT_Food/releases)
![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C?logo=cplusplus&logoColor=white)
![Qt](https://img.shields.io/badge/Qt-%E2%89%A55.15%20%7C%206.x-41CD52?logo=qt&logoColor=white)
![License](https://img.shields.io/badge/License-MIT-green.svg)
![Platform](https://img.shields.io/badge/platform-Linux%20%7C%20Windows%20%7C%20macOS-lightgrey)

*فارسی? The UI is Persian — the docs below are in English. [پایین را ببینید 👇](#-پروژه)*

</div>

---

## ✨ What is this?

IUT-Food is a food-ordering platform for university students (built as a software-engineering
course project at Isfahan University of Technology). It ships as **two Qt applications**:

| App | What it does |
|---|---|
| **`iut-food-client`** (GUI) | Customers browse restaurants, order food, pay from a wallet, redeem coupons, track orders live and chat. Restaurant owners manage their profile, menu and incoming orders. Admins watch over users, coupons, orders and live reports. |
| **`iut-food-server`** (console) | A TCP server (newline-delimited JSON) that owns the remote database, authenticates logins, and **broadcasts order-status changes, chat messages and new-order events to every connected client in real time**. |

The client is offline-first: it keeps a local SQLite cache and degrades gracefully when the
server is not running, then syncs through the server whenever it is available.

## 🎬 Try it in 60 seconds

```bash
git clone https://github.com/Abolfazlrwm/IUT_Food.git
cd IUT_Food
scripts/run_demo.sh    # builds if needed, seeds a fresh demo DB, starts server + client
```

The script parks your real database aside, waits for the server's built-in
`--healthcheck` probe to say *healthy* and puts the launcher on screen —
closing the client stops the demo and restores your data. Variants:
`--tls` (encrypted session), `--metrics` (Prometheus on :9101),
`--no-client` (headless). The full click-by-click tour lives in
[docs/DEMO.md](docs/DEMO.md):

![demo](docs/images/demo.gif)

## 🖼 Screenshots

| Launcher | Customer workspace |
|---|---|
| ![launcher](docs/screenshots/01_launcher.webp) | ![client](docs/screenshots/03_client.webp) |

| Menu with favorites | Checkout with coupon + wallet |
|---|---|
| ![menu](docs/screenshots/05_menu.webp) | ![checkout](docs/screenshots/06_checkout.webp) |

| 🌙 Dark mode | Live order tracking |
|---|---|
| ![dark](docs/screenshots/11_client_dark.webp) | ![tracking](docs/screenshots/08_tracking.webp) |

| Wallet page | Admin panel with coupon manager |
|---|---|
| ![wallet](docs/screenshots/07_profile_wallet.webp) | ![admin](docs/screenshots/09_admin.webp) |

| 🖥 Admin server-health tab (v2.6) | |
|---|---|
| ![server health](docs/screenshots/13_admin_server.webp) | |

## 🚀 Features

### Ordering experience
- 👤 **Customer** — search & filter restaurants, browse menus, shopping cart, checkout,
  order history, delivery confirmation, star ratings with comments, live chat per order
- 💳 **Wallet** — top up a balance, pay orders from the wallet (transactional, atomic
  deduction, full transaction log), fall back to cash
- 🎟 **Coupon codes** — percent or fixed-amount discounts with minimum-order thresholds,
  usage limits and expiry; admins manage them, customers redeem them at checkout
- 🚦 **Live order tracking** — a real-time pipeline widget (`placed → confirmed → shipped
  → delivered`) that updates in place as the restaurant works on the order
- 📅 **Scheduled reservations (v2.11)** — tick "رزرو برای زمان دیگر" at checkout and pick
  a future pickup slot (30-minute minimum lead, up to a week ahead); the server validates
  the slot, the order row carries it, and the restaurant dashboard + order history show it
- 🔄 **One-click reorder** — push a previous order's dishes back into the cart
- ⭐ **Favorites** — bookmark restaurants and filter the list down to them

### Platform
- 🏪 **Restaurant owner** — login/registration (admin-approved), profile editor,
  full menu CRUD, incoming-order dashboard, one-click *confirm → ship* transitions
- 🛡 **Admin** — credential-gated sign-in, user management (block / unblock / delete),
  restaurant approval workflow, order browser, coupon manager, **four live reports**
  (orders by status, revenue per restaurant, most active restaurants, average rating per
  restaurant) rendered with Qt Charts, a **live server-health tab (v2.6)** that reads
  the admin-only `get_server_stats` command — uptime, sessions, connections, TLS usage,
  served / rate-limited requests and auth failures — and **one-click CSV export (v2.7)**
  for the reports and the order browser (RFC 4180 quoting, UTF-8 BOM so Persian headers
  survive Excel)
- 🌙 **Dark & light themes** — full application-wide stylesheets, switched live from any
  window and persisted across restarts
- 🔌 **Real-time server push** — status changes, chat messages and new-order events are
  broadcast over TCP; every window of every process updates instantly
- 🔒 **TLS transport (default on the client)** — start the server with
  `--tls-cert/--tls-key` and the same newline-delimited JSON travels inside a
  standard TLS 1.2/1.3 channel. The desktop client connects with TLS out of the
  box (uncheck it only for a plaintext demo); certificate errors are fatal
  unless the demo self-signed consent box is ticked, and even then only the
  self-signed error is waived — hostname/expiry failures stay fatal. A server
  started without `--tls-cert/--tls-key` logs a warning and serves plaintext.
  unit suite + CI smoke run verify the encrypted path
- 💾 **Offline-first client** — local SQLite cache; the app is fully usable without the server
- 📜 **Rotating file logging + graceful shutdown (v2.4)** — `--log-file/--log-level` with
  size rotation and level filtering, per-request timing lines, and a clean
  SIGTERM/docker-stop path that says goodbye to clients before exiting
- 🚄 **Tuned SQLite data layer (v2.4)** — WAL journal, `synchronous=NORMAL`, busy timeout
  and prepared-statement reuse cut tail latency by ~20-37% (see the performance section)
- 💾 **Rolling backups + JSONL audit trail (v2.5)** — scheduled `VACUUM INTO`
  snapshots with retention, and one-JSON-object-per-line records of every
  login, moderation, wallet and order event (see the operations section)
- 🚩 **Production-friendly deployment (v2.6)** — `--no-demo-data` starts a fresh
  database empty (no demo accounts, no pre-charged wallets), CMake presets give
  every platform a one-line configure, and the client launcher has an About
  dialog that names the running release
- 📊 **Prometheus metrics + Docker health (v2.7)** — `--metrics-port 9101` serves the
  counters in the Prometheus text format (`docs/METRICS.md` has the scrape config and
  PromQL recipes), `--healthcheck` lets the container report its own liveness via the
  unauthenticated `ping` command, and the compose stack wires both in
- 🪟 **Product-grade desktop UX (v2.8)** — the status bar permanently pins the link
  state (with a `🔒TLS` badge on encrypted sessions) **and the exact server release the
  login handshake announced** — the v2.7 wire field finally reaches the user, and the
  server's `outdated_client` warning surfaces too; `F1` opens About, `Ctrl+Q` quits,
  `Ctrl+F` jumps into search, tooltips explain every toolbar action and titles carry
  the release; a one-command demo (`scripts/run_demo.sh`) boots the whole product
- 🌱 **Self-seeding demo data** — first launch creates restaurants, menus, orders, a review,
  wallet balance and coupons, so every screen has content immediately
- 🎨 **Bundled Vazirmatn typeface** + full right-to-left UI — Persian renders identically on
  Windows, Linux and macOS (no more broken Tahoma)
- 🔒 **Authenticated protocol** — every command except `login` and the `ping` probe
  requires a server-minted
  256-bit session token (30-minute sliding idle lifetime, `logout`, per-session role);
  wallets, orders, profiles and menus are ownership-checked against the session, so a
  client-sent `user_id` is never trusted.  Since v2.7 logins announce
  `server_version` and can flag an outdated `client_version`
- 🔑 **Hardened auth** — salted PBKDF2-HMAC-SHA256 password hashing with a transparent
  one-time upgrade of pre-v2.1 unsalted hashes; per-connection rate limiting (token bucket)
  and a 64 KiB message cap on the wire
- 💾 **Parameterised SQL everywhere**, canonical order-state machine, smooth schema
  migration (v1/v2 databases upgrade in place)

## 🏗 Architecture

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
        SRV["Server (QTcpServer)\nbroadcast hub"]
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
Wondering how this stacks up against the campus food-automation suites
and the delivery apps?  [`docs/COMPARISON.md`](docs/COMPARISON.md) has
the honest field notes - what they do better, what we do better, and
what v2.10 borrowed from them.

## 🗄 Database

Nine tables — `users` (customers, restaurants and admins in one table with a `role`
column + wallet `balance`), `foods`, `orders` (with discount/coupon/payment columns),
`order_items` (with a denormalised food-name snapshot so history survives menu edits),
`restaurants` (server-sync cache), `reviews`, plus the v2 tables `wallet_transactions`,
`coupons` and `favorites`:

```mermaid
erDiagram
    users ||--o{ foods : "owns menu"
    users ||--o{ orders : "places / receives"
    orders ||--|{ order_items : "contains"
    orders ||--o| reviews : "rated by"
    users ||--o{ wallet_transactions : "wallet log"
    users ||--o{ favorites : "bookmarks"
    coupons ||..o{ orders : "discounts"
```

## 📦 Build

### Prerequisites

- **Qt 5.15+ or Qt 6.2+** with the modules `Widgets`, `Network`, `Sql`, `Charts`
  - WebP icons require the **Qt Image Formats** module (bundled in standard Qt installs)
- **CMake ≥ 3.16** (recommended) *or* qmake (any Qt Creator version)

### Option A — CMake (recommended)

```bash
git clone https://github.com/Abolfazlrwm/IUT_Food.git
cd IUT_Food
cmake --preset linux-release          # windows-release on Windows; plain
                                      # "cmake -B build" also works
cmake --build build/linux-release -j

# run the server (terminal 1)
./build/linux-release/iut-food-server
# run the client (terminal 2)
./build/linux-release/iut-food-client
```

### Option B — qmake / Qt Creator

Open `IUT-Food.pro` in Qt Creator → *Configure Project* → build & run. It builds both
`src/client/client.pro` and `src/server/server.pro`.

> **Windows:** run the server from a terminal (`iut-food-server.exe`), then the client.
> Both executables must be able to reach `127.0.0.1:1234`.

### Option C — Docker (server)

```bash
docker compose up          # builds the image and serves on 1234 with a named volume
```

The image is a two-stage build (distro Qt 6 toolchain → slim runtime with only the
server and its Qt libraries) and is built *and* smoke-tested inside CI on every push.

### Option D — ready-made builds (Windows, Linux, macOS, Android)

Every release ships native artifacts built by CI from the tagged sources,
each with a SHA-256 checksum.  Grab them from
[Releases](https://github.com/Abolfazlrwm/IUT_Food/releases/latest):

| Platform | Artifact | What's inside |
|---|---|---|
| Windows 10/11 x64 | `IUT-Food-<v>-windows-x64.zip` | one tidy folder: `IUT-Food Client.cmd` + `IUT-Food Server.cmd` launchers on top, `runtime/` with the binaries + Qt DLLs, `docs/`, `licenses/`, bilingual `START-HERE.txt` |
| Linux x64 | `IUT-Food-<v>-linux-x64.tar.gz` | one tidy folder: `iut-food-client` + `iut-food-server` on top, `docs/`, `licenses/`, optional `desktop/` menu-entry installer, `START-HERE.txt` (needs the distro Qt 6 runtime) |
| Linux x64, Debian/Ubuntu | `iut-food_<v>_amd64.deb` | client + server with bundled Qt under `/opt/iut-food`, menu entry and icon — **no system Qt needed** |
| macOS | `IUT-Food-<v>-macos.dmg` | the client `.app` carrying the brand icon (unsigned: right-click → *Open* on first launch) |
| Android 8.0+ (arm64) | `IUT-Food-<v>-android-arm64.apk` | the client with the branded launcher icon, debug-signed; install + server connection in `docs/ANDROID.md` |

Every desktop archive extracts into **one folder that explains itself**:
the two executables on top, documentation and licenses in their own
folders, and a bilingual `START-HERE.txt` (English + فارسی) that walks
through the two-command demo — server first, client second, log in with
`admin / admin123`.  On Windows the top level shows only the two
double-click launchers; the Qt runtime they point at lives in `runtime/`.
The Windows executables, the macOS bundle, the deb and the APK all carry
the same brand icon (regenerate the set with
`scripts/make_brand_assets.py`).

The Android client and the macOS bundle store their SQLite database in the
per-user app-data directory; Windows and Linux stay portable
(database next to the binary) so `run_demo.sh` keeps working unchanged.

## ▶ Quick tour (2 minutes)

1. Start `iut-food-server` (keeps running — it prints every connection).
2. Start `iut-food-client`.
3. **سفارش غذا** → log in with `demo_customer` / `123456`.
4. Show restaurants → pick **پیتزا پاردیس** → add dishes → cart → checkout.
5. At checkout type coupon **`WELCOME20`** → watch 20 % come off, then pay from the wallet 🪙
6. A live **tracking window** opens — start a **second** client instance →
   **پنل رستوران** → log in with `pizza_pardis` / `123456` → confirm & ship the order →
   watch the tracker jump steps in the first window instantly. Say hi in the chat tab 🎉
7. Profile → **کیف پول** → top up, check the transaction log; open an old order → **🔄 سفارش دوباره**.
8. **پنل مدیریت** (any client) → manage users, create coupons, render the live charts.

### Demo accounts (seeded automatically on first run)

| Role | Username | Password | Extra |
|---|---|---|---|
| Admin | `admin` | `admin123` | coupon manager |
| Customer | `demo_customer` | `123456` | wallet pre-charged with 200,000 تومان |
| Restaurants | `kebab_hafez`, `pizza_pardis`, `burger_bam` | `123456` | |

Demo coupons: `WELCOME20` (20 % off, min 100,000) and `IUT50` (50,000 تومان off, min 250,000).

### Server options

```
iut-food-server [--port 1234] [--db server.db]
iut-food-server --tls-cert certs/server.crt --tls-key certs/server.key   # TLS mode
iut-food-server --log-file logs/server.log --log-level info              # v2.4 logging
iut-food-server --backup-dir backups --backup-interval 60                # v2.5 snapshots
iut-food-server --audit-file audit/audit.jsonl                           # v2.5 audit trail
iut-food-server --no-demo-data                                           # v2.6 production start
```

TLS demo in one line: `sh scripts/generate_certs.sh` creates a self-signed
localhost certificate, the server then accepts encrypted connections on the
same port, and the client login dialog gets a **رمزگذاری TLS** switch
(see [PROTOCOL.md §12](docs/PROTOCOL.md)).

Logging (v2.4): without a `--log-file` the server logs to stderr as before;
with one, every line is mirrored into a size-rotated file (5 MiB per generation, 3 generations kept as `server.log.1`, `server.log.2`).  Levels:
`debug` (per-request lines with durations), `info` (connections, handshakes,
shutdown), `warning` (rate-limit rejections, oversize frames), `error`.  A
`SIGTERM` / Ctrl+C / `docker stop` now ends the process gracefully: the
listener closes, connected clients receive a final `server_shutdown`
note, and the exit code stays 0.

Operations (v2.5): `--backup-dir <dir>` turns on rolling snapshots — a
`VACUUM INTO` baseline at start-up, one every `--backup-interval` minutes
(default 60), and a final one during shutdown, with the newest
`--backup-keep` (default 5) generations kept as
`iut_food-backup-YYYYMMDD-HHMMSS-zzz.db`.  Every snapshot is a valid,
compacted SQLite database even while orders are being written.  The
companion `--audit-file <file>` appends one compact JSON object per
security-relevant event — logins (successes **and** failures), admin
moderation, coupon management, wallet movements and placed orders — each
with the actor, the peer address and the amounts or ids involved
([PROTOCOL.md §14](docs/PROTOCOL.md) lists the full record set); the file
is plain JSON Lines, rotated at 5 MiB with 3 generations kept.

Observability (v2.7): `--metrics-port <port>` serves the same counters in
the [Prometheus text format](docs/METRICS.md) — build info, uptime,
sessions, connections, TLS usage, served / rejected requests and auth
failures — so Grafana, alert rules and capacity dashboards read the
server without an admin login.  The Docker image ships a `HEALTHCHECK`
driven by the new `--healthcheck` probe (a `ping` round trip), so
`docker ps` reports a green `healthy` state.

## 🧪 Tests

### Unit tests — fifteen Qt Test suites, 82 cases

The business rules are covered by Qt Test suites that run against a scratch SQLite
database (and one suite against the official RFC vectors):

| Suite | Covers |
|---|---|
| `passwordhasher_tests` | PBKDF2-HMAC-SHA256 against the **official RFC vectors**, salt uniqueness, tampering rejection |
| `ratelimiter_tests` | token-bucket burst, refill, cap and flood shedding |
| `loginthrottle_tests` (v2.10) | five-failure lockout, cooldown expiry, per-account isolation, no lock extension under flood |
| `session_tests` | 256-bit token minting, sliding expiry, logout revocation, sweeping, store cap |
| `wallet_tests` | atomic payment, overdraw rejection, transaction audit log |
| `coupon_tests` | percent/amount math, min-order, expiry, usage limits |
| `orders_tests` | canonical status machine, item snapshots, cancel path, **reservation rules + scheduled-order round trip (v2.11)** |
| `users_tests` | registration/login, blocking, **transparent legacy-hash migration** |
| `tls_tests` | TLS handshake against the bundled certificate, encrypted login/wallet round-trip, chat broadcast over TLS, plain-text clients rejected |
| `logger_tests` | level filtering, size-based rotation generations, stderr-only fallback, level parser |
| `backup_tests` | snapshot validity over a second connection, retention pruning, disabled and missing-source modes, **failure-path connection hygiene (v2.6)** |
| `audit_tests` | JSONL record shape, rotation generations, disabled mode |
| `metrics_tests` (v2.7) | Prometheus text format shape, live gauges, real HTTP 200/404/405 round trips |
| `csv_tests` (v2.7) | RFC 4180 quoting, CRLF rows, UTF-8 BOM (and the Qt BOM-decoder gotcha), Persian text |
| `handshake_tests` (v2.7) | ping/pong with version, login version fields, outdated-client warning (real server) |

```bash
ctest --test-dir build --output-on-failure    # 15 suites, 82 cases
# or, with the presets:
ctest --preset linux-release
```

### End-to-end smoke test — 58 protocol checks

`scripts/smoke_test.py` speaks the wire protocol against a running server and exercises
every command — login and session tokens, filters, menu, ordering, status pushes, chat
broadcast, reviews, wallet, coupons and user administration — **plus a dedicated
security section**: unauthenticated/forged tokens, foreign wallets and profiles, the
admin role matrix, server stats and logout revocation.

```bash
./build/iut-food-server &        # start the server
python3 scripts/smoke_test.py    # ✅ 53 checks

# the same suite over an encrypted channel:
./build/iut-food-server --tls-cert certs/server.crt --tls-key certs/server.key &
python3 scripts/smoke_test.py --tls
```

### Performance

`scripts/benchmark.py` drives 50 concurrent client connections and records every
round trip (scratch database, read-mostly workload).  Since v2.4 the same run
is kept for the previous release in `docs/benchmark-results-baseline.json`, so
the chart shows the data-layer work instead of a single snapshot:

| Requests | Throughput | p50 | p90 | p95 | p99 |
|---|---|---|---|---|---|
| 1000 | 406 req/s | 1.1 ms | 1.6 ms | 1.9 ms | 2.8 ms |

![benchmark](docs/images/benchmark.webp)

The v2.3 baseline on the same sandbox: 400 req/s with p50 1.7 ms and p99 3.5 ms —
v2.4 (WAL journal, `synchronous=NORMAL`, prepared-statement reuse on the hot read
paths) keeps the throughput ceiling of the 2-core event loop while cutting **p50
by ~38% and p99 by ~21%**.  A paced 10,000-request run (`--pacing 15` under the
rate limiter) shows the same shape: p50 0.37 ms vs 0.83 ms and p99 1.75 ms vs 2.43 ms at
~633 req/s on both builds.

Logins intentionally cost one PBKDF2 derivation on the server (~30 ms each); the
`max` tail in the chart is the initial 50-client login stampede draining the
single-threaded event loop.

The GitHub Actions workflow builds both targets on **Ubuntu and Windows** on every push,
runs `ctest` and the smoke test on both, runs the **whole smoke suite a second time over
TLS** on Ubuntu, and builds + smoke-tests the Docker image in its own job. A separate
release workflow attaches portable Windows and Linux artifacts to every `v*` tag.

## 📁 Project structure

```
IUT-Food/
├── src/
│   ├── common/          # shared data layer (SQLite, models, status machine, demo seed, version.h)
│   ├── client/          # Qt Widgets GUI (customer, restaurant, admin) + TCP client
│   └── server/          # console TCP server (broadcasts + JSON command dispatch)
├── resources/           # qrc: WebP icons + bundled Vazirmatn fonts
├── fonts/               # Vazirmatn (SIL OFL 1.1)
├── docs/
│   ├── PROTOCOL.md      # full JSON protocol reference
│   ├── ARCHITECTURE.md  # module map, request lifecycle, security model (v2.8)
│   ├── DEMO.md          # the 60-second demo tour (v2.8)
│   ├── METRICS.md       # Prometheus scrape config + PromQL recipes
│   ├── images/          # hero banner + demo animation (WebP/GIF)
│   └── screenshots/     # real app screenshots (WebP)
├── scripts/
│   ├── run_demo.sh           # one-command demo: build + seed + server + client (v2.8)
│   ├── smoke_test.py         # end-to-end protocol test (60+ checks)
│   ├── benchmark.py          # latency / throughput harness
│   ├── screenshot_driver.cpp # offscreen capture driver for the docs
│   ├── make_demo_gif.py      # stitches the gallery into docs/images/demo.gif (v2.8)
│   └── convert_screenshots.py # PNG → WebP for the gallery (v2.6)
├── tests/               # fourteen Qt Test suites (run with ctest)
├── Dockerfile           # two-stage server image (+ docker-compose.yml)
├── CMakePresets.json    # linux-release / linux-debug / linux-asan / windows-release
├── .clang-format        # style + tidy baseline (v2.6)
├── .github/workflows/   # CI (Ubuntu + Windows build, sanitizers, docker) + release pipeline
└── CMakeLists.txt       # two targets: iut-food-client, iut-food-server
```

## 🛣 Roadmap

- [x] Wallet & coupon system (v2.0)
- [x] Live order tracking pipeline (v2.0)
- [x] Dark/light themes (v2.0)
- [x] Salted password hashing (PBKDF2-HMAC-SHA256) with transparent legacy migration (v2.1)
- [x] Unit tests, Docker image and latency benchmark (v2.1)
- [x] Session-token authentication with role & ownership enforcement (v2.2)
- [x] Windows CI build + automated release artifacts (v2.2)
- [x] TLS transport for remote deployments (v2.3)
- [x] Rotating file logger, graceful shutdown and WAL-based database tuning (v2.4)
- [x] Rotating SQLite backups and a JSONL audit trail (v2.5)
- [x] Live server-health tab in the admin console + `--no-demo-data` for real deployments (v2.6)
- [x] One version header, CMake presets, clang-format/tidy baseline and a truthful security policy (v2.6)
- [x] Prometheus /metrics endpoint, Docker HEALTHCHECK and the client-side version handshake display (v2.7)
- [x] One-command demo (`scripts/run_demo.sh`), permanent connection/version status bar and desktop UX polish (v2.8)
- [x] Windows zip, Linux tarball + self-contained deb, macOS DMG and an Android APK from the same tag (v2.9)
- [x] Account lockout + instant search, borrowed from the campus-food comparison pass (v2.10)
- [x] Scheduled reservations with pickup slots, the university suites' signature feature (v2.11)
- [ ] Per-order chat rooms instead of global broadcast
- [ ] WebSocket transport option
- [ ] Telegram bot for order notifications

## 🤝 Contributing

Issues and PRs are welcome — this is a student project that is meant to be poked at.
See [CONTRIBUTING.md](CONTRIBUTING.md); please keep the build green (CI runs the smoke
test) and match the existing code style (4 spaces, `QStringLiteral`, documented classes).

## 📜 License

- Project code: **MIT** — see [LICENSE](LICENSE).
- [Vazirmatn font](https://github.com/rastikerdar/vazirmatn): SIL Open Font License 1.1.

---

<div align="center">

## 🍔 پروژه

**IUT-Food** یک سامانه سفارش غذای دانشگاهی است که با Qt و C++17 ساخته شده:
کلاینت گرافیکی برای مشتری، رستوران و مدیر + سرور TCP با قابلیت push لحظه‌ای وضعیت سفارش‌ها و چت.
در نسخهٔ ۲، **کیف پول، کدهای تخفیف، رهگیری زنده سفارش، حالت تاریک و علاقه‌مندی‌ها** اضافه شده‌اند؛
نسخهٔ ۲.۴ **لاگ چرخشی و خاموشی تمیز**، نسخهٔ ۲.۵ **پشتیبان‌گیری چرخشی SQLite و گزارش حسابرسی JSONL**،
نسخهٔ ۲.۶ **تب سلامت سرور در پنل مدیریت، پرچم --no-demo-data برای استقرار واقعی و یک هدر نسخهٔ واحد**،
نسخهٔ ۲.۷ **معیارهای Prometheus و healthcheck داکر** و نسخهٔ ۲.۸ **دموی یک‌فرمانی، نوار وضعیت دائمی اتصال/نسخه سرور و پولیش کامل تجربه کاربری** را می‌آورد.
رابط کاربری کاملاً فارسی و راست‌به‌چپ است و داده‌های نمونه در اولین اجرا ساخته می‌شوند.

⭐ اگر این پروژه برایتان مفید بود، یک ستاره بزنید!

</div>
