"""Measure interactive verification reuse and decide its default switch."""
from verification_report import report_checks
import argparse
from copy import deepcopy
import json
import math
from pathlib import Path
import platform
import shutil
import statistics
import subprocess
import sys
import tempfile
from time import perf_counter

from verification_audit import (PROCESS_SECONDS, SOLVER_MS, checkout, identity,
                                library, library_inputs)
from verification_graph import canonical
from verification_samples import POLICY, STRICT
from verify_impact import Project
from verify_preview import Session

SCHEMA = 2
ITERATIONS = 30
WARMUP = 2
SAMPLE_FUNCTIONS = 12
SCENARIOS = ("cold", "no_change", "leaf_edit", "contract_edit", "tool_replace")
THRESHOLDS = {"no_change_hit_rate": 0.99, "leaf_edit_latency_reduction": 0.90}
BUDGET = {"solver_ms": SOLVER_MS, "process_seconds": PROCESS_SECONDS}
MS_PER_SECOND = 1000


def sample_source():
    parts = [f"@ensures(result == x)\nint f{index}(int x) {{ return x; }}"
             for index in range(SAMPLE_FUNCTIONS)]
    parts.append("@ensures(result == x)\nint top(int x) { return f0(x); }")
    return "\n".join(parts) + "\n"


def leaf_source(source):
    return source.replace("int f6(int x) { return x; }", "int f6(int x) { return x + 0; }")


def contract_source(source):
    return source.replace("@ensures(result == x)\nint f7(",
                          "@ensures(result == x + 1)\nint f7(")


def percentile(values, fraction):
    ordered = sorted(values)
    index = min(len(ordered) - 1, max(0, math.ceil(fraction * len(ordered)) - 1))
    return ordered[index]


def measure(run_once, iterations, warmup):
    for _ in range(warmup):
        run_once()
    times = []
    last = None
    for _ in range(iterations):
        start = perf_counter()
        last = run_once()
        times.append(round(MS_PER_SECOND * (perf_counter() - start), 1))
    # Summaries derive from the same rounded list that gets stored, so a
    # later validation recomputes them exactly (a raw-median can sit on a
    # .x5 boundary that the rounded items do not reproduce).
    return {"iterations": iterations,
            "median_ms": round(statistics.median(times), 1),
            "p95_ms": round(percentile(times, 0.95), 1),
            "times_ms": times,
            "last": last}


def statuses(report):
    return sorted((row.get("target"), row.get("property"), row.get("function"), row.get("status"))
                  for row in report_checks(report))


def summary(measured, full=None, reference=None, affected=None):
    last = measured.pop("last")
    result = dict(measured, fresh=sorted(last.get("fresh", [])),
                  reused=sorted(last.get("reused", [])), state=last.get("state"))
    if affected is not None:
        result["affected"] = affected
    if full is not None:
        result["full_median_ms"] = full["median_ms"]
        result["full_p95_ms"] = full["p95_ms"]
        result["agree"] = statuses(last) == statuses(full["last"])
    elif reference is not None:
        result["agree"] = statuses(last) == statuses(reference)
    return result


def cold(project, iterations, warmup):
    def once():
        return Session(project).check()

    return summary(measure(once, iterations, warmup))


def no_change(project, iterations, warmup):
    session = Session(project)
    session.check()

    def once():
        return session.check()

    result = summary(measure(once, iterations, warmup), reference=Session(project).check())
    result["cache_bytes"] = len(canonical(session.cache).encode()) if session.cache else 0
    return result


def edited(project, root, source, transformed, affected, iterations, warmup):
    original = root / "entry.n"
    session = Session(project)
    session.check()
    cache, checksum = deepcopy(session.cache), session.checksum

    def restore():
        original.write_text(source, encoding="utf8")
        session.cache, session.checksum = deepcopy(cache), checksum

    def preview():
        restore()
        original.write_text(transformed, encoding="utf8")
        return session.check()

    def full():
        original.write_text(transformed, encoding="utf8")
        try:
            return Session(project).check()
        finally:
            original.write_text(source, encoding="utf8")

    try:
        return summary(measure(preview, iterations, warmup),
                       measure(full, iterations, warmup), affected=affected)
    finally:
        original.write_text(source, encoding="utf8")


def replaced(paths, project, root, iterations, warmup):
    copy = root / "z3-copy.exe"
    shutil.copyfile(paths["z3"], copy)
    shutil.copymode(paths["z3"], copy)
    with copy.open("ab") as stream:
        stream.write(b"\0")
    replacement = Project(root, root / "entry.n", paths["ncc"], copy)
    session = Session(project)
    session.check()
    cache, checksum = deepcopy(session.cache), session.checksum
    session.project = replacement

    def preview():
        session.cache, session.checksum = deepcopy(cache), checksum
        return session.check()

    def full():
        return Session(replacement).check()

    return summary(measure(preview, iterations, warmup),
                   measure(full, iterations, warmup))


