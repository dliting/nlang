"""Predict NLang recheck scope, then always check the entire project."""
from verification_report import report_checks, validate
import argparse
from dataclasses import dataclass
import json
from pathlib import Path
import platform
import subprocess
import sys

from verification_audit import library, library_inputs, portable, PROCESS_SECONDS, SOLVER_MS
from verification_graph import digest, evidence, extract, predict, recursive_groups, targets
from verify_project import snapshot


VERSION = 1
BAD_RECORD = (ValueError, TypeError, KeyError, IndexError, AttributeError, OSError, RecursionError)


def read_baseline(path):
    if not path:
        raise ValueError("initial run")
    old = json.loads(path.read_text(encoding="utf8"))
    checksum = old.pop("checksum")
    if old["version"] != VERSION or checksum != digest(old):
        raise ValueError("damaged or incompatible baseline")
    return old


@dataclass(frozen=True)
class Project:
    root: Path
    entry: Path
    compiler: Path
    solver: Path

    def inputs(self):
        data = snapshot(self.root, self.entry, self.compiler, self.solver, None)
        data.update(stdlib=library_inputs(library(self.compiler)),
                    platform=[platform.system(), platform.machine()],
                    budget=[SOLVER_MS, PROCESS_SECONDS], rules=VERSION)
        return data

    def sources(self, current):
        sources = []
        for name in current["sources"]:
            if self.root / name != self.entry:
                sources.extend(["--dependency", self.root / name])
        return [*sources, self.entry]

    def index(self):
        current = self.inputs()
        record = dict(version=VERSION, inputs=current, nodes={}, groups=[], context={}, disagreements=[])
        try:
            index = subprocess.run([self.compiler, "--verification-index", *self.sources(current)],
                                   capture_output=True, timeout=PROCESS_SECONDS, check=True)
            nodes, context = extract(self.root, current, json.loads(index.stdout))
            record.update(nodes=nodes, context=context, groups=recursive_groups(nodes))
        except BAD_RECORD + (subprocess.SubprocessError,) as error:
            record["index_error"] = str(error)
        return record

    def verify(self, current, deferred=()):
        flags = ["--verification-preview" if deferred else "--verify", "--format=json"]
        for name in deferred:
            flags.extend(["--defer", name])
        result = subprocess.run([self.compiler, *flags, "--timeout-ms", str(SOLVER_MS),
                                 "--z3", self.solver, *self.sources(current)],
                                capture_output=True, timeout=PROCESS_SECONDS)
        return result.returncode, portable(json.loads(result.stdout), self.root, library(self.compiler))


def run(root, entry, compiler, solver, baseline):
    project = Project(root, entry, compiler, solver)
    record = project.index()
    current = record["inputs"]
    try:
        old = read_baseline(baseline)
        prediction = predict(old, record)
    except BAD_RECORD as error:
        prediction = dict(candidates=[], invalidated={}, fallback=str(error))
    record["prediction"] = prediction
    prediction["targets"] = len(targets(record))
    prediction["predicted_hits"] = len(prediction["candidates"])

    # Neither an index failure nor an apparent hit may bypass this invocation.
    code, full = project.verify(current)
    validate(full)
    record["full"] = full
    if project.inputs() != current:
        record["disagreements"].append("inputs changed during verification")
    #v0.16.32 sec2: exit codes carry the three-way conclusion (0 passed,
    #1 defective, 2 incomplete, 3 tool error) while the gate is the
    #merge verdict — incomplete sweep functions leave the gate open, so
    #only exit 0 pins the gate and exit 3 invalidates the report.
    if (code not in (0, 1, 2)
            or full["mode"] != "standard" or not report_checks(full)
            or full["assumptionCount"] or full["assumptions"]
            or (code == 0 and full["gate"] != "passed")):
        record["disagreements"].append("invalid standard verification report")
    for name in prediction["candidates"]:
        try:
            if evidence(old, name) == evidence(record, name):
                continue
        except BAD_RECORD:
            pass
        record["disagreements"].append(name)
    record["checksum"] = digest(record)
    return record


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for flag in ("ncc", "z3", "root", "entry", "output", "against"):
        parser.add_argument("--" + flag, required=flag != "against", type=Path)
    args = parser.parse_args()
    try:
        root = args.root.resolve(strict=True)
        if args.output.suffix.lower() != ".json" or args.output.exists():
            raise ValueError("expected a new .json output file")
        report = run(root, (root / args.entry).resolve(strict=True), args.ncc.resolve(strict=True),
                     args.z3.resolve(strict=True), args.against)
        with args.output.open("x", encoding="utf8") as stream:
            json.dump(report, stream, ensure_ascii=False, indent=2)
        summary = report["prediction"]
        print(f"Predicted {summary['predicted_hits']}/{summary['targets']}, "
              f"full verification {report['full']['gate']}, disagreements {report['disagreements']}")
        return int(report["full"]["gate"] != "passed" or bool(report["disagreements"]))
    except BAD_RECORD + (subprocess.SubprocessError,) as error:
        print(error, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
