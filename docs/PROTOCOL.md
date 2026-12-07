# IUT-Food Network Protocol

The client and the server speak **newline-delimited JSON over TCP**
(default port `1234`). Every request is one line ending with `\n`;
every response is one line ending with `\n`.

- Requests carry a `"command"` field.
- Responses echo `"command"` and set `"type": "response"` (or a
  dedicated `type` for pushed data).
- Push notifications (`*_notification`, `restaurant_list_response`) are
  sent **without** a matching request — the client dispatches them by
  their `type` field.
- Since **v2.2** every command except `login` must carry the session
  token issued by the server (see §1). Since **v2.7** the exception
  list has exactly one more member: the unauthenticated `ping` probe.

---

## 1. Authentication (v2.2)

The wire protocol is **session-token authenticated**. `login` is the
only unauthenticated data command; a successful login mints a 256-bit
token (32 bytes from the OS CSPRNG, hex-encoded) that represents the
signed-in identity `(user_id, role, username)`. (The `ping` probe of
v2.7 needs no session either - it exchanges no credentials.)

### `ping` (v2.7, unauthenticated)
The liveness probe behind `--healthcheck`, Docker `HEALTHCHECK` and
load balancers. No session, no arguments; the answer names the
running release so a plain probe doubles as a compatibility check.
```json
→ {"command": "ping"}

← {"type": "pong", "command": "ping", "server_version": "2.7.0",
   "server_time": 1763475900123}
```
`server_time` is the server clock in epoch milliseconds — cheap way
for a client to sanity-check its own clock. Everything else in this
section (except `login`) requires a session token.

### `login`
```json
→ {"command": "login", "username": "demo_customer", "password": "123456",
   "client_version": "2.7.0"}

← {"type": "response", "command": "login", "success": true,
   "role": "customer", "user_id": 2,
   "server_version": "2.7.0",
   "session_token": "9f86d081884c7d65…(64 hex chars)",
   "expires_in": 1800}
```

- `session_token` — present only on success. Attach it to every
  subsequent request as the `"token"` field.
- `expires_in` — idle lifetime in seconds (default 1800 = 30 min).
  The window is **sliding**: each accepted request refreshes it.
- `server_version` (v2.7) — the running release on every login reply.
- `client_version` (v2.7, optional request field) — lets the client
  report itself. When its **major** version is older than the
  server's, the reply carries `"warning": "outdated_client"`; login
  still succeeds and minor-version drift is tolerated silently. The
  field is optional — older clients that never send it are unaffected.
- **Account lockout (v2.10)** — after **5 consecutive failed logins**
  for the same username, further attempts for the next **10 minutes**
  are refused before the database is even consulted:
  ```json
  ← {"type": "response", "command": "login", "success": false,
     "error": "account_locked", "retry_after_seconds": 600}
  ```
  The throttle is shared across all connections, so reconnecting does
  not reset the count; a successful login resets it, attempts made
  while locked do not extend the cooldown, and other usernames are
  never affected. Each refused attempt lands in the audit trail as
  `login_throttled`.
- Passwords are stored as salted PBKDF2-HMAC-SHA256 on the server
  (30 000 iterations); the raw password is only ever visible on the
  wire of this demo protocol (see Roadmap).

### `logout`
Revokes the presented token immediately. Any later use of it answers
`unauthorized`.
```json
→ {"command": "logout", "token": "…"}
← {"type": "response", "command": "logout", "success": true}
```

### `change_password` (v2.18)
Changes the signed-in account's password.  The current password is
always required, the new one must pass the shared password policy
(8–128 characters, not the username, not a single repeated character,
not one of the most common passwords), and a wrong current password
counts toward the same five-strikes lockout as a failed `login`.
```json
→ {"command": "change_password", "token": "…",
   "current_password": "123456", "new_password": "saffron-rice-42"}
← {"type": "response", "command": "change_password", "success": true,
   "other_sessions_revoked": 1}
```
On success every **other** session of the account is revoked and its
open connections receive `session_revoked` (reason `password_changed`);
the calling session stays signed in.  Refusals:
`weak_password` (+ `reason`: `too_short`, `too_long`, `same_as_username`,
`single_character`, `too_common`, and a Persian `message`),
`wrong_password`, or `account_locked` (+ `retry_after_seconds`).

### Authorization model
The server **never trusts client-sent ids**. `user_id` /
`customer_id` / `restaurant_id` fields are cross-checked against the
session; ownership checks read the database.