def strict_check(paths, root):
    (root / "strict.n").write_text(STRICT, encoding="utf8")
    (root / "accepted.n").write_text(STRICT, encoding="utf8")
    (root / "policy.xml").write_text(POLICY, encoding="utf8")
    result = subprocess.run([paths["ncc"], "--verify", "--format=json", "--strict",
                             "--policy", "policy.xml", "--z3", paths["z3"], "strict.n"],
                            cwd=root, capture_output=True, timeout=PROCESS_SECONDS,
                            text=True, encoding="utf8", errors="replace")
    try:
        report = json.loads(result.stdout)
    except (TypeError, ValueError):
        report = {}
    ok = (result.returncode == 0 and report.get("gate") == "passed"
          and report.get("mode") == "strict" and report_checks(report))
    return {"exit": result.returncode, "gate": report.get("gate"),
            "mode": report.get("mode"), "checks": len(report_checks(report)), "ok": bool(ok)}


def decide(metrics):
    reasons = []
    if metrics["no_change_hit_rate"] < THRESHOLDS["no_change_hit_rate"]:
        reasons.append("no-change hit rate below threshold")
    if metrics["leaf_edit_latency_reduction"] < THRESHOLDS["leaf_edit_latency_reduction"]:
        reasons.append("leaf-edit latency reduction below threshold")
    if metrics["stale_success"]:
        reasons.append("stale success observed")
    if not metrics["strict_available"]:
        reasons.append("strict verification unavailable")
    return {"preview_default": "off" if reasons else "on",
            "thresholds": dict(THRESHOLDS), "reasons": reasons}


def derive(record):
    scenarios = record["scenarios"]
    no_change = scenarios["no_change"]
    total = len(no_change["reused"]) + len(no_change["fresh"])
    leaf = scenarios["leaf_edit"]
    contract = scenarios["contract_edit"]
    tool = scenarios["tool_replace"]
    cold_ms = scenarios["cold"]["median_ms"]
    stale = not (no_change.get("agree")
                 and leaf.get("agree") and leaf.get("affected") not in leaf.get("reused", [])
                 and contract.get("agree") and contract.get("affected") not in contract.get("reused", [])
                 and tool.get("agree") and not tool.get("reused"))
    return {"no_change_hit_rate": len(no_change["reused"]) / total if total else 0.0,
            "leaf_edit_latency_reduction": (
                (leaf["full_median_ms"] - leaf["median_ms"]) / leaf["full_median_ms"])
            if leaf["full_median_ms"] else 0.0,
            "no_change_latency_reduction": (cold_ms - no_change["median_ms"]) / cold_ms
            if cold_ms else 0.0,
            "stale_success": stale}


def run(paths, iterations, warmup):
    stdlib = library(paths["ncc"])
    source = sample_source()
    record = {"schema": SCHEMA, "checkout": checkout(), "tools": identity(paths),
              "stdlib": library_inputs(stdlib), "platform": [platform.system(), platform.machine()],
              "budget": dict(BUDGET), "sample": {"functions": SAMPLE_FUNCTIONS, "source": source},
              "scenarios": {}, "peak_memory_kb": None,
              "peak_memory_note": "child peak memory is not measurable without psutil"}
    work_root = Path(__file__).resolve().parents[1] / "temp"
    work_root.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=work_root) as tmp:
        root = Path(tmp)
        (root / "entry.n").write_text(source, encoding="utf8")
        project = Project(root, root / "entry.n", paths["ncc"], paths["z3"])
        record["scenarios"]["cold"] = cold(project, iterations, warmup)
        record["scenarios"]["no_change"] = no_change(project, iterations, warmup)
        record["scenarios"]["leaf_edit"] = edited(project, root, source,
                                                  leaf_source(source), "Int32 f6(Int32 x)", iterations, warmup)
        record["scenarios"]["contract_edit"] = edited(project, root, source,
                                                      contract_source(source), "Int32 f7(Int32 x)",
                                                      iterations, warmup)
        record["scenarios"]["tool_replace"] = replaced(paths, project, root,
                                                       iterations, warmup)
        record["strict"] = strict_check(paths, root)
    record["metrics"] = derive(record)
    record["decision"] = decide(record["metrics"] | {"strict_available": record["strict"]["ok"]})
    return record


