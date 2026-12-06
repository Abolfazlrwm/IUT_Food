#!/usr/bin/env python3
"""Focused latency probe for the customer order history (`get_my_orders`).

Places --orders cash orders of three dishes each for demo_customer (the
real place_order path, so order_items grows like production), then times
--samples `get_my_orders` round trips and prints the median / p95 latency
and the reply size as one JSON line.  Used to measure the v2.18 N+1 fix:
run it against an old and a new server binary on identical data.

    bench_order_history.py --port 1234 [--orders 400] [--samples 25]
"""
import argparse
import json
import socket
import statistics
import time


class Wire:
    def __init__(self, port):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=30)
        self.buf = b""
        self.token = None

    def request(self, obj):
        if self.token:
            obj = dict(obj, token=self.token)
        self.sock.sendall((json.dumps(obj) + "\n").encode())
        want = obj["command"]
        while True:
            while b"\n" not in self.buf:
                chunk = self.sock.recv(1 << 20)
                if not chunk:
                    raise ConnectionError("server closed the connection")
                self.buf += chunk
            line, self.buf = self.buf.split(b"\n", 1)
            msg = json.loads(line)
            if msg.get("command") == want:
                return msg, len(line)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--port", type=int, default=1234)
    p.add_argument("--orders", type=int, default=400)
    p.add_argument("--samples", type=int, default=25)
    a = p.parse_args()

    w = Wire(a.port)
    r, _ = w.request({"command": "login", "username": "demo_customer", "password": "123456"})
    w.token = r["session_token"]
    restaurants, _ = w.request({"command": "get_restaurants"})
    kitchen = restaurants["data"][0]["id"]
    menu, _ = w.request({"command": "get_menu_items_for_restaurant", "restaurant_id": kitchen})
    dishes = [m["id"] for m in menu["data"][:3]]

    placed = 0
    for i in range(a.orders):
        r, _ = w.request({"command": "place_order", "restaurant_id": kitchen,
                          "payment_method": "cash", "request_id": f"bench-{i}",
                          "items": [{"id": d, "quantity": 1} for d in dishes]})
        placed += bool(r.get("success"))
        # The per-connection token bucket refills at 25 req/s; stay under it.
        time.sleep(0.045)

    timings, size, count = [], 0, 0
    for _ in range(a.samples):
        t0 = time.perf_counter()
        r, size = w.request({"command": "get_my_orders"})
        timings.append((time.perf_counter() - t0) * 1000.0)
        count = len(r.get("data", []))
        time.sleep(0.045)
    timings.sort()
    print(json.dumps({"orders_placed": placed, "orders_returned": count,
                      "reply_bytes": size,
                      "median_ms": round(statistics.median(timings), 2),
                      "p95_ms": round(timings[int(len(timings) * 0.95) - 1], 2)}))


if __name__ == "__main__":
    main()