| Scope | Commands | Rule |
|---|---|---|
| public | `login` | no token required |
| any session | `get_restaurants`, `validate_coupon`, `get_meal_plan`, `logout` | valid token |
| any session (scoped) | `get_menu_items_for_restaurant` | admins and customers read any menu; a restaurant session only its own |
| any session (self) | `get_wallet_balance`, `get_wallet_transactions` | wallet identity is derived from the authenticated session; client-supplied `user_id` is ignored |
| any session (self) | `change_password` (v2.18) | acts on the session's own account; the current password is required |
| customer (self) | `get_my_orders`, `place_order`, `submit_review` | order ownership is derived from the authenticated session; client-supplied customer IDs are not authoritative |
| customer (self) | `update_profile` | the requested `user_id` must match the authenticated session |
| chat room / order party | `send_chat_message`, `notify_order_placed` | caller must be the order's customer or its restaurant; pushes travel only between those parties |
| restaurant (own) | `add_menu_item`, `update_menu_item`, `delete_menu_item`, `get_orders_for_restaurant`, `set_meal_plan` | order-list scope is derived from the session; menu and meal-plan mutations verify the restaurant role and ownership |
| restaurant + customer | `update_order_status` | restaurants: pending→confirmed/cancelled, confirmed→shipped; customers: pending→cancelled or shipped→delivered; admins may set any valid state except that `cancelled` is terminal and `delivered` can only become `cancelled` (v2.18) |
| payment provider only | wallet credit | top-ups require a verified payment-provider callback; the public `charge_wallet` command is rejected |
| admin only | `get_users`, `block_user`, `unblock_user`, `delete_user`, `approve_restaurant`, `disapprove_restaurant`, `get_orders`, `get_reviews`, `get_coupons`, `create_coupon`, `toggle_coupon`, `get_server_stats`, `get_audit_log` | session role must be `admin` |

Failures answer `unauthorized` (no/invalid/expired token) or
`forbidden` (valid token, insufficient role or ownership):
```json
← {"type": "response", "command": "get_users", "success": false,
   "error": "unauthorized", "message": "Authentication required: …"}
← {"type": "response", "command": "block_user", "success": false,
   "error": "forbidden", "message": "Admin role required."}
```

Sessions live in server memory (never persisted); a server restart
simply means the clients log in again.

**Account state is re-checked on every request (v2.18).**  A token is
only honoured while its account still exists, is not blocked and (for a
restaurant) is approved — the rule `login` applies.  Otherwise the reply
is `account_inactive` and the token is revoked on the spot:
```json
← {"type": "response", "command": "get_my_orders", "success": false,
   "error": "account_inactive",
   "message": "This account has been blocked, removed or is awaiting approval."}
```
When an admin blocks, deletes or disapproves an account (or the account
changes its password from another device), the server additionally
tells that account's open connections why and closes them:
```json
⟳ {"type": "session_revoked", "reason": "block_user"}
```
`reason` is the moderation command (`block_user`, `delete_user`,
`disapprove_restaurant`) or `password_changed`.

### `get_server_stats` (admin)
Operational counters, useful with the benchmark harness:
```json
→ {"command": "get_server_stats", "token": "…"}

← {"type": "response", "command": "get_server_stats", "success": true,
   "uptime_seconds": 372, "active_sessions": 3, "sessions_opened_total": 9,
   "connections_accepted": 11, "requests_served": 214,
   "requests_rejected": 0, "auth_failures": 2}
```

### `get_audit_log` (admin, v2.16)
Reads back the JSONL audit trail the server writes since v2.5 (logins,
moderation, wallet movements, coupon actions) — the panel tab over the
same file an operator could `docker compose exec` for. Records come
back **newest first**, spanning every rotated generation plus the
active file; a disabled or empty trail answers an empty list, never an
error. Optional `limit` (1–1000, default 200):
```json
→ {"command": "get_audit_log", "token": "…", "limit": 50}

← {"type": "response", "command": "get_audit_log", "success": true,
   "data": [
     {"ts": "2026-12-03 08:18:08.957", "kind": "login_ok",
      "actor": "admin", "extra": {"ip": "::ffff:127.0.0.1"}}
   ]}
```
Reading the trail is not itself audited (the trail records actions,
not views); the same records also stay on disk next to the server via
`--audit-file`, in exactly the same order.

## 2. Restaurants & menu

### `get_restaurants`
Filters are optional; the literal values `"همه"` / `"All"` / `""` mean
*no filtering*.
```json
→ {"command": "get_restaurants", "name": "", "type": "فست فود", "location": ""}

← {"type": "restaurant_list_response", "command": "get_restaurants",
   "data": [
     {"id": 4, "name": "پیتزا پاردیس", "type": "فست فود",
      "location": "منطقه 2", "price_range": 1}
   ]}
```

