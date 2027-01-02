"""Stdlib self-review: the corpus face with self-baselines (v0.16.33 sec5).

The stdlib contracts are the first real contracts and have never been
weakened, so --review over every tracked examples/stdlib .n file with a
policy that targets all of its body-bearing functions against itself
must produce an empty review report. A coverage gap (scope
MissingProperty on an empty plan) blocks the gate on its own but is not
a specification change. Files whose single-file compile fails for
corpus-shape reasons (multi-module projects fed alone) are counted, not
hidden: more than the known set reds this face.
"""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
#Corpus-shaped single-file compile failures, known since the v0.16.32
#timing face: stdlib/http, stdlib/regex, stdlib/web members and the
#multi-file examples fed one file at a time.
KNOWN_ERRORS = 14
INDEX_TIMEOUT = 180
VERIFY_TIMEOUT = 180


def body_functions(ncc, source, rel):
    run = subprocess.run([ncc, "--verification-index", str(source)],
                         capture_output=True, text=True, encoding="utf8",
                         errors="replace", timeout=INDEX_TIMEOUT)
    if run.returncode != 0 or not run.stdout.lstrip().startswith("{"):
        return None
    data = json.loads(run.stdout)
    names = []
    for entry in data.get("functions", []):
        if entry.get("body") in (None, "null"):
            continue
        if not str(entry.get("at", {}).get("file", "")).replace("\\", "/").endswith(rel):
            continue
        name = entry.get("name")
        if name and name not in names:
            names.append(name)
    return names


def self_review(ncc, z3, source, names, work):
    policy = work / "policy.xml"
    policy.write_text('<?xml version="1.0" encoding="UTF-8"?>\n<verification baseline="%s">%s</verification>'
                      % (source.resolve().as_posix(),
                         "".join('<target name="%s"/>' % n for n in names)), encoding="utf8")
    run = subprocess.run([ncc, "--verify", "--format=json", "--policy", str(policy),
                          "--review", "--z3", z3, "--timeout-ms", "5000", str(source)],
                         cwd=work, capture_output=True, text=True, encoding="utf8",
                         errors="replace", timeout=VERIFY_TIMEOUT)
    if not run.stdout.lstrip().startswith("{"):
        return {"error": "crash" if run.returncode not in (0, 1, 2, 3) else "no report",
                "exit": run.returncode}
    report = json.loads(run.stdout)
    configuration = [c for group in report.get("functions", []) for c in group.get("checks", [])
                     if c.get("property") == "configuration"]
    if configuration:
        return {"error": "corpus shape", "message": configuration[0].get("message", "")[:120]}
    return {"review": report["review"],
            "gaps": sum(1 for c in report_checks(report)
                        if c["property"] == "scope" and c["status"] == "MissingProperty"),
            "exit": run.returncode}


def main():
    ncc, z3 = (Path(arg).resolve() for arg in sys.argv[1:3])
    run = subprocess.run(["git", "-C", str(ROOT), "ls-files", "--", "examples", "stdlib"],
                         capture_output=True, text=True, encoding="utf8", timeout=120)
    files = [ROOT / line for line in run.stdout.splitlines() if line.endswith(".n")]
    totals = {"files": 0, "reviewed": 0, "review_entries": 0, "gaps": 0,
              "errors": 0, "crashes": 0}
    error_files = []
    with tempfile.TemporaryDirectory(dir=ROOT / "temp") as tmp:
        work = Path(tmp)
        for source in files:
            totals["files"] += 1
            names = body_functions(str(ncc), source, source.relative_to(ROOT).as_posix())
            if not names:
                continue  # nothing with a body: no policy to review
            result = self_review(str(ncc), str(z3), source, names, work)
            if result.get("error") == "corpus shape":
                totals["errors"] += 1
                error_files.append(source.relative_to(ROOT).as_posix())
                continue
            if result.get("error"):
                totals["crashes"] += 1
                print(f"CRASH {source.relative_to(ROOT)}: {result}", file=sys.stderr)
                continue
            totals["reviewed"] += 1
            totals["review_entries"] += len(result["review"])
            totals["gaps"] += result["gaps"]
            if result["review"]:
                print(f"REVIEW {source.relative_to(ROOT)}: {result['review']}", file=sys.stderr)
    assert totals["crashes"] == 0, totals
    assert totals["review_entries"] == 0, totals
    assert totals["errors"] <= KNOWN_ERRORS, (totals, error_files)
    print("stdlib self-review passed:", json.dumps(totals), "+", len(error_files), "corpus-shape errors")


if __name__ == "__main__":
    main()
