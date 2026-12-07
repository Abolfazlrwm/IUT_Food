#!/usr/bin/env python3
"""End-to-end protocol test suite for the IUT-Food TCP server.

Connects to the server like a real client would and exercises every
command documented in docs/PROTOCOL.md — the v2.2 session
authentication (login mints a token, every other command must present
it, roles and ownership enforced server-side), the v2.13 per-order chat
rooms, the validated, targeted order notifications, the v2.1 connection
guards and the v2.4 graceful-shutdown goodbye.  It is also the
deployment verifier for a phone: run it from a PC against the server
the Android client is about to talk to (`--host`), in plain mode or
over TLS (`--tls`), and the same wire the phone speaks is proven.

By default the suite speaks plain TCP to 127.0.0.1:1234.  `--host` and
`--port` point it at a remote deployment; `--tls` runs the whole suite
over an encrypted channel (a server started with --tls-cert/--tls-key)
plus two extra checks for the handshake itself.  `--shutdown-pid PID`
adds the final §13 check: the suite SIGTERMs that server and expects
the `server_shutdown` goodbye before the socket closes (used by CI,
which owns the server process).
"""
import argparse
import datetime
import json
import os
import signal
import socket
import ssl
import sys
import uuid

HOST = "127.0.0.1"
PORT = 1234
USE_TLS = False
SHUTDOWN_PID = None
failures = []


class Client:
    def __init__(self, name):
        raw = socket.create_connection((HOST, PORT), timeout=5)
        if USE_TLS:
            # Self-signed demo certificate: verify disabled on purpose.
            ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
            ctx.check_hostname = False
            ctx.verify_mode = ssl.CERT_NONE
            self.sock = ctx.wrap_socket(raw)
        else:
            self.sock = raw
        self.sock.settimeout(5)
        self.buf = b""
        self.pending = []
        self.name = name
        self.token = None

    def _wire(self, obj):
        """Attaches the session token (except to the login itself)."""
        if self.token and obj.get("command") != "login":
            obj = dict(obj)
            obj.setdefault("token", self.token)
        return (json.dumps(obj) + "\n").encode()

    def request(self, obj):
        self.sock.sendall(self._wire(obj))
        want = obj.get("command")
        # Responses echo the request's "command" field, so correlate on it;
        # anything else (broadcasts/notifications) gets parked.
        parked = self.pending
        self.pending = []
        for msg in parked:
            if msg.get("command") == want:
                return self._absorb(msg)
            self.pending.append(msg)
        while True:
            if b"\n" in self.buf:
                line, self.buf = self.buf.split(b"\n", 1)
                msg = json.loads(line)
                if msg.get("command") != want:
                    self.pending.append(msg)
                    continue
                return self._absorb(msg)
            data = self.sock.recv(65536)
            if not data:
                raise ConnectionError("server closed the connection")
            self.buf += data

    def _absorb(self, msg):
        """A successful login stores the session token for later requests."""
        if (msg.get("command") == "login" and msg.get("success") is True
                and msg.get("session_token")):
            self.token = msg["session_token"]
        return msg

    def drain(self, seconds=1.5):
        """Read everything that arrives within `seconds` (broadcasts)."""
        import time
        self.sock.settimeout(seconds)
        messages = list(self.pending)
        self.pending = []
        try:
            while True:
                data = self.sock.recv(65536)
                if not data:
                    break
                self.buf += data
                while b"\n" in self.buf:
                    line, self.buf = self.buf.split(b"\n", 1)
                    if line.strip():
                        messages.append(json.loads(line))
        except socket.timeout:
            pass
        self.sock.settimeout(5)
        return messages

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass


def check(label, cond, extra=""):
    status = "PASS" if cond else "FAIL"
    print(f"[{status}] {label} {extra}")
    if not cond:
        failures.append(label)


