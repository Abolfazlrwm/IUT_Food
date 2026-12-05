#!/usr/bin/env python3
"""Release-drift guard: the three version sources must agree.

src/common/version.h is the single source of truth for the code; the
packaging and citation metadata (CITATION.cff, CHANGELOG.md) must quote
exactly the same release.  When CI runs on a `v*` tag push, the tag must
agree too - the classic "tag and code disagree" release bug cannot pass.

Usage:
    python3 scripts/check_version_consistency.py [--tag vX.Y.Z]

Exit 0 when everything agrees, 2 on any mismatch.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def die(msg):
    print("FAIL:", msg)
    sys.exit(2)


def version_from_header():
    text = (ROOT / "src/common/version.h").read_text(encoding="utf-8")
    m = re.search(r'#define IUT_FOOD_VERSION\s+"([^"]+)"', text)
    return m.group(1) if m else None


def version_from_citation():
    text = (ROOT / "CITATION.cff").read_text(encoding="utf-8")
    m = re.search(r'(?m)^version:\s*(\S+)\s*$', text)
    return m.group(1) if m else None


def version_from_changelog():
    text = (ROOT / "CHANGELOG.md").read_text(encoding="utf-8")
    m = re.search(r"(?m)^## \[(\d+\.\d+\.\d+)\]", text)
    return m.group(1) if m else None


def main():
    header = version_from_header()
    citation = version_from_citation()
    changelog = version_from_changelog()

    print(f"src/common/version.h : {header}")
    print(f"CITATION.cff         : {citation}")
    print(f"CHANGELOG.md (top)   : {changelog}")

    if not (header and citation and changelog):
        die("one of the three sources has no parseable version")
    if not (header == citation == changelog):
        die("the three version sources disagree")

    tag = sys.argv[sys.argv.index("--tag") + 1] if "--tag" in sys.argv else None
    if tag:
        expected = tag[1:] if tag.startswith("v") else tag
        print(f"tag under test       : {tag} -> {expected}")
        if expected != header:
            die(f"tag {tag} does not match the sources' version {header}")

    print("PASS: all version sources agree")
    sys.exit(0)


if __name__ == "__main__":
    main()