### `get_menu_items_for_restaurant`
```json
→ {"command": "get_menu_items_for_restaurant", "restaurant_id": 4}

← {"type": "response", "command": "get_menu_items_for_restaurant",
   "success": true,
   "data": [{"id": 5, "name": "پیتزا پپرونی", "price": 320000.0,
             "description": "خمیر ایتالیایی…"}]}
```

### `search_foods` (v2.14)
The customer's question "who serves X?" answered in one command: a
substring match over the menus of **every approved kitchen** (the same
visibility rule as `get_restaurants`).  Read-only, so any signed-in
role may ask.
```json
→ {"command": "search_foods", "query": "پیتزا"}

← {"type": "response", "command": "search_foods", "success": true,
   "foods": [
     {"id": 5, "restaurant_id": 4, "restaurant_name": "پیتزا پاردیس",
      "name": "پیتزا پپرونی", "price": 320000.0,
      "description": "خمیر ایتالیایی، پپرونی، پنیر موزارلا"},
     {"id": 11, "restaurant_id": 5, "restaurant_name": "برگر بام",
      "name": "پیتزا سبزیجات", "price": 260000.0,
      "description": "سبزیجات تازه و پنیر موزارلا"}
   ]}
```
Rows are ordered by kitchen name, then dish name, and each carries
`restaurant_id` + `restaurant_name` so a client can fill the cart
straight from the results.  A blank or whitespace-only `query` is
refused with the `empty_query` error of §9.

### `add_menu_item` / `update_menu_item` / `delete_menu_item`
```json
→ {"command": "add_menu_item", "restaurant_id": 4,
   "name": "پیتزا چهارپنیر", "price": 350000, "description": "…"}

← {"type": "response", "command": "add_menu_item", "success": true}
```
`update_menu_item` and `delete_menu_item` address the dish by `"id"`.

### `set_meal_plan` (v2.12)
Publishes the restaurant's **weekly meal plan** — the campus suites'
"which dish on which day" grid — replacing the whole week in one
transaction. Only the restaurant itself may publish its plan; the
plan is a flat array of `{weekday, food_id}` rows. Weekdays are
Saturday-based: `0=شنبه … 6=جمعه`; a weekday with no rows means the
kitchen does not serve that day (scheduled reservations for it are
refused, see §3).
```json
→ {"command": "set_meal_plan", "restaurant_id": 4,
   "plan": [{"weekday": 0, "food_id": 5}, {"weekday": 2, "food_id": 5}]}

← {"type": "response", "command": "set_meal_plan", "success": true}
```
A plan with an out-of-range weekday or the same dish twice on one day
answers `success: false` and touches nothing. Publishing is audited as
`meal_plan_updated`.

### `get_meal_plan` (v2.12)
Any session may read a plan; rows carry the dish name and current
price. `"published": false` marks a restaurant that never set one.
```json
→ {"command": "get_meal_plan", "restaurant_id": 4}

← {"type": "response", "command": "get_meal_plan", "success": true,
   "published": true,
   "data": [{"weekday": 0, "food_id": 5, "name": "پیتزا پپرونی",
             "price": 320000.0}]}
```

## 3. Ordering

Order states use the canonical vocabulary `pending`, `confirmed`, `shipped`,
`delivered` and `cancelled`. Role-specific transitions are enforced by the
server. The UI translates them to Persian via `orderstatus.h`.

### `get_my_orders`
Returns the authenticated customer's order history, including each order's
canonical item snapshots. The server does not accept a customer ID filter.

### `place_order`

**Reviewed price (2.19).** A successful login advertises `checkout_price_guard: true`.
`max_total` is an optional JSON number (0 through 1e14, in toman): the maximum
payable amount approved by the customer, not a price override. After pricing the
actual menu items and validating the coupon, the checkout transaction rejects a
higher total with `price_changed` (`invalid_max_total` for an invalid ceiling).
Neither rejection creates an order, a wallet debit or a coupon use. A lower total
is allowed. The original receipt is returned when retrying an already committed
`request_id`, even if the menu has changed in the meantime.

Supplying `max_total` also means the caller can read a zero-total receipt. A valid
full discount consumes the coupon once and creates the order normally, but no
wallet payment. Cancellation releases the coupon without recording a cash refund.
Requests without a ceiling retain the pre-2.19 behaviour for fully discounted meals.
Checkout is server-authoritative. The client sends only food IDs and
quantities; submitted names, prices, totals and customer IDs are ignored.
The server derives the customer from the authenticated session, reloads
prices and names from the restaurant's menu, and calculates the final total.
The optional `request_id` is an idempotency key (up to 64 characters):
retrying the same request ID for the same customer returns the original
order instead of charging or creating it twice.

