"""Run a fixed engineering pilot over repository samples and report every goal."""
from verification_report import report_checks
import argparse
from collections import Counter
import difflib
import hashlib
import json
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
from time import perf_counter

from verification_audit import (PROCESS_SECONDS, SOLVER_MS, checkout, identity,
                                library, library_inputs, portable)

SCHEMA = 1
BUDGET = {"solver_ms": SOLVER_MS, "process_seconds": PROCESS_SECONDS}
UNREACHABLE = "Unreachable"
MS_PER_SECOND = 1000

CLASS_BOUNDED = """
@requires(0 <= x && x <= 100 && 0 <= y && y <= 100)
@ensures(result == x + y)
int boundedSum(int x, int y) { return x + y; }
"""
CLASS_BOUNDED_BAD = CLASS_BOUNDED.replace("@ensures(result == x + y)",
                                          "@ensures(result == x + y + 1)")

ARRAY_FIRST = """
@ensures(result == 0 || result == 1)
int firstRead(int[] a) {
    if (a != null && a.length() > 0 && a[0] == a[0]) { return 1; }
    return 0;
}
"""
ARRAY_FIRST_BAD = ARRAY_FIRST.replace("result == 0 || result == 1", "result == 0")

IO_READ_INT = "import io;\n@ensures(result >= 0)\nint readProbe() { return io.readInt(); }\n"
IO_READ_INT_BAD = IO_READ_INT.replace("result >= 0", "result == 1")
IO_HAS_INPUT = "import io;\n@ensures(result == 0)\nint hasProbe() { bool ready = io.hasInput(); return 0; }\n"
IO_HAS_INPUT_BAD = IO_HAS_INPUT.replace("result == 0", "result == 1")

HELLO_MAIN = "@requires(true)\n@ensures(result == 0)\n"
HELLO_UTILS = ("@requires(0 <= a && a <= 1000 && 0 <= b && b <= 1000)\n"
               "@ensures(result == a + b)\n")
HELLO_UTILS_BAD = HELLO_UTILS.replace("result == a + b", "result == a + b + 1")
HELLO_CHECK = "\n@ensures(result == 42)\nint check() { return addBoth(40, 2); }\n"

LIB_SQUARE = "@requires(x == 6)\n@ensures(result == 36)\n"
LIB_SQUARE_BAD = LIB_SQUARE.replace("result == 36", "result == 35")
LIB_CHECK = "\n@ensures(result == 36)\nint check() { return square(6); }\n"
LIB_MAIN = "@requires(true)\n@ensures(result == 0)\n"


def hello_utils(text):
    return HELLO_UTILS + text.strip() + "\n" + HELLO_CHECK


def hello_utils_bad(text):
    return HELLO_UTILS_BAD + text.strip() + "\n" + HELLO_CHECK


def lib_square(text):
    return LIB_SQUARE + text.strip() + "\n" + LIB_CHECK


def lib_square_bad(text):
    return LIB_SQUARE_BAD + text.strip() + "\n" + LIB_CHECK


