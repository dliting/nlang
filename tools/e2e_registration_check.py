#!/usr/bin/env python3
# Guard the manifest-registration contract in both directions: every
# corpus under tests/e2e (a `name.n` file, or a `name/` directory
# carrying order.txt) must have a row in the main manifest, or be
# listed below with the channel that schedules it -- an unregistered
# corpus is invisible to every e2e leg and silently never runs (the
# class that bit 0.14.8, 0.14.16 and the 0.14.19 split pins). And every
# manifest row must resolve to a corpus: the runner turns a missing
# corpus into "SKIP name (file missing)", which drowns in the env-gate
# skips instead of failing the leg. Directory corpora WITHOUT order.txt
# (the proj_* project-mode fixtures) are not manifest corpora: they are
# scheduled by dedicated project tests in tests/CMakeLists.txt.
# Usage: e2e_registration_check.py [--selftest]

import os
import sys

# Corpora scheduled outside tests/e2e/manifest.txt. The regex redos
# family rides ctest as the regex_redos_{compile,run} and
# regex_redos_perf_* halves (tests/CMakeLists.txt), not an e2e row.
ALLOWED_UNREGISTERED = (
    "stdlib_regex_redos",
    "stdlib_regex_redos_perf",
)

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
E2E_DIR = os.path.join(os.path.dirname(TOOLS_DIR), "tests", "e2e")


def ManifestNames(manifest_text):
    """Test names from manifest rows (comments and blanks skipped)."""
    names = set()
    for line in manifest_text.splitlines():
        line = line.strip()
        if line and not line.startswith("#"):
            names.add(line.split()[0])
    return names


def Corpora(e2e_dir):
    """Corpus names the e2e runner can execute from the tests/e2e tree."""
    names = set()
    for entry in os.listdir(e2e_dir):
        path = os.path.join(e2e_dir, entry)
        if entry.endswith(".n"):
            names.add(entry[:-2])
        elif os.path.isdir(path) and os.path.isfile(
                os.path.join(path, "order.txt")):
            names.add(entry)
    return names


def RunSelftest():
    import tempfile
    with tempfile.TemporaryDirectory() as tmp:
        open(os.path.join(tmp, "alpha.n"), "w").close()
        os.mkdir(os.path.join(tmp, "beta"))
        open(os.path.join(tmp, "beta", "order.txt"), "w").close()
        os.mkdir(os.path.join(tmp, "gamma"))  # no order.txt: not a corpus
        got = Corpora(tmp)
        assert got == {"alpha", "beta"}, got
    rows = ManifestNames("# c\nalpha 0\n\nbeta compile_error x\n")
    assert rows == {"alpha", "beta"}, rows
    # Both violation directions must be reported.
    orphans = sorted(got - rows - set(ALLOWED_UNREGISTERED))
    assert orphans == [], orphans
    stale = sorted(rows - got)
    assert stale == [], stale
    # "unrowed" is a corpus with no manifest row, "norow" a row with no
    # corpus; each must surface on its own side of the contract.
    got2 = got | {"unrowed"}
    rows2 = rows | {"norow"}
    assert sorted(got2 - rows2 - set(ALLOWED_UNREGISTERED)) == ["unrowed"]
    assert sorted(rows2 - got2) == ["norow"]
    print("selftest ok")
    return 0


def main():
    if "--selftest" in sys.argv:
        return RunSelftest()
    with open(os.path.join(E2E_DIR, "manifest.txt"), encoding="utf-8") as f:
        names = ManifestNames(f.read())
    corpora = Corpora(E2E_DIR)
    missing = sorted(corpora - names - set(ALLOWED_UNREGISTERED))
    stale = sorted(names - corpora)
    for name in missing:
        print("unregistered corpus: %s (add a manifest.txt row)" % name)
    for name in stale:
        print("manifest row without corpus: %s (corpus deleted?)" % name)
    return 1 if missing or stale else 0


if __name__ == "__main__":
    sys.exit(main())