Order header, item snapshots, coupon consumption and wallet debit are
committed in one SQLite transaction. If any step fails (including an
insufficient wallet balance or a coupon-use race), the whole transaction
rolls back and no partial order remains.
```json
→ {"command": "place_order", "request_id": "8c2c…", "restaurant_id": 4,
   "payment_method": "wallet", "coupon_code": "WELCOME20",
   "items": [{"id": 5, "quantity": 1}]}

← {"type": "response", "command": "place_order", "success": true,
   "order_id": 3, "total_price": 328000}
```
`payment_method` is `"cash"` by default or `"wallet"`. A failed wallet
payment leaves no order row; the client keeps the cart and displays the
server's error.

**Scheduled reservations (v2.11, optional)** — add a `scheduled_for`
field and the order becomes a reservation for a future pickup slot
instead of an order-now request:
```json
→ {"command": "place_order", "customer_id": 2, "restaurant_id": 4,
   "total_price": 300000,
   "items": [{"id": 5, "name": "پیتزا پپرونی", "price": 320000, "quantity": 1}],
   "scheduled_for": "2026-12-05T12:30"}

← {"type": "response", "command": "place_order", "success": true,
   "order_id": 9, "total_price": 300000,
   "scheduled_for": "2026-12-05T12:30"}
```
- the slot is validated server-side: at least **30 minutes** ahead, at
  most **7 days** out, ISO form `yyyy-MM-ddTHH:mm` (a space-separated
  form is accepted and normalized to ISO)
- a rejected slot answers `success: false` + `"error": "invalid_schedule"`
  plus a Persian `"message"` explaining which rule tripped
- the canonical slot rides on the order row and comes back in
  `get_orders` / `get_orders_for_restaurant`; ordinary orders carry no
  `scheduled_for`
- since v2.12 a reservation also aims at the restaurant's **weekly meal
  plan**: when the kitchen published one, every ordered dish must be
  ticked for the pickup weekday. A dish the kitchen does not serve
  that day answers `success: false` + `"error": "off_plan"` with the
  day's Persian name and the offending dishes in the `"message"` —
  before any row is written. A kitchen without a published plan keeps
  serving its whole menu
- the desktop checkout exposes the same rules through a calendar picker
  clamped to the valid window (`checkoutdialog.cpp`)

### `notify_order_placed` (v2.13: validated, targeted)
Clients that write orders to the shared database directly (offline-first)
use this command so the restaurant's live sessions learn about the order
without re-inserting it.  Since v2.13 it is neither a broadcast nor a
trust-the-caller command:

- the order row must exist (`order_not_found` otherwise),
- only the order's own customer may announce it (`forbidden` otherwise),
- every field of the push is read back from the database row — the
  caller's `restaurant_id` / `total_price` / `customer` are ignored.
```json
→ {"command": "notify_order_placed", "order_id": 12, "restaurant_id": 4,
   "total_price": 328000, "customer": "demo_customer"}

← {"type": "response", "command": "notify_order_placed", "success": true}

⟳ push to the owning restaurant's sessions only:
{"type": "new_order_notification",
 "data": {"order_id": 12, "restaurant_id": 4, "total_price": 328000,
          "customer": "demo_customer"}}
```

### `get_orders`
With `"restaurant_id"` → only that restaurant's orders; without → all
orders (admin).
```json
→ {"command": "get_orders", "restaurant_id": 4}

← {"type": "response", "command": "get_orders",
   "data": [{"id": 3, "restaurant_id": 4, "customer_id": 2,
             "status": "pending", "total_price": 410000,
             "created_at": "2026-11-02 18:53:49"}]}
```

### `get_orders_for_restaurant`
Restaurant-scoped variant that also resolves the customer username:
```json
→ {"command": "get_orders_for_restaurant", "restaurant_id": 4}

← {"type": "response", "command": "get_orders_for_restaurant", "success": true,
   "data": [{"id": 3, "customer_username": "demo_customer", "status": "pending",
             "total_price": 410000, "created_at": "2026-11-02 18:53:49"}]}
```

### `update_order_status`
```json
→ {"command": "update_order_status", "order_id": 3, "new_status": "confirmed"}

← {"type": "response", "command": "update_order_status", "success": true}

⟳ push to the order's customer + restaurant only (v2.13):
{"type": "order_status_update_notification",
 "data": {"order_id": 3, "new_status": "confirmed"}}
```
Invalid status values are rejected by the database layer.  The status-
change push is private (v2.13): it reaches the order's customer and its
restaurant only — other connected sessions see nothing.

