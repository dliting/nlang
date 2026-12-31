"""Generate and replay bounded scalar NLang programs against ncc, NVM and an independent oracle."""
from verification_report import report_checks
import argparse
from collections import Counter
import json
from pathlib import Path
import platform
import random
import subprocess
import sys
import tempfile

from verification_audit import (ROOT, SOLVER_MS, PROCESS_SECONDS, checkout, digest, identity,
                                library, library_inputs, portable, run)

GENERATOR = 1
MIN_INT, MAX_INT = -(2**31), 2**31 - 1
REDUCTION_BUDGET = 8
BOUNDARIES = (
    (MAX_INT, ("add", 1)), (MIN_INT, ("sub", 1)),
    (128, ("narrow", 0)), (-129, ("narrow", 0)),
    (0, ("short", 3)), (2, ("short", 3)),
    (3, ("loop", 4)), (-4, ("cleanup", 2)),
    (-1, ("branch", 5)), (0, ("branch", -3)),
)
KINDS = ("add", "sub", "narrow", "short", "branch", "loop", "cleanup")


def generate(seed, index):
    if index < len(BOUNDARIES):
        x, op = BOUNDARIES[index]
        return x, [op], index % 2 == 0
    rng = random.Random(f"{GENERATOR}:{seed}:{index}")
    x = rng.choice([MIN_INT, MAX_INT, -1, 0, 1, rng.randint(MIN_INT, MAX_INT)])
    ops = []
    for _ in range(rng.randint(2, 4)):
        kind = rng.choice(KINDS)
        arg = 0 if kind == "narrow" else rng.randint(0, 5) if kind == "loop" else rng.randint(-9, 9)
        ops.append((kind, arg))
    return x, ops, index % 2 == 0


def signed(value, bits=32):
    sign = 1 << (bits - 1)
    return (value + sign) % (sign * 2) - sign


