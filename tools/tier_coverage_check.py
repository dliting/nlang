# tier_coverage_check.py -- the coverage-invariant guard for the
# tiered gates (docs/dev/gate_tiering_design.md): every e2e manifest
# entry must be selected by at least one tier's selector. Tiering
# reschedules WHEN a test runs; it must never create a test with no
# tier that runs it. A tier selector matching zero manifest rows is a
# misconfiguration (stale regex after a manifest rename) and fails
# loud too.
#
# Tier definitions live in tools/gate_tiers.txt (one source of truth,
# consumed by this guard and referenced by tools/gate_tier.sh):
#   # comment
#   tier <leg-name> selector <regex over manifest test names>
#   claim <resource-name> <ctest entry>...
# The claim line names a named resource and the entries that hold it
# (gate timing design D-11); tools/gate_tier.sh turns it into the leg's
# --claim argument and emit-cmake into the ctest RESOURCE_LOCK
# properties. This guard only validates its shape (the same charset
# gate.sh enforces at acquisition) and keeps it out of the coverage
# math: the claim roster never selects manifest rows.
#
# Usage: python tier_coverage_check.py <manifest> <tiers-file>
# <manifest> is one manifest file or the e2e directory (its families
# bundle IS the main manifest and concatenates in the runner's read
# order).
# Verdict line: "GATE tier_coverage_check: PASS" (or FAIL), exit code
# follows.

import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from gate_time_table import main_manifest_files, parse_claim_line


def _manifest_text(path):
    """The manifest's text: one file read as-is, or the e2e directory
    whose families bundle IS the main manifest -- resolved through the
    gate-time table's one definition of the bundle, so the guard reads
    the same files in the same order the runner does. A directory
    without the bundle is refused by name (main_manifest_files)."""
    path = Path(path)
    if path.is_dir():
        return "".join(p.read_text(encoding="utf-8")
                       for p in main_manifest_files(path))
    return path.read_text(encoding="utf-8")


def _manifest_names(manifest_text):
    names = []
    for line in manifest_text.splitlines():
        stripped = line.strip()
        if not stripped or stripped.startswith("#"):
            continue
        names.append(stripped.split()[0])
    return names


def _tiers(tiers_text):
    tiers = []
    for line in tiers_text.splitlines():
        stripped = line.strip()
        if not stripped or stripped.startswith("#"):
            continue
        parts = stripped.split(None, 3)
        # A claim line names a resource and its entries (D-11); the
        # shape is owned by gate_time_table.parse_claim_line (emit-cmake
        # reads the same roster), and gate_tiers.txt is that roster's
        # single source, so a typo surfaces here rather than as a silent
        # no-lock leg. The claim line never joins the coverage math.
        if parts[0] == "claim":
            parse_claim_line(stripped)
            continue
        if len(parts) != 4 or parts[0] != "tier" or parts[2] != "selector":
            raise ValueError("malformed tier line: %r" % line)
        tiers.append((parts[1], re.compile(parts[3])))
    return tiers


def check_coverage(manifest_text, tiers_text):
    """Returns (ok, uncovered_names, dead_selector_descriptions)."""
    names = _manifest_names(manifest_text)
    tiers = _tiers(tiers_text)
    uncovered = [n for n in names
                 if not any(rx.search(n) for _, rx in tiers)]
    dead = []
    for tier_name, rx in tiers:
        if not any(rx.search(n) for n in names):
            dead.append("%s: selector %r matches no manifest row"
                        % (tier_name, rx.pattern))
    return (not uncovered and not dead), uncovered, dead


def main():
    if len(sys.argv) != 3:
        print("usage: tier_coverage_check.py <manifest> <tiers-file>")
        return 2
    try:
        manifest_text = _manifest_text(sys.argv[1])
    except ValueError as exc:
        print("ERROR: %s" % exc)
        return 1
    tiers_text = Path(sys.argv[2]).read_text(encoding="utf-8")
    ok, uncovered, dead = check_coverage(manifest_text, tiers_text)
    for name in uncovered:
        print("UNCOVERED: %s" % name)
    for d in dead:
        print("DEAD SELECTOR: %s" % d)
    if not ok:
        print("GATE tier_coverage_check: FAIL (%d uncovered, %d dead)"
              % (len(uncovered), len(dead)))
        return 1
    print("GATE tier_coverage_check: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
