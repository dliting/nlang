# tier_coverage_check_test.py -- self-test corpus for the tier
# coverage guard. Pins the coverage invariant (gate_tiering_design.md):
# every e2e manifest entry is selected by at least one tier's selector;
# a tier selector that matches nothing is a misconfiguration and fails
# loud; comment and blank lines never count; a claim line validates its
# shape but never joins the coverage math; the first argument may be
# the e2e directory, whose families bundle IS the main manifest. Run:
# python tier_coverage_check_test.py
# Verdict line: "GATE tier_coverage_check_selftest: PASS" (or FAIL),
# exit code follows.

import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from tier_coverage_check import _manifest_text, check_coverage


failures = []

def check(cond, msg):
    if not cond:
        failures.append(msg)

MANIFEST = """#header
return_literal 42
conc_mutex_counter 16
stabilize_indep_sweep 42
"""

TIERS_FULL = """# tier <name> selector <regex>
tier T1-debug-e2e selector .
tier T1-asan-subset selector ^(conc_|stabilize_)
"""

TIERS_GAP = """tier T1-only-conc selector ^(conc_)
"""

TIERS_EMPTY = """tier T1-ghost selector ^(never_matches_anything_)
"""

# The claim roster line (gate timing design D-11) names a named resource
# and the entries that hold it; the coverage guard validates its shape
# but never lets it participate in the coverage math.
TIERS_WITH_CLAIM = """tier T1-debug-e2e selector .
tier T1-asan-subset selector ^(conc_|stabilize_)

claim nide-gui mainwindow_tests editor_tests terminal_tests
"""


def _claim_verdict(tiers_text):
    """Returns the ValueError message a claim line must raise, or None
    when the tiers text parses."""
    try:
        check_coverage(MANIFEST, tiers_text)
    except ValueError as exc:
        return str(exc)
    return None


def _directory_text(e2e_dir):
    """The directory-form manifest text, or the ValueError message a
    refused directory raises (so a refusal lands as a FAIL line)."""
    try:
        return _manifest_text(e2e_dir)
    except ValueError as exc:
        return "ValueError: %s" % exc


def test_full_coverage():
    ok, uncovered, dead = check_coverage(MANIFEST, TIERS_FULL)
    check(ok, "coverage: fully covered manifest must pass, uncovered=%r"
          % uncovered)
    check(not dead, "coverage: no dead selectors expected, got %r" % dead)


def test_uncovered_row_fails():
    ok, uncovered, dead = check_coverage(MANIFEST, TIERS_GAP)
    check(not ok, "coverage: an unselected row must fail the guard")
    check("return_literal" in uncovered and "stabilize_indep_sweep"
          in uncovered,
          "coverage: uncovered rows must be named, got %r" % uncovered)


def test_dead_selector_fails():
    ok, uncovered, dead = check_coverage(MANIFEST, TIERS_FULL
                                         + TIERS_EMPTY)
    check(not ok, "coverage: a selector matching zero rows must fail")
    check(any("T1-ghost" in d for d in dead),
          "coverage: the dead selector must be named, got %r" % dead)


def test_claim_line_does_not_affect_coverage():
    try:
        ok, uncovered, dead = check_coverage(MANIFEST, TIERS_WITH_CLAIM)
    except ValueError as exc:
        check(False, "coverage: a well-formed claim line must parse, "
                     "got %s" % exc)
        return
    check(ok, "coverage: a claim line must not change the verdict, "
              "uncovered=%r dead=%r" % (uncovered, dead))


def test_claim_line_without_entries_rejected():
    msg = _claim_verdict("claim nide-gui\n")
    check(msg is not None and "claim line" in msg,
          "claim shape: a claim without entries must raise a named "
          "malformed claim line, got %r" % msg)


def test_claim_line_bad_charset_rejected():
    msg = _claim_verdict("claim bad/name mainwindow_tests\n")
    check(msg is not None and "claim line" in msg,
          "claim shape: a resource name outside [A-Za-z0-9_.-] must "
          "raise a named malformed claim line, got %r" % msg)


def test_cli_wraps_missing_families_error():
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        e2e_dir = root / "e2e"
        e2e_dir.mkdir()
        tiers = root / "tiers.txt"
        tiers.write_text("tier T1 selector .\n", encoding="utf-8")
        proc = subprocess.run(
            [sys.executable, "-I", str(Path(__file__).with_name(
                "tier_coverage_check.py")), str(e2e_dir), str(tiers)],
            capture_output=True, text=True)
        check(proc.returncode == 1,
              "coverage CLI: a missing families bundle must return 1, "
              "got %d" % proc.returncode)
        check(proc.stdout.startswith("ERROR: "),
              "coverage CLI: a missing families bundle must be reported "
              "as ERROR, got %r" % proc.stdout)


def test_directory_form_reads_the_families_bundle():
    # Since the Task 16 split the main manifest is a families bundle,
    # not one file: given the e2e directory the guard reads exactly the
    # files the runner reads, in the runner's name order (the same one
    # definition, gate_time_table.main_manifest_files). The members are
    # written out of name order on purpose -- the read order is the
    # name order, never the write order.
    with tempfile.TemporaryDirectory() as tmp:
        e2e_dir = Path(tmp)
        families = e2e_dir / "families"
        families.mkdir()
        (families / "02-later.txt").write_text(
            "stabilize_indep_sweep 42\n", encoding="utf-8")
        (families / "01-early.txt").write_text(
            "#header\nreturn_literal 42\nconc_mutex_counter 16\n",
            encoding="utf-8")
        text = _directory_text(e2e_dir)
        check(text == MANIFEST,
              "coverage: the e2e directory must read as its name-ordered "
              "families bundle, got %r" % text)
        if text == MANIFEST:
            ok, uncovered, dead = check_coverage(text, TIERS_GAP)
            check(not ok and set(uncovered) == {"return_literal",
                                                "stabilize_indep_sweep"},
                  "coverage: the directory form must judge the same "
                  "rows as the file form, uncovered=%r" % uncovered)
        # A directory without the bundle is refused by name, never read
        # as an empty manifest.
        for member in families.glob("*.txt"):
            member.unlink()
        refusal = _directory_text(e2e_dir)
        check(isinstance(refusal, str)
              and refusal.startswith("ValueError:")
              and "families" in refusal,
              "coverage: an e2e directory without the families bundle "
              "must be refused by name, got %r" % refusal)


def main():
    test_full_coverage()
    test_uncovered_row_fails()
    test_dead_selector_fails()
    test_claim_line_does_not_affect_coverage()
    test_claim_line_without_entries_rejected()
    test_claim_line_bad_charset_rejected()
    test_cli_wraps_missing_families_error()
    test_directory_form_reads_the_families_bundle()
    if failures:
        for f in failures:
            print("FAIL: %s" % f)
        print("GATE tier_coverage_check_selftest: FAIL (%d)"
              % len(failures))
        return 1
    print("GATE tier_coverage_check_selftest: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
