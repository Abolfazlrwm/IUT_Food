# Changelog

All notable changes to IUT-Food are documented here.
The format follows [Keep a Changelog](https://keepachangelog.com/) (admittedly loosely).

## [Unreleased]

- Verify rolling SQLite backups before publishing them. Interrupted or invalid
  copies never rotate out the last good generation. Retention excludes links,
  the source database and hand-named files, and understands older naming formats.
- Add `iut-food-server --verify-backup FILE` for a read-only, offline check of a
  standalone snapshot. Reject invalid retention and interval values at startup.

## [2.19.0] - 2026-12-07

### Checkout
- The receipt is a spending limit. The client sends the reviewed payable total;
  if current menu prices or discounts would increase it, the server refuses the
  order without charging the wallet or consuming a coupon. A lower price stands.
- A valid coupon can cover the whole meal. Checkout still records the items and
  consumes the coupon, but writes no payment or refund for money that never moved.
- Payment waits for the coupon preview. Delayed previews are matched to their
  request on 2.19 servers; a timeout or disconnect restores the code for retry.
- Older clients can still place ordinary paid orders. A new client asks before
  submitting to a server that cannot guarantee the price on its receipt.

### Release packaging
- The tag must match the source version. All four platform builds finish before
  a draft release is assembled. SHA-256 checks now cover the downloadable Windows
  ZIP and Linux tarball themselves as well as the DEB, DMG and APK.

## [2.18.0] - 2026-12-06

The storefront release: the customer side is rebuilt around the layout
the delivery marketplaces converged on (SnappFood, Uber Eats, DoorDash) -
app bar with search and a live cart button, an offer banner, cuisine
chips and a grid of restaurant cards - on top of a single token-based
design system for both themes.  It also fixes a set of real bugs the
v2.17 redesign had introduced or left behind.

It is also the production-hardening release: an engineering audit of the
server, the data layer and the wire protocol found accounts that kept
working after they were blocked, cancelled wallet orders that never
refunded, a documented production switch that did not exist, and several
unbounded resources - all fixed below, each with regression tests (Qt
Test suites 19 -> 22, test functions 110 -> 148, smoke checks 100 -> 116,
plus a new command-line suite against the real server binary).

### Security
- **Blocked, deleted or disapproved accounts kept their sessions.** A
  token outlived the account behind it for the rest of its sliding
  lifetime - indefinitely while the client stayed busy.  The server now
  re-checks the account on every authenticated request
  (`account_inactive`), revokes the account's tokens when an admin
  moderates it and closes its open connections with a new
  `session_revoked` push.  Admins can no longer block, delete or
  disapprove their own account.
- **`--no-demo-data` did not exist.**  It was documented since v2.6 as the
  production start, but never parsed: the documented command failed, and
  every fresh server - the published container included - seeded the
  demo accounts, `admin/admin123` among them.  It is implemented now,
  together with a first-admin bootstrap from
  `IUT_FOOD_BOOTSTRAP_ADMIN_PASSWORD` (environment, policy-checked, only
  while no admin exists) and a startup warning while `admin/admin123`
  still works.
- **Passwords could not be changed at all.**  New `change_password`
  command and a dialog for every role: the current password is required,
  failures count toward the login lockout, one shared policy applies to
  every new password (registration included, instead of a 4-character
  minimum), and the account's other devices are signed out.
- **Login timing revealed which usernames exist**: unknown, blocked or
  unapproved usernames returned in microseconds while real ones paid a
  PBKDF2 run.  Both now pay the same derivation.
- **Unbounded login-throttle table**: every username ever tried stayed in
  memory for the process lifetime.  Failures now decay, the table is
  capped and pruned every minute, and a running lock is never evicted.
- **Metrics listener**: request heads are capped at 8 KiB (431), a client
  that hangs up mid-request no longer leaks its buffer (which a later
  socket at the same address could have inherited), and idle
  connections are dropped after 10 s.

### Fixed
- **Cancelling an order kept the customer's money.**  A wallet-paid order
  rejected by the kitchen or cancelled by the customer was never
  refunded and its coupon use never released.  A cancellation now
  settles both in the same transaction as the status change - computed
  from the order's own ledger, so it can never pay out twice - and the
  reply and the status push name the refunded amount.  `cancelled` is
  terminal for every role (an admin can still cancel a delivered order
  as a refund).
- **Input accepted as-is**: `updateFoodItem` stored empty names and zero
  or negative prices (breaking every later checkout of the dish); coupons
  took negative limits, arbitrary expiry text, and a date-only expiry
  ended at 00:00 of the day it named; `update_profile` stored any login
  name; chat relayed blank lines and up to 64 KiB of text.  All are
  validated now (`invalid_profile`, `invalid_message`, ...).
- The customer settings field labelled "display name" renamed the
  **login username**; it now edits the display name and address only.
- A reservation sent with an explicit UTC offset was stored in that
  offset's wall-clock time instead of the server's local time.
- Moderating an account id that does not exist answered `success: true`.
- `--port abc` silently listened on port 1 and `--port 70000` on 4464;
  invalid ports now stop the server with a message.
- `Server::disconnectClients()` iterated its client list while a
  synchronous `disconnected()` removed entries from it.
- The coupon minimum-order message printed large amounts as `1e+06`.
- `CITATION.cff` still said 2.17.0, so the release-drift guard was red on
  `main` after the storefront merge.
- **The launcher's customer and restaurant buttons did nothing** - the
  redesign overwrote their `objectName` in `mainwindow.ui` for styling,
  which silently broke Qt's name-based `on_<object>_clicked`
  auto-connection (only the admin button had been rewired by hand).  Every
  launcher button is now connected explicitly and styling uses a
  `uiClass` dynamic property, so object names stay unique.
- **The customer home's category chips, "browse" and "history" buttons
  were dead** for the same reason (`findChild` looked up names the form
  had renamed); the second and third launcher cards were unstyled
  (duplicate `roleCard` names became `roleCard1/2`).
- **Customer home layout overlapped** at its default size (the search row
  was drawn over the hero banner).
- **Toolbar icons were blank on stock Qt installs** - they were WebP,
  which Qt only decodes with the optional Image Formats add-on; shipped as
  PNG now.
- **Menu rows were clipped** (spin box, price and button squeezed into a
  row narrower than its content, with a horizontal scrollbar) and the
  **login dialog squashed the server fields** into unreadable slivers
  because of a fixed height shorter than its content.
- **Order tracker**: a delivered order showed its last step as still "in
  progress", and the step text was hard-coded near-black - unreadable on
  the dark theme; it now follows the theme and recolours on a live switch.
- **Switching accounts left the previous window alive**: a second
  customer login only hid the old `Client`, which stayed connected to the
  push notifications and kept ringing; a different restaurant account
  reused the previous kitchen's dashboard.  Both are disposed of now
  (without their `destroyed()` handlers clearing the new window).
- **Menus of server-only restaurants opened empty** - `MenuDialog` read
  only the local database; it now also asks the server
  (`get_menu_items_for_restaurant`) and merges the answer.
- **The cart could not be edited** and a dish from a second kitchen was
  only rejected at checkout; the basket now has − n + controls and asks
  "empty the cart and add this?" at add time (one order = one kitchen).
- **Coupons were applied blind** - the checkout now previews the code with
  the server's read-only `validate_coupon` and shows the discount (or the
  server's reason) before paying; the order transaction still re-validates.
- **MSVC build** - the shared theme template is split into several string
  literals (MSVC rejects a single literal over ~16 KB, error C2026), and
  `SessionManager::revoke` no longer compares a `bool` with `>` (C4804).
- **Android E2E**: the login dialog's connection-settings fold button was a
  *checkable* button kept checked on Android; the E2E asserts that no
  checkable control stays checked after TLS is switched off, so it failed.
  Android now shows the panel without any fold button, and the desktop
  fold button is a plain (non-checkable) button.  Enter no longer fires the
  login twice (an extra `returnPressed` hook duplicated the default button).
- Hard-coded light-blue selection and text colours in the restaurant list
  delegate and the menu rows that clashed with both themes.

### Added
- **Customer home** (`Client::buildHome`): app bar (brand, search with
  instant grid filtering + Enter for the full dish search, orders &
  wallet, theme toggle, cart button with item count and total), offer
  banner with the welcome coupon, cuisine chips generated from the data,
  zone filter, favourites-only switch, empty states, and a reflowing grid
  of **`RestaurantCard`s** (painted cover in a stable accent colour,
  monogram, cuisine/zone, ★ average rating from the reviews table, price
  range, favourite heart).
- **Store-page menu**: header card with rating and weekly-plan button,
  dish cards with a quantity stepper, and a sticky "your cart" bar that
  jumps straight to checkout.
- **Receipt-style checkout**: lines, subtotal, discount and payable total;
  payment chosen with option cards that show the wallet balance (server
  value when connected) and block the obviously failing "wallet balance
  too low" case.
- **`Toast`** snackbar notifications ("added to cart", "order placed").
- **`UiFormat`** - prices everywhere read like a Persian app:
  `۲۵۰٬۰۰۰ تومان` (Persian digits, thousands separator); order history now
  shows each order's total.
- **`UiIcons`** - heart, star, sun/moon and check icons painted at
  runtime, because the bundled Vazirmatn font has no such glyphs (they
  rendered blank on machines without a fallback font).
- Login: folded "connection settings" panel with a one-line summary
  (always unfolded on Android so the E2E drive still reaches the TLS
  switch), show-password, Enter to sign in, coloured error/success messages.
- `DataBaseHandler::restaurantRatings()`; `ShoppingCart::setQuantity`,
  `removeItem`, `itemCount`, `restaurantId`, `restaurantName`.
- `scripts/screenshot_driver.pro` - qmake build of the screenshot driver
  (also captures the cart popup and dark menu/tracker now).
- **Order cancellation in the UI**: a "reject" button on the kitchen
  dashboard (pending orders) and a "cancel order" button on the
  customer's order page (while pending), both behind a confirmation; the
  refund is announced with a toast / status-bar message and refunds are
  listed as such in the wallet history (`UiFormat::walletEntry`).
- **`ChangePasswordDialog`** in the customer and kitchen Settings menus and
  the admin console; `PasswordPolicy` (`src/common/passwordpolicy.h`).
- Server: `--no-demo-data`, `IUT_FOOD_BOOTSTRAP_ADMIN_PASSWORD` /
  `IUT_FOOD_BOOTSTRAP_ADMIN_USER`, the `change_password` command, the
  `session_revoked` push, the `refunded` field on status replies/pushes,
  and the `account_inactive`, `weak_password`, `wrong_password`,
  `invalid_profile` and `invalid_message` errors (docs/PROTOCOL.md).
- Tests: `accountsecurity_tests`, `refund_tests`, `validation_tests`,
  `server_cli_tests` (Python, against the real binary) and new cases in
  eight existing suites; `scripts/bench_order_history.py`.

### Performance
- **Order history ~2.9x faster** (`get_my_orders`, 400 orders: median
  34.4 ms -> 12.0 ms, p95 45.7 -> 17.9 ms, identical reply): one batched
  item query instead of one per order, and a new index on
  `order_items(order_id)`, which every order-detail read lacked (added by
  `CREATE INDEX IF NOT EXISTS`, so existing databases gain it on start).
- Functions that return a `QSqlQuery` no longer copy the shared cached
  statement (deprecated since Qt 6.10, and one cursor shared by every
  copy); single-row cached reads `finish()` so they stop pinning a WAL
  read snapshot between requests.

### Changed
- **ThemeManager** renders both themes from one stylesheet template and
  two palettes of design tokens (the two hand-kept copies had drifted);
  painted widgets read the same tokens via `ThemeManager::color()`.
- Admin tables stretch to the panel width; destructive moderation buttons
  use the danger style.
- **Order lifecycle**: `cancelled` is terminal for every role; an admin
  can move a `delivered` order only to `cancelled` (a refund).
- Moderation commands answer `success: false` for unknown ids.
- New registrations need an 8+ character password that passes the
  policy (existing accounts are not re-checked).
- The admin console asks before the irreversible, cascading account
  delete.

## [2.17.0] - 2026-12-04

The on-device proof release: CI now boots the shipped client sources on a
real Android system, drives the whole admin journey - open the admin
entry, type the credentials, flip the TLS switch, submit - against the
published ghcr server through `adb reverse`, and the pass condition is
the server's own audit trail: a fresh `login_ok` for `admin`.  Seventeen
red runs were spent pinning down every layer that could lie - the APK's
real package id, the emulator's AVD home, the runner's empty kvm group,
the a11y bridge that keeps field text private, Gboard's composing
handshake, and an `adb root` call that silently dropped the reverse
relay - and the surviving test asserts every one of them.

### Added
- **Android emulator E2E (`android-e2e` CI job + `scripts/android_e2e.py`)**
  - the client cross-builds for the emulator's x86_64 ABI on the same
    Qt 6.6 Android kit as the release arm64 APK (the runner's `/dev/kvm`
    is opened up to the job because the image ships it root-only), a real
    server runs from the published ghcr image with its audit trail
    mounted, and the APK is debug-signed so the emulator will have it.
    The drive reads Qt's accessibility tree through `uiautomator dump`:
    every field, button and checkbox is located and verified before it is
    used - no blind coordinates - and the TAB-focus navigation types
    cleanly where touch-focus races the IME.  Evidence ships with every
    run: stage screenshots (blank-checked by a dependency-free PNG
    decoder), the a11y dumps, the on-device sqlite (pulled via adb root,
    users table asserted non-empty), the server container's log and the
    APK's declared permissions.
- **The login dialog remembers the last successful username** - prefilled
  from `login/last_username` on the next launch, saved only when the
  local login passes, never the password.  It is the field a person
  retypes every morning; it is also what the E2E's recovery leans on: a
  locally-rejected attempt restarts the app with a pre-seeded settings
  file (written via adb root; two candidate paths cover the
  Qt-version-dependent QSettings location) so the flaky first-keystroke
  race never blocks the proof.

### Fixed
- **The APK's package id is documented honestly** - `QT_ANDROID_PACKAGE_NAME
  "ir.iut.food"` has been ignored by the Qt 6.6 Android kit (the newest
  release that ships Android binaries) since v2.8; every shipped APK
  carries the generated default `org.qtproject.example.iut_food_client`.
  The dead property is gone from CMakeLists with a note explaining why
  the default id must stay: a rename would make Android treat the update
  as a different app and force a manual uninstall on every phone.

## [2.16.1] - 2026-12-03

The desk-test release: every v2.15/v2.16 feature was exercised end to end
on the developer bench (server, TLS, metrics, chimes against a live
PulseAudio sink, the whisper pipeline), and the two faults the bench
exposed are fixed.  No wire command changes.

### Fixed
- **`run_demo.sh` could corrupt the parked database with stale WAL
  sidecars** - the script parked and restored only `iut_food.db`, while
  SQLite's `-wal`/`-shm` siblings stayed behind.  Killing a demo run
  (or running it twice in a row) then left the restored database open
  against the *demo's* WAL pages: the next server start died with
  `disk I/O error` on `CREATE TABLE`, as reproduced on the bench.  The
  sidecars now travel with the database in both directions, the demo
  server is stopped (and waited for) *before* any file is restored, and
  the fresh-demo path removes orphan sidecars too.
- **The TLS demo could never pass its own health check** - the
  `--healthcheck` probe spoke plain TCP only, so `run_demo.sh --tls`
  always reported "server did not become healthy within 20s" and exited
  1 while the TLS server sat there healthy (bench-verified with
  `openssl s_client`: TLSv1.3 handshake completed), and the
  `server-tls` service of `docker-compose.yml` reported "unhealthy"
  forever for the same reason.  `--healthcheck` now accepts the
  server's own `--tls-cert/--tls-key` pair and wraps the ping in TLS
  (identity verification intentionally off: the demo certificate is
  self-signed); the compose TLS service passes its flags along, the
  Docker image's plain-port HEALTHCHECK is unchanged, and the probe
  prints the transport it used
  (`healthy: server version 2.16.1 (TLS)`).

### Changed
- `run_demo.sh`'s healthy banner now prints the healthcheck's own
  answer (version + transport) instead of whatever log line happened
  to be last in the server log.

## [2.16.0] — 2026-12-03

The voice-and-audit release: the kitchen can now speak its search, and
the admin finally gets a window into the audit trail the server has
been writing since v2.5.  No wire command is removed and nothing about
the existing messages changes - `get_audit_log` is additive, and the
voice pipeline is entirely client-local (a transcript enters the same
`search_foods` path a typed query takes).

### Added
- **Kitchen voice search** (v2.16, desktop builds) — a mic button on the
  customer's search field and inside the results window records a short
  clip, transcribes it **locally** with whisper.cpp v1.9.6 (pinned
  release tarball, verified SHA-256, linked statically), and drops the
  transcript into the exact search pipeline a typed query runs.  Nothing
  leaves the machine: the audio never touches the network, and the one
  download is the ~75 MiB ggml model (Hugging Face, first use only - or
  point the dialog at any local `.bin`).  Recognition is biased toward
  the menu: dish and kitchen names ride along as whisper's
  `initial_prompt`, and the transcript is then snapped to the closest
  menu word when the small model misses by a letter ("فیتزا" searches as
  "پیتزا") - unrelated speech stays raw, so the field never lies about
  what it heard.  The engine runs on a worker thread, keeps the model
  warm between searches, resamples any WAV rate, and reads 16-bit WAVs
  chunk-by-chunk (TTS services prepend LIST/fact chunks freely).
  The feature is compiled out of the Android cross-build and the
  server-only container (`IUT_ENABLE_VOICE_SEARCH`), whose pipelines are
  exactly what 2.15 shipped; the suite's plumbing (WAV decode, query
  normalization, vocabulary snapping, no-model failure path) is unit
  tested without any model download in CI.
- **Audit tab in the admin panel** (v2.16) — the JSONL trail the server
  already writes for logins, moderation, wallet movements and coupon
  actions is now readable from the panel over a new admin-only
  `get_audit_log` command (default 200 records, hard cap 1000).  The
  tab loads on open, offers 50/200/1000-record limits, and exports the
  exact table to CSV like every other admin table.  Server-side,
  `AuditLog::recentEvents()` walks the rotated generations plus the
  active file newest-first under the same mutex as the writes, so a
  record that just rotated away is still visible.  A disabled or empty
  trail answers an empty list, never an error.
- **Table search in the admin panel** (v2.16) — instant client-side
  narrowing of the users and orders tables (any column, case- and
  ZWNJ-insensitive, same rule the dish list applies), with a live
  "n of m orders" counter; a refresh no longer resets a filter the
  admin is mid-way through typing.
- **Health auto-refresh** (v2.16) — an opt-in 5-second heartbeat on the
  server-health tab for demos and busy evenings; off by default, the
  panel never hammers the server uninvited.

### Changed
- whisper.cpp is fetched pinned (`v1.9.6`,
  `7ab15dc88022d2425ad94dcffd8abbf1b6d7018089b4e48d6b40780738e0b445`)
  and built statically into the desktop client; `WHISPER_BUILD_IS_DEV`
  is off so the library reports its release version.
- The screenshot driver and documentation gallery gain the audit tab
  and the voice-search dialog windows.

## [2.15.0] — 2026-12-03

The audible-push release: the client finally reacts to the wire's
push notifications the way a desktop app should.  The kitchen hears
the sale land, the customer hears the kitchen move, and the
dependabot hygiene patch rides along with no wire change at all.

### Added
- **Notification chimes** (`NotificationSound`, v2.15) — the events the
  client already received now announce themselves.  The restaurant's
  dashboard, which silently dropped the server's validated
  `new_order_notification` push (a customer could pay and the orders
  tab would never refresh itself), now rebuilds the table, names the
  buyer on the status bar and rings a rising three-note chime; the
  customer's status updates and chat replies ring a softer two-note
  figure.  Because `Server::deliverToUsers` never echoes a session's
  own action back, a chime always means somebody else did something
  you care about.  Both windows carry a settings-menu mute switch
  persisted under `notifications/sound` in QSettings.
- `scripts/make_sounds.py` synthesizes the two chimes into
  `resources/sounds/*.wav` deterministically — the assets stay
  reproducible from code (same discipline as the brand assets and the
  benchmark chart), with no recorded file of unknown provenance.

### Changed
- Qt Multimedia is an optional link, probed by CMake and qmake and
  guarded by `IUT_HAVE_MULTIMEDIA`: the client builds the real audio
  path when the module exists and compiles `play()` down to a no-op
  where it does not — the server-only container image keeps building
  from `qt6-base-dev` alone.  The CI legs that build the client
  (matrix, apt, sanitizers, screenshots, every release job) install
  the module, so the audio path compiles everywhere the client does.
- `actions/setup-java` bumped 4.9.1 → 6.3.0 (dependabot, SHA-pinned
  as always — the release workflow's Android leg is the only user).

## [2.14.0] — 2026-12-03

The dish-search release: one wire command answers the campus-wide
question "who serves X?", the client renders the answer under the
results it already opens, and the compose stack hands the JSONL audit
trail to the admin's host.  It also ships the documentation-cycle work
that waited in [Unreleased] since 2.13.1: the protocol suite grew from
86 to 91 checks (93 on the TLS leg, 94 with the shutdown probe) and
`docs/PROTOCOL.md` now claims only what the code enforces.

### Added
- **Global dish search** (`search_foods`, v2.14) — the customer's "who
  serves X?" answered in one command.  The server runs a substring match
  over the menus of every approved kitchen (same visibility rule as
  `get_restaurants`) and each row travels with its kitchen's id and
  display name, ordered by kitchen then dish; a blank query is refused
  with the new `empty_query` error (§9).  The client renders the answer
  under the restaurant list it already opens: the launcher's search box
  now searches dishes too, rows reuse the menu's add-to-cart widget
  (stamped «از رستوران …»), the section merges local matches with the
  server's authoritative answer, and the instant in-list search narrows
  dishes with the same ZWNJ-forgiving matching.  Documented in
  `docs/PROTOCOL.md` §2, covered by the new `foodsearch_tests` unit
  suite (approved-kitchen visibility, cross-kitchen rows, ASCII
  case-folding, blank-needle contract) and five E2E checks against the
  real server.
- The protocol suite now covers what was only documented: the §10
  connection guards (a flooded connection answers one
  `rate_limit_error` and is disconnected; a >64 KiB frame is rejected
  with `Message too large`) and the §13 graceful-shutdown goodbye (a
  connected client receives `server_shutdown` before the socket closes;
  CI passes `--shutdown-pid` on the Linux leg, where the suite owns the
  server process).  91 checks run against the real server on every push
  (93 on the TLS leg, which adds its two handshake checks), 94 on the
  Linux CI leg with the shutdown probe, plus the in-container Docker
  run.
- `scripts/smoke_test.py --host` aims the suite at a remote deployment,
  so the exact wire an Android client will speak can be verified from a
  PC before the phone connects (`docs/ANDROID.md` gained the step).
- **Admin-accessible audit trail in the compose stack** — the sample
  `docker-compose.yml` bind-mounts `./audit` to `/data/audit` in both
  services, so the server admin reads `./audit/audit.jsonl` (logins,
  moderation, wallet movements — one JSON object per event) right on
  the host with any tool instead of a `docker compose exec` detour.

### Changed
- `docs/PROTOCOL.md` truth pass against `connectionhandler.cpp`: the
  authorization matrix now states what the code enforces (wallets are
  self-service for every role, `get_menu_items_for_restaurant` serves
  admins/customers any menu and restaurants only their own,
  `set_meal_plan`/`get_meal_plan` rows added), the duplicated v2.7
  sentence is gone, the §9 error table lists every discriminator the
  wire carries (`account_locked`, `invalid_schedule`, `off_plan`,
  `order_not_found`, `empty_query`), and a Conformance section
  documents that the suite enforces the document instead of the
  document just describing the code.

## [2.13.1] — 2026-12-02

The packaging professionalization release: no wire change and no
database-schema change — everything here is about how IUT-Food is
distributed, inspected and kept honest on the day after the release.

### Added
- **Release-signed Android APK** — the `android-apk` job signs with the
  project's release key (RSA 4096, installed as the encrypted
  `ANDROID_KEYSTORE_*` repo secrets) via zipalign + apksigner instead of
  shipping the debug signature, and re-hashes the signed artifact so the
  checksum file describes what is actually uploaded.  *Upgrade note: the
  v2.13.0 APK was debug-signed, so Android refuses to install 2.13.1
  over it — uninstall the old app first (the local demo data resets with
  it).*  When the secrets are absent the pipeline still falls back to
  the debug signature, so a fork can build the same tag unchanged.
- **arm64 Docker image** — `publish-ghcr.yml` now builds each
  architecture on a native runner (amd64 on `ubuntu-24.04`, arm64 on
  `ubuntu-24.04-arm`, no QEMU emulation), healthchecks each before it
  leaves the pipeline, and merges both into one manifest list on
  `ghcr.io/abolfazlrwm/iut-food-server` — the version tag and `latest`
  now carry `linux/amd64` and `linux/arm64`.  The per-architecture tags
  (`<tag>-amd64`, `<tag>-arm64`) stay in the package so a broken
  platform is debuggable in isolation.

### Changed
- The evidence was regenerated from the real windows instead of being
  hand-maintained: the `screenshots` and `benchmark` CI jobs ran on
  `workflow_dispatch`, the docs gallery now shows the post-emoji-sweep UI
  (status bars pinning `سرور v2.13.0`), and `docs/benchmark-results.json`
  carries a fresh CI-runner record labeled `v2.13.0` (367 req/s, p50 3.5 ms,
  p99 13.2 ms) with the v2.4.0 record moved to
  `docs/benchmark-results-baseline.json`. The benchmark chart script now
  reads both bar labels from the JSON records, so it can no longer drift
  into a hard-coded claim.
- Every GitHub Action in the workflows is pinned by commit SHA (checkout,
  install-qt-action, upload-artifact, setup-java) — a version tag alone
  moves under its owner; a SHA does not. A new `publish-ghcr.yml` publishes
  the server image that CI already smoke-tests: `workflow_dispatch` or a
  published release builds it, healthchecks the container, and pushes
  `ghcr.io/abolfazlrwm/iut-food-server` with the version tag and `latest`.
- README and the landing page lead with the published container now:
  `docker pull ghcr.io/abolfazlrwm/iut-food-server:v2.13.1` comes before the
  build-it-yourself `docker compose up`, and both link the registry package.
- The published image carries proper OCI labels.  It used to inherit the
  base image's `org.opencontainers.image.version: 24.04`, so the GHCR
  package page claimed the server is Ubuntu 24.04; the Dockerfile now
  labels title, description, source, license and the real release tag
  (passed from the publish workflow as `--build-arg APP_VERSION`).
- Every Docker instruction a user can meet — README, the landing page,
  `docs/ANDROID.md` and the START-HERE.txt inside each release archive —
  pulls the published image instead of telling people to build it first.

## [2.13.0] — 2026-12-02

The "mind your own business" release: per-order chat rooms and targeted
order notifications.  Before this, every chat line and every order
event reached every connected client — harmless in the one-cafeteria
demo, wrong in the multi-restaurant world the server actually serves.

Shipped together with the engineering pass: the UI strings lose their
emoji-as-icons decoration, the clang-format baseline is applied and
gated in CI, a landing page joins the repository, and the docs stop
lagging behind the tree.  No database-schema change; the only wire
changes are the room semantics below.

### Added
- **Per-order chat rooms** — an order's room has exactly two members:
  the customer who placed it and the restaurant that owns it.  The
  server refuses everybody else with `forbidden` (admins included —
  moderation is the audit trail's job, not eavesdropping).  The
  restaurant's گفت‌وگو tab grew an order picker (سفارش #id — status),
  so a kitchen speaks into a specific order's room instead of shouting
  into a lobby; the customer's tracker page now also *renders* the
  incoming replies, which previously were relayed into a signal nobody
  consumed.
- **Sender names are stamped by the server** — the `sender` field a
  client sends is ignored, and the wire carries the authenticated
  session's username.  A spoofed «پیام از مدیریت» can no longer cross
  the wire.
- **New-order announcements are validated and targeted** —
  `notify_order_placed` requires the order row to exist
  (`order_not_found`), only the order's own buyer may announce it
  (`forbidden`), and every field of the push (restaurant, total,
  customer name) is read back from the database row instead of the
  caller's payload.  It now also answers `{"success": true}` so the
  sender knows the kitchen actually heard it.
- **Private status pushes** — `order_status_update_notification` and
  `new_order_notification` reach the order's two parties only; the
  rest of the campus sees nothing.
- `chatroom_tests` (5 cases, a real server with three concurrent
  sessions): outsiders refused and hearing nothing, server-stamped
  senders, validated + targeted announcements, private confirm/deliver
  pushes both ways.
- **A landing page** (`site/index.html`) — self-contained, in the
  repository's own design tokens (brand #0078d7 family, bundled
  Vazirmatn, automatic dark mode), linked from the README.  Every claim
  on it points at something in the repo; no user counts, no
  testimonials, no logos, no fake live-demo button.
- **CI jobs that regenerate the evidence**: a `screenshots` job that
  rebuilds the docs gallery offscreen from the real windows and uploads
  it as an artifact (a human reviews and commits it), and a
  `benchmark` job that measures the data layer on demand and uploads
  the raw JSON record, labeled with the version it actually measured.
  Both `workflow_dispatch` only, both artifacts-only — CI never
  quietly rewrites the docs.

### Changed
- `smoke_test.py` grew the room checks — an outside admin refused and
  hearing nothing, buyer→kitchen→buyer round trip, spoofed sender
  ignored, bogus/foreign announcements refused — **81 checks** now;
  the old chat-broadcast and notify-broadcast assertions are gone with
  the behaviour they pinned.
- `docs/PROTOCOL.md` rewrites §4 for the room semantics, adds the
  `order_not_found` error and moves the two commands to a "chat room /
  order party" row in the authorization table; `docs/ARCHITECTURE.md`
  updates the request-lifecycle step 6 and the server module row.
- Restaurant clients that still send the old lobby message (no
  `order_id`) get an explicit `order_not_found` answer instead of a
  silent broadcast; the v2.7 login handshake already flags them as
  outdated.
- **UI strings no longer use emoji as icons** — status dots, food
  pictographs, arrows and stars came from platform-dependent fallback
  fonts (they painted differently per OS and the bundled Vazirmatn
  never carried them).  Labels are plain Persian text now; the live
  tracker's step circles show Persian numerals, and the TLS state reads
  `متصل به سرور (TLS)`.  Same signals, same objectNames — no behavior
  change.
- **clang-format baseline applied and gated** — one mechanical pass
  over every C++ source (whitespace-only; token streams verified
  identical), with two deliberate config restrictions for this
  codebase: `BreakStringLiterals: false` (the formatter's width
  estimation is non-idempotent on RTL literals) and `SortIncludes:
  Never` (include order is a reviewable semantic).  CI runs the pinned
  formatter with `--dry-run -Werror` as a gate, and source files drop
  a stray executable bit (755 → 644).

### Fixed
- `SECURITY.md`'s supported-versions table was stuck at 2.6.x — it now
  names 2.13.x/2.12.x current and 2.11.x security-only, and documents
  the `tests/certs/` loopback fixture for what it is so nobody files it
  as a leaked secret.
- `docs/DEMO.md` still toured the v2.11-era app — it now walks the
  per-order chat room and the weekly meal plan and quotes the current
  UI strings; `docs/COMPARISON.md` gained the v2.13 differentiator;
  `CONTRIBUTING.md` said "50+" smoke checks where the suite runs 81.

## [2.12.0] — 2026-12-01

The "what does the kitchen cook today?" release: weekly meal plans, the
last item the v2.10 comparison pass still had on the list, and the piece
that makes the v2.11 reservations finally look like the campus suites —
a reservation now aims at a published week, not at a menu snapshot.

### Added
- **Weekly meal plans per restaurant** — the owner opens «برنامه
  هفتگی منو» in the menu tab and ticks, per weekday (شنبه تا جمعه),
  which dishes the kitchen serves; a day left unticked simply is not
  served (the demo kitchens close on Friday, like the real dining
  halls). Customers read the same grid read-only from every menu
  («برنامه هفتگی»). New `meal_plans` table (schema v5) keyed
  (restaurant, weekday, dish) with cascade cleanup when a dish leaves
  the menu; the whole week is replaced in one transaction, and a plan
  with an out-of-range day or a duplicated dish is refused before the
  transaction opens.
- **Plan-aware reservations** — a scheduled order is now checked
  against the plan: every dish in the cart must be ticked for the
  pickup weekday, otherwise the server answers `off_plan` with the
  day's Persian name and the offending dishes before any row is
  written. Kitchens that never published a plan keep serving whatever
  their menu lists. The desktop checkout runs the same check locally,
  so the customer learns about it before paying, not from the wire.
- **Wire commands** — `set_meal_plan` (owner-only, whole-grid replace,
  audited as `meal_plan_updated`) and `get_meal_plan` (any session,
  dish names and prices joined in).
- **Demo data** — کباب‌سرای حافظ and پیتزا پاردیس publish their week;
  برگر بام never gets around to it, so both paths are visible in the
  demo.
- `mealplan_tests` (7 cases): the Saturday-based weekday mapping,
  plan round trips and per-day lookups, whole-week replacement,
  malformed-plan rejection, off-plan cart detection, cascade cleanup.

### Changed
- `smoke_test.py` publishes a plan through the wire, re-reads it, and
  books both an on-plan and an off-plan reservation — 72 checks now;
  the plain v2.11 reservation rules check moved to برگر بام, the one
  kitchen without a plan.
- `docs/PROTOCOL.md` §2 documents the two commands, §3 the `off_plan`
  answer, §9 the new error; `docs/COMPARISON.md` moves meal plans to
  "shipped".

## [2.11.0] — 2026-11-30

The "reserve Wednesday's lunch on Monday" release: scheduled
reservations, the feature the university food-automation suites always
had and the v2.10 comparison pass flagged as the next one to borrow.

### Added
- **Scheduled reservations with pickup slots** — the checkout grew a
  " رزرو برای زمان دیگر" toggle with a calendar picker clamped to the
  same rules the server enforces: at least **30 minutes** ahead, at
  most **7 days** out. On the wire, `place_order` takes an optional
  `scheduled_for` (`yyyy-MM-ddTHH:mm`); a slot that breaks the rules
  answers `invalid_schedule` with a Persian explanation before any row
  is written. The canonical slot is stored on the order row (schema
  v4 migration `scheduled_for`), echoed in the reply, and shows up in
  `get_orders`, the restaurant dashboard (new "زمان تحویل رزرو"
  column) and the customer's history (" تحویل رزروشده: …").
- `orders_tests` grew two suites: the reservation rules (malformed
  input, lead time, horizon, normalization) and a scheduled-order
  round trip through the database.

### Changed
- `smoke_test.py` places a real reservation and re-reads it through
  `get_orders`; a past slot is probed too and must be refused.
- `docs/PROTOCOL.md` §3 documents the `scheduled_for` contract.
- `docs/COMPARISON.md` moves the reservations row to "shipped".

## [2.10.0] — 2026-11-25

The "know the neighbours" release: a review pass over the products
IUT-Food compet with - the university food-automation suites and the
SnappFood-class delivery apps - two features borrowed from that
review, and one security upgrade of our own (`docs/COMPARISON.md`
documents the whole exercise).

### Added
- **Account lockout on repeated failed logins** — the defence every
  campus food-automation system has for its student wallets. Five
  consecutive wrong passwords lock the username for ten minutes: the
  server answers `account_locked` with `retry_after_seconds` before
  even touching the database, the attempt lands in the audit trail as
  `login_throttled`, the client shows a Persian hint with the
  remaining time. Shared across connections (reconnecting resets
  nothing), a successful login resets the counter, attempts during
  the cooldown never extend it, and neighbours are never affected.
  New `loginthrottle_tests` suite (7 cases) pins every rule.
- **Instant search inside the restaurant list and every menu** —
  the delivery apps' basic courtesy. The launcher already filtered
  restaurants; now the list dialog and each menu dialog have a live
  box (`جستجو در همین فهرست…` / `جستجوی غذا در این منو…`) that
  narrows as you type: pure client-side, ZWNJ/RLM-tolerant matching
  (نیم‌فاصله typed or not, same result), clear button, no extra
  round-trips.
- **`docs/COMPARISON.md`** — honest field notes against the
  neighbours: what they do better, what IUT-Food does better, what
  v2.10 borrowed, and what stays on the list on purpose (scheduled
  reservations with pickup slots, allergen tags, Android push).

### Changed
- `smoke_test.py` grew a lockout scenario (probed last, on a
  throwaway username, so it can never interfere with the checks
  before it).
- `docs/PROTOCOL.md` §1 documents the `account_locked` reply.
- Dropped five accidental duplicate `#include "version.h"` lines in
  `connectionhandler.cpp` left over from an earlier merge.

## [2.9.0] — 2026-11-23

The "everywhere" release: the same sources now ship as native
artifacts for four platforms, and the client runs on sandboxed
platforms without touching its desktop behaviour.

### Added
- **Android APK (arm64-v8a)** — the release workflow cross-builds
  the client with the Qt 6.8 Android kit against the NDK and attaches
  a debug-signed, directly-installable APK to every tag
  (`docs/ANDROID.md` covers install, server connection and
  troubleshooting). Launcher icons in five densities, app label and
  package id (`ir.iut.food`) come from the new
  `packaging/android/res` tree.
- **Self-contained Debian package** — `scripts/package_deb.sh`
  stages the client + server with their Qt libraries, the xcb/eglfs/
  offscreen platform plugins, the WebP image formats and the SQLite
  driver under `/opt/iut-food` (`$ORIGIN` rpaths), adds a `.desktop`
  entry and an hicolor icon, and builds `iut-food_<v>_amd64.deb` —
  no system Qt required on the target machine.
- **macOS DMG** — a new release job builds the client as an .app
  bundle and deploys it with `macdeployqt -dmg`.
- **`CITATION.cff`** — the repo is now citable; the GitHub
  "Cite this repository" button picks it up.

### Changed
- **Platform-aware database location** — the client kept its
  database next to the binary, which is read-only on Android (inside
  the APK) and inside the bundle on macOS. The new `AppDirs` helper
  moves it to `QStandardPaths::AppDataLocation` on those two
  platforms; Windows and Linux keep the portable
  *database-next-to-binary* behaviour (and `run_demo.sh` keeps
  working unchanged).
- **Release matrix** — `release.yml` now produces windows-x64.zip,
  linux-x64.tar.gz + amd64.deb, macos.dmg and android-arm64.apk,
  each with SHA-256 checksums, plus a `workflow_dispatch` trigger for
  manual re-runs.
- **One brand mark everywhere** — a proper app icon (a white serving
  cloche on the stylesheet-blue tile) is compiled into the Windows
  executables (`.ico` resource), bundled into the macOS .app
  (`.icns`), installed by the deb, shown in the window/taskbar on
  every desktop OS and used for the Android launcher in all five
  densities; regenerate the whole set with
  `scripts/make_brand_assets.py`.
- **Packages that explain themselves** — every release archive
  extracts into one folder: the two executables (double-click
  launchers on Windows) on top, `docs/` and `licenses/` beside them
  and a bilingual `START-HERE.txt` quickstart (English + فارسی);
  the Linux tarball adds an optional `desktop/install-desktop.sh`
  menu-entry installer, and the Windows zip exposes only the two
  launchers with the Qt runtime tucked into `runtime/`.

### Fixed (carried over from the Nov 20 push)
- **TLS by default on the client** — new connections are encrypted
  unless explicitly switched off; the self-signed waiver is scoped to
  the host you actually consented to (the server keeps printing the
  cleartext warning when it runs without certificates).
- **Docker hardening** — the server container runs as a dedicated
  non-root user (UID 1001; 24.04 images reserve 1000).
- **`docs/adr/0001`** — the opt-in-TLS + offline-first design is
  recorded as an architecture decision record.

## [2.8.0] — 2026-11-18

The "presentable" release: one command runs the whole product, the
client finishes the v2.7 version handshake on screen, and the desktop
UX gets the polish a reviewer expects.

### Added
- **One-command demo** (`scripts/run_demo.sh`) — builds when needed,
  parks your database aside, lets the server seed a fresh one, waits
  for the built-in `--healthcheck` probe and launches the client;
  `--tls`, `--metrics` and `--no-client` variants; closing the client
  restores your data. The click-by-click tour lives in the new
  `docs/DEMO.md`, and `scripts/make_demo_gif.py` stitches the
  screenshot gallery into the README's `docs/images/demo.gif`.
- **Permanent connection & server-version status bar** — the
  customer workspace pins two labels instead of flashing 4-second
  messages: the link state (with a `TLS` badge on encrypted
  sessions) and the release the server announced in its login reply.
- **`docs/ARCHITECTURE.md`** — module map, the life of a request,
  the security-model table and the threading model in one document.

### Changed
- **The client listens to the version handshake** — since v2.7 every
  login reply carries `server_version`; the client kept dropping the
  field. `NetworkManager::serverVersion()` plus two new signals
  surface it in the status bar, and the server's `outdated_client`
  warning finally reaches the user as a 12-second status message.
- ⌨ **Desktop-standard shortcuts & hints** — `F1` opens About (which
  now names the MIT license and the repository), `Ctrl+Q` quits,
  `Ctrl+F` jumps into the restaurant search (which gained a clear
  button), tooltips explain every launcher button and toolbar action,
  and window titles carry the running release.

### Fixed
- **Flaky snapshot collisions on coarse clocks** — two rapid
  snapshots could land on the same millisecond stamp, and `VACUUM INTO`
  refuses to overwrite an existing file (it made the backup retention
  test fail intermittently under ctest). Destinations are now
  uniquified with zero-padded suffixes, keeping lexical order ==
  chronological order for pruning.
- **README test table repeated the three v2.7 suites three times** —
  one row per suite again; the clone instructions also say
  `cd IUT_Food` (the directory git actually creates).

## [2.7.0] — 2026-11-18

The "observable & operational" release: the server joins standard
monitoring stacks (Prometheus, Docker health), the admin console
exports its reports, and CI grows an ASan+UBSan leg.

### Added
- **Prometheus `/metrics` endpoint** (`src/server/metricsserver.h`) —
  start the server with `--metrics-port 9101` and any Prometheus
  scraper can read nine families in the text exposition format
  (build info with version label, uptime, active/total sessions,
  accepted/TLS connections, served/rejected requests, auth failures).
  Read-only, one-shot HTTP/1.0, plain HTTP by design (scraping belongs
  on the internal network); 404 for unknown paths, 405 for non-GET
  methods. The same counters power `get_server_stats`, so the admin
  tab and a Grafana panel can never disagree.
- **Version handshake on the wire** — a new unauthenticated `ping`
  command answers `pong` with `server_version` and `server_time`, and
  every login reply names the release; an optional `client_version`
  field earns `"warning": "outdated_client"` when the client's major
  version is behind (purely additive: older clients are unaffected).
- **`--healthcheck` probe + Docker `HEALTHCHECK`** — the server
  binary can probe a running instance (send `ping`, expect a pong with
  a version) and exit 0/1, so the Dockerfile ships a real
  `HEALTHCHECK` and `docker compose` services go green in `docker ps`.
  The probe runs before any database is opened, so it never touches
  the SQLite file of the process it checks.
- **CSV export in the admin console** — new " خروجی CSV" buttons on
  the reports tab and the order browser. The CSV writer implements
  RFC 4180 quoting and prepends a UTF-8 BOM so Persian headers survive
  Excel on Windows (a test pins the exact quoting of
  `فست فود "قهرمان"` and `9,700`).
- **Three new test suites** — `metrics_tests` (text format + real
  HTTP round trips), `csv_tests` (quoting, BOM, Persian) and
  `handshake_tests` (ping, version fields, outdated-client warning
  against a real in-process server). Fourteen suites, 73 cases. The
  protocol smoke test grew eight v2.7 checks.
- **`linux-asan` preset + CI sanitizers job** — the whole suite
  compiles with `-fsanitize=address,undefined -fno-sanitize-recover=all`
  (`cmake --preset linux-asan`) and runs green in a new CI job.
  Leak detection stays off in the preset: Qt keeps intentional
  process-lifetime singletons LeakSanitizer would misreport.
- **Issue & PR templates** — GitHub issue forms for bugs (component,
  steps, platform, version) and feature requests, plus a PR checklist.

### Fixed
- **`iut-food-server --version` lied** — it still printed `2.5.0`
  while v2.6's changelog claimed a single version header; it now reads
  `IUT_FOOD_VERSION` like everything else.
- **Qt 6's UTF-8 decoder eats the BOM** — `QString::fromUtf8` treats
  a leading U+FEFF as encoding metadata and returns an empty string;
  the CSV writer therefore emits the byte-order mark as an explicit
  `QChar(0xFEFF)` (documented in `csvwriter.h`, pinned by a test that
  would otherwise have passed vacuously with an empty needle).

## [2.6.0] — 2026-11-15

The "presentable product" release: everything a reviewer pokes before
trusting a repo now matches what the code actually does, plus a live
operations view inside the admin console.

### Added
- **Live server-health tab in the admin console** — a new "سلامت سرور"
  tab calls the admin-only `get_server_stats` command and shows uptime,
  active/total sessions, accepted connections, TLS connections, served
  and rate-limited requests and auth failures; it refreshes every time
  the tab is opened or the refresh button is pressed. (The command
  existed since v2.2 — no client UI ever called it, while the README
  already advertised "live server-health stats".)
- **`--no-demo-data` server flag** — real deployments can now start a
  fresh database empty instead of silently seeding `admin/admin123`,
  demo restaurants, pre-charged wallets and coupon codes.
- ℹ **About dialog in the client launcher** — the GUI finally says which
  release it is (the server had `--version` from the start).
- **CMakePresets.json** — `cmake --preset linux-release` /
  `windows-release` with matching build and ctest presets.
- **`.clang-format` + `.clang-tidy`** — the code style that used to
  live only in CONTRIBUTING prose is now a machine-readable baseline
  (`clang-format -i` on touched files; the linter stays advisory).
- **Backup failure-path regression test** — a snapshot into an
  unwritable destination must fail with a truthful message and must not
  leak its named SQLite connection (see the fix below). The blocked
  destination is built portably (a regular file where the backup
  directory belongs): the first cut chmod'ed a directory read-only,
  which Windows ignores for folders, so the suite failed on
  windows-2022 while Ubuntu stayed green. Unit suite count: eleven
  suites, 60 cases.
- **Screenshot pipeline** — the driver captures a thirteenth window
  (the server-health tab) and `scripts/convert_screenshots.py` documents
  the PNG→WebP step that used to be tribal knowledge; three orphaned
  screenshots from an older numbering scheme were dropped.

### Fixed
- **BackupManager failure paths** — open()/`VACUUM INTO` failures
  returned early and left a dead named connection in Qt's global
  registry per failed snapshot (unbounded growth on an unwritable
  backup directory), and `backupFinished(false, …)` emitted an **empty**
  message because `m_lastError` was never written. Both fixed; the new
  regression test pins the behaviour.

### Changed
- **CI actually exercises TLS now** — the Ubuntu leg runs the full
  smoke suite a second time against a `--tls-cert/--tls-key` server
  (README claimed this since v2.3; now it is true, and the push branch
  filter of the workflow was double-checked while in there).
- **SECURITY.md rewritten** — the old policy still claimed "no TLS,
  unsalted SHA-256, no session auth", i.e. it contradicted v2.1–v2.3.
  It now carries the real supported-version matrix, the actual security
  posture with pointers to the tests, and the honest remaining
  limitation (clear-text credentials without TLS).
- **CONTRIBUTING.md refreshed** — presets-based quick start, the
  screenshot regeneration recipe, the one-version rule, and metric
  numbers that no longer drift ("50+ checks" instead of a hardcoded
  count from v2.0).
- **One version to rule them all** — `src/common/version.h` is the
  single source of truth: CMake parses it into `project(VERSION)`, the
  server `--version`, the client About dialog and the screenshot driver
  all read the same macro (the driver still claimed 2.0.0 in v2.5).

## [2.5.0] — 2026-11-14

The "operability" release: the server can now back itself up on a
schedule and answers "who did what" with a machine-readable audit trail.

### Added
- **Rolling SQLite snapshots** (`src/common/backupmanager.h`) — `--backup-dir`
  enables `VACUUM INTO` snapshots, which stay valid, fully compacted
  databases even while orders are being written in WAL mode;
  `--backup-interval` (default 60 min) paces them and `--backup-keep`
  (default 5) bounds the directory. A baseline snapshot runs at start-up
  and a final one during the graceful shutdown, so `docker stop` never
  loses more than a minute of data; a failed snapshot logs a warning and
  never stops the server.
- **JSONL audit trail** (`src/common/auditlog.h`) — `--audit-file` appends
  one compact JSON object per security-relevant event: `login_ok` /
  `login_failed`, `logout`, `moderation` (block / unblock / delete /
  approve), `coupon_created` / `coupon_toggled`, `wallet_topup` /
  `wallet_paid` and `order_placed` — each with actor, peer address and
  structured amounts or ids. Rotated at 5 MiB, 3 generations kept; one
  event per line means `jq` is already a working security report.
- **Compose side channels** — the demo services now write snapshots and
  the audit trail into the existing data volume (`/data/backups`,
  `/data/audit/audit.jsonl`), so they survive container recreation.
- **`backup_tests` (4 cases) + `audit_tests` (3 cases)** — snapshot
  validity against a second connection, retention pruning, disabled and
  missing-source error modes, JSONL shape and rotation. Eleven suites /
  59 cases total.

### Changed
- `get_server_stats` responses are unchanged, but the admin panel's data
  now has an offline twin: the audit trail can answer "who blocked this
  user" without touching the server.

## [2.4.0] — 2026-11-11

The "performance & observability" release: the data layer gets the standard
SQLite tuning for a long-running service, and the server finally ships a
real logger plus a graceful shutdown path.

### Added
- **Rotating file logger** (`src/common/logger.h`) — `--log-file` mirrors every
  line into a size-rotated file (5 MiB per generation, 3 kept as
  `server.log.1`, `server.log.2`); `--log-level` filters by severity
  (debug / info / warning / error, a typo falls back to info). Per-request
  round trips are logged as `debug` with their duration; rejections as
  `warning`.
- **Graceful shutdown** — SIGTERM / SIGINT / Ctrl+C / `docker stop` close the
  listener, send every connected client a final `{"type":"server_shutdown"}`
  notification, flush, and exit 0. POSIX signals are handled through an
  async-signal-safe atomic flag polled by the event loop; Windows uses
  `SetConsoleCtrlHandler`.
- **`logger_tests` suite (4 cases)** — level filtering, rotation generations,
  stderr-only fallback and the level parser. Nine suites / 52 cases total.
- **WAL regression check** — `orders_tests` asserts every freshly opened
  database reports `journal_mode = wal` and `synchronous = 1`.
- **Compose log volume** — both demo services now write
  `/data/logs/server.log` inside the existing data volume.
- **Benchmark `--pacing` flag** — sustained runs can stay deliberately under
  the 25 req/s token-bucket refill (a 50×200 unpaced run trips the limiter by
  design); `--label` annotates the results JSON.

### Changed
- **SQLite performance profile** — every opened database now runs with
  `journal_mode = WAL`, `synchronous = NORMAL` and a 5 s busy timeout, so
  readers never block writers and rare contention waits instead of failing.
- **Prepared-statement reuse** — the hot read paths (login lookup,
  restaurant listing, menu, wallet balance, order lists, wallet history) reuse
  compiled statements instead of re-preparing on every request.
- **Measured effect** (same 2-core sandbox, same workload): throughput stays
  at the event-loop ceiling (~400 req/s burst, 632 req/s paced) while
  **p50 drops 1.70 → 1.06 ms and p99 3.52 → 2.78 ms** in the burst run, and
  p50 0.83 → 0.37 ms / p99 2.43 → 1.75 ms in the paced 10,000-request run.
  The baseline numbers are kept in `docs/benchmark-results-baseline.json` and
  the chart now draws both releases side by side.
- `docs/PROTOCOL.md` gains §13 (logging + graceful shutdown).

## [2.3.0] — 2026-11-10

The "encrypted transport" release: the same newline-delimited JSON protocol can
now travel inside a standard TLS channel, end to end — server flags, client
switch, tests and CI included.

### Added
- **TLS transport (opt-in)** — start the server with
  `--tls-cert certs/server.crt --tls-key certs/server.key` and every connection
  performs a standard TLS 1.2/1.3 handshake (QSslSocket +
  `startServerEncryption`); the framing stays byte-identical and the listener
  keeps the same port. Plain-text clients are disconnected during the
  handshake, never answered in the clear.
- **Certificate loading** — `Server::enableTls()` parses PEM chains and
  RSA/EC keys, logs parse failures and keeps the server in plain mode instead
  of starting half-configured.
- **Client connection settings** — the login dialog gained a connection
  section (server address, port, **رمزگذاری TLS** switch, self-signed consent
  checkbox); all four values persist via `QSettings`, and the network manager
  no longer forgets a custom host/port when it re-establishes a session.
- **`tls_tests` suite (4 cases)** — boots a real server in-process with the
  bundled `tests/certs/*.pem` fixtures (CN=localhost, SAN 127.0.0.1):
  handshake + certificate identity, encrypted login + wallet round-trip, a
  chat broadcast between two TLS clients, and rejection of a plain-text
  client. Skips itself when the Qt build has no TLS backend.
- **TLS demo stack** — `docker-compose.yml` grew a `server-tls` service
  (profile `tls`) that mounts `./certs`; `scripts/generate_certs.sh` creates a
  self-signed SAN certificate in one line.
- **`tls_connections` counter** — `get_server_stats` now reports how many
  connections completed the handshake.

### Changed
- CI: the smoke suite runs **a second time over TLS** (`--tls --port 1235`)
  on the Ubuntu job, and the `main`-branch push trigger is fixed
  (a corrupted `branches` filter previously silenced it).
- The server code is built as a linkable `iutfood_server` library so the TLS
  suite can boot it in-process; the executable target shrinks to `main.cpp`.
- `scripts/smoke_test.py` accepts `--tls` and `--port` and checks the
  negotiated protocol version and cipher when run encrypted.
- Unit test count grows from 7 suites / 43 cases to **8 suites / 47 cases**.

## [2.2.0] — 2026-11-08

The "secure sessions" release: the wire protocol gets real authentication,
the admin console gets a gate, and the project gets Windows builds plus
an automated release pipeline.

### Added
- **Session authentication (wire protocol)** — a successful `login` now mints a
  256-bit session token (OS CSPRNG, hex-encoded) with a 30-minute sliding idle
  lifetime. Every other command must present it; sessions support `logout`,
  sweeping, and a 512-session store cap.
- **Role & ownership enforcement** — the server no longer trusts client-sent
  ids: wallets, profiles, orders and menus are checked against the session
  identity. Admin-only management (`get_users`, `block_user`, coupon manager…),
  restaurant-only menu/order commands and customer self-scoping are enforced in
  the dispatcher; violations answer `unauthorized` / `forbidden`.
- **`get_server_stats`** (admin) — uptime, active sessions, connections,
  requests served/rejected and auth failures, straight from the running server.
- **Windows build in CI** — a `windows-2022` matrix job runs the full pipeline
  (CMake → Qt Test → smoke suite) on every push, next to the Ubuntu job.
- **Automated release pipeline** (`release.yml`) — every `v*` tag now
  attaches a portable Windows x64 build (Qt DLLs bundled via `windeployqt`) and
  a Linux tarball to the GitHub release, each with a SHA-256 checksum; both are
  smoke-tested before upload.
- **Admin console sign-in** — the desktop admin panel asks for credentials
  (new `Admin` login mode) instead of opening unauthenticated.

### Changed
- The GUI clients open the authenticated TCP session right after the local
  sign-in succeeds; `NetworkManager` attaches the token to every outgoing
  request and parks requests that fire before the login round-trip finishes.
- `new_order_notification`s are stamped with the username bound to the
  session, so restaurant dashboards cannot be fed spoofed customer names.
- Smoke suite grown from 35 to 52 checks, including a dedicated
  authentication/authorization section (forged tokens, foreign wallets,
  role matrix, logout revocation).

### Security
- Previously **every** command — including user deletion, wallet charging and
  user listing — was callable without any credentials. v2.2 closes this by
  requiring a server-issued session for everything except `login` itself.

## [2.1.0] — 2026-10-31

The "production-ready" release: tested, hardened, containerised and measured.

### Added
- **Six Qt Test suites (33 cases)** — the PBKDF2 primitive is checked against the
  official RFC vectors; wallet atomicity, coupon rules, the canonical order-state
  machine, rate limiting and the legacy-hash migration all run against scratch
  databases. Wired into CI with `ctest`.
- **Docker** — a two-stage `Dockerfile` (distro Qt 6 toolchain → slim runtime) plus
  `docker-compose.yml` for a one-command demo server; CI builds the image and
  smoke-tests the running container on every push.
- **Benchmark harness** (`scripts/benchmark.py`) — 50 concurrent clients with
  per-request latency recording; the real results (394 req/s, p50 1.6 ms, p99 3.2 ms)
  are published in the README with a chart.

### Security
- **Salted password hashing** — passwords are now stored as
  `pbkdf2_sha256$<iterations>$<salt>$<hash>` (PBKDF2-HMAC-SHA256, 30 000 iterations,
  16-byte random salt, constant-time comparison), implemented on Qt's
  `QMessageAuthenticationCode` so the project stays dependency-free.
- **Transparent migration** — pre-v2.1 databases keep working: on the first
  successful login, a legacy unsalted SHA-256 digest is re-hashed to PBKDF2 in place.
- **Per-connection rate limiting** — a token bucket (60-request burst, 25 req/s
  refill) sheds floods; abusive connections receive `rate_limit_error` and are closed.
- **Message size cap** — frames larger than 64 KiB are rejected and the connection
  is closed before the read buffer can grow without bound.

### Fixed
- `updateOrderStatus` now reports failure for unknown/deleted order ids instead of
  silently succeeding (caught by the new unit tests).

## [2.0.0] — 2026-10-25

The "real product" release: money, discounts, live tracking and a dark mode.

### Added
- **Wallet** — per-user balance with a transactional top-up/payment API
  (`payFromWallet` deduces atomically and can never overdraw), a wallet page in the
  profile (balance, top-up, transaction log) and wallet payment at checkout with a
  live balance check that disables the pay button when funds are short.
- **Coupon codes** — `coupons` table with percent/fixed kinds, minimum order,
  usage limit and expiry; server-side validation + consumption tracking; admin
  manager tab (create / toggle) and a checkout box that validates live and shows
  the discount.
- **Live order tracking** — non-modal pipeline window
  (`placed → confirmed → shipped → delivered`, plus a cancelled state) that updates
  in place from the server's status pushes instead of interrupting modal dialogs.
- **Favorites** — bookmark restaurants from the menu dialog and filter the
  restaurant list down to them.
- **Reorder** — one button pushes a previous order's dishes back into the cart.
- **Dark / light themes** — full stylesheets applied application-wide, toggled
  from the launcher, the customer toolbar and the admin menu bar, persisted in
  `QSettings`; the admin console no longer carries a hard-coded stylesheet.
- Protocol: `get_wallet_balance`, `charge_wallet`, `pay_from_wallet`, `get_coupons`,
  `create_coupon`, `toggle_coupon`, `validate_coupon` and the
  `notify_order_placed` broadcast (`new_order_notification`).
- `scripts/smoke_test.py` grew from 22 to 35 checks (wallet, coupons, consumption,
  overdraw rejection, inactive coupons, new-order broadcast).
- Schema v3 with in-place migration: `users.balance`, `orders.discount`,
  `orders.coupon_code`, `orders.payment_method`, plus `wallet_transactions`,
  `coupons`, `favorites` tables — old v1/v2 databases upgrade automatically.
- `scripts/screenshot_driver.cpp` — offscreen capture driver that produces the
  documentation screenshots from the real windows.
- CONTRIBUTING.md, SECURITY.md, GitHub issue templates, release tags.

### Fixed
- **Duplicate orders**: going online while checking out re-inserted the order
  through `place_order` after it was already written locally. The client now
  broadcasts `notify_order_placed` (informational) instead of re-inserting.
- **Server and client used different SQLite files**: the server defaulted to
  `server.db` inside its working directory while the client opened
  `iut_food.db` next to its binary, so a same-machine demo silently split
  its data. Both now default to `iut_food.db` next to the binary
  (`--db` still overrides for split deployments).

### Changed
- Wallet charge + coupon consumption happen only after the order and its items
  are safely persisted; a failed wallet payment cancels the order it created.
- Demo seed now includes a pre-charged wallet (200,000 تومان), two demo coupons
  (`WELCOME20`, `IUT50`) and a bookmarked restaurant.
- Smoke-test coverage and documentation screenshots regenerated for v2.

## [1.0.0] — 2026-10-18

The first release that actually compiles, runs, and is safe to demo.
This is a complete overhaul of the original coursework tree.

### Fixed — correctness
- **Server did not compile**: `DataBaseHandler` was instantiated through a
  private constructor and includes used wrong file casing.
- **Customer requests never reached the server**: `NetworkManager::sendJson`
  forgot the `\n` framing the server parses with `canReadLine()`.
- **Admin panel could never connect** (port 5555 vs. server 1234) and used
  its network manager through an uninitialised pointer.
- **Order items were never persisted**: queries referenced a
  `menu_item_id` column that does not exist (`food_id` is the real one);
  the checkout path also inserted them twice.
- **Three different database files** were opened depending on which
  launcher button you clicked — now one `iut_food.db` per app.
- **The customer menu was always empty**: `MenuDialog` read the dead
  `menu_items` table; it now reads `foods`, the table actually written to.
- **Order status machine was broken**: the client stored Persian text, the
  restaurant dashboard compared against English literals. All states are
  now canonical (`pending/confirmed/shipped/delivered/cancelled`) with a
  Persian display mapping (`orderstatus.h`).
- **Every order belonged to "user 1"**: there was no login at all; the new
  login/registration dialog gives each customer a real session.
- **Profile screen listed all users' orders**; it is now scoped to the
  signed-in customer and items appear once (the nested debug loop is gone).
- **Admin selection operated on `user_id = 0`**: the table never stored the
  id in `Qt::UserRole`; block/delete/approve now hit the right row.
- **Admin charts showed hard-coded demo numbers**; all four reports are
  computed from live server data (plus a new ratings report).
- Restaurant dashboard "Created At" column was never filled; leak on every
  launcher click fixed; cart is emptied after checkout; duplicate
  `get_restaurants` requests and double-connected signals removed.

### Changed
- New **`LoginDialog`** (customer / restaurant modes) with registration.
- `NetworkManager` and `AdminNetworkManager` merged into one correct
  singleton; the server pushes `order_status_update_notification`.
- Server gained `--port` / `--db` flags, real broadcasts (chat + status),
  and a `get_reviews` command; the unused Qt-Creator `mainwindow` template
  and the dead `hasOrder` chat path were removed.
- Demo data is seeded automatically on first launch (restaurants, menus,
  orders, one review) — every screen has content out of the box.
- Food names are snapshotted into `order_items`, so order history survives
  menu edits and deletions.
- Passwords stored as SHA-256 hashes (see README roadmap for the caveat).
- Prepared statements everywhere (the restaurant search had string-built SQL).
- Bundled **Vazirmatn** font + RTL layout; all screens share one visual theme.
- All images converted to **WebP** (1.04 MB hero → 121 KB) and actually
  shipped via the resource file (the old `resourses.qrc` referenced three
  files that did not exist and was never compiled into any binary).

### Added
- Live **chat tab** in the restaurant dashboard.
- Customer-side **delivery confirmation** and star-rating flow.
- `scripts/smoke_test.py` — 22-check end-to-end protocol test.
- CMake build (Qt 5.15+/Qt 6), qmake retained, GitHub Actions CI.
- Documentation: architecture diagrams, `docs/PROTOCOL.md`, screenshots.

### Removed
- Dead code: broken `order.cpp`, six unused `NetworkManager` request
  methods, empty `adminpanel.ui` / `profilepanel.ui` placeholders,
  debug database-status helpers, commented-out blocks.
