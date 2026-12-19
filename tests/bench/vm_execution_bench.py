#!/usr/bin/env python3
"""VM execution micro-benchmarks: the cost of statement debug anchors.

Times six workloads inside nvm, each built twice with Release ncc: the
default artifact and the `--no-debug-info` artifact. The gap between the
two is what statement anchors (line tracking plus the debugger switch)
cost normal execution. `--session` additionally times the default
artifact under ndb with an immediate continue — the debug path, where
every statement reaches the breakpoint check. Manual tool —
intentionally NOT wired into ctest. Usage:

    python vm_execution_bench.py [build_dir] [--runs N] [--session]

build_dir defaults to the repo's build (ncc/nvm/ndb under
src/tools/<tool>/Release). Every workload ends in `return <value> % 251`
so the exit code is a checksum: both variants must agree on it, and a
disagreement fails the run instead of timing a mis-compiled program.
"""

import pathlib
import statistics
import subprocess
import sys
import tempfile
import time

REPO = pathlib.Path(__file__).resolve().parents[2]
DEFAULT_RUNS = 11

WORKLOADS = {
    #Four short statements per iteration: anchor cost at its densest.
    "bench_loop": """
int main() {
    int a = 0;
    int b = 1;
    int i = 0;
    while (i < 3000000) {
        int t = a + b;
        a = b;
        b = t % 1000003;
        i = i + 1;
    }
    return b % 251;
}
""",
    #Two short statements per call: the frame push/pop path.
    "bench_calls": """
int add3(int a, int b, int c) {
    int s = a + b;
    s = s + c;
    return s;
}
int main() {
    int acc = 0;
    int i = 0;
    while (i < 2000000) {
        acc = add3(acc, i, 1);
        i = i + 1;
    }
    return acc % 251;
}
""",
    #Every iteration raises, builds the backtrace list and unwinds
    #three frames.
    "bench_exceptions": """
int level3(int v) {
    int zero = 0;
    return v / zero;
}
int level2(int v) {
    return level3(v);
}
int level1(int v) {
    return level2(v);
}
int main() {
    int caught = 0;
    int i = 0;
    while (i < 30000) {
        try {
            level1(i);
        } catch (Exception e) {
            caught = caught + 1;
        }
        i = i + 1;
    }
    return caught % 251;
}
""",
    #Recursion: call-heavy with a branch at every level.
    "bench_fib": """
int fib(int n) {
    if (n < 2)
        return n;
    return fib(n - 1) + fib(n - 2);
}
int main() {
    return fib(28) % 251;
}
""",
    #String building: concatenation, interpolation and length in a loop.
    "bench_string": """
int main() {
    string s = "";
    int i = 0;
    int total = 0;
    while (i < 100000) {
        s = s + "i=" + i + ";";
        int v = i % 7;
        string t = "v${v}";
        total = total + t.length();
        if (s.length() > 4000)
            s = "";
        i = i + 1;
    }
    return (total + s.length()) % 251;
}
""",
    #Collections: object creation, List and Dict operations, foreach.
    "bench_collections": """
class Point {
    public int x;
    public int y;

    public Point(int x, int y) {
        this.x = x;
        this.y = y;
    }

    public int manhattan() {
        return x + y;
    }
}

int main() {
    List<Point> pts = {};
    Dict<string, int> counts = {};
    int i = 0;
    int total = 0;
    while (i < 25000) {
        Point p = Point(i % 97, i % 89);
        pts.add(p);
        string key = "k" + (i % 50);
        if (counts.containsKey(key))
            counts[key] = counts[key] + 1;
        else
            counts[key] = 1;
        i = i + 1;
    }
    foreach (Point p in pts) {
        total = total + p.manhattan();
    }
    foreach (string k in counts.keys()) {
        total = total + counts[k];
    }
    return total % 251;
}
""",
}


