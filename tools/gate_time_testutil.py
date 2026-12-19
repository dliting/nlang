# gate_time_testutil.py -- helpers shared by the gate-timing self-test
# corpus (gate_time_check_test.py and its companion case modules). The
# `failures` list and `check` are the corpus's verdict plumbing: every
# case module appends through check, and the entry's main() prints the
# FAIL lines and the verdict line from this one list. The table writers
# and CAPS_TABLE, and the check-budget pair BUDGET_TABLE plus its
# run_check_budget driver (junit_xml builds the document it passes as
# --junit), serve several case modules, so they live here rather than in
# any one of them. Stdlib only; run with -I.

import io
import sys
import tempfile
from contextlib import redirect_stdout
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from gate_time_check import main as run_cli

failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)


def close(a, b):
    return abs(a - b) < 1e-6


def write_table(tmp, text, name="reference.txt"):
    path = Path(tmp) / name
    path.write_text(text, encoding="utf-8")
    return path


def drop_line(text, prefix):
    lines = text.splitlines()
    kept = [ln for ln in lines if not ln.startswith(prefix)]
    assert len(kept) < len(lines), "stub line %r not found" % prefix
    return "\n".join(kept) + "\n"


# Stub table for the caps() unit cases and the caps/record CLI cases
# (two consumers: gate_time_table_test.py and the entry corpus). The
# 100.00/5.00/1.00 references exercise the above-floor, watchdog-floored
# and budget-clamped paths of D-1.
CAPS_TABLE = (
    "# stub caps table\n"
    "ctest-Debug caps_over_floor 100.00 1 ctest-junit-serial - stub\n"
    "ctest-Debug caps_small_entry 5.00 1 ctest-junit-serial - stub\n"
    "ctest-Debug caps_tiny_entry 1.00 1 ctest-junit-serial - stub\n")


# Stub table for the post-hoc budget checker (guard three and the scope
# grading of R-17/D-15), shared by the two check-budget case modules
# (gate_time_budget_test.py and gate_time_ratchet_test.py). Entry refs of
# 100.00 give a budget of 200 and a watchdog cap of 1000 at scalar 1; the
# e2e aggregate rows (10.00) give the MIN_CAP_S-floored budget of 60
# (D-5: the advisory must quote the very number the caps() consumer judges
# against, floor included). Every reading in those modules is hand-picked
# against these numbers, so the corpus stays deterministic (no wall-clock
# dependency).
BUDGET_TABLE = (
    "# stub budget table (gate_time_check selftest)\n"
    "ctest-Debug budget_over_entry 100.00 1 ctest-junit-serial - over stub\n"
    "ctest-Debug budget_under_entry 100.00 1 ctest-junit-serial - under stub\n"
    "ctest-Debug budget_timeout_entry 100.00 1 ctest-junit-serial - killed stub\n"
    "ctest-Debug budget_failed_entry 100.00 1 ctest-junit-serial - failed stub\n"
    "ctest-Debug budget_form_entry 100.00 1 ctest-junit-serial - form stub\n"
    "ctest-Debug budget_flat_entry 100.00 1 ctest-junit-serial - scalar stub\n"
    "ctest-Debug budget_ratchet_mid_entry 100.00 1 ctest-junit-serial - scalar ratchet stub\n"
    "ctest-Debug budget_ratchet_low_entry 100.00 1 ctest-junit-serial - scalar ratchet stub\n"
    "ctest-Debug budget_ratchet_ratio_entry 100.00 1 ctest-junit-serial - ratio ratchet stub\n"
    "ctest-Debug budget_ratchet_high_entry 100.00 1 ctest-junit-serial - ratio ratchet stub\n"
    "ctest-Debug budget_rounds_ok_entry 100.00 100 ctest-junit-serial - rounds stub\n"
    "ctest-Debug budget_rounds_missing_entry 100.00 100 ctest-junit-serial - rounds stub\n"
    "ctest-Debug budget_floor_entry 20.00 1 ctest-junit-serial - floored budget stub\n"
    "ctest-Debug budget_watchdog_floor_entry 8.00 1 ctest-junit-serial - floored watchdog stub\n"
    "e2e-Debug default 10.00 1 e2e-serial - coarse scope stub\n"
    "e2e-ASan manifest.txt 10.00 1 e2e-serial - manifest scope stub\n")


def junit_xml(cases):
    """Build a junit document in the CMake 3.25.2 shape the checker must
    parse (status="run" completed, status="fail" for both Failed and
    Timeout — no attribute tells them apart). A 4th tuple element adds
    that testcase's <system-out> text: the channel the D-8 self-report
    and an inline BUDGET-EXCEEDED verdict travel on."""
    body = ""
    for case in cases:
        name, status, secs = case[:3]
        if len(case) > 3:
            body += ('<testcase name="%s" status="%s" time="%.4f">'
                     '<system-out>%s</system-out></testcase>'
                     % (name, status, secs, case[3]))
        else:
            body += ('<testcase name="%s" status="%s" time="%.4f"/>'
                     % (name, status, secs))
    return ('<?xml version="1.0" encoding="UTF-8"?>\n'
            '<testsuites><testsuite name="s" tests="%d">%s</testsuite>'
            '</testsuites>' % (len(cases), body))


def run_check_budget(table_path, config, cases, extra=None):
    with tempfile.TemporaryDirectory() as tmp:
        xml = Path(tmp) / "junit.xml"
        xml.write_text(junit_xml(cases), encoding="utf-8")
        buf = io.StringIO()
        with redirect_stdout(buf):
            rc = run_cli(["check-budget", "--junit", str(xml),
                          "--config", config, "--table", str(table_path)]
                         + list(extra or []))
        return rc, buf.getvalue()