**Cancellation settles the order (v2.18).**  Moving an order to
`cancelled` (the restaurant rejecting it, the customer cancelling it
while pending, or an admin refunding it) runs in one database
transaction with:

- a **wallet refund** of exactly what the order debited and has not
  already returned (computed from the order's own wallet ledger, so a
  repeated or mirrored cancellation never pays twice), recorded as a
  `refund` entry in `get_wallet_transactions`;
- the **coupon use released** (`used_count − 1`), so a limited code is
  not burnt by an order that never happened.

The reply and the push carry the credited amount when there was one:
```json
← {"type": "response", "command": "update_order_status", "success": true,
   "refunded": 162000}
⟳ {"type": "order_status_update_notification",
   "data": {"order_id": 6, "new_status": "cancelled", "refunded": 162000}}
```
`cancelled` is terminal for every role; trying to leave it answers
`invalid_status_transition`.

### Conformance

This document is **enforced, not just written**: `scripts/smoke_test.py`
exercises every command above — plus the §10 connection guards and the
§13 shutdown push — against a live server on every CI push, in plain
mode and over TLS, and against the packaged artifacts of every release.
Point it at any deployment (including the Docker image a phone will
talk to) to verify it before letting clients connect:

```bash
python3 scripts/smoke_test.py --host <server-ip> --port 1234
```

## 4. Chat (per-order rooms, v2.13)

### `send_chat_message`
Since v2.13 chat is private to one order: the room's members are the
order's customer and the order's restaurant, and nobody else.  The
command therefore requires a real order and a party of that order:

- the order must exist — `success: false` + `"error": "order_not_found"`,
- the sender must be that order's customer or its restaurant —
  `success: false` + `"error": "forbidden"` otherwise (an admin is not
  a room member either),
- the `sender` field of the request is ignored: the server names the
  speaker on the wire from the authenticated session, so a spoofed
  name never reaches the other side.
- the text is trimmed and must be 1–1000 characters (v2.18) —
  `success: false` + `"error": "invalid_message"` otherwise.

The reply is `{"success": true}`; the message itself travels as a push
to the room's other sessions (every window of both parties, not the
originating connection — it rendered its own line already):
```json
→ {"command": "send_chat_message", "order_id": 3,
   "message_text": "سلام، سفارش آماده است"}

← {"type": "response", "command": "send_chat_message", "success": true}

⟳ push to the order's customer + restaurant (except the sender's own
  connection):
{"type": "new_chat_message_notification",
 "data": {"order_id": 3, "sender": "pizza_pardis",
          "message_text": "سلام، سفارش آماده است"}}
```

## 5. Reviews

### `submit_review`
One review per order (UNIQUE constraint). `rating` is clamped to 1–5;
the server resolves `restaurant_id` / `customer_id` from the order.
```json
→ {"command": "submit_review", "order_id": 3, "rating": 4,
   "review_text": "سریع بود"}

← {"type": "response", "command": "submit_review", "success": true}
```

### `get_reviews`
```json
→ {"command": "get_reviews"}

← {"type": "response", "command": "get_reviews",
   "data": [{"order_id": 3, "restaurant_id": 4,
             "restaurant_name": "پیتزا پاردیس",
             "customer_name": "demo_customer", "rating": 4,
             "comment": "سریع بود", "created_at": "2026-11-02 18:59:44"}]}
```

## 6. Profiles & administration

### `update_profile`
```json
→ {"command": "update_profile", "user_id": 2,
   "data": {"username": "demo_customer", "address": "تهران"}}

← {"type": "response", "command": "update_profile", "success": true}
```
`data.username` is the **login name**.  Since v2.18 it must be 3–32
characters with no blanks, control or invisible formatting characters
(`invalid_profile` otherwise), the address is capped at 300 characters,
and a rename is reflected by the account's live sessions (audit lines
and server-stamped chat senders use the new name).

### `get_users`
```json
→ {"command": "get_users"}

← {"type": "response", "command": "get_users",
   "data": [{"id": 2, "username": "demo_customer", "role": "customer",
             "is_active": true, "is_approved": true}]}
```

### `block_user` / `unblock_user` / `delete_user`
```json
→ {"command": "block_user", "user_id": 2}
← {"type": "response", "command": "block_user", "success": true}
```
Since v2.18: `success` is `false` for an id that does not exist; an admin
cannot block, delete or disapprove their own account (`forbidden`); and a
successful block, delete or disapproval revokes the target's sessions
and closes its connections with a `session_revoked` push (§1).
`delete_user` cascades through the account's orders, reviews, menu and
wallet history and cannot be undone — the admin console asks first.

