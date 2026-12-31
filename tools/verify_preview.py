"""Opt-in interactive verification. Commands on stdin: check, clear, quit."""
from verification_report import report_checks, grouped, validate
import argparse
from copy import deepcopy
import json
from pathlib import Path
import subprocess
import sys

from verification_graph import candidates_for, canonical, digest, targets
from verify_impact import BAD_RECORD, Project

MAX_BYTES = 8 * 1024 * 1024
SUCCESS = {"Verified", "Feasible", "Unreachable"}


def exclusion(record, capacity):
    if not capacity:
        return "disabled"
    if record.get("index_error"):
        return "index unavailable"
    if not targets(record) or len(targets(record)) > capacity:
        return "target count outside capacity"
    if record["groups"]:
        return "recursive project"
    nodes = list(record["nodes"].values())
    if len({n["name"] for n in nodes}) != len(nodes) or any(n["opaque"] for n in nodes):
        return "ambiguous or opaque dependency"
    return None


def reusable(old, current):
    result = candidates_for(old, current, old["checks"])
    # Only the reused candidates need stable positions: an edit elsewhere in
    # the file may change other functions' lines without changing what the
    # candidate itself verified. An edited candidate has already lost
    # candidacy through the dependency graph. Names are unique among
    # candidates (candidates_for rejects duplicates), so the name-keyed
    # view below resolves each candidate to its single node.
    #
    # No line-shift handling is needed: the project-context net (the hash
    # over the text between functions, per file) pins that text, so equal
    # context implies unchanged line positions for every surviving
    # function; a context change voids the session before reuse is even
    # considered. Cached rows therefore always sit at their original
    # lines whenever they are reused at all.
    now = {n["name"]: (key, n) for key, n in current["nodes"].items()}
    before = {n["name"]: n for n in old["nodes"].values()}
    for name in result["candidates"]:
        key, node = now[name]
        past = before[name]
        if past["span"] != node["span"] or past["line"] != node["line"]:
            raise ValueError("source locations changed")
    return result["candidates"], result["invalidated"]


def check_subset(report, deferred, expected):
    actual = {c["target"] for c in report_checks(report)}
    return (report["mode"] == "preview" and "gate" not in report and
            sorted(report["deferred"]) == deferred and actual == expected - set(deferred)
            and not report["assumptions"] and not report["assumptionCount"])


class Session:
    def __init__(self, project, capacity=128):
        self.project = project
        self.capacity = capacity
        self.clear()

    def clear(self):
        self.cache = self.checksum = None

    def check(self):
        # Consume first, publish last. Exceptions and interrupts leave no usable evidence.
        old, checksum = self.cache, self.checksum
        self.clear()
        current = self.project.index()
        expected = targets(current)
        excluded = exclusion(current, self.capacity)
        reason = excluded or "cold start"
        hits, invalid = [], {}
        if not excluded and old is not None:
            try:
                if digest(old) != checksum:
                    raise ValueError("damaged session record")
                hits, invalid = reusable(old, current)
                reason = "session reuse" if hits else "no reusable target"
            except BAD_RECORD as error:
                reason = str(error)

        inputs = current["inputs"]
        if hits:
            try:
                code, report = self.project.verify(inputs, hits)
                validate(report)
                if not check_subset(report, hits, expected):
                    raise ValueError("incomplete preview")
            except BAD_RECORD + (subprocess.SubprocessError,):
                hits, reason = [], "preview unavailable, full recheck"
        if not hits:
            code, report = self.project.verify(inputs)
            validate(report)
            #v0.16.32 sec2: exit codes carry the conclusion; the gate is
            #the merge verdict. Only exit 0 pins the gate to "passed".
            if (report["mode"] != "standard" or code not in (0, 1, 2)
                    or (code == 0 and report["gate"] != "passed")):
                raise ValueError("inconsistent verification result")
        if self.project.inputs() != inputs:
            raise ValueError("inputs changed during verification")
        fresh = {row["target"] for row in report_checks(report)}
        rows = list(report_checks(report))
        if hits:
            # Cached rows keep their original lines: reuse only happens with
            # an unchanged project context, which pins every line position.
            rows.extend(deepcopy(c) for c in old["checks"] if c["target"] in hits)
        if code not in (0, 1, 2) or not rows or report["assumptions"] or report["assumptionCount"]:
            raise ValueError("incomplete standard evidence")

        #v0.16.32 sec2: state and retention follow the gate, the merge
        #verdict — a gate-passed run that is merely 未能检查完 (exit 2)
        #stays complete, though its non-success rows never store.
        blocked = (code != 0) if hits else report["gate"] != "passed"
        if blocked:
            retention = "blocked"
        elif excluded:
            retention = excluded
        elif {c["target"] for c in rows} != expected or any(c["status"] not in SUCCESS for c in rows):
            retention = "unsupported evidence"
        else:
            current["checks"] = rows
            if len(canonical(current).encode()) > MAX_BYTES:
                retention = "size limit"
            else:
                self.cache, self.checksum = deepcopy(current), digest(current)
                retention = "stored"
        return dict(state="blocked" if blocked else "complete", inputs=digest(inputs), reason=reason,
                    cache=retention, reused=hits, fresh=sorted(fresh), invalidated=invalid,
                    assumptions=report["assumptions"], **grouped(rows))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for flag in ("root", "entry", "ncc", "z3"):
        parser.add_argument("--" + flag, type=Path, required=True)
    parser.add_argument("--capacity", type=int, default=128)
    args = parser.parse_args()
    if args.capacity < 0:
        parser.error("expected nonnegative capacity")
    root = args.root.resolve()
    project = Project(root, (root / args.entry).resolve(), args.ncc.resolve(), args.z3.resolve())
    session = Session(project, args.capacity)
    try:
        for line in sys.stdin:
            command = line.strip()
            if command == "quit":
                break
            if command == "clear":
                session.clear()
                result = dict(state="cleared")
            elif command == "check":
                try:
                    result = session.check()
                except BAD_RECORD + (subprocess.SubprocessError,) as error:
                    session.clear()
                    result = dict(state="error", reason=str(error))
            else:
                result = dict(state="error", reason="expected check, clear or quit")
            print(json.dumps(result), flush=True)
    except KeyboardInterrupt:
        session.clear()
        print(json.dumps(dict(state="cancelled")), flush=True)
        return 130
    return 0


if __name__ == "__main__":
    sys.exit(main())
