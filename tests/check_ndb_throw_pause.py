#!/usr/bin/env python3
"""check_ndb_throw_pause.py -- break-on-throw must not pause mid-unwind.

v0.13.23 Task 12 (spec D-10): while the VM is inside an exception
unwinding search (deferred tail copies and catch filters run in that
window), the throw freeze must stay silent -- pausing there would
resume with the drain/filter bookkeeping still in flight and shift
the recovery semantics. A throw on a normal execution leg keeps the
documented ndb/IDE pause promise unchanged.

Real ncc build + real `ndb --machine` session (no mocks), the
check_ndb_native.py driving shape. `breakthrow on` arms the freeze;
the machine event stream then pins exactly how many `stopped throw`
events one run produces and that the program still reaches its outer
catch and exits 0.

Usage: check_ndb_throw_pause.py <ncc> <ndb>
Exit 0 = every case passes; exit 1 = any failure (all listed).
"""
import os
import subprocess
import sys
import tempfile

BUILD_TIMEOUT = 60   # seconds per ncc build
RUN_TIMEOUT = 120    # seconds per ndb session

# `breakthrow on` then `run`; the queued `c` lines are deliberate slack:
# a session stopped at a throw consumes one and continues, and commands
# arriving after the program exited are harmless. The verdict comes from
# the event stream (stop count), never from timing.
INPUT = "breakthrow on\nrun\nc\nc\nc\n"

SRC_NORMAL = """\
import io;

const class PlainBoom : Exception {
    public PlainBoom() { super("normal-leg"); }
}

int main() {
    try {
        throw PlainBoom();
    } catch (PlainBoom p) {
        io.printLine("normal-caught");
    }
    return 0;
}
"""

# The trigger throw arms the unwinding search (one freeze, expected);
# the deferred call then throws inside that window -- the replacement
# must NOT freeze a second time and must propagate to the outer catch
# (the inner BoomA clause stays skipped: it was already crossed).
SRC_DEFER = """\
import io;

const class BoomA : Exception {
    public BoomA() { super("boom-a"); }
}

const class BoomB : Exception {
    public BoomB() { super("boom-b"); }
}

void boomB() {
    throw BoomB();
}

int main() {
    try {
        try {
            defer boomB();
            throw BoomA();
        } catch (BoomA a) {
        }
    } catch (BoomB b) {
        io.printLine("repl-caught");
    }
    return 0;
}
"""

CASES = [
    ("normal_leg_throw_pauses", SRC_NORMAL, 1, "normal-caught"),
    ("defer_unwind_throw_not_paused", SRC_DEFER, 1, "repl-caught"),
]


def drive(ncc, ndb, work, name, source):
    src = os.path.join(work, name + ".n")
    with open(src, "w", encoding="utf-8") as f:
        f.write(source)
    ncu = os.path.join(work, name + ".ncu")
    built = subprocess.run([ncc, "build", src, "-o", ncu],
                           capture_output=True, text=True,
                           timeout=BUILD_TIMEOUT)
    if built.returncode != 0:
        raise RuntimeError(f"{name}: ncc build failed:\n{built.stderr}")
    proc = subprocess.run([ndb, "--machine", ncu], input=INPUT,
                          capture_output=True, text=True,
                          timeout=RUN_TIMEOUT)
    return proc.stdout


def check_case(ncc, ndb, work, name, source, stops_want, marker, failures):
    try:
        out = drive(ncc, ndb, work, name, source)
    except (RuntimeError, subprocess.TimeoutExpired) as exc:
        failures.append(f"{name}: {exc}")
        return
    lines = out.splitlines()
    stops = sum(1 for ln in lines if ln.startswith("stopped\tthrow"))
    exited = any(ln == "exited\t0" for ln in lines)
    if stops != stops_want:
        failures.append(f"{name}: {stops} 'stopped throw' events, want "
                        f"{stops_want}; stream:\n{out}")
    if not exited:
        failures.append(f"{name}: no 'exited 0' event; stream:\n{out}")
    if marker not in out:
        failures.append(f"{name}: marker {marker!r} missing; "
                        f"stream:\n{out}")


def main():
    if len(sys.argv) != 3:
        sys.exit("usage: check_ndb_throw_pause.py <ncc> <ndb>")
    ncc, ndb = sys.argv[1], sys.argv[2]
    failures = []
    with tempfile.TemporaryDirectory(prefix="ndb_throw_pause_") as work:
        for name, source, stops_want, marker in CASES:
            check_case(ncc, ndb, work, name, source, stops_want, marker,
                       failures)
    if failures:
        for f in failures:
            print(f"FAIL: {f}", file=sys.stderr)
        return 1
    print("ndb throw-pause windows: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