PROJECTS = {
    "class_basic": {
        "origin": {"entry.n": "examples/class_basic.n"},
        "runs": [
            {"id": "runtime", "kind": "runtime", "entry": "entry.n", "sources": ["entry.n"],
             "expected_exit": 3,
             "goals": [{"id": "entry_exit", "kind": "runtime", "target": "entry.n",
                        "property": "exit", "expected": "Observed"}]},
            {"id": "proof", "kind": "verify", "entry": "entry.n", "sources": ["entry.n"],
             "modify": {"entry.n": lambda text: text + CLASS_BOUNDED},
             "goals": [{"id": "bounded_sum", "kind": "proof", "target": "Int32 boundedSum(Int32 x, Int32 y)",
                        "property": "normal_return", "expected": "Verified"}]},
            {"id": "control", "kind": "verify", "entry": "entry.n", "sources": ["entry.n"],
             "control": True, "modify": {"entry.n": lambda text: text + CLASS_BOUNDED_BAD},
             "goals": [{"id": "bounded_sum_bad", "kind": "proof", "target": "Int32 boundedSum(Int32 x, Int32 y)",
                        "property": "normal_return", "expected": "Failed"}]},
        ],
    },
    "array_initlist": {
        "origin": {"entry.n": "examples/array_initlist.n"},
        "runs": [
            {"id": "runtime", "kind": "runtime", "entry": "entry.n", "sources": ["entry.n"],
             "expected_exit": 8,
             "goals": [{"id": "entry_exit", "kind": "runtime", "target": "entry.n",
                        "property": "exit", "expected": "Observed"}]},
            {"id": "proof", "kind": "verify", "entry": "entry.n", "sources": ["entry.n"],
             "modify": {"entry.n": lambda text: text + ARRAY_FIRST},
             "goals": [{"id": "first_read", "kind": "proof", "target": "Int32 firstRead(Int32[] a)",
                        "property": "normal_return", "expected": "Verified"}]},
            {"id": "control", "kind": "verify", "entry": "entry.n", "sources": ["entry.n"],
             "control": True, "modify": {"entry.n": lambda text: text + ARRAY_FIRST_BAD},
             "goals": [{"id": "first_read_bad", "kind": "proof", "target": "Int32 firstRead(Int32[] a)",
                        "property": "normal_return", "expected": "Failed"}]},
        ],
    },
    "stdlib_io": {
        "origin": {"io.n": "stdlib/io.n"},
        "runs": [
            {"id": "read_int", "kind": "verify", "entry": "entry.n", "sources": [],
             "add": {"entry.n": IO_READ_INT},
             "goals": [{"id": "read_int", "kind": "proof", "target": "Int32 readProbe()",
                        "property": "expression", "expected": "Unsupported"}]},
            {"id": "has_input", "kind": "verify", "entry": "entry.n", "sources": [],
             "add": {"entry.n": IO_HAS_INPUT},
             "goals": [{"id": "has_input", "kind": "proof", "target": "Int32 hasProbe()",
                        "property": "expression", "expected": "Unsupported"}]},
            {"id": "read_int_control", "kind": "verify", "entry": "entry.n", "sources": [],
             "control": True, "add": {"entry.n": IO_READ_INT_BAD},
             "goals": [{"id": "read_int_bad", "kind": "proof", "target": "Int32 readProbe()",
                        "property": "expression", "expected": "Unsupported"}]},
            {"id": "has_input_control", "kind": "verify", "entry": "entry.n", "sources": [],
             "control": True, "add": {"entry.n": IO_HAS_INPUT_BAD},
             "goals": [{"id": "has_input_bad", "kind": "proof", "target": "Int32 hasProbe()",
                        "property": "expression", "expected": "Unsupported"}]},
        ],
    },
    "hello_project": {
        "origin": {"main.n": "examples/hello_project/main.n",
                   "utils.n": "examples/hello_project/utils.n"},
        "runs": [
            {"id": "proof", "kind": "verify", "entry": "main.n", "deps": ["utils.n"],
             "sources": ["main.n", "utils.n"],
             "modify": {"main.n": lambda text: HELLO_MAIN + text, "utils.n": hello_utils},
             "goals": [
                 {"id": "entry_return", "kind": "proof", "target": "Int32 main()",
                  "property": "normal_return", "expected": "Verified"},
                 {"id": "fixed_call", "kind": "proof", "target": "Int32 check()",
                  "property": "normal_return", "expected": "Verified"}]},
            {"id": "control", "kind": "verify", "entry": "main.n", "deps": ["utils.n"],
             "sources": ["main.n", "utils.n"], "control": True,
             "modify": {"main.n": lambda text: HELLO_MAIN + text, "utils.n": hello_utils_bad},
             "goals": [
                 {"id": "entry_return_bad", "kind": "proof", "target": "Int32 main()",
                  "property": "normal_return", "expected": "Failed"},
                 {"id": "fixed_call_bad", "kind": "proof", "target": "Int32 check()",
                  "property": "normal_return", "expected": "Failed"}]},
        ],
    },
    "libdemo": {
        "origin": {"main.n": "examples/libdemo/main.n", "mylib.n": "examples/libdemo/mylib.n"},
        "runs": [
            {"id": "proof_call", "kind": "verify", "entry": "mylib.n", "sources": ["mylib.n"],
             "modify": {"mylib.n": lib_square},
             "goals": [{"id": "fixed_call", "kind": "proof", "target": "Int32 check()",
                        "property": "normal_return", "expected": "Verified"}]},
            {"id": "proof_entry", "kind": "verify", "entry": "main.n", "deps": ["mylib.n"],
             "sources": ["main.n", "mylib.n"],
             "modify": {"main.n": lambda text: LIB_MAIN + text},
             "goals": [{"id": "entry_return", "kind": "proof", "target": "Int32 main()",
                        "property": "normal_return", "expected": "Unsupported"}]},
            {"id": "control", "kind": "verify", "entry": "mylib.n", "sources": ["mylib.n"],
             "control": True, "modify": {"mylib.n": lib_square_bad},
             "goals": [{"id": "fixed_call_bad", "kind": "proof", "target": "Int32 check()",
                        "property": "normal_return", "expected": "Failed"}]},
        ],
    },
}


