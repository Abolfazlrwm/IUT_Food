#!/usr/bin/env python3
"""Poll the CI runs for commit 1fa3e20 until they complete."""
import json
import sys
import time
import urllib.request

REPO = "Abolfazlrwm/IUT_Food"
TOKEN = open("/home/z/my-project/work/deploy_token.txt").read().strip()
HEAD = sys.argv[1] if len(sys.argv) > 1 else "1fa3e20"


def fetch(url: str):
    req = urllib.request.Request(url, headers={
        "Authorization": f"token {TOKEN}",
        "Accept": "application/vnd.github+json",
        "User-Agent": "iut-food-ci-poll",
    })
    with urllib.request.urlopen(req, timeout=30) as resp:
        return json.load(resp)


def main() -> None:
    for i in range(1, 15):
        data = fetch(
            f"https://api.github.com/repos/{REPO}/actions/runs?per_page=12")
        runs = [r for r in data.get("workflow_runs", [])
                if r["head_sha"].startswith(HEAD)]
        summary = "; ".join(
            f"{r['name'][:30]}={r['status']}/{r['conclusion']}" for r in runs)
        print(f"poll {i}: {summary or 'no runs yet'}", flush=True)
        if runs and all(r["status"] == "completed" for r in runs):
            bad = [r for r in runs if r["conclusion"] != "success"]
            print("RESULT:", "ALL GREEN" if not bad else f"FAILURES: {bad}")
            return
        time.sleep(28)
    print("RESULT: TIMEOUT")


if __name__ == "__main__":
    main()