### `approve_restaurant` / `disapprove_restaurant`
Toggles `is_approved` on a `role = 'restaurant'` account; unapproved
restaurants never appear in `get_restaurants`.
```json
→ {"command": "approve_restaurant", "user_id": 5}
← {"type": "response", "command": "approve_restaurant", "success": true}
```

## 7. Wallet (v2)

Every user carries a `balance`. All mutations go through transactional
SQL, so concurrent payments can never overdraw a wallet.

### `get_wallet_balance`
```json
→ {"command": "get_wallet_balance", "user_id": 2}
← {"type": "response", "command": "get_wallet_balance", "balance": 200000}
```

### `get_wallet_transactions`
Returns the authenticated user's recent wallet entries (amount, kind,
order ID and timestamp).  `kind` is `topup`, `payment` or — since
v2.18 — `refund` (credited back when a wallet-paid order is cancelled).

### `charge_wallet` and `pay_from_wallet`
Both standalone mutation commands are rejected. Wallet debits happen only
inside the atomic `place_order` transaction. Wallet credits require a
verified payment-provider callback; no payment gateway is integrated yet,
so the client-side top-up control is disabled.

## 8. Coupons (v2)

Coupon kinds: `"percent"` (value = percent, ≤ 100) and `"amount"`
(value = تومان). Constraints enforced by the server: `min_order`,
`max_uses` (`0` = unlimited), `expires_at` (`""` = never), `is_active`.
Since v2.18 `create_coupon` refuses a negative `min_order` or `max_uses`
and codes over 64 characters, and `expires_at` must be `""`,
`"yyyy-MM-dd"` (valid through 23:59:59 of that day) or
`"yyyy-MM-dd HH:mm:ss"`; it is stored in the full form.

### `create_coupon` (admin)
```json
→ {"command": "create_coupon", "code": "WELCOME20", "kind": "percent",
   "value": 20, "min_order": 100000, "max_uses": 100, "expires_at": ""}
← {"type": "response", "command": "create_coupon", "success": true}
```

### `get_coupons`
```json
→ {"command": "get_coupons"}
← {"type": "response", "command": "get_coupons",
   "data": [{"id": 1, "code": "WELCOME20", "kind": "percent", "value": 20,
             "min_order": 100000, "max_uses": 100, "used_count": 3,
             "is_active": true, "expires_at": ""}]}
```

### `toggle_coupon` (admin)
```json
→ {"command": "toggle_coupon", "coupon_id": 1, "active": false}
← {"type": "response", "command": "toggle_coupon", "success": true}
```

### `validate_coupon`
On a 2.19 server, an optional `preview_id` string is echoed on a completed preview
(up to 64 characters). Clients use it to discard responses for an older preview.
Read-only check used by the checkout dialog; answers Persian error text
in `message` when the code is unknown, inactive, expired, exhausted or
below `min_order`.
```json
→ {"command": "validate_coupon", "code": "welcome20", "total": 410000}
← {"type": "response", "command": "validate_coupon", "ok": true,
   "discount": 82000, "coupon_id": 1, "message": "کد تخفیف اعمال شد "}
```
Codes are case-insensitive (normalized to upper-case on both sides).

## 9. Errors

Unknown commands answer immediately:
```json
→ {"command": "does_not_exist"}
← {"type": "response", "command": "does_not_exist", "error": "Unknown command"}
```
Malformed lines (not JSON, no `"command"`) are dropped with a log entry.

Authentication/authorization failures (v2.2) answer with
`success: false` plus an `error` discriminator:

| `error` | Meaning | Typical cause |
|---|---|---|
| `unauthorized` | no valid session | token missing, forged or expired; also after `logout` |
| `forbidden` | session lacks role/ownership | customer calling an admin command, touching a foreign wallet, editing another profile, publishing another restaurant's meal plan, chatting in a room you are not a party of… |
| `account_locked` (v2.10) | username throttled | 5 consecutive failed logins; retry after `retry_after_seconds` |
| `invalid_schedule` (v2.11) | pickup slot rejected | `scheduled_for` in the past, beyond 7 days, or malformed |
| `off_plan` (v2.12) | dish not on that day's meal plan | scheduled order for a weekday the kitchen does not serve the dish |
| `order_not_found` (v2.13) | the order row does not exist | `notify_order_placed` / `send_chat_message` with a bogus `order_id` |
| `empty_query` (v2.14) | nothing typed to look for | `search_foods` with a blank or whitespace-only `query` |
| `invalid_status_transition` | not allowed by the lifecycle | skipping a step, or leaving the terminal `cancelled` state |
| `account_inactive` (v2.18) | the token's account may no longer act | blocked, deleted or disapproved after the token was issued; the token is revoked |
| `weak_password` (v2.18) | new password fails the policy | `change_password`; `reason` names the rule |
| `wrong_password` (v2.18) | current password does not match | `change_password`; counts toward the login lockout |
| `invalid_profile` (v2.18) | login name or address rejected | `update_profile` outside the username rules |
| `invalid_message` (v2.18) | chat text empty or too long | `send_chat_message` outside 1–1000 characters |