def digest_text(text):
    return hashlib.sha256(text.encode("utf8")).hexdigest()


def digest_file(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def origin_paths(spec):
    root = Path(__file__).resolve().parents[1]
    return {dest: root / path for dest, path in spec["origin"].items()}


def read_origin(spec):
    return {dest: path.read_text(encoding="utf8") for dest, path in origin_paths(spec).items()}


def origin_hashes(spec):
    return {dest: digest_file(path) for dest, path in origin_paths(spec).items()}


def stdlib_source(stdlib):
    repo = digest_file(origin_paths(PROJECTS["stdlib_io"])["io.n"])
    built = stdlib / "io.n"
    build = digest_file(built) if built.is_file() else None
    return {"repo": repo, "build": build, "matches": repo == build}


def run_files(run, originals):
    files = {name: originals[name] for name in run.get("sources", [])}
    for name, transform in run.get("modify", {}).items():
        files[name] = transform(files[name])
    files.update(run.get("add", {}))
    return files


def diff_text(before, after, name):
    return "".join(difflib.unified_diff(before.splitlines(True), after.splitlines(True),
                                        fromfile="a/" + name, tofile="b/" + name))


def execute(argv, work):
    return subprocess.run(argv, cwd=work, capture_output=True, timeout=PROCESS_SECONDS,
                          text=True, encoding="utf8", errors="replace")


def aggregate(report, target, prop):
    rows = [row for row in report_checks(report)
            if row.get("target") == target and row.get("property") == prop]
    if not rows:
        return "Missing", "no matching obligation"
    statuses = [row.get("status") for row in rows]
    reason = next((row.get("message", "") for row in rows if row.get("message")), "")
    if "Failed" in statuses:
        return "Failed", reason
    if "Unsupported" in statuses:
        return "Unsupported", reason
    if "Verified" in statuses:
        return "Verified", reason
    if all(status == UNREACHABLE for status in statuses):
        return "Verified", "unreachable"
    return statuses[0], reason


def goal(spec, actual, reason, elapsed_ms):
    return {"id": spec["id"], "kind": spec["kind"], "target": spec["target"],
            "property": spec["property"], "expected": spec["expected"],
            "actual": actual, "status": actual, "reason": reason,
            "elapsed_ms": elapsed_ms}


def elapsed_ms(start):
    return round(MS_PER_SECOND * (perf_counter() - start), 1)


def observe_run(run, files, paths, stdlib, work):
    start = perf_counter()
    for name, text in files.items():
        (work / name).write_text(text, encoding="utf8", newline="\n")
    record = {"id": run["id"], "kind": run["kind"], "entry": run["entry"],
              "commands": [], "goals": [], "error": None,
              "files": {name: digest_text(text) for name, text in files.items()}}
    try:
        if run["kind"] == "runtime":
            build = ["build", run["entry"], "-o", "out.ncu"]
            record["commands"].append(["ncc", *build])
            built = execute([paths["ncc"], *build], work)
            record["exit"] = built.returncode
            if built.returncode != 0:
                record["error"] = "build failed"
                record["goals"] = [goal(spec, "Undecided", "build failed", elapsed_ms(start))
                                   for spec in run["goals"]]
                record["elapsed_ms"] = elapsed_ms(start)
                return record
            record["commands"].append(["nvm", "out.ncu"])
            ran = execute([paths["nvm"], "out.ncu"], work)
            record["exit"] = ran.returncode
            record["stdout"] = ran.stdout
            record["stderr"] = ran.stderr
            expected = run["expected_exit"]
            status = "Observed" if ran.returncode == expected else "Mismatch"
            reason = "" if status == "Observed" else f"exit {ran.returncode} != {expected}"
            record["goals"] = [goal(spec, status, reason, elapsed_ms(start))
                               for spec in run["goals"]]
            record["elapsed_ms"] = elapsed_ms(start)
            return record

        flags = ["--verify", "--format=json", "--timeout-ms", str(SOLVER_MS)]
        for dependency in run.get("deps", []):
            flags.extend(["--dependency", dependency])
        record["commands"].append(["ncc", *flags, "--z3", "z3", run["entry"]])
        verified = execute([paths["ncc"], *flags, "--z3", paths["z3"], run["entry"]], work)
        record["exit"] = verified.returncode
        try:
            report = json.loads(verified.stdout)
        except (TypeError, ValueError):
            report = None
        if not isinstance(report, dict):
            record["error"] = "no JSON report"
            record["goals"] = [goal(spec, "Undecided", "no JSON report", elapsed_ms(start))
                               for spec in run["goals"]]
            record["elapsed_ms"] = elapsed_ms(start)
            return record
        report = portable(report, work, stdlib)
        record.update(mode=report.get("mode"), gate=report.get("gate"),
                      assumptionCount=report.get("assumptionCount"))
        undecided = (report.get("mode") != "standard" or report.get("assumptionCount")
                     or report.get("assumptions"))
        if undecided:
            record["error"] = "boundary assumptions not allowed"
            record["goals"] = [goal(spec, "Undecided", "boundary assumptions not allowed",
                                    elapsed_ms(start)) for spec in run["goals"]]
            record["elapsed_ms"] = elapsed_ms(start)
            return record
        configuration = next((row for row in report_checks(report)
                              if row.get("property") == "configuration"), None)
        if configuration is not None:
            record["analysis_error"] = configuration.get("message", "analysis failed")
        for spec in run["goals"]:
            if configuration is not None:
                actual, reason = "Unsupported", record["analysis_error"]
            else:
                actual, reason = aggregate(report, spec["target"], spec["property"])
            record["goals"].append(goal(spec, actual, reason, elapsed_ms(start)))
        record["elapsed_ms"] = elapsed_ms(start)
        return record
    except subprocess.TimeoutExpired:
        record["goals"] = [goal(spec, "Undecided", "process timeout", elapsed_ms(start))
                           for spec in run["goals"]]
        record["elapsed_ms"] = elapsed_ms(start)
        return record
    except OSError as error:
        record["error"] = str(error)
        record["goals"] = [goal(spec, "Undecided", str(error), elapsed_ms(start))
                           for spec in run["goals"]]
        record["elapsed_ms"] = elapsed_ms(start)
        return record


def run(paths):
    root = Path(__file__).resolve().parents[1]
    stdlib = library(paths["ncc"])
    record = {"schema": SCHEMA, "checkout": checkout(), "tools": identity(paths),
              "stdlib": library_inputs(stdlib), "stdlib_source": stdlib_source(stdlib),
              "platform": [platform.system(), platform.machine()],
              "budget": dict(BUDGET), "projects": {}}
    work_root = root / "temp"
    work_root.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=work_root) as tmp:
        for name, spec in PROJECTS.items():
            originals = read_origin(spec)
            project = {"origin": origin_hashes(spec),
                       "diffs": {}, "goals": [], "control": {"goals": []}, "runs": []}
            for index, run_spec in enumerate(spec["runs"]):
                files = run_files(run_spec, originals)
                for dest, text in files.items():
                    before = originals.get(dest, "")
                    if text != before:
                        key = dest if dest not in project["diffs"] else run_spec["id"] + ":" + dest
                        project["diffs"][key] = diff_text(before, text, dest)
                work = Path(tmp) / f"{name}-{index}-{run_spec['id']}"
                work.mkdir()
                observed = observe_run(run_spec, files, paths, stdlib, work)
                observed["diffs"] = {dest: diff_text(originals.get(dest, ""), text, dest)
                                     for dest, text in files.items()
                                     if text != originals.get(dest, "")}
                project["runs"].append(observed)
                target = project["control"] if run_spec.get("control") else project
                target["goals"].extend(observed["goals"])
            record["projects"][name] = project
    record["totals"] = totals(record)
    return record


