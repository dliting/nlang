#!/usr/bin/env python3
"""Stamp a release version and verify the closeout docs checklist.

Stamp mode rewrites VERSION and both specification anchors in one
step, so a hand-edited anchor can no longer lag the stamp (0.16.26
and 0.16.28 both shipped that drift; the release recipe's debt note
is this script). Verify mode pins the same invariant the pytest gate
checks, plus --expect-changelog for the docs step: both changelog
heads must name the version being closed out (0.16.32 through 0.16.35
shipped without their zh entries).

Usage:
  python tools/stamp_version.py 0.16.36
  python tools/stamp_version.py --verify [--expect-changelog]
  python tools/stamp_version.py --root DIR ...

All edits are byte-level on the anchor substring only, so existing
line endings (CRLF or LF) pass through untouched. VERSION is always
written as "<version>\\n" (LF).
"""
import argparse
import re
import sys
from pathlib import Path

DEFAULT_ROOT = Path(__file__).resolve().parents[1]
ANCHOR = re.compile(r"NLang (\d+\.\d+\.\d+)")
VERSION_SHAPE = re.compile(r"\d+\.\d+\.\d+")


def spec_indexes(root):
    for lang in ("en", "zh"):
        yield root / "docs" / "user_manual" / lang / "specification" / "index.md"


def fail(message):
    print(message, file=sys.stderr)
    sys.exit(1)


def stamp(root, new_version):
    version_file = root / "VERSION"
    if not version_file.exists():
        fail(f"{version_file}: missing")
    old = version_file.read_text(encoding="utf-8").strip()
    version_file.write_bytes((new_version + "\n").encode("ascii"))

    for index in spec_indexes(root):
        if not index.exists():
            fail(f"{index}: missing")
        text = index.read_bytes().decode("utf-8")
        hits = ANCHOR.findall(text)
        if len(hits) != 1:
            fail(f"{index}: expected exactly one 'NLang <x.y.z>' anchor, found {len(hits)}")
        if hits[0] not in (old, new_version):
            fail(f"{index}: anchor says NLang {hits[0]}, VERSION said {old}")
        index.write_bytes(
            text.replace(f"NLang {hits[0]}", f"NLang {new_version}", 1).encode("utf-8"))
        print(f"stamped: {index} (NLang {hits[0]} -> {new_version})")
    print(f"stamped: {version_file} ({old} -> {new_version})")


def verify(root, expect_changelog):
    version = (root / "VERSION").read_text(encoding="utf-8").strip()
    ok = True
    for index in spec_indexes(root):
        try:
            text = index.read_bytes().decode("utf-8")
        except OSError as error:
            print(f"DRIFT {index}: unreadable ({error})")
            ok = False
            continue
        if f"NLang {version}" not in text:
            print(f"DRIFT {index}: no 'NLang {version}' anchor")
            ok = False
    if expect_changelog:
        for name in ("CHANGELOG.md", "CHANGELOG.zh-CN.md"):
            path = root / name
            try:
                head = path.read_bytes().split(b"\n", 1)[0].decode("utf-8").rstrip("\r")
            except OSError as error:
                print(f"DRIFT {path}: unreadable ({error})")
                ok = False
                continue
            if not head.startswith(f"## [{version}]"):
                print(f"DRIFT {name}: head is {head!r}, expected '## [{version}]'")
                ok = False
    if ok:
        print(f"closeout docs consistent at {version}")
    return 0 if ok else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", type=Path, default=DEFAULT_ROOT)
    parser.add_argument("--verify", action="store_true",
                        help="check VERSION/anchors (and with --expect-changelog, both changelog heads)")
    parser.add_argument("--expect-changelog", action="store_true",
                        help="with --verify: both changelog heads must open with '## [<VERSION>]'")
    parser.add_argument("version", nargs="?")
    args = parser.parse_args()
    if args.verify:
        sys.exit(verify(args.root, args.expect_changelog))
    if not args.version or not VERSION_SHAPE.fullmatch(args.version):
        fail("usage: stamp_version.py [--root DIR] [--verify] [--expect-changelog] <x.y.z>")
    stamp(args.root, args.version)


if __name__ == "__main__":
    main()
