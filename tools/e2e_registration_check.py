#!/usr/bin/env python3
# Guard the manifest-registration contract in both directions: every
# corpus under tests/e2e (a `name.n` file, or a `name/` directory
# carrying order.txt) must have a row in the main manifest (the
# tests/e2e/families bundle), or be listed below with the channel
# that schedules it -- an unregistered
# corpus is invisible to every e2e leg and silently never runs (the
# class that bit 0.14.8, 0.14.16 and the 0.14.19 split pins). And every
# manifest row must resolve to a corpus: the runner turns a missing
# corpus into "SKIP name (file missing)", which drowns in the env-gate
# skips instead of failing the leg. Directory corpora WITHOUT order.txt
# (the proj_* project-mode fixtures) are not manifest corpora: they are
# scheduled by dedicated project tests in tests/CMakeLists.txt.
# Usage: e2e_registration_check.py [--selftest]

import os
import re
import sys

# Corpora scheduled outside the tests/e2e/families bundle. The regex redos
# family rides ctest as the regex_redos_{compile,run} and
# regex_redos_perf_* halves (tests/CMakeLists.txt), not an e2e row.
ALLOWED_UNREGISTERED = (
    "stdlib_regex_redos",
    "stdlib_regex_redos_perf",
    #The catch-filter depth-hostdeath arm asserts the host-level report
    #text and rides tests/check_exit_codes.py (the e2e row channel is
    #exit-code only), per the families/74 comment.
    "filter_depth_hostdeath",
)

# Transient corpora a runner test plants in tests/e2e for the span of
# one run (the runner's manifest override resolves entries against
# that directory, so they cannot live in a scratch dir). Under a
# parallel ctest -- or across two build trees' ctest invocations --
# they are simply alive while this guard scans, and no RESOURCE_LOCK
# spans separate invocations. Their random hex suffix is the contract
# that marks them transient (see the prefixes in
# tests/e2e/test_runner_timing_gate.py and the failure-detail runner's
# module/reject probes in tests/e2e/test_runner_failure_detail.py); a
# real corpus never carries one. A straggler left by a killed run is
# reclaimed by the planter's own cleanup, so exempting the pattern
# loses nothing.
TRANSIENT = re.compile(
    r"^(?:timing_gate_(?:pass|fail|budget)_|failure_detail_(?:module|reject)_)"
    r"probe_[0-9a-f]{8}$")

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


def ManifestNamesFromFamilies(e2e_dir):
    """Registered test names from the families bundle (the main tour's
    physical manifest since v0.13.18: one name-sorted file per family
    under tests/e2e/families)."""
    names = set()
    families = os.path.join(e2e_dir, "families")
    for entry in sorted(os.listdir(families)):
        if not entry.endswith(".txt"):
            continue
        with open(os.path.join(families, entry), encoding="utf-8") as f:
            names |= ManifestNames(f.read())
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
    # A transient probe (file- or directory-form) is exempt in the
    # orphan direction; a real corpus with a near-miss name is not.
    transient = {
        "timing_gate_pass_probe_deadbeef",
        "timing_gate_fail_probe_deadbeef",
        "timing_gate_budget_probe_deadbeef",
        "failure_detail_module_probe_deadbeef",
        "failure_detail_reject_probe_deadbeef",
    }
    real = {
        "timing_gate_pass_probe_deadbeefg",
        "timing_gate_x_probe_deadbeef",
        "failure_detail_module_probe_deef5173g",
    }
    flagged = [n for n in sorted(transient | real) if not TRANSIENT.match(n)]
    assert flagged == sorted(real), flagged
    print("selftest ok")
    return 0


def main():
    if "--selftest" in sys.argv:
        return RunSelftest()
    names = ManifestNamesFromFamilies(E2E_DIR)
    corpora = Corpora(E2E_DIR)
    missing = sorted(n for n in corpora - names - set(ALLOWED_UNREGISTERED)
                     if not TRANSIENT.match(n))
    stale = sorted(names - corpora)
    for name in missing:
        print("unregistered corpus: %s (add a manifest.txt row)" % name)
    for name in stale:
        print("manifest row without corpus: %s (corpus deleted?)" % name)
    return 1 if missing or stale else 0


if __name__ == "__main__":
    sys.exit(main())