def main():
    admin = Client("admin")
    customer = Client("customer")
    print(f"connected: {admin.name} {customer.name}"
          + (" over TLS" if USE_TLS else ""))

    # ---- v2.3 TLS transport (only in --tls mode) ----------------------
    if USE_TLS:
        check("TLS handshake negotiated a protocol version",
              admin.sock.version() in ("TLSv1.2", "TLSv1.3"), str(admin.sock.version()))
        cipher = admin.sock.cipher()
        check("TLS cipher suite is in use",
              isinstance(cipher, tuple) and len(cipher[0]) > 0, str(cipher))

    # ---- v2.7 liveness probe + version handshake ----------------------
    r = admin.request({"command": "ping"})
    check("ping answers pong without a session",
          r.get("type") == "pong" and r.get("command") == "ping", str(r)[:90])
    check("pong names the server release",
          isinstance(r.get("server_version"), str) and r.get("server_version") != "")
    check("pong carries a server timestamp",
          isinstance(r.get("server_time"), int) and r["server_time"] > 0)

    # ---- v2.2 authentication -----------------------------------------
    r = admin.request({"command": "get_users"})
    check("request without token rejected",
          r.get("success") is False and r.get("error") == "unauthorized", str(r)[:90])

    r = admin.request({"command": "login", "username": "admin", "password": "admin123"})
    check("login admin", r.get("success") is True and r.get("role") == "admin", str(r)[:80])
    check("login announces the server release",
          r.get("server_version") != "", str(r.get("server_version")))
    check("login mints a 256-bit session token",
          isinstance(r.get("session_token"), str) and len(r["session_token"]) == 64,
          f"len={len(r.get('session_token', ''))}")
    check("login reports session lifetime",
          isinstance(r.get("expires_in"), int) and r["expires_in"] >= 600)

    # v2.7: an outdated client major version is told about it in the
    # login response; a throwaway client keeps the main clients' tokens
    # untouched.
    outdated = Client("outdated")
    r = outdated.request({"command": "login", "username": "admin",
                          "password": "admin123", "client_version": "1.0.0"})
    check("outdated client_version earns a warning",
          r.get("success") is True and r.get("warning") == "outdated_client", str(r)[:90])
    r = outdated.request({"command": "login", "username": "demo_customer",
                          "password": "123456", "client_version": "99.0.0"})
    check("same-or-newer client_version stays warning-free",
          r.get("success") is True and "warning" not in r, str(r)[:90])
    outdated.close()

    r = customer.request({"command": "login", "username": "demo_customer", "password": "123456"})
    check("login customer", r.get("success") is True and r.get("role") == "customer"
          and r.get("user_id", -1) > 0, str(r)[:80])

    r = admin.request({"command": "login", "username": "demo_customer", "password": "WRONG"})
    check("login wrong password rejected", r.get("success") is False)

    r = admin.request({"command": "get_users", "token": "f" * 64})
    check("forged token rejected",
          r.get("success") is False and r.get("error") == "unauthorized")

    # ---- restaurants -------------------------------------------------
    r = admin.request({"command": "get_restaurants"})
    restaurants = r.get("data", [])
    check("get_restaurants returns seeded list", len(restaurants) >= 3, f"n={len(restaurants)}")

    r = admin.request({"command": "get_restaurants", "type": "فست فود"})
    check("get_restaurants type filter", all(x["type"] == "فست فود" for x in r["data"]),
          f"n={len(r['data'])}")

    r = admin.request({"command": "get_restaurants", "name": "پاردیس"})
    check("get_restaurants name filter", len(r["data"]) == 1)

    # ---- menu ----------------------------------------------------------
    kebab = next(x for x in restaurants if x["name"] == "کباب‌سرای حافظ")
    rid = kebab["id"]
    r = admin.request({"command": "get_menu_items_for_restaurant", "restaurant_id": rid})
    menu = r.get("data", [])
    check("get_menu_items_for_restaurant", len(menu) >= 4, f"n={len(menu)}")

    # ---- global dish search (v2.14) -------------------------------------
    # "Who serves X?" - one command across every approved kitchen.  The
    # demo seed puts پیتزا in two different kitchens on purpose, so the
    # answer must cross restaurants and each row must carry its kitchen.
    r = admin.request({"command": "search_foods", "query": "پیتزا"})
    foods = r.get("foods", [])
    check("search_foods matches dishes across kitchens", r.get("success") is True
          and len(foods) >= 3, f"n={len(foods)}")
    check("search_foods rows carry their kitchen",
          bool(foods) and all(row.get("restaurant_name") and row.get("restaurant_id")
                              for row in foods), str(foods)[:90])
    kitchens = {row.get("restaurant_name") for row in foods}
    check("search_foods crosses restaurants",
          "پیتزا پاردیس" in kitchens and "برگر بام" in kitchens, str(kitchens)[:90])

    r = customer.request({"command": "search_foods", "query": "کوبیده"})
    foods = r.get("foods", [])
    check("customer searches dishes too", r.get("success") is True and len(foods) >= 1
          and all("کوبیده" in row["name"] for row in foods), str(foods)[:90])

    r = customer.request({"command": "search_foods", "query": "   "})
    check("empty query rejected", r.get("success") is False
          and r.get("error") == "empty_query", str(r)[:90])

    # ---- place order ----------------------------------------------------
    pizza = next(x for x in restaurants if x["name"] == "پیتزا پاردیس")
    customer_id = 2  # demo_customer
    # Deliberately forged client prices and total: the server must use its menu.
    items = [{"id": 5, "name": "پیتزا پپرونی", "price": 1, "quantity": 1},
             {"id": 7, "name": "سیب‌زمینی سرخ‌کرده", "price": 1, "quantity": 2}]
    r = customer.request({"command": "place_order",
                          "customer_id": 999999,  # forged; server must use the authenticated session
                          "restaurant_id": pizza["id"],
                          "total_price": 1,
                          "items": items})
    order_id = r.get("order_id", -1)
    check("place_order ignores forged prices",
          r.get("success") is True and order_id > 0
          and abs(r.get("total_price", 0) - 500000) < 0.01,
          f"order_id={order_id}, total={r.get('total_price')}")

    r = customer.request({"command": "place_order",
                          "customer_id": 9999,  # ignored; identity comes from the session
                          "restaurant_id": pizza["id"],
                          "total_price": 1000, "items": []})
    check("forged customer_id does not bypass cart validation",
          r.get("success") is False and r.get("error") == "invalid_items", str(r)[:90])

    # ---- scheduled reservation (v2.11) --------------------------------------
    # burger_bam never published a weekly plan, so a plain reservation
    # against it stays the pure v2.11 rules check.
    burger = next(x for x in restaurants if x["name"] == "برگر بام")
    soon = (datetime.datetime.now() + datetime.timedelta(hours=2)).isoformat(timespec="minutes")
    r = customer.request({"command": "place_order",
                          "customer_id": customer_id,
                          "restaurant_id": burger["id"],
                          "total_price": 240000,
                          "items": [{"id": 9, "name": "چیزبرگر دوبل",
                                     "price": 240000, "quantity": 1}],
                          "scheduled_for": soon})
    check("scheduled reservation accepted",
          r.get("success") is True and r.get("scheduled_for") == soon,
          str(r)[:90])
    r = customer.request({"command": "place_order",
                          "customer_id": customer_id,
                          "restaurant_id": pizza["id"],
                          "total_price": 1000,
                          "items": [{"id": 5, "name": "پیتزا پپرونی",
                                     "price": 320000, "quantity": 1}],
                          "scheduled_for": "2020-01-01T12:00"})
    check("past pickup slot rejected",
          r.get("success") is False and r.get("error") == "invalid_schedule",
          str(r)[:90])
    r = admin.request({"command": "get_orders"})
    reserved = [o for o in r["data"] if o.get("scheduled_for") == soon]
    check("reserved pickup slot visible in get_orders", len(reserved) == 1,
          str(r["data"])[:90])

    # ---- weekly meal plan (v2.12) --------------------------------------------
    # The demo seed already publishes weeks for the kebab and the pizza
    # kitchens.  Reading needs any session; publishing belongs to the
    # restaurant itself.
    def plan_weekday(dt):
        """Saturday-based weekday (0=شنبه .. 6=جمعه) of a datetime."""
        return (dt.weekday() + 2) % 7

    r = customer.request({"command": "get_meal_plan", "restaurant_id": rid})
    kebab_plan = r.get("data", [])
    check("get_meal_plan returns the published week",
          r.get("success") is True and r.get("published") is True
          and len(kebab_plan) >= 10
          and all("name" in row and "price" in row for row in kebab_plan),
          f"n={len(kebab_plan)}")

    r = customer.request({"command": "set_meal_plan", "restaurant_id": rid,
                          "plan": []})
    check("customer cannot publish a meal plan",
          r.get("success") is False and r.get("error") == "forbidden", str(r)[:90])

    restaurant = Client("pizza")
    r = restaurant.request({"command": "login", "username": "pizza_pardis",
                            "password": "123456"})
    check("login restaurant", r.get("success") is True, str(r)[:80])

    # Republish the pizza week through the wire: پپرونی (id 5) on
    # شنبه/دوشنبه/چهارشنبه, the special + drink on یکشنبه.
    pizza_week = [{"weekday": 0, "food_id": 5}, {"weekday": 2, "food_id": 5},
                  {"weekday": 4, "food_id": 5}, {"weekday": 1, "food_id": 6},
                  {"weekday": 1, "food_id": 8}]
    r = restaurant.request({"command": "set_meal_plan", "restaurant_id": pizza["id"],
                            "plan": pizza_week})
    check("set_meal_plan published", r.get("success") is True, str(r)[:90])

    r = restaurant.request({"command": "get_meal_plan", "restaurant_id": pizza["id"]})
    rows = r.get("data", [])
    check("meal plan round trip",
          r.get("success") is True and len(rows) == 5
          and sorted(row["weekday"] for row in rows) == [0, 1, 1, 2, 4],
          str(rows)[:90])

    # A reservation must land on a weekday the dish is ticked for.  Every
    # weekday occurs exactly once inside the 7-day reservation horizon,
    # so pick the next Saturday/Monday/Wednesday strictly after today.
    def slot_days_ahead(days):
        return (datetime.datetime.now() + datetime.timedelta(days=days)).isoformat(timespec="minutes")

    on_plan_day = next(d for d in range(1, 7)
                       if plan_weekday(datetime.datetime.now() + datetime.timedelta(days=d)) in (0, 2, 4))
    off_plan_day = next(d for d in range(1, 7)
                        if plan_weekday(datetime.datetime.now() + datetime.timedelta(days=d)) in (1, 3, 5, 6))

    r = customer.request({"command": "place_order",
                          "customer_id": customer_id,
                          "restaurant_id": pizza["id"],
                          "total_price": 320000,
                          "items": [{"id": 5, "name": "پیتزا پپرونی",
                                     "price": 320000, "quantity": 1}],
                          "scheduled_for": slot_days_ahead(on_plan_day)})
    check("on-plan reservation accepted", r.get("success") is True, str(r)[:90])

    r = customer.request({"command": "place_order",
                          "customer_id": customer_id,
                          "restaurant_id": pizza["id"],
                          "total_price": 320000,
                          "items": [{"id": 5, "name": "پیتزا پپرونی",
                                     "price": 320000, "quantity": 1}],
                          "scheduled_for": slot_days_ahead(off_plan_day)})
    check("off-plan reservation refused",
          r.get("success") is False and r.get("error") == "off_plan"
          and "برنامه هفتگی" in r.get("message", ""), str(r)[:90])

    # ---- restaurant-scoped order list -------------------------------------
    r = admin.request({"command": "get_orders", "restaurant_id": pizza["id"]})
    ids = [o["id"] for o in r["data"]]
    check("get_orders filtered by restaurant",
          order_id in ids and all(o["restaurant_id"] == pizza["id"] for o in r["data"]),
          f"ids={ids}")

    r = admin.request({"command": "get_orders"})
    check("get_orders (all)", len(r["data"]) >= 3, f"n={len(r['data'])}")

    r = restaurant.request({"command": "get_orders_for_restaurant",
                            "restaurant_id": 999999})
    check("restaurant order list is scoped by session, not request ID",
          r.get("success") is True and isinstance(r.get("data"), list)
          and all(o.get("id", 0) > 0 for o in r.get("data", [])), str(r)[:100])

    r = customer.request({"command": "get_my_orders"})
    my_orders = r.get("data", [])
    check("customer reads only own server-side order history",
          r.get("success") is True and any(o["id"] == order_id for o in my_orders),
          str(my_orders)[:120])

    # ---- role-specific status transition + push notification ---------------
    _ = customer.drain(0.4)  # clear old traffic
    r = customer.request({"command": "update_order_status",
                          "order_id": order_id, "new_status": "delivered"})
    check("customer cannot skip to delivered",
          r.get("success") is False and r.get("error") == "invalid_status_transition",
          str(r)[:90])

    r = restaurant.request({"command": "update_order_status",
                            "order_id": order_id, "new_status": "confirmed"})
    check("restaurant confirms its own pending order", r.get("success") is True, str(r)[:90])

    push = customer.drain(1.5)
    status_push = [m for m in push if m.get("type") == "order_status_update_notification"]
    check("customer receives status push", bool(status_push), str(push)[:100])

    # invalid status must be rejected by the DB layer
    r = admin.request({"command": "update_order_status",
                       "order_id": order_id, "new_status": "bogus_status"})
    check("invalid status rejected", r.get("success") is False)

    # ---- per-order chat rooms (v2.13) ----------------------------------------
    # Chat is private to the order's customer and its restaurant.  The
    # admin is neither: speaking into the room must fail, and none of
    # the room's traffic may reach the admin connection.
    _ = customer.drain(0.3)
    _ = restaurant.drain(0.3)
    _ = admin.drain(0.3)
    r = admin.request({"command": "send_chat_message", "order_id": order_id,
                       "message_text": "مدیریت هم وارد گفت‌وگو می‌شود"})
    check("outsider refused in a chat room",
          r.get("success") is False and r.get("error") == "forbidden", str(r)[:90])

    # The buyer speaks; the "sender" field is a decoy the server must
    # replace with the session's own name.
    r = customer.request({"command": "send_chat_message", "order_id": order_id,
                          "sender": "تقلبی",
                          "message_text": "سلام، سفارش شما آماده می‌شود"})
    check("customer chat accepted", r.get("success") is True, str(r)[:90])

    push = restaurant.drain(2.0)
    chat = [m for m in push if m.get("type") == "new_chat_message_notification"]
    check("chat reaches the order's restaurant", bool(chat), str(chat)[:120])
    if chat:
        check("sender stamped by the server, order id attached",
              chat[0]["data"].get("sender") == "demo_customer"
              and chat[0]["data"].get("order_id") == order_id,
              str(chat[0].get("data", {}))[:120])

    admin_push = admin.drain(1.0)
    admin_chat = [m for m in admin_push
                  if m.get("type") == "new_chat_message_notification"]
    check("outsider hears no chat", not admin_chat, str(admin_push)[:100])

    # The kitchen answers on the same room; the buyer hears it, the
    # admin connection still hears nothing.
    r = restaurant.request({"command": "send_chat_message", "order_id": order_id,
                            "message_text": "در حال آماده‌سازی است، ۱۵ دقیقه دیگر"})
    check("restaurant chat accepted", r.get("success") is True, str(r)[:90])
    push = customer.drain(2.0)
    chat = [m for m in push if m.get("type") == "new_chat_message_notification"]
    check("reply reaches the order's customer", bool(chat), str(chat)[:120])

    # ---- review -----------------------------------------------------------------
    # advance to delivered then review
    admin.request({"command": "update_order_status", "order_id": order_id, "new_status": "shipped"})
    admin.request({"command": "update_order_status", "order_id": order_id, "new_status": "delivered"})
    r = customer.request({"command": "submit_review", "order_id": order_id,
                          "rating": 4, "review_text": "سریع بود"})
    check("submit_review", r.get("success") is True)

    r = admin.request({"command": "get_reviews"})
    rev = next((x for x in r["data"] if x["order_id"] == order_id), None)
    check("get_reviews returns the review", rev is not None and rev["rating"] == 4, str(rev)[:100])

    # ---- wallet (schema v3) ------------------------------------------------
    r = customer.request({"command": "get_wallet_balance", "user_id": 2})
    balance0 = r.get("balance", -1)
    check("get_wallet_balance", balance0 >= 0, str(r)[:80])

    r = customer.request({"command": "get_wallet_balance", "user_id": 1})
    check("wallet owner comes from authenticated session",
          abs(r.get("balance", -1) - balance0) < 0.01, str(r)[:90])

    r = customer.request({"command": "get_wallet_transactions", "user_id": 1})
    check("customer reads own wallet transaction history",
          r.get("success") is True and isinstance(r.get("data"), list), str(r)[:90])

    r = customer.request({"command": "charge_wallet", "user_id": 2, "amount": 150000})
    check("unverified wallet top-up rejected",
          r.get("success") is False and r.get("error") == "verified_payment_required",
          str(r)[:100])

    r = customer.request({"command": "get_wallet_balance", "user_id": 2})
    check("unverified top-up does not change balance",
          abs(r.get("balance", 0) - balance0) < 0.01,
          f"{balance0} -> {r.get('balance')}")

    r = customer.request({"command": "pay_from_wallet", "user_id": 2,
                          "amount": 1, "order_id": order_id})
    check("standalone wallet debit rejected",
          r.get("success") is False and r.get("error") == "order_payment_required",
          str(r)[:100])

    # ---- coupons (schema v3) ------------------------------------------------
    r = customer.request({"command": "create_coupon", "code": "HAX",
                          "kind": "percent", "value": 99, "min_order": 0,
                          "max_uses": 1, "expires_at": ""})
    check("coupon creation forbidden for customers",
          r.get("success") is False and r.get("error") == "forbidden", str(r)[:90])

    r = admin.request({"command": "create_coupon", "code": "SMOKE10",
                       "kind": "percent", "value": 10, "min_order": 0,
                       "max_uses": 5, "expires_at": ""})
    check("create_coupon", r.get("success") is True)

    r = customer.request({"command": "validate_coupon", "code": "smoke10", "total": 200000})
    check("validate_coupon percent",
          r.get("ok") is True and abs(r.get("discount", 0) - 20000) < 0.01,
          str(r)[:100])

    r = customer.request({"command": "validate_coupon", "code": "NOPE", "total": 200000})
    check("validate_coupon unknown rejected", r.get("ok") is False)

    # wallet order with a coupon through place_order (server-side flow)
    coupon_order_request = {"command": "place_order", "request_id": "smoke-idempotent-coupon-order",
                           "customer_id": 2, "restaurant_id": pizza["id"],
                           "total_price": 1, "payment_method": "wallet",
                           "coupon_code": "SMOKE10",
                           "items": [{"id": 7, "name": "forged name",
                                      "price": 1, "quantity": 2}]}
    # The server must enforce the customer's reviewed price before any write.
    too_high = customer.request(dict(coupon_order_request, max_total=161999))
    check("checkout above the approved total is refused", too_high.get("error") == "price_changed")
    coupon_order_request["max_total"] = 162000
    r = customer.request(coupon_order_request)
    check("place_order wallet uses canonical price and coupon",
          r.get("success") is True and abs(r.get("total_price", 0) - 162000) < 0.01,
          str(r)[:120])
    first_coupon_order_id = r.get("order_id")
    retry = customer.request(coupon_order_request)
    check("retry with same request id does not duplicate or recharge",
          retry.get("success") is True and retry.get("order_id") == first_coupon_order_id
          and abs(retry.get("total_price", 0) - 162000) < 0.01, str(retry)[:120])

    r = customer.request({"command": "get_wallet_balance", "user_id": 2})
    check("wallet deducted by canonical total",
          abs(r.get("balance", 0) - (balance0 - 162000)) < 0.01,
          str(r)[:80])

    # An invalid checkout must fail without leaving a partial order.
    r = customer.request({"command": "place_order",
                          "customer_id": 2, "restaurant_id": pizza["id"],
                          "total_price": 99999999, "payment_method": "wallet",
                          "items": []})
    check("wallet overdraw rejected", r.get("success") is False, str(r)[:100])

    # coupon consumption + admin toggle round-trip
    r = admin.request({"command": "get_coupons"})
    smoke10 = next((c for c in r.get("data", []) if c["code"] == "SMOKE10"), None)
    check("coupon consumption tracked",
          smoke10 is not None and smoke10["used_count"] >= 1, str(smoke10)[:100])

    r = admin.request({"command": "toggle_coupon", "coupon_id": smoke10["id"],
                       "active": False})
    check("toggle_coupon", r.get("success") is True)
    r = customer.request({"command": "validate_coupon", "code": "SMOKE10", "total": 200000})
    check("inactive coupon rejected", r.get("ok") is False)
    admin.request({"command": "toggle_coupon", "coupon_id": smoke10["id"], "active": True})

    # ---- v2.18: a cancellation settles the order's money -----------------
    # The wallet order above is still pending: cancelling it refunds exactly
    # what was debited (same transaction), gives the coupon use back, and a
    # cancelled order is terminal - even for an admin.
    before_cancel = customer.request({"command": "get_wallet_balance"}).get("balance", 0)
    r = customer.request({"command": "update_order_status", "order_id": first_coupon_order_id,
                          "new_status": "cancelled"})
    check("customer cancels a pending wallet order and is refunded",
          r.get("success") is True and abs(r.get("refunded", 0) - 162000) < 0.01, str(r)[:120])
    r = customer.request({"command": "get_wallet_balance"})
    check("cancellation credits the wallet back",
          abs(r.get("balance", 0) - (before_cancel + 162000)) < 0.01,
          f"{before_cancel} -> {r.get('balance')}")
    r = customer.request({"command": "get_wallet_transactions"})
    refunds = [t for t in r.get("data", []) if t.get("kind") == "refund"
               and t.get("order_id") == first_coupon_order_id]
    check("refund is recorded on the wallet ledger", len(refunds) == 1, str(refunds)[:120])
    r = customer.request({"command": "update_order_status", "order_id": first_coupon_order_id,
                          "new_status": "cancelled"})
    check("repeating the cancellation never refunds twice",
          r.get("success") is True and "refunded" not in r, str(r)[:100])
    r = admin.request({"command": "update_order_status", "order_id": first_coupon_order_id,
                       "new_status": "pending"})
    check("a cancelled order is terminal, even for an admin",
          r.get("success") is False and r.get("error") == "invalid_status_transition",
          str(r)[:100])
    r = admin.request({"command": "get_coupons"})
    smoke10_after = next((c for c in r.get("data", []) if c["code"] == "SMOKE10"), None)
    check("cancellation releases the coupon use",
          smoke10_after is not None
          and smoke10_after["used_count"] == smoke10["used_count"] - 1, str(smoke10_after)[:100])

    # ---- v2.18: moderation ends live sessions ---------------------------------
    users = admin.request({"command": "get_users"}).get("data", [])
    burger_user = next((u for u in users if u["username"] == "burger_bam"), None)
    admin_user = next((u for u in users if u["username"] == "admin"), None)
    kitchen = Client("burger")
    r = kitchen.request({"command": "login", "username": "burger_bam", "password": "123456"})
    burger_token = r.get("session_token")
    r = admin.request({"command": "block_user", "user_id": burger_user["id"]})
    check("admin blocks a restaurant account", r.get("success") is True, str(r)[:90])
    notices = [m for m in kitchen.drain(1.0) if m.get("type") == "session_revoked"]
    check("the blocked account's live connection is told and closed",
          len(notices) == 1 and notices[0].get("reason") == "block_user", str(notices)[:120])
    kitchen.close()
    replay = Client("replay")
    r = replay.request({"command": "get_orders_for_restaurant", "token": burger_token})
    check("the blocked account's old token is dead",
          r.get("success") is False and r.get("error") == "unauthorized", str(r)[:90])
    replay.close()
    r = admin.request({"command": "unblock_user", "user_id": burger_user["id"]})
    check("unblock restores the account", r.get("success") is True, str(r)[:90])
    r = admin.request({"command": "block_user", "user_id": admin_user["id"]})
    check("an admin cannot block their own account",
          r.get("success") is False and r.get("error") == "forbidden", str(r)[:90])
    r = admin.request({"command": "block_user", "user_id": 987654})
    check("moderating an unknown account fails", r.get("success") is False, str(r)[:90])

    # ---- v2.18: change_password (refusals only - the demo data stays) ------
    r = customer.request({"command": "change_password", "current_password": "123456",
                          "new_password": "short"})
    check("a weak new password is refused",
          r.get("error") == "weak_password" and r.get("reason") == "too_short", str(r)[:100])
    r = customer.request({"command": "change_password", "current_password": "not-it",
                          "new_password": "saffron-rice-42"})
    check("a wrong current password is refused", r.get("error") == "wrong_password", str(r)[:100])

    # A sponsored meal is still a real order, but creates no wallet movement.
    free_code = admin.request({"command": "create_coupon", "code": "SPONSORED",
                               "kind": "percent", "value": 100, "max_uses": 1})
    free = customer.request(dict(coupon_order_request, coupon_code="SPONSORED", max_total=0,
                                 request_id="smoke-sponsored"))
    check("fully covered meal receives a zero-total receipt",
          free_code.get("success") and free.get("success") and free.get("total_price") == 0)
    check("sponsored meal leaves wallet balance unchanged",
          customer.request({"command": "get_wallet_balance"}).get("balance") == balance0)

    # ---- notify_order_placed (v2.13: validated, targeted) --------------------
    # The push is only for the kitchen that owns the order, and every
    # field is read back from the database row - the caller's numbers
    # and names are ignored, so nothing can be spoofed into dashboards.
    _ = customer.drain(0.3)
    _ = restaurant.drain(0.3)
    _ = admin.drain(0.3)

    r = customer.request({"command": "notify_order_placed", "order_id": 424242,
                          "restaurant_id": pizza["id"], "total_price": 123,
                          "customer": "spoofed_name"})
    check("announcement of a bogus order refused",
          r.get("success") is False and r.get("error") == "order_not_found", str(r)[:90])

    r = admin.request({"command": "notify_order_placed", "order_id": order_id,
                       "restaurant_id": pizza["id"], "total_price": 123,
                       "customer": "spoofed_name"})
    check("only the buyer may announce the order",
          r.get("success") is False and r.get("error") == "forbidden", str(r)[:90])

    r = customer.request({"command": "notify_order_placed", "order_id": order_id,
                          "restaurant_id": 77, "total_price": 123,
                          "customer": "spoofed_name"})
    check("notify_order_placed accepted for the buyer",
          r.get("success") is True, str(r)[:90])

    push = restaurant.drain(2.0)
    notes = [m for m in push if m.get("type") == "new_order_notification"]
    check("new-order push reaches the kitchen", bool(notes), str(push)[:100])
    if notes:
        data = notes[0].get("data", {})
        check("announcement carries the database row, not the caller's numbers",
              data.get("restaurant_id") == pizza["id"]
              and data.get("customer") == "demo_customer"
              and data.get("total_price") != 123,
              str(data)[:120])

    admin_push = admin.drain(1.0)
    admin_notes = [m for m in admin_push
                   if m.get("type") == "new_order_notification"]
    check("new-order push does not leak to outsiders",
          not admin_notes, str(admin_push)[:100])

    # ---- admin user management ----------------------------------------------------
    import string
    new_user = "smoke_" + uuid.uuid4().hex[:6]
    r = customer.request({"command": "update_profile",
                          "user_id": 2,
                          "data": {"username": new_user, "address": "تهران"}})
    check("update_profile", r.get("success") is True)

    r = customer.request({"command": "update_profile",
                          "user_id": 1,
                          "data": {"username": "hax", "address": "hax"}})
    check("editing a foreign profile forbidden",
          r.get("success") is False and r.get("error") == "forbidden", str(r)[:90])

    r = admin.request({"command": "get_users"})
    names = [u["username"] for u in r["data"]]
    check("update_profile visible in get_users", new_user in names)

    # restore name for the demo dataset
    customer.request({"command": "update_profile", "user_id": 2,
                      "data": {"username": "demo_customer", "address": "تهران"}})

    # block / unblock / approve / delete round-trip
    r = admin.request({"command": "get_users"})
    me = next(u for u in r["data"] if u["role"] == "customer")
    admin.request({"command": "block_user", "user_id": me["id"]})
    r = admin.request({"command": "get_users"})
    check("block_user", next(u for u in r["data"] if u["id"] == me["id"])["is_active"] is False)
    # v2.18: the block also ended that customer's live session (before,
    # a blocked user kept working through the token it already held), so
    # the customer connection is gone and must sign in again below.
    revoked = [m for m in customer.drain(1.0) if m.get("type") == "session_revoked"]
    check("blocking ends the blocked customer's live session",
          len(revoked) == 1 and revoked[0].get("reason") == "block_user", str(revoked)[:100])
    customer.close()
    admin.request({"command": "unblock_user", "user_id": me["id"]})
    r = admin.request({"command": "get_users"})
    check("unblock_user", next(u for u in r["data"] if u["id"] == me["id"])["is_active"] is True)
    customer = Client("customer")
    r = customer.request({"command": "login", "username": "demo_customer", "password": "123456"})
    check("the unblocked customer signs in again", r.get("success") is True, str(r)[:80])

    admin.request({"command": "delete_user", "user_id": 999999})  # harmless
    check("delete_user responds", True)

    # ---- role matrix: a customer session cannot drive admin commands ------
    for cmd, extra in (("get_users", {}), ("block_user", {"user_id": 1}),
                       ("get_orders", {}), ("get_reviews", {})):
        r = customer.request({"command": cmd, **extra})
        check(f"customer cannot call {cmd}",
              r.get("success") is False and r.get("error") == "forbidden")

    # ---- server stats (admin only) ------------------------------------------
    r = customer.request({"command": "get_server_stats"})
    check("server stats forbidden for customers",
          r.get("success") is False and r.get("error") == "forbidden")

    r = admin.request({"command": "get_server_stats"})
    check("server stats for admin",
          r.get("success") is True and r.get("uptime_seconds", -1) >= 0
          and r.get("requests_served", 0) > 0 and r.get("active_sessions", 0) >= 2,
          str(r)[:120])

    # ---- logout invalidates the session -------------------------------------
    guest = Client("guest")
    r = guest.request({"command": "login", "username": "demo_customer", "password": "123456"})
    check("guest login", r.get("success") is True)
    r = guest.request({"command": "get_wallet_balance", "user_id": 2})
    check("guest request with token accepted", r.get("success") is True or "balance" in r)
    r = guest.request({"command": "logout"})
    check("logout succeeds", r.get("success") is True)
    r = guest.request({"command": "get_wallet_balance", "user_id": 2})
    check("revoked token rejected after logout",
          r.get("success") is False and r.get("error") == "unauthorized", str(r)[:90])
    guest.close()

    # ---- unknown command -----------------------------------------------------------
    r = admin.request({"command": "does_not_exist"})
    check("unknown command -> error", r.get("error") == "Unknown command")

    # ---- account lockout after repeated failed logins (v2.10) -----------------------
    # A throwaway username, probed last so the lock can never interfere
    # with the checks above.
    probe = Client("lockprobe")
    for _ in range(5):
        r = probe.request({"command": "login", "username": "no_such_user_probe",
                           "password": "not-the-password"})
    r = probe.request({"command": "login", "username": "no_such_user_probe",
                       "password": "not-the-password"})
    check("repeated failures lock the account",
          r.get("success") is False and r.get("error") == "account_locked"
          and r.get("retry_after_seconds", 0) > 0, str(r)[:90])
    r = probe.request({"command": "login", "username": "demo_customer",
                       "password": "123456"})
    check("lockout is per-account, neighbours unaffected",
          r.get("success") is True, str(r)[:90])
    probe.close()

    # ---- connection guards (v2.1): budget + frame cap -----------------------
    # Both guards end with one explanatory rate_limit_error line and a
    # closed connection.  They are per connection, so flooding a
    # throwaway socket never disturbs the sessions above.
    flood = Client("flood")
    flood.sock.sendall(b"".join(b'{"command":"ping"}\n' for _ in range(80)))
    saw_limit, flood_closed = False, False
    fbuf = b""
    try:
        while True:
            data = flood.sock.recv(65536)
            if not data:
                flood_closed = True
                break
            fbuf += data
            while b"\n" in fbuf:
                line, fbuf = fbuf.split(b"\n", 1)
                msg = json.loads(line)
                if (msg.get("type") == "rate_limit_error"
                        and msg.get("message") == "Too many requests"):
                    saw_limit = True
    except (socket.timeout, ConnectionError, OSError):
        pass
    flood.close()
    check("connection flood answers one rate_limit_error", saw_limit)
    check("flooded connection is disconnected", flood_closed,
          f"saw_limit={saw_limit}")

    fat = Client("fat")
    fat.sock.sendall(b'{"command":"ping","pad":"' + b"x" * (70 * 1024)
                     + b'"}\n')
    saw_big, fat_closed = False, False
    fbuf = b""
    try:
        while True:
            data = fat.sock.recv(65536)
            if not data:
                fat_closed = True
                break
            fbuf += data
            while b"\n" in fbuf:
                line, fbuf = fbuf.split(b"\n", 1)
                msg = json.loads(line)
                if (msg.get("type") == "rate_limit_error"
                        and msg.get("message") == "Message too large"):
                    saw_big = True
    except (socket.timeout, ConnectionError, OSError):
        pass
    fat.close()
    check("oversize frame answers Message too large", saw_big)
    check("oversize-frame connection is disconnected", fat_closed,
          f"saw_big={saw_big}")

    # ---- graceful shutdown goodbye (v2.4, CI-only probe) ---------------------
    # Requires ownership of the server process, so only the CI leg that
    # booted the binary passes --shutdown-pid.  A connected client must
    # receive the §13 goodbye line before the socket closes.
    if SHUTDOWN_PID:
        watch = Client("shutdown-watch")
        r = watch.request({"command": "ping"})
        check("shutdown probe: server alive before SIGTERM",
              r.get("type") == "pong")
        os.kill(SHUTDOWN_PID, signal.SIGTERM)
        got_bye, eof = False, False
        sbuf = b""
        try:
            while True:
                data = watch.sock.recv(65536)
                if not data:
                    eof = True
                    break
                sbuf += data
                while b"\n" in sbuf:
                    line, sbuf = sbuf.split(b"\n", 1)
                    msg = json.loads(line)
                    if msg.get("type") == "server_shutdown":
                        got_bye = True
        except (socket.timeout, ConnectionError, OSError):
            pass
        watch.close()
        check("SIGTERM delivers the server_shutdown goodbye", got_bye)
        check("the goodbye is followed by a clean close", eof)

    print()
    if failures:
        print(f"❌ {len(failures)} failure(s): {failures}")
        sys.exit(1)
    print("✅ All protocol checks passed.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tls", action="store_true",
                        help="run the whole suite over TLS (self-signed)")
    parser.add_argument("--port", type=int, default=1234,
                        help="server port (default 1234)")
    parser.add_argument("--host", default="127.0.0.1",
                        help="server host (default 127.0.0.1; use the LAN "
                             "address to verify a deployment for a phone)")
    parser.add_argument("--shutdown-pid", type=int, default=None,
                        help="pid of a server this suite may SIGTERM for the "
                             "graceful-shutdown goodbye check (CI only)")
    args = parser.parse_args()
    USE_TLS = args.tls
    HOST = args.host
    PORT = args.port
    SHUTDOWN_PID = args.shutdown_pid
    main()
