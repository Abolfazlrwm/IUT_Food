# IUT-Food on Android

Since v2.9.0 every release ships an **arm64-v8a APK** of the desktop
client, built by CI from the same sources as the Windows/Linux/macOS
artifacts.  Since 2.13.1 the APK is **release-signed** (older tags were
debug-signed); it installs on any modern Android device (Android 8.0 /
API 26 or newer) without Play Store involvement.

## What the Android build is (and is not)

| | |
|---|---|
| **Shipped** | the customer/restaurant/admin **GUI client** (`iut-food-client`) |
| **Not shipped** | the TCP server — it is a desktop/console app and keeps running on a PC, a laptop or a Docker host |
| **Not shipped** | the v2.16 **kitchen voice search** — the desktop builds transcribe locally with whisper.cpp; the Android cross-build compiles the feature out for now (no native STT engine wired into the NDK pipeline yet), so the phone's search field has no mic button. The dish search itself works as before. |
| **Data location** | the client's SQLite database lives in the app's private storage (`QStandardPaths::AppDataLocation`), not next to the binary |

## Install

1. Grab `IUT-Food-<version>-android-arm64.apk` from the
   [latest release](https://github.com/Abolfazlrwm/IUT_Food/releases/latest)
   (checksum in `IUT-Food-<version>-android-checksums.txt`).
2. Copy it to the phone and open it.  Android will ask to allow
   installation from that app ("install unknown apps") because the APK
   is self-signed for direct distribution — this is normal.
   **Upgrading from a 2.13.0 or older APK?** Those were signed with a
   different (debug) key, so Android refuses the in-place update —
   uninstall the old app first.  The local demo database resets with
   it; the server data is untouched.
3. Launch **IUT-Food**.  First run seeds a local demo database, exactly
   like the desktop client.

## Verify the APK before you trust it

The release APK is signed with the project's own release key — the
same key has signed every APK since 2.13.1, which is why Android
accepts the in-place upgrades between them.  Two 30-second checks
prove a given `IUT-Food-<version>-android-arm64.apk` is the official
artifact, not a re-signed imitation:

```bash
# 1. integrity - byte-for-byte match with the published checksum:
sha256sum IUT-Food-2.17.0-android-arm64.apk
cat IUT-Food-2.17.0-android-checksums.txt # the digests must be equal

# 2. authenticity - the signing certificate and its fingerprint:
keytool -printcert -jarfile IUT-Food-2.17.0-android-arm64.apk
```

The certificate must read `CN=IUT-Food Release Signing, O=IUT-Food,
C=IR` (valid through Nov 24, 2056) with exactly this SHA-256
fingerprint — the value the published v2.17.0 APK carries:

```
73:10:D7:B2:4A:6C:F0:72:BC:95:31:7C:03:CF:AA:FC:4B:78:3D:D7:33:43:CA:A2:17:6E:65:4D:16:AD:79:07
```

A build whose fingerprint differs is not an official release build:
don't install it, and don't expect Android to upgrade an official
installation to it (signature mismatch).

## Connect it to your server

The phone needs to reach a running `iut-food-server`:

1. Start the server on your machine (PC on the same Wi-Fi/LAN):
   ```bash
   docker run -d -p 1234:1234 -v iut-food-data:/data \
     ghcr.io/abolfazlrwm/iut-food-server:v2.17.0
   # or the desktop binary you built yourself:
   ./iut-food-server --port 1234
   ```
2. Find your PC's LAN IP (`ip addr` / `ipconfig`).
3. **Verify the deployment before connecting the phone.** The protocol
   test suite speaks the exact wire the Android client speaks — run it
   from the PC against that server and it exercises the whole app
   journey end-to-end (login, menus, orders, the per-order chat room,
   wallet, coupons, TLS) plus the connection guards:
   ```bash
   python3 scripts/smoke_test.py --host <PC-LAN-IP> --port 1234
   # with a TLS server: add --tls
   ```
   `All protocol checks passed.` means the phone will see exactly the
   behaviour CI proves on every push.
4. In the client's login dialog open the **connection settings**
   (host, port, TLS switch) and enter the IP and port `1234`.
5. Sign in — order status updates and the order's own chat room are
   pushed to the phone in real time, same as on the desktop.

Enable TLS on the server (`--tls-cert/--tls-key`, see
`docs/PROTOCOL.md`) and switch TLS on in the client's connection
section; traffic is then encrypted end-to-end.

## Troubleshooting

- **"Connection refused"** — the server is not listening on that
  address/port, or a firewall blocks it.  `adb logcat | grep IUT-Food`
  shows the client's view of the failure.
- **App closes immediately** — run `adb logcat` and check for a missing
  SQLite/plugin message; if you can reproduce it, please open an issue
  with the logcat output attached.
- **Where is my database?** — private app storage; clearing the app's
  data from Android settings returns the client to a fresh first run.

## Building the APK yourself

```bash
# one-time: Qt 6.8 android_arm64_v8a via aqt or the Qt online installer,
# plus the Android NDK r26+ and JDK 17
cmake -B build-android -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$QT_ROOT_DIR/lib/cmake/Qt6/qt.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DQT_ANDROID_BUILD_ALL_ABIS=OFF
cmake --build build-android
cmake --build build-android --target apk
```

The CI does exactly this in `.github/workflows/release.yml`
(`android-apk` job) — the APK attached to each release is reproducible
from the tag.