def totals(record):
    counts = Counter()
    control_goals = 0
    control_mismatches = 0
    for project in record["projects"].values():
        for item in project["goals"]:
            counts[item["status"]] += 1
        for item in project["control"]["goals"]:
            control_goals += 1
            if item["actual"] != item["expected"]:
                control_mismatches += 1
    return {"projects": len(record["projects"]), "goals": sum(counts.values()),
            "verified": counts["Verified"], "observed": counts["Observed"],
            "failed": counts["Failed"], "unsupported": counts["Unsupported"],
            "undecided": counts["Undecided"], "control_goals": control_goals,
            "control_mismatches": control_mismatches}


def validate(record, paths, root=None):
    root = Path(root or Path(__file__).resolve().parents[1])
    paths = {name: Path(path) for name, path in paths.items()}
    errors = []
    blocked = []
    if record.get("schema") != SCHEMA:
        errors.append("incompatible schema")
    try:
        tools = identity(paths)
        stdlib_inputs = library_inputs(library(paths["ncc"]))
        current_checkout = checkout()
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        errors.append(f"cannot revalidate inputs: {error}")
    else:
        if record.get("tools") != tools:
            errors.append("tools changed")
        if record.get("stdlib") != stdlib_inputs:
            errors.append("stdlib changed")
        if record.get("stdlib_source") != stdlib_source(library(paths["ncc"])):
            errors.append("stdlib source changed")
        if record.get("checkout") != current_checkout:
            errors.append("checkout changed")
    if record.get("platform") != [platform.system(), platform.machine()]:
        errors.append("platform changed")
    if record.get("budget") != BUDGET:
        errors.append("budget changed")

    projects = record.get("projects", {})
    if tuple(sorted(projects)) != tuple(sorted(PROJECTS)):
        errors.append("project coverage")
    counts = Counter()
    control_goals = 0
    control_mismatches = 0
    for name, spec in PROJECTS.items():
        project = projects.get(name)
        if not project:
            continue
        try:
            hashes = origin_hashes(spec)
        except OSError as error:
            errors.append(f"{name}: inputs unavailable: {error}")
        else:
            if project.get("origin") != hashes:
                errors.append(f"{name}: inputs changed")
        for observed in project.get("runs", []):
            run_id = observed.get("id")
            if observed.get("error"):
                errors.append(f"{name}/{run_id}: {observed['error']}")
            if observed.get("kind") == "verify" and (
                    observed.get("mode") != "standard" or observed.get("assumptionCount")):
                errors.append(f"{name}/{run_id}: non-standard mode or boundary assumptions")
            if observed.get("analysis_error") and any(
                    item.get("expected") == "Verified" for item in observed.get("goals", [])):
                errors.append(f"{name}/{run_id}: analysis failed for a supported goal")
        expected_goals = [item for run_spec in spec["runs"] if not run_spec.get("control")
                          for item in run_spec["goals"]]
        expected_controls = [item for run_spec in spec["runs"] if run_spec.get("control")
                             for item in run_spec["goals"]]
        goals = project.get("goals", [])
        goal_keys = ("id", "kind", "target", "property")
        if [tuple(item[key] for key in goal_keys) for item in goals] != [
                tuple(item[key] for key in goal_keys) for item in expected_goals]:
            errors.append(f"{name}: missing or reordered goals")
        else:
            for expected, actual in zip(expected_goals, goals):
                status = actual.get("actual")
                counts[status] += 1
                if status == "Missing":
                    errors.append(f"{name}/{actual['id']}: missing target")
                elif status == "Undecided":
                    blocked.append(f"{name}/{actual['id']}: undecided")
                elif expected["expected"] == "Verified" and status != "Verified":
                    blocked.append(f"{name}/{actual['id']}: {status}")
                elif expected["expected"] != status:
                    errors.append(f"{name}/{actual['id']}: {status} != {expected['expected']}")
        controls = project.get("control", {}).get("goals", [])
        if [tuple(item[key] for key in goal_keys) for item in controls] != [
                tuple(item[key] for key in goal_keys) for item in expected_controls]:
            errors.append(f"{name}: missing or reordered controls")
        else:
            for expected, actual in zip(expected_controls, controls):
                control_goals += 1
                status = actual.get("actual")
                if status == "Missing":
                    errors.append(f"{name}/{actual['id']}: missing control target")
                elif status == "Undecided":
                    blocked.append(f"{name}/{actual['id']}: undecided control")
                elif status != expected["expected"]:
                    control_mismatches += 1
                    errors.append(f"{name}/{actual['id']}: control {status}")

    declared = record.get("totals", {})
    expected_totals = {"projects": len(PROJECTS), "goals": sum(counts.values()),
                       "verified": counts["Verified"], "observed": counts["Observed"],
                       "failed": counts["Failed"], "unsupported": counts["Unsupported"],
                       "undecided": counts["Undecided"], "control_goals": control_goals,
                       "control_mismatches": control_mismatches}
    if declared != expected_totals:
        errors.append("totals mismatch")
    expected_ok = not errors and not blocked
    if "ok" in record and record["ok"] != expected_ok:
        errors.append("ok flag")
    expected_exit = 2 if errors else (1 if blocked else 0)
    if "exit" in record and record["exit"] != expected_exit:
        errors.append("exit code")
    return {"errors": sorted(errors), "blocked": sorted(blocked)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("ncc", "nvm", "z3", "output"):
        parser.add_argument("--" + key, type=Path, required=True)
    args = parser.parse_args()
    try:
        if args.output.suffix != ".json" or args.output.exists():
            raise ValueError("use a new .json output path")
        paths = {name: getattr(args, name).resolve(strict=True)
                 for name in ("ncc", "nvm", "z3")}
        record = run(paths)
        result = validate(record, paths)
        record["errors"] = result["errors"]
        record["blocked"] = result["blocked"]
        record["ok"] = not result["errors"] and not result["blocked"]
        record["exit"] = 2 if result["errors"] else (1 if result["blocked"] else 0)
        with args.output.open("x", encoding="utf8") as stream:
            json.dump(record, stream, ensure_ascii=False, indent=2)
        print(json.dumps(record["totals"], ensure_ascii=False))
        for message in result["errors"]:
            print(message, file=sys.stderr)
        for message in result["blocked"]:
            print(message, file=sys.stderr)
        return record["exit"]
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as error:
        print(f"Pilot error: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
