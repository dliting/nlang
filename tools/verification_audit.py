"""Run fixed NLang reliability probes and compare observations across builds."""
from verification_report import report_checks
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
from time import perf_counter

from verification_samples import ROOT, samples

SCHEMA = 3
SOLVER_MS = 5000
PROCESS_SECONDS = 90
GRAPH_KEYS = ("declarations", "calls", "implementations", "effects")


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def run(argv, cwd):
    return subprocess.run(argv, cwd=cwd, input="", capture_output=True, timeout=PROCESS_SECONDS,
                          text=True, encoding="utf8", errors="replace")


def identity(paths):
    tools = {}
    for name, path in paths.items():
        version = run([path, "--version"], ROOT)
        version.check_returncode()
        tools[name] = {"version": version.stdout.strip(), "sha256": digest(path)}
    for name in ("ncc", "nvm"):
        line = tools[name]["version"]
        if not line.startswith(name + " (NLang) "):
            raise ValueError("unexpected version for " + name)
    if tools["ncc"]["version"].split()[-1] != tools["nvm"]["version"].split()[-1]:
        raise ValueError("ncc and nvm versions differ")
    return tools


def library(ncc):
    for parent in list(ncc.parents)[:8]:
        directory = parent / "stdlib"
        if directory.is_dir():
            return directory
    raise ValueError("compiler standard library not found")


def library_inputs(directory):
    # Include packaged providers as well as source units and loose overrides.
    return {p.name: digest(p) for p in sorted(directory.iterdir())
            if p.suffix.lower() in (".n", ".npkg", ".ncu")}


def portable(value, work, stdlib):
    if isinstance(value, list):
        return [portable(item, work, stdlib) for item in value]
    if not isinstance(value, dict):
        return value
    out = {}
    for key, item in value.items():
        if key == "file" and item:
            path = Path(item)
            if path.is_relative_to(work):
                item = path.relative_to(work).as_posix()
            elif path.is_relative_to(stdlib):
                item = "stdlib/" + path.relative_to(stdlib).as_posix()
        out[key] = portable(item, work, stdlib)
    return out


def validate_case(item):
    report, expected = item["report"], item["expected"]
    observed = sorted([[check[k] for k in ("target", "function", "property", "status")]
                       for check in report_checks(report)])
    if not observed or observed != expected["checks"]:
        raise ValueError(f"unexpected verification obligations: {observed}")
    #v0.16.32 sec2: gate and exit are independent axes, pinned as
    #reviewed facts per sample (a blocked gate can carry exit 2 when no
    #row failed and the remainder is merely 未能检查完).
    if (report["gate"] != expected["gate"] or item["exit"] != expected["verify_exit"]
            or report["mode"] != expected["mode"]):
        raise ValueError("gate, exit code or mode changed")
    if not all(isinstance(report["summary"][k], list) for k in GRAPH_KEYS):
        raise ValueError("invalid summary")
    events = report["assumptions"]
    if not isinstance(events, list) or report["assumptionCount"] != len(events):
        raise ValueError("incomplete assumptions")
    event = expected["event"]
    if [[e["symbol"], e["invalidated"]] for e in events] != ([event] if event else []):
        raise ValueError("boundary assumptions changed")
    if event:
        e = events[0]
        if (e["backend"] != "NVM" or not e["maySuspend"] or e["assumesLockStability"] or
                e["runtimeChecks"] != "preserved" or e["caller"] != "Sample.Int32 read()" or
                e["file"] != "entry.n" or e["line"] != 9 or e["model"] != "nvm-scheduler-v2"):
            raise ValueError("wrong scheduler model or site")
    runtime = item["runtime"]
    if expected["exit"] is None:
        if runtime is not None:
            raise ValueError("unexpected runtime observation")
    elif runtime != {"exit": expected["exit"], "stdout": "", "stderr": ""}:
        raise ValueError(f"unexpected runtime observation: {runtime}")


def observe(case, paths, stdlib, work):
    start = perf_counter()
    for filename, source in case["files"].items():
        (work / filename).write_text(source, encoding="utf8", newline="\n")
    flags = ["--verify", "--format=json", "--timeout-ms", str(SOLVER_MS)]
    if "lib.n" in case["files"]:
        flags += ["--dependency", "lib.n"]
    mode = case["expected"]["mode"]
    if mode == "conditional":
        flags.append("--assume-nvm-boundaries")
    elif mode == "strict":
        flags += ["--strict", "--policy", "policy.xml"]
    verify = run([paths["ncc"], *flags, "--z3", paths["z3"], "entry.n"], work)
    report = portable(json.loads(verify.stdout), work, stdlib)
    commands = [["ncc", *flags, "--z3", "z3", "entry.n"]]
    runtime = None
    if case["expected"]["exit"] is not None:
        build = ["build", "entry.n", "-o", "entry.ncu"]
        run([paths["ncc"], *build], work).check_returncode()
        vm = run([paths["nvm"], "entry.ncu"], work)
        commands.extend([["ncc", *build], ["nvm", "entry.ncu"]])
        runtime = {"exit": vm.returncode, "stdout": vm.stdout, "stderr": vm.stderr}
    return dict(case, commands=commands, exit=verify.returncode, report=report, runtime=runtime,
                elapsed_ms=round(1000 * (perf_counter() - start), 1))