## 10. Connection guards (v2.1)

The server protects itself per TCP connection:

- **Rate limiting** — each connection gets a token bucket of 60 requests with a
  25 req/s refill. A connection that exhausts the bucket receives one explanation
  and is disconnected:
```json
← {"type": "rate_limit_error", "message": "Too many requests"}
```
  The limit is per connection, so 50 concurrent clients each get their own budget.
- **Message size cap** — a single frame longer than 64 KiB (with or without the
  terminating newline) is dropped and the connection is closed:
```json
← {"type": "rate_limit_error", "message": "Message too large"}
```
- **Login cost** — every `login` performs one PBKDF2-HMAC-SHA256 derivation
  (30 000 iterations) on the server; clients should treat login as a slow-path
  command (~30 ms) and keep other requests on the fast path. Passwords created
  before v2.1 are migrated from unsalted SHA-256 to PBKDF2 automatically on the
  first successful login.  Since v2.18 a login for an unknown, blocked or
  unapproved username pays the same derivation, so response timing no longer
  reveals which accounts exist.

## 11. Session guards (v2.2)

- **Token issuance** — only a successful `login` obtains a token; there is no
  other way onto the server. Tokens are 256-bit values from the operating
  system CSPRNG (`QRandomGenerator::system()`), so they cannot be guessed or
  forged by cycling connection ids.
- **Idle expiry** — a session dies after 30 minutes without traffic (sliding
  window, refreshed by every accepted request). The server sweeps expired
  sessions once a minute and caps the store at 512 live sessions, so login
  floods cannot grow memory without bound.
- **Role matrix** — the dispatch table enforces the §1 authorization model on
  every command; a customer session simply cannot reach `block_user`, and a
  restaurant session cannot read another restaurant's orders.
- **Identity stamping** — pushed `new_order_notification`s carry the
  username bound to the session, so restaurant dashboards cannot be fed a
  spoofed customer name.
- **Revocation (v2.18)** — besides `logout`, a session ends when its account
  is blocked, deleted or disapproved, or when the account changes its password
  from another device (§1).  A disconnect alone does not revoke a token.
- **Lockout bookkeeping (v2.18)** — failed-login counters decay after the
  ten-minute window, and the table is bounded (10 000 usernames, pruned every
  minute) without ever evicting a running lock.

## 12. Transport security — TLS (v2.3)

The framing is byte-identical with and without TLS: the JSON lines of
this document are simply wrapped inside a standard TLS 1.2/1.3 channel
instead of raw TCP. The server listener stays on the **same port**;
when it runs with a certificate it accepts *only* TLS connections (a
plain-text client is disconnected during the handshake, never answered
in the clear).

### Enabling it (server)

```bash
iut-food-server --tls-cert certs/server.crt --tls-key certs/server.key
```

- Both flags together or neither; without them the listener is plain TCP.
- The certificate must be PEM; the key can be RSA or EC, unencrypted
  (`QSslKey` parses both).
- No client certificates are requested — the server authenticates
  clients through the §1 session tokens, not through mutual TLS.
- `get_server_stats` reports how many connections completed the
  handshake under `tls_connections`.

### Certificates for a demo

`scripts/generate_certs.sh` creates a self-signed pair
(`certs/server.crt` + `certs/server.key`) with
`subjectAltName=DNS:localhost,IP:127.0.0.1` — exactly what modern TLS
stacks require for a loopback demo. For real deployments use a
CA-signed certificate and keep the key out of any shared folder.

### Client side

The login dialog has a connection section: server address, port, a
**رمزگذاری TLS** switch and a **پذیرش گواهی self-signed** consent
checkbox (off = the handshake aborts and the certificate error is
shown). Both switches persist via `QSettings`; the JSON wire format,
session tokens and the smoke suite (`scripts/smoke_test.py --tls`) are
identical to plain mode.

### In the test suite