def validate(record, paths):
    paths = {name: Path(path) for name, path in paths.items()}
    errors = []
    if record.get("schema") != SCHEMA:
        errors.append("incompatible schema")
    try:
        tools = identity(paths)
        stdlib = library_inputs(library(paths["ncc"]))
        current = checkout()
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        errors.append(f"cannot revalidate inputs: {error}")
    else:
        if record.get("tools") != tools:
            errors.append("tools changed")
        if record.get("stdlib") != stdlib:
            errors.append("stdlib changed")
        if record.get("checkout") != current:
            errors.append("checkout changed")
    if record.get("platform") != [platform.system(), platform.machine()]:
        errors.append("platform changed")
    if record.get("budget") != BUDGET:
        errors.append("budget changed")
    scenarios = record.get("scenarios", {})
    if tuple(sorted(scenarios)) != tuple(sorted(SCENARIOS)):
        errors.append("scenario coverage")
    for name in SCENARIOS:
        item = scenarios.get(name)
        if not item:
            continue
        times = item.get("times_ms", [])
        if item.get("iterations", 0) < 1 or item.get("median_ms", 0) <= 0:
            errors.append(f"{name}: invalid measurement")
        if len(times) != item.get("iterations"):
            errors.append(f"{name}: iteration count")
        elif (round(statistics.median(times), 1) != item.get("median_ms")
              or round(percentile(times, 0.95), 1) != item.get("p95_ms")):
            errors.append(f"{name}: derived timing")
        if item.get("p95_ms", 0) < item.get("median_ms", 0):
            errors.append(f"{name}: p95 below median")
    no_change = scenarios.get("no_change", {})
    if not no_change.get("agree"):
        errors.append("no-change differs from full verification")
    leaf = scenarios.get("leaf_edit", {})
    if not leaf.get("agree") or leaf.get("affected") in leaf.get("reused", []):
        errors.append("leaf edit reused an affected obligation")
    if leaf.get("state") != "complete":
        errors.append("leaf edit did not complete")
    contract = scenarios.get("contract_edit", {})
    if not contract.get("agree") or contract.get("affected") in contract.get("reused", []):
        errors.append("contract edit reused an affected obligation")
    if contract.get("state") != "blocked":
        errors.append("contract edit did not block")
    tool = scenarios.get("tool_replace", {})
    if not tool.get("agree") or tool.get("reused"):
        errors.append("tool replacement reused prior results")
    if tool.get("state") != "complete":
        errors.append("tool replacement did not complete")
    strict = record.get("strict", {})
    if not strict.get("ok") or strict.get("gate") != "passed" or strict.get("mode") != "strict":
        errors.append("strict verification unavailable")
    try:
        metrics = derive(record)
    except (KeyError, TypeError, ZeroDivisionError) as error:
        errors.append(f"cannot derive metrics: {error}")
    else:
        if record.get("metrics") != metrics:
            errors.append("metrics mismatch")
        expected = decide(metrics | {"strict_available": strict.get("ok") is True})
        if record.get("decision") != expected:
            errors.append("decision mismatch")
        if metrics["stale_success"]:
            errors.append("stale success observed")
    expected_ok = not errors
    if "ok" in record and record["ok"] != expected_ok:
        errors.append("ok flag")
    if "exit" in record and record["exit"] != (0 if expected_ok else 2):
        errors.append("exit code")
    return {"errors": sorted(errors), "blocked": []}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("ncc", "nvm", "z3", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--iterations", type=int, default=ITERATIONS)
    parser.add_argument("--warmup", type=int, default=WARMUP)
    args = parser.parse_args()
    try:
        if args.iterations < 1 or args.warmup < 0:
            raise ValueError("expected positive iterations and nonnegative warmup")
        if args.output.suffix != ".json" or args.output.exists():
            raise ValueError("use a new .json output path")
        paths = {name: getattr(args, name).resolve(strict=True)
                 for name in ("ncc", "nvm", "z3")}
        record = run(paths, args.iterations, args.warmup)
        result = validate(record, paths)
        record["errors"] = result["errors"]
        record["blocked"] = result["blocked"]
        record["ok"] = not result["errors"]
        record["exit"] = 0 if record["ok"] else 2
        with args.output.open("x", encoding="utf8") as stream:
            json.dump(record, stream, ensure_ascii=False, indent=2)
        print(json.dumps({"metrics": record["metrics"], "decision": record["decision"]},
                         ensure_ascii=False))
        for message in result["errors"]:
            print(message, file=sys.stderr)
        return record["exit"]
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as error:
        print(f"Acceptance error: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
