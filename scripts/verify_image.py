#!/usr/bin/env python3
"""Anonymous verification of a GHCR image tag: manifest, per-arch, labels.

Usage: python3 scripts/verify_image.py <tag> <expected-version-label>
e.g.   python3 scripts/verify_image.py v2.16.1 v2.16.1
"""
import sys, json, urllib.request, urllib.error

IMAGE = "ghcr.io/abolfazlrwm/iut-food-server"
TAG = sys.argv[1]
EXPECT = sys.argv[2] if len(sys.argv) > 2 else TAG

ACCEPT_ANY = ", ".join([
    "application/vnd.docker.distribution.manifest.list.v2+json",
    "application/vnd.oci.image.index.v1+json",
    "application/vnd.docker.distribution.manifest.v2+json",
    "application/vnd.oci.image.manifest.v1+json",
    "application/vnd.docker.distribution.manifest.v1+json",
    "application/vnd.docker.container.image.v1+json",
])

# Anonymous pull: GHCR requires exchanging for a bearer token first.
def _bearer():
    req = urllib.request.Request(
        "https://ghcr.io/token?scope=repository:abolfazlrwm/iut-food-server:pull",
        headers={"Accept": "application/json", "User-Agent": "iut-food-verify"})
    with urllib.request.urlopen(req, timeout=30) as r:
        return json.loads(r.read())["token"]

BEARER = _bearer()

class _NoRedirect(urllib.request.HTTPRedirectHandler):
    """Disable urllib's built-in redirect-following: it drops the
    Authorization/Accept headers when it re-requests the CDN URL."""
    def redirect_request(self, req, fp, code, msg, hdrs, newurl):
        return None

_OPENER = urllib.request.build_opener(_NoRedirect)

def fetch(url, accept=ACCEPT_ANY, raw=False):
    """GET with manual redirect-following: GHCR redirects to a CDN and
    urllib would otherwise drop the Authorization/Accept headers."""
    headers = {"Accept": accept, "User-Agent": "iut-food-verify",
               "Authorization": f"Bearer {BEARER}"}
    for _hop in range(5):
        req = urllib.request.Request(url, headers=headers)
        try:
            with _OPENER.open(req, timeout=30) as r:
                data = r.read()
                return data if raw else json.loads(data)
        except urllib.error.HTTPError as e:
            if e.code in (301, 302, 303, 307, 308):
                url = e.headers.get("Location")
                continue
            raise
    raise RuntimeError("too many redirects")

def fail(msg):
    print("FAIL:", msg); sys.exit(2)

idx = fetch(f"https://ghcr.io/v2/abolfazlrwm/iut-food-server/manifests/{TAG}")
mt = idx.get("mediaType", "")
if "index" not in mt and "list" not in mt:
    fail(f"top-level manifest is {mt}, expected an index/list")
digests = {m["platform"]["architecture"]: m["digest"]
           for m in idx.get("manifests", [])
           if m.get("platform", {}).get("architecture") != "unknown"}
print(f"index mediaType: {mt}")
print(f"architectures: {sorted(digests)}")
if not {"amd64", "arm64"} <= set(digests):
    fail("missing amd64 or arm64 in index")

# Per-arch manifest -> config blob -> labels
label_version, label_created = None, None
cmd, ports = [], []
for arch, dg in sorted(digests.items()):
    man = fetch(f"https://ghcr.io/v2/abolfazlrwm/iut-food-server/manifests/{dg}")
    cfg_dg = man["config"]["digest"]
    cfg = fetch(f"https://ghcr.io/v2/abolfazlrwm/iut-food-server/blobs/{cfg_dg}")
    labels = cfg.get("config", {}).get("Labels", {}) or {}
    v = labels.get("org.opencontainers.image.version")
    c = labels.get("org.opencontainers.image.created", "")[:10]
    print(f"{arch}: label.version={v} created={c}")
    if v != EXPECT:
        fail(f"{arch}: version label {v!r} != expected {EXPECT!r}")
    if arch == "amd64":
        label_version = v; label_created = c
        cmd = cfg.get("config", {}).get("Cmd") or []
        ports = cfg.get("config", {}).get("ExposedPorts") or {}

print(f"Cmd: {cmd}")
print(f"ExposedPorts: {ports}")
if "--port" not in " ".join(cmd) or "1234" not in " ".join(cmd):
    fail("Cmd does not run the server on port 1234")
if "1234/tcp" not in ports:
    fail("port 1234/tcp not exposed")
print(f"PASS: {IMAGE}:{TAG} == {EXPECT}, dual-arch, Cmd+Ports correct")