`tests/tls_tests.cpp` boots a real server in-process with the bundled
`tests/certs/*.pem` fixtures and verifies: the handshake presents the
expected certificate, login + wallet round-trips stay encrypted, a chat
room round-trip between an order's two parties reaches the kitchen over
TLS, and a plain-text client is rejected. The suite skips itself when
the Qt build has no TLS backend.

## 13. Server logging (v2.4)

The server mirrors everything it logs to stderr **and** (since v2.4) to an
optional size-rotated file, so a long-running deployment can be inspected
after the fact:

```
iut-food-server --log-file logs/server.log --log-level info
```

| Flag | Meaning |
|---|---|
| `--log-file <path>` | append to this file; rotated at 5 MiB into `<path>.1`, `<path>.2`, `<path>.3` (3 generations); omitted = stderr only |
| `--log-level <level>` | minimum severity: `debug` < `info` < `warning` < `error`; a typo falls back to `info` |

Line shape (all lines carry a millisecond timestamp and a component tag):

```
2026-11-11 19:12:44.312 [info] server: listening on port 1234 (TLS enabled) | database: /data/iut_food.db
2026-11-11 19:12:51.880 [debug] req: ::ffff:127.0.0.1 get_menu_items_for_restaurant 1ms
2026-11-11 19:13:02.115 [warning] guard: rejecting client ::ffff:10.0.0.7: Message too large
2026-11-11 19:14:00.000 [info] tls: handshake complete: ::ffff:127.0.0.1 | TLS_AES_256_GCM_SHA384
```

Levels are assigned so the file stays readable at the default `info`:
per-request round trips (with durations) are `debug`, connection lifecycle
and TLS handshakes are `info`, rate-limit / frame-cap rejections are
`warning`, and start-up failures are `error`.

### Graceful shutdown

`SIGTERM` / `SIGINT` / Ctrl+C / `docker stop` are handled as a shutdown
request: the listener closes, every connected client receives a final
`{"type":"server_shutdown"}` notification before its socket closes, and the
process exits with code 0. Clients treat the note like any other
notification (unknown types are ignored), so older clients simply see the
connection end.

## 14. Backups and audit trail (v2.5)

Two operational side channels complete the picture: rolling database
snapshots for disaster recovery and a machine-readable audit trail for
"who did what".

### Rolling backups

```
iut-food-server --db /data/iut_food.db --backup-dir /data/backups \
                --backup-interval 60 --backup-keep 5
```

| Flag | Meaning |
|---|---|
| `--backup-dir <dir>` | enable snapshots into this directory (default: disabled) |
| `--backup-interval <min>` | minutes between snapshots (default 60; a baseline snapshot is taken at start-up) |
| `--backup-keep <n>` | how many generations survive (default 5; pruning runs after every snapshot) |

Snapshots are produced with SQLite's `VACUUM INTO`, which takes a
consistent read snapshot of the WAL database and writes it fully
compacted, so every file is a valid database that opens even while the
server is running. Names are `iut_food-backup-YYYYMMDD-HHMMSS-zzz.db`
(zero-padded, millisecond resolution), and one final snapshot is taken
during the graceful shutdown, so `docker stop` never loses more than a
minute of data. Every snapshot attempt is logged (`[info] backup:` on
success, `[warning] backup:` on failure); a failed backup never stops
the server.

### Audit trail (JSONL)

```
iut-food-server --audit-file /data/audit/audit.jsonl
```

With the flag set, every security-relevant action appends exactly one
compact JSON object per line (rotated at 5 MiB, 3 generations kept):

```json
{"actor":"demo_customer","extra":{"amount":150000,"ip":"::ffff:127.0.0.1"},"kind":"wallet_topup","ts":"2026-11-14 21:04:11.123"}
{"actor":"admin","extra":{"action":"block_user","ip":"::ffff:127.0.0.1","target_id":7},"kind":"moderation","ts":"2026-11-14 21:06:40.002"}
```

| Kind | When |
|---|---|
| `login_ok` / `login_failed` | every login attempt, actor = attempted username |
| `logout` | session revocation |
| `moderation` | `block_user`, `unblock_user`, `delete_user`, `approve_restaurant`, `disapprove_restaurant` |
| `coupon_created` / `coupon_toggled` | admin coupon management |
| `wallet_topup` / `wallet_paid` | successful wallet movements, with `amount` |
| `order_placed` | successful order, with `order_id` and `total` |

Every record carries `ts` (server local time, millisecond precision),
`kind`, `actor` (username or `?`) and, when available, `extra.ip` — the
client address. The file is plain JSON Lines, so `jq 'select(.kind ==
"login_failed")' audit.jsonl` is already a working security report.
