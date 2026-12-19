# gate_time_ratchet_test.py -- the reference-based ratchet cases for the
# check-budget subcommand (gate_time_budget.check_budget via the CLI): the
# machine scalar scales the budget but never the ratchet line (D-1 with
# D-15's aggregate-scope frequency rule and D-4's opposite-direction
# clause), while the row's own work ratio does enter the line. Entry
# point: gate_time_check_test.py (its main() calls run()). Stdlib only;
# run with -I.

import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from gate_time_table import SAFETY_MULTIPLIER
from gate_time_testutil import (BUDGET_TABLE, check, run_check_budget,
                                write_table)


def test_check_budget_aggregate_ratchet_once_with_max_reading():
    # D-15's aggregate-scope frequency rule: the coarse row would fire per
    # entry every round (grinding the coarse design back to fine), so the
    # aggregate scope prints ONE advisory naming its largest reading.
    with tempfile.TemporaryDirectory() as tmp:
        table = write_table(tmp, BUDGET_TABLE)
        rc, out = run_check_budget(table, "e2e-Debug",
                                   [("agg_low_a", "run", 2.0),
                                    ("agg_low_b", "run", 3.0),
                                    ("agg_low_c", "run", 1.0)])
        check(rc == 0, "budget: aggregate ratchet readings must not red "
              "the checker, got rc=%r out=%r" % (rc, out))
        lines = [ln for ln in out.splitlines() if "建议下调参考" in ln]
        check(len(lines) == 1,
              "budget: the aggregate scope prints one advisory, got "
              "%r" % (lines,))
        if len(lines) == 1:
            check("agg_low_b" in lines[0] and "max_actual=3.00" in lines[0],
                  "budget: the single advisory must name the scope's "
                  "largest reading, got %r" % lines[0])


def test_check_budget_scalar_scales_budget_not_ratchet():
    # D-1 scales the budget with the machine scalar; D-15's ratchet line
    # stays reference-based on purpose — D-4's opposite-direction argument:
    # a contention-inflated scalar must not make normal readings look
    # worth lowering the reference for.
    with tempfile.TemporaryDirectory() as tmp:
        table = write_table(tmp, BUDGET_TABLE)
        rc, out = run_check_budget(table, "ctest-Debug",
                                   [("budget_flat_entry", "run", 201.0)],
                                   extra=["--scalar", "2.0"])
        check(rc == 0 and "BUDGET-FAIL" not in out
              and "advisory: budget_flat_entry" not in out,
              "budget: at scalar 2 the same 201 s reading is inside its "
              "budget and above the reference-based line, got rc=%r "
              "out=%r" % (rc, out))
        rc, out = run_check_budget(table, "ctest-Debug",
                                   [("budget_flat_entry", "run", 50.0)],
                                   extra=["--scalar", "2.0"])
        check(rc == 0 and "advisory: budget_flat_entry 建议下调参考" in out,
              "budget: the ratchet threshold must ignore the scalar, got "
              "rc=%r out=%r" % (rc, out))


# The 100.00 reference of the budget_ratchet_* rows in numeric form: the
# corridor readings below are computed from this and SAFETY_MULTIPLIER
# instead of hand-typed numbers, so they keep straddling the two lines
# even if the pinned constant moves.
RATCHET_REF_S = 100.0


def test_check_budget_ratchet_line_scalar_free():
    # D-15's reference-based ratchet and D-4's opposite-direction clause
    # (a contention-inflated scalar must not make normal readings look
    # worth lowering the reference for), pinned by a discriminating
    # corridor: mid sits between the reference line and what that line
    # would become if the scalar multiplied in, so a scalar-carrying
    # ratchet line fires an advisory here and must not. low sits under
    # both lines, so the advisory must still fire -- without it, turning
    # the ratchet off entirely would also read green.
    with tempfile.TemporaryDirectory() as tmp:
        table = write_table(tmp, BUDGET_TABLE)
        line = RATCHET_REF_S * SAFETY_MULTIPLIER / 2
        polluted = line * 2.0                      # scalar 2 multiplied in
        rc, out = run_check_budget(
            table, "ctest-Debug",
            [("budget_ratchet_mid_entry", "run", (line + polluted) / 2),
             ("budget_ratchet_low_entry", "run", line / 2)],
            extra=["--scalar", "2.0"])
        check(rc == 0 and "BUDGET-FAIL" not in out,
              "budget: readings inside the corridor must not red, got "
              "rc=%r out=%r" % (rc, out))
        check("advisory: budget_ratchet_mid_entry" not in out,
              "budget: the ratchet line must not carry the machine "
              "scalar, got out=%r" % out)
        check("advisory: budget_ratchet_low_entry 建议下调参考" in out,
              "budget: the reading under both lines must still fire the "
              "advisory, got out=%r" % out)


def test_check_budget_ratchet_line_carries_work_ratio():
    # The ratchet line carries the row's own work ratio (that half is
    # workload, not machine). At work factor 2 the line sits at
    # ratio * SAFETY_MULTIPLIER / 2 times the reference: the ratio_entry
    # reading is under the ratio-carrying line and over the ratio-free
    # one, so its advisory must fire; the high_entry reading is over the
    # line and under a scalar-multiplied one, so it must stay silent.
    # Each pair of assertions alone turns this case red on one of the
    # two mutations (ratio dropped / scalar multiplied in).
    with tempfile.TemporaryDirectory() as tmp:
        table = write_table(tmp, BUDGET_TABLE)
        ratio_line = RATCHET_REF_S * 2.0 * SAFETY_MULTIPLIER / 2
        polluted = ratio_line * 2.0                # scalar 2 multiplied in
        rc, out = run_check_budget(
            table, "ctest-Debug",
            [("budget_ratchet_ratio_entry", "run",
              (RATCHET_REF_S + ratio_line) / 2),
             ("budget_ratchet_high_entry", "run",
              (ratio_line + polluted) / 2)],
            extra=["--work-factor", "2.0", "--scalar", "2.0"])
        check(rc == 0 and "BUDGET-FAIL" not in out,
              "budget: readings inside the corridor must not red, got "
              "rc=%r out=%r" % (rc, out))
        check("advisory: budget_ratchet_ratio_entry 建议下调参考" in out,
              "budget: the work ratio must enter the ratchet line, got "
              "out=%r" % out)
        check("advisory: budget_ratchet_high_entry" not in out,
              "budget: the ratchet line must not carry the machine "
              "scalar at work factor 2, got out=%r" % out)


def run():
    test_check_budget_aggregate_ratchet_once_with_max_reading()
    test_check_budget_scalar_scales_budget_not_ratchet()
    test_check_budget_ratchet_line_scalar_free()
    test_check_budget_ratchet_line_carries_work_ratio()