def interpret(x, ops):
    trace = [x]
    y = x
    for kind, arg in ops:
        if kind == "add":
            y = signed(y + arg)
        elif kind == "sub":
            y = signed(y - arg)
        elif kind == "narrow":
            y = signed(y, 8)
        elif kind == "short":
            if y:
                quotient = (10 // abs(y)) * (1 if y > 0 else -1)
                if quotient > 0:
                    y = signed(y + arg)
        elif kind == "branch":
            y = signed(y + arg if y < 0 else y - arg)
        elif kind == "loop":
            count = 0
            while count < arg:
                count += 1
            y = signed(y + count)
        elif kind == "cleanup":
            # The inner finally executes before the outer handler.
            y = signed(signed(y + 1) + arg)
        else:
            raise ValueError("unknown operation")
        trace.append(y)
    return trace


def literal(n):
    return "(-2147483647 - 1)" if n == MIN_INT else f"({n})"


def render(x, ops, expected):
    lines = ["import io;", f"@requires(x == {literal(x)})", f"@ensures(result == {literal(expected)})",
             "int probe(int x) {", "    int y = x;"]
    for i, (kind, arg) in enumerate(ops):
        n = literal(arg)
        counter = f"i{i}"
        statement = {
            "add": f"y = y + {n};",
            "sub": f"y = y - {n};",
            "narrow": "y = (y as byte) as int;",
            "short": f"if (y != 0 && 10 / y > 0) {{ y = y + {n}; }}",
            "branch": f"if (y < 0) {{ y = y + {n}; }} else {{ y = y - {n}; }}",
            "loop": (f"int {counter} = 0;\n"
                     f"    @invariant(0 <= {counter} && {counter} <= {n})\n"
                     f"    @decreases({n} - {counter})\n"
                     f"    while ({counter} < {n}) {{ {counter} += 1; }}\n"
                     f"    y = y + {counter};"),
            "cleanup": ('try { try { throw Exception("probe"); } finally { y = y + 1; } } '
                        f'catch (Exception e) {{ y = y + {n}; }}'),
        }[kind]
        lines.append("    " + statement)
    lines += ["    return y;", "}", f"int main() {{ io.printLine(probe({literal(x)})); return 0; }}"]
    return "\n".join(lines) + "\n"


def classify(report, code, positive):
    if (report.get("mode") != "standard" or report.get("assumptions") != [] or
            report.get("assumptionCount") != 0):
        return "inconclusive"
    returns = []
    feasible = False
    for check in report_checks(report):
        prop, status = check["property"], check["status"]
        if check["function"] != "Int32 probe(Int32 x)" or check["target"] != check["function"]:
            #v0.16.32 sec2 sweeps every namespace function, so the
            #rendered main() contributes rows of its own; only probe's
            #rows classify the run.
            continue
        if prop == "entry":
            if status != "Feasible" or feasible:
                return "inconclusive"
            feasible = True
        elif prop == "normal_return":
            if status != "Unreachable":
                returns.append(status)
        elif status not in ("Verified", "Unreachable") and (prop, status) != ("machine_range", "MayWrap"):
            return "inconclusive"
    # For a deterministic program at a single input, exactly one path returns.
    if not feasible or len(returns) != 1 or returns[0] not in ("Verified", "Failed"):
        return "inconclusive"
    accepted = "Failed" not in returns
    #v0.16.32 sec2: the gate is the merge verdict, the exit code the
    #conclusion. An accepted probe can share its report with incomplete
    #sweep functions (exit 2, gate open); a rejected probe is a defect
    #on a claiming function, so gate blocks and exit is 1.
    if accepted != (report["gate"] == "passed") or (code not in (0, 2) if accepted else code != 1):
        return "inconclusive"
    if accepted == positive:
        return "match"
    return "false-pass" if accepted else "false-rejection"


def observe(paths, x, ops, positive, emit=render):
    trace = interpret(x, ops)
    expected = trace[-1] if positive else signed(trace[-1] + 1)
    source = emit(x, ops, expected)
    item = {"input": x, "ops": ops, "trace": trace, "expected": expected, "source": source,
            "positive": positive, "outcome": "inconclusive"}
    with tempfile.TemporaryDirectory(dir=ROOT / "temp") as tmp:
        work = Path(tmp)
        (work / "entry.n").write_text(source, encoding="utf8", newline="\n")
        try:
            v = run([paths["ncc"], "--verify", "--format=json", "--z3", paths["z3"],
                     "--timeout-ms", str(SOLVER_MS), "entry.n"], work)
            item.update(verify_exit=v.returncode, diagnostic=v.stderr)
            report = portable(json.loads(v.stdout), work, library(paths["ncc"]))
            item["report"] = report
            build = run([paths["ncc"], "build", "entry.n", "-o", "entry.ncu"], work)
            if build.returncode:
                item["build_error"] = build.stderr + build.stdout
                return item
            vm = run([paths["nvm"], "entry.ncu"], work)
            item["runtime"] = {"exit": vm.returncode, "stdout": vm.stdout, "stderr": vm.stderr}
            if vm.returncode or vm.stderr:
                return item
            actual = int(vm.stdout.strip())
            item["outcome"] = ("runtime-mismatch" if actual != trace[-1]
                               else classify(report, v.returncode, positive))
        except (ValueError, KeyError, TypeError, subprocess.TimeoutExpired, OSError) as error:
            item["error"] = str(error)
    return item


def reduce_case(ops, category, replay, budget=REDUCTION_BUDGET):
    # Keep the input, truth of the contract and mismatch category fixed.
    best = replay(ops)
    record = {"reproduced": best["outcome"] == category, "attempts": 1, "best": best}
    if not record["reproduced"]:
        return record
    current = list(ops)
    i = 0
    while i < len(current) and record["attempts"] < budget:
        candidate = current[:i] + current[i + 1:]
        trial = replay(candidate)
        record["attempts"] += 1
        if trial["outcome"] == category:
            current = candidate
            record["best"] = trial
        else:
            i += 1
    for i, (kind, arg) in enumerate(current):
        if not arg or record["attempts"] >= budget:
            continue
        candidate = current.copy()
        candidate[i] = (kind, 0)
        trial = replay(candidate)
        record["attempts"] += 1
        if trial["outcome"] == category:
            current = candidate
            record["best"] = trial
    return record


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("ncc", "nvm", "z3", "output"):
        parser.add_argument("--" + key, required=True, type=Path)
    parser.add_argument("--seed", type=int, default=42)
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--count", type=int, default=16)
    group.add_argument("--index", type=int)
    args = parser.parse_args()
    if args.output.exists() or args.output.suffix != ".json":
        parser.error("expected a new JSON output file")
    if args.count < 1 or (args.index is not None and args.index < 0):
        parser.error("expected a positive count or nonnegative index")
    paths = {key: getattr(args, key).resolve(strict=True) for key in ("ncc", "nvm", "z3")}
    stdlib = library(paths["ncc"])
    tools = identity(paths)
    sources = library_inputs(stdlib)
    revision = checkout()
    (ROOT / "temp").mkdir(exist_ok=True)
    indices = [args.index] if args.index is not None else range(args.count)
    results = []
    for index in indices:
        x, ops, positive = generate(args.seed, index)
        item = observe(paths, x, ops, positive)
        item["index"] = index
        if item["outcome"] in ("runtime-mismatch", "false-pass", "false-rejection"):
            item["reduction"] = reduce_case(
                ops, item["outcome"], lambda candidate: observe(paths, x, candidate, positive))
        results.append(item)
        print(index, item["outcome"], flush=True)
    stable = tools == identity(paths) and sources == library_inputs(stdlib) and revision == checkout()
    counts = Counter(item["outcome"] for item in results)
    ok = stable and counts["match"] == len(results)
    record = {"generator": GENERATOR, "generator_sha256": digest(Path(__file__)),
              "python": platform.python_version(), "seed": args.seed, "tools": tools,
              "checkout": revision, "stdlib": sources, "solver_ms": SOLVER_MS,
              "process_seconds": PROCESS_SECONDS, "reduction_budget": REDUCTION_BUDGET,
              "cases": results, "counts": counts, "stable": stable, "ok": ok}
    with args.output.open("x", encoding="utf8") as stream:
        json.dump(record, stream, indent=2, ensure_ascii=False)
    print(dict(counts), "stable:", stable)
    return 0 if ok else 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        sys.exit(f"Differential error: {error}")
