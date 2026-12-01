# IUT-Food vs. the neighbours

Honest field notes from a review pass over the products this project
compete with, written while planning v2.10.0. The point was not to
clone anyone - it was to find out what a reviewer would miss next to
the tools they already use, and to ship the parts that make sense for
a self-contained client/server desktop-and-phone application.

## Who the neighbours are

**University food-automation suites** (the `اتوماسیون تغذیه` systems
every Iranian campus runs - Kantal, Kontor, GoldNet and friends):

- a weekly meal plan you reserve from, typically up to **48 hours
  ahead**, with per-meal distribution time windows
- account lockout after repeated wrong passwords (they guard real
  student wallets)
- self-service kiosks and smart gates at the dining hall itself
- wallet charging wired to a bank payment gateway

**Delivery-app incumbents** (the SnappFood-class apps):

- instant search everywhere: restaurants, menus, cuisines
- ratings and reviews with a visible aggregate
- live order tracking with status push
- coupons, promos and wallet credit

**Campus-ordering SaaS** (Jamezz and similar): QR-code ordering at the
table, kiosk mode, meal-plan integration.

## What they do that IUT-Food didn't (v2.9 and earlier)

| Gap | Who has it | status |
| --- | --- | --- |
| Instant search inside the restaurant list and menus | delivery apps | **shipped in v2.10** - live, ZWNJ-tolerant, no extra round-trips |
| Account lockout on repeated failed logins | university suites | **shipped in v2.10** - 5 failures → 10-minute cooldown, audited |
| Scheduled reservations with pickup slots | university suites | **shipped in v2.11** - reserve up to a week ahead, 30-minute minimum lead, validated server-side |
| Weekly meal-plan templates | university suites | **shipped in v2.12** - per-weekday dish grid published by each kitchen, reservations checked against it on both ends |
| QR / table ordering | campus SaaS | out of scope for a client/server app without kiosk hardware |
| Wallet top-up through a bank gateway | both | out of scope - no PSP to test against; `charge_wallet` stays admin-op |

## What IUT-Food does better than any of them

The neighbours are web/kiosk services with a server room behind them.
IUT-Food is a complete, self-contained product you can hand to someone
on a USB stick:

- one SQLite file, one TCP listener, one client binary - the whole
  stack runs on a laptop for a demo, no cloud account needed
- the wire protocol is **fully documented** (`docs/PROTOCOL.md`) and
  stable across versions, with a compatibility handshake on login
- TLS by default, session tokens, role-based authorization, audit
  trails of every interesting event, and a Prometheus metrics endpoint
- the same sources build native artifacts for **four platforms**
  (Windows zip, Linux tarball + deb, macOS dmg, Android APK) with
  checksums, icons and a bilingual START-HERE in every archive
- chat and order events travel in **per-order private rooms** (v2.13)
  - the server routes a status change or a chat line to exactly the two
    sessions involved — the order's buyer and its kitchen — and refuses
    everyone else with `forbidden`, admins included; in a
    multi-restaurant deployment one cafeteria's traffic never reaches
    another, which none of the shared-lobby systems above can say
- Docker image, smoke-test suite, 17 unit-test suites, CI on every
  push, and a citable repo (`CITATION.cff`)

That combination - "clone it, run it, read every byte that crosses
the wire" - is exactly what a course project should be able to do,
and none of the commercial systems can offer it.

## Borrowed and shipped in v2.10.0

1. **Account lockout** (`src/common/loginthrottle.h`) - the university
   suites' defence for their student wallets, adapted: five
   consecutive failures lock the username for ten minutes, attempts
   during the cooldown never extend it, and neighbours are untouched.
2. **Instant search** (`RestaurantModel::setNameFilter`,
   `MenuDialog::applyMenuFilter`) - the delivery apps' basic courtesy:
   type "قهوه" and see the coffee, without reloading anything.

## Still on the list (deliberately, not forgotten)

- ~~**Scheduled reservations**~~ - **shipped in v2.11**: the checkout
  grew a "رزرو برای زمان دیگر" picker, the server validates the slot
  (30-minute lead, one-week horizon) and every dashboard shows the
  reserved pickup time.
- ~~**Meal-plan templates**~~ - **shipped in v2.12**: each kitchen
  publishes its week (the suites' fixed per-day menus) and scheduled
  reservations are checked against it - on the wire (`set_meal_plan`/
  `get_meal_plan`, `off_plan` error) and in the desktop checkout.
- **Nutrition / allergen tags** on menu items - easy schema work,
  unglamorous UI, still worth doing.
- **Android push notifications** - currently the client polls while
  open; FCM would need a server component the project deliberately
  does not have.