def graph_entries(graph):
    # Declaration order has no meaning. Retain duplicate edges and all metadata.
    return {key: Counter(json.dumps(item, sort_keys=True) for item in graph[key])
            for key in GRAPH_KEYS}


def compare(before, after, allow_build_change):
    differences = []
    for key in ("schema", "platform", "stdlib", "budget"):
        if before[key] != after[key]:
            differences.append(key)
    if before["ok"] is not True or after["ok"] is not True:
        differences.append("failed audit")
    for tool in ("ncc", "nvm", "z3"):
        if (tool == "z3" or not allow_build_change) and before["tools"][tool] != after["tools"][tool]:
            differences.append(tool)
    old, new = before["cases"], after["cases"]
    for name in sorted(set(old) | set(new)):
        if name not in old or name not in new:
            differences.append(name + ": coverage")
            continue
        left, right = old[name], new[name]
        for key in ("origin", "files", "commands", "expected", "exit", "runtime"):
            if left[key] != right[key]:
                differences.append(name + ": " + key)
        if graph_entries(left["report"]["summary"]) != graph_entries(right["report"]["summary"]):
            differences.append(name + ": dependency graph")
        for key in ("mode", "gate", "assumptionCount", "assumptions"):
            if left["report"][key] != right["report"][key]:
                differences.append(name + ": " + key)
        # Different satisfying assignments and elapsed times are permitted.
        def obligations(item):
            return Counter(json.dumps({k: c[k] for k in ("target", "function", "property",
                                                          "status", "location", "related_lines")},
                                      sort_keys=True) for c in report_checks(item["report"]))
        if obligations(left) != obligations(right):
            differences.append(name + ": obligations or sites")
    return differences

def checkout():
    commit = run(["git", "rev-parse", "HEAD"], ROOT)
    commit.check_returncode()
    changes = run(["git", "status", "--porcelain", "--", "src", "include", "VERSION",
                   "stdlib", "CMakeLists.txt"], ROOT)
    changes.check_returncode()
    return {"commit": commit.stdout.strip(), "modified": changes.stdout.splitlines()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("ncc", "nvm", "z3", "output"):
        parser.add_argument("--" + key, type=Path, required=True)
    parser.add_argument("--against", type=Path)
    parser.add_argument("--allow-build-change", action="store_true")
    args = parser.parse_args()
    if args.allow_build_change and not args.against:
        parser.error("--allow-build-change requires --against")
    if args.output.suffix != ".json" or args.output.exists():
        parser.error("use a new .json output path")
    previous = json.loads(args.against.read_text(encoding="utf8")) if args.against else None
    if args.against and (not isinstance(previous, dict) or previous.get("schema") != SCHEMA):
        raise ValueError("incompatible audit schema")
    if previous is not None and previous.get("ok") is not True:
        raise ValueError("baseline must be a successful audit")
    paths = {name: getattr(args, name).resolve(strict=True) for name in ("ncc", "nvm", "z3")}
    stdlib = library(paths["ncc"])
    tools = identity(paths)
    units = library_inputs(stdlib)
    revision = checkout()
    audit = {"schema": SCHEMA, "checkout": revision, "tools": tools, "stdlib": units,
             "platform": [platform.system(), platform.machine()],
             "budget": {"solver_ms": SOLVER_MS, "process_seconds": PROCESS_SECONDS},
             "cases": {}, "ok": True, "errors": []}
    workdir = ROOT / "temp"
    workdir.mkdir(exist_ok=True)
    for name, case in samples().items():
        with tempfile.TemporaryDirectory(dir=workdir) as tmp:
            item = observe(case, paths, stdlib, Path(tmp))
        audit["cases"][name] = item
        try:
            validate_case(item)
        except ValueError as exc:
            audit["errors"].append(f"{name}: {exc}")
    if tools != identity(paths) or units != library_inputs(stdlib) or revision != checkout():
        raise ValueError("tools, libraries or checkout changed during audit")
    audit["ok"] = bool(audit["cases"]) and not audit["errors"]
    if previous is not None:
        differences = compare(previous, audit, args.allow_build_change)
        audit["comparison"] = {"checkout": previous["checkout"],
                               "allow_build_change": args.allow_build_change,
                               "changed_tools": [t for t in paths if tools[t] != previous["tools"][t]],
                               "differences": differences}
        audit["ok"] = audit["ok"] and not differences
        print("Comparison:", audit["comparison"])
    with args.output.open("x", encoding="utf8") as stream:
        json.dump(audit, stream, indent=2, ensure_ascii=False)
    counts = Counter(c["status"] for case in audit["cases"].values() for c in report_checks(case["report"]))
    print(len(audit["cases"]), "cases", dict(counts))
    for error in audit["errors"]:
        print(error, file=sys.stderr)
    return 0 if audit["ok"] else 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as error:
        sys.exit(f"Audit error: {error}")