def tool(build_dir, name):
    #The Windows build names its executables .exe; other hosts do not.
    exe = build_dir / "src/tools" / name / "Release" / (name + ".exe")
    if exe.exists():
        return exe
    return build_dir / "src/tools" / name / "Release" / name


def run_timed(command, stdin_text=None):
    """Wall seconds and the exit code (the workload's checksum)."""
    start = time.perf_counter()
    proc = subprocess.run([str(part) for part in command], input=stdin_text,
                          capture_output=True, text=True)
    return time.perf_counter() - start, proc.returncode


def main():
    args = [a for a in sys.argv[1:]]
    runs = DEFAULT_RUNS
    session = False
    positional = []
    i = 0
    while i < len(args):
        if args[i] == "--runs" and i + 1 < len(args):
            runs = int(args[i + 1])
            i += 2
        elif args[i] == "--session":
            session = True
            i += 1
        else:
            positional.append(args[i])
            i += 1
    build_dir = pathlib.Path(positional[0] if positional
                             else REPO / "build").resolve()
    ncc = tool(build_dir, "ncc")
    nvm = tool(build_dir, "nvm")
    ndb = tool(build_dir, "ndb")

    header = (f"{'workload':18} {'default med':>11} {'min':>6} {'max':>6}"
              f" {'stripped med':>12} {'min':>6} {'max':>6}"
              f" {'ratio':>6} {'bytes d/s':>14}")
    if session:
        header += f" {'debug session':>14}"
    print(f"Release tools: {build_dir}; runs per variant: {runs}")
    print(header)
    failed = False
    with tempfile.TemporaryDirectory() as scratch:
        work = pathlib.Path(scratch)
        for name, source in WORKLOADS.items():
            (work / (name + ".n")).write_text(source, encoding="utf-8")
            #One directory per variant: the module name stays <name> in
            #both, so the two artifacts differ only in their debug info.
            artifacts = {}
            for variant, extra in (("default", []),
                                   ("stripped", ["--no-debug-info"])):
                (work / variant).mkdir(exist_ok=True)
                artifacts[variant] = work / variant / (name + ".ncu")
                subprocess.run([str(ncc), "build", name + ".n", "-o",
                                str(artifacts[variant])] + extra, cwd=work,
                               check=True, capture_output=True)
            checksums = {}
            times = {"default": [], "stripped": []}
            for variant in ("default", "stripped"):   #warm-up
                checksums[variant] = run_timed([nvm, artifacts[variant]])[1]
            for _ in range(runs):
                #Alternate the order so a drifting machine load cannot
                #favor one variant.
                order = (("default", "stripped") if len(times["default"]) % 2 == 0
                         else ("stripped", "default"))
                for variant in order:
                    seconds, code = run_timed([nvm, artifacts[variant]])
                    times[variant].append(seconds)
                    checksums[variant] = code
            default_median = statistics.median(times["default"])
            stripped_median = statistics.median(times["stripped"])
            if checksums["default"] != checksums["stripped"]:
                print(f"{name:18} CHECKSUM MISMATCH {checksums}")
                failed = True
                continue
            row = (f"{name:18} {default_median * 1e3:>11.0f}"
                   f" {min(times['default']) * 1e3:>6.0f}"
                   f" {max(times['default']) * 1e3:>6.0f}"
                   f" {stripped_median * 1e3:>12.0f}"
                   f" {min(times['stripped']) * 1e3:>6.0f}"
                   f" {max(times['stripped']) * 1e3:>6.0f}"
                   f" {default_median / stripped_median:>6.3f}"
                   f" {artifacts['default'].stat().st_size:>6}/"
                   f"{artifacts['stripped'].stat().st_size:<6}")
            if session:
                debug = [run_timed([ndb, artifacts["default"]],
                                   stdin_text="c\n")[0]
                        for _ in range(runs)]
                row += f" {statistics.median(debug) * 1e3:>14.0f}"
            print(row)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
