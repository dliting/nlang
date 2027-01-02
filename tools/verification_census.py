"""Report verification outcomes across the tracked NLang corpus: solved,
defective, and the unknown family (unmodeled writings report Unknown with
the writing and its site; v0.16.34 sec5 retired Unsupported from
external conclusions — it survives only for internal invariant breaks)."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
SCHEMA = 1
SOLVER_MS = 5000
INDEX_TIMEOUT = 180
VERIFY_TIMEOUT = 180
# The policy run also compares the source against itself; those rows are
# strict-report noise for this census and never name an unsupported construct.
STRICT_PROPERTIES = {"baseline_entry", "candidate_entry", "input_domain", "return_guarantee"}
# The verifier's Scalar() accepts bool and integer kinds; this is the same
# scope as the 2026-12-25 policy census (72 free functions).
SCALAR_RETURNS = {"Bool", "Byte", "UByte", "Short", "UShort", "Int32", "UInt32", "Long", "ULong"}


def digest(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def version(path):
    run = subprocess.run([str(path), "--version"], capture_output=True, text=True,
                         encoding="utf8", timeout=60)
    return run.stdout.strip()


def corpus():
    run = subprocess.run(["git", "-C", str(ROOT), "ls-files", "--", "examples", "stdlib"],
                         capture_output=True, text=True, encoding="utf8", timeout=120)
    if run.returncode != 0:
        raise ValueError(run.stderr.strip() or "git ls-files failed")
    return [ROOT / line for line in run.stdout.splitlines() if line.endswith(".n")]


def index(ncc, source):
    run = subprocess.run([str(ncc), "--verification-index", str(source)],
                         capture_output=True, text=True, encoding="utf8",
                         errors="replace", timeout=INDEX_TIMEOUT)
    if run.returncode != 0 or not run.stdout.lstrip().startswith("{"):
        return None, {"error": "index failed", "detail": (run.stderr or run.stdout)[-400:]}
    try:
        data = json.loads(run.stdout)
    except ValueError as error:
        return None, {"error": "index json", "detail": str(error)}
    rel = source.relative_to(ROOT).as_posix()
    names = []
    for entry in data.get("functions", []):
        # Namespace functions with a body: class methods and constructors
        # report a null body and belong to the class-invariant path, not
        # this per-function census.
        if entry.get("body") in (None, "null"):
            continue
        if not str(entry.get("at", {}).get("file", "")).replace("\\", "/").endswith(rel):
            continue
        name = entry.get("name")
        if not name or name in names:
            continue
        head = name.split("(", 1)[0]
        if " " not in head or head.rsplit(" ", 1)[0] not in SCALAR_RETURNS:
            continue
        names.append(name)
    return names, None


def policy_file(root, source, names):
    node = ET.Element("verification", {"baseline": str(source.resolve()).replace("\\", "/")})
    for name in names:
        ET.SubElement(node, "target", {"name": name})
    path = root / "policy.xml"
    ET.ElementTree(node).write(path, encoding="utf-8", xml_declaration=True)
    return path


def verify(ncc, z3, source, names, work):
    policy = policy_file(work, source, names)
    run = subprocess.run([str(ncc), "--verify", "--format=json", "--policy", str(policy),
                          "--z3", str(z3), "--timeout-ms", str(SOLVER_MS), str(source)],
                         capture_output=True, text=True, encoding="utf8",
                         errors="replace", timeout=VERIFY_TIMEOUT)
    if not run.stdout.lstrip().startswith("{"):
        #v0.16.32 §2 exit codes: 0 passed, 1 defective, 2 incomplete,
        #3 tool error — anything else is a crash.
        crash = run.returncode not in (0, 1, 2, 3)
        return {"error": "crash" if crash else "verify failed",
                "crash": crash, "exit": run.returncode,
                "detail": (run.stderr or run.stdout)[-400:]}
    try:
        report = json.loads(run.stdout)
    except ValueError as error:
        return {"error": "verify json", "crash": False, "detail": str(error)}
    configuration = next((check for group in report.get("functions", [])
                          for check in group.get("checks", [])
                          if check.get("property") == "configuration"), None)
    if configuration is not None:
        return {"error": "analysis failed", "crash": False, "exit": run.returncode,
                "detail": configuration.get("message", "")}
    wanted = set(names)
    functions = []
    for group in report.get("functions", []):
        name = group.get("function")
        if name not in wanted:
            continue
        checks = group.get("checks", [])
        unsupported = []
        unknown = []
        statuses = set()
        for check in checks:
            prop = check.get("property") or ""
            if prop in STRICT_PROPERTIES or prop.startswith("example:"):
                continue
            statuses.add(check.get("status"))
            if check.get("status") not in ("Unsupported", "Unknown"):
                continue
            row = {"property": prop,
                   "category": check.get("category"),
                   "message": check.get("message"),
                   "line": (check.get("location") or {}).get("line", 0)}
            if check.get("status") == "Unsupported":
                unsupported.append(row)
            else:
                unknown.append(row)
        missing = "MissingTarget" in statuses
        no_obligations = any(check.get("property") == "scope" and
                             check.get("status") == "MissingProperty" for check in checks)
        if "Failed" in statuses:
            conclusion = "defective"
        elif "Unsupported" in statuses or "Unknown" in statuses or missing:
            conclusion = "incomplete"
        else:
            conclusion = "passed"
        first = min((item["line"] for item in unsupported if item["line"]), default=0)
        first_item = min((item for item in unsupported if item["line"]),
                         key=lambda item: item["line"], default=None)
        functions.append({"function": name, "conclusion": conclusion,
                          "report_conclusion": group.get("conclusion"),
                          "unsupported": unsupported, "first_unsupported": first,
                          "first_category": (first_item["category"] or first_item["property"])
                          if first_item else None,
                          "unknown": unknown,
                          "missing": missing, "no_obligations": no_obligations})
    return {"functions": functions, "crash": False, "exit": run.returncode}


def run(ncc, z3, files, limit=None):
    tools = {"ncc": {"version": version(ncc), "sha256": digest(ncc)},
             "z3": {"version": version(z3), "sha256": digest(z3)}}
    corpus_hashes = {str(path.relative_to(ROOT)).replace("\\", "/"): digest(path)
                     for path in files}
    results = []
    totals = {"files": 0, "functions": 0, "unsupported_checks": 0,
              "functions_with_unsupported": 0, "first_unsupported_functions": 0,
              "unknown_checks": 0, "functions_with_unknown": 0,
              "missing": 0, "no_obligations": 0, "crashes": 0, "errors": 0}
    categories = {}
    first_categories = {}
    unknown_categories = {}
    for source in files[:limit] if limit else files:
        names, problem = index(ncc, source)
        entry = {"file": str(source.relative_to(ROOT)).replace("\\", "/")}
        if problem:
            entry.update(problem, crash=False)
            results.append(entry)
            totals["files"] += 1
            totals["errors"] += 1
            continue
        if not names:
            #A file with no scalar free function has no policy to run; it is
            #not an analysis failure, matching the 2026-12-25 42-file count.
            entry.update({"functions": [], "crash": False, "exit": 0})
            results.append(entry)
            totals["files"] += 1
            continue
        with tempfile.TemporaryDirectory(dir=ROOT / "temp") as tmp:
            result = verify(ncc, z3, source, names, Path(tmp))
        entry.update(result)
        results.append(entry)
        totals["files"] += 1
        if result.get("crash"):
            totals["crashes"] += 1
        elif result.get("error"):
            totals["errors"] += 1
        for function in result.get("functions", []):
            totals["functions"] += 1
            if function.get("missing"):
                totals["missing"] += 1
            if function.get("no_obligations"):
                totals["no_obligations"] += 1
            unsupported = function["unsupported"]
            totals["unsupported_checks"] += len(unsupported)
            if unsupported:
                totals["functions_with_unsupported"] += 1
                if function["first_unsupported"]:
                    totals["first_unsupported_functions"] += 1
                if function.get("first_category"):
                    key = function["first_category"]
                    first_categories[key] = first_categories.get(key, 0) + 1
            for item in unsupported:
                key = item["category"] or item["property"] or "unknown"
                categories[key] = categories.get(key, 0) + 1
            unknown = function["unknown"]
            totals["unknown_checks"] += len(unknown)
            if unknown:
                totals["functions_with_unknown"] += 1
            for item in unknown:
                key = item["category"] or item["property"] or "unknown"
                unknown_categories[key] = unknown_categories.get(key, 0) + 1
    totals["categories"] = categories
    totals["first_categories"] = first_categories
    totals["unknown_categories"] = unknown_categories
    if totals["functions"]:
        totals["unsupported_ratio"] = round(
            totals["functions_with_unsupported"] / totals["functions"], 4)
        totals["first_unsupported_ratio"] = round(
            totals["first_unsupported_functions"] / totals["functions"], 4)
    else:
        totals["unsupported_ratio"] = None
        totals["first_unsupported_ratio"] = None
    return {"schema": SCHEMA, "tools": tools, "corpus": corpus_hashes,
            "files": results, "totals": totals}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ncc", type=Path, required=True)
    parser.add_argument("--z3", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--limit", type=int)
    args = parser.parse_args()
    try:
        if args.output.suffix != ".json" or args.output.exists():
            raise ValueError("use a new .json output path")
        ncc, z3 = args.ncc.resolve(strict=True), args.z3.resolve(strict=True)
        files = corpus()
        report = run(ncc, z3, files, args.limit)
        with args.output.open("x", encoding="utf8") as stream:
            json.dump(report, stream, ensure_ascii=False, indent=2)
        print(json.dumps(report["totals"], ensure_ascii=False))
        return 0
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        print(f"census error: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
