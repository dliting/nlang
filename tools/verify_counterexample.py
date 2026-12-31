"""Explain fresh NLang counterexamples. Execute a narrow replay only on request."""
from verification_report import report_checks
import argparse
from hashlib import sha256
import json
import operator
from pathlib import Path
import re
import subprocess
import sys
import tempfile

from verification_audit import SOLVER_MS, digest, identity, library, library_inputs, run
from verification_differential import literal

OPS = {"==": operator.eq, "!=": operator.ne, "<": operator.lt, "<=": operator.le,
       ">": operator.gt, ">=": operator.ge}
NUMBER = r"-?(?:0|[1-9][0-9]{0,9})"
CMP = r"==|!=|<=|>=|<|>"
EXPR = rf"(?:{NUMBER}|[A-Za-z_]\w*)(?:\s*[+-]\s*[0-9]+)?"
# Match the entire unit, excluding calls, initialization, imports and user entry points.
UNIT = re.compile(rf"""
    \s*(?:@requires\s*\(\s*(?P<arg>\w+)\s*(?P<pre>{CMP})\s*(?P<bound>{NUMBER})\s*\)\s*)?
    (?P<post>@ensures)\s*\(\s*result\s*(?P<op>{CMP})\s*
    (?P<rhs>{NUMBER}|[A-Za-z_]\w*)(?:\s*(?P<sign>[+-])\s*(?P<delta>0|[1-9][0-9]{{0,9}}))?\s*\)
    \s*int\s+(?P<name>\w+)\s*\(\s*int\s+(?P<param>\w+)\s*\)\s*\{{
    (?:\s*if\s*\(\s*(?P<test>\w+)\s*(?P<cmp>{CMP})\s*(?P<limit>{NUMBER})\s*\)
    \s*\{{\s*(?P<early>return)\s+{EXPR}\s*;\s*\}})?
    \s*(?P<final>return)\s+{EXPR}\s*;\s*\}}\s*
""", re.ASCII | re.VERBOSE)


def prepare(text, item):
    m = UNIT.fullmatch(text)
    if not m or m["name"] in ("main", "io"):
        raise ValueError("unsupported replay source")
    name, param = m["name"], m["param"]
    #Targets are qualified signatures; a single-parameter replay unit matches
    #a target whose name part is this function and whose only parameter is param.
    signature = "Int32 %s(Int32 %s)" % (name, param)
    if item["target"] != signature or item["function"] != signature or item["property"] != "normal_return":
        raise ValueError("unsupported obligation")
    if param not in item["values"]:
        raise ValueError("missing argument")
    x = int(item["values"][param])
    if not -(2**31) <= x < 2**31:
        raise ValueError("argument outside Int32")
    if m["pre"] and (m["arg"] != param or not OPS[m["pre"]](x, int(m["bound"]))):
        raise ValueError("precondition not confirmed")

    def line(group):
        return 1 + text.count("\n", 0, m.start(group))

    path, early = [], False
    if m["test"]:
        if m["test"] != param:
            raise ValueError("unknown branch variable")
        early = OPS[m["cmp"]](x, int(m["limit"]))
        path.append({"line": line("test"), "truth": early})
    if (item["path"] != path or item["related_lines"] != [line("early" if early else "final")]
            or item["location"]["line"] != line("post")):
        raise ValueError("path or contract location mismatch")
    if m["rhs"] != param and not re.fullmatch(NUMBER, m["rhs"]):
        raise ValueError("unknown postcondition operand")
    rhs = x if m["rhs"] == param else int(m["rhs"])
    if m["sign"]:
        rhs += int(m["sign"] + m["delta"])
    return x, m["op"], rhs, name


def replay(text, item, index, source, paths):
    x, op, rhs, name = prepare(text, item)
    declarations = [f for f in index["functions"] if f["target"] and f["name"] == item["target"]
                    and f["at"] and Path(f["at"]["file"]) == source]
    if (len(declarations) != 1 or declarations[0]["opaque"] or declarations[0]["calls"]
            or Path(item["location"]["file"]) != source):
        raise ValueError("unconfirmed function binding")
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        #The harness calls the bare function name from the source unit; the
        #signature spelling is the report key, not callable NLang syntax.
        harness = "import io;\n" + text + "\nint main() { io.printLine(" + name
        harness += "(" + literal(x) + ")); return 0; }\n"
        (work / "probe.n").write_text(harness, encoding="utf8")
        build = run([paths["ncc"], "build", "probe.n", "-o", "probe.ncu"], work)
        if build.returncode:
            raise ValueError("replay build failed")
        vm = run([paths["nvm"], "probe.ncu"], work)
        if vm.returncode or vm.stderr or not re.fullmatch(r"-?[0-9]+", vm.stdout.strip()):
            raise ValueError("replay runtime did not return an integer")
        actual = int(vm.stdout)
        item.update(input=x, actual=actual, comparison=op, expected_operand=rhs)
        if OPS[op](actual, rhs):
            raise ValueError("observed value satisfies the postcondition")
        item.update(state="reproduced", reason="NVM result violates the postcondition")


def collect(source, paths):
    def inputs():
        return dict(source=digest(source), tools={k: digest(p) for k, p in paths.items()},
                    stdlib=library_inputs(library(paths["ncc"])), solver_ms=SOLVER_MS)

    before = inputs()
    raw = source.read_bytes()
    if sha256(raw).hexdigest() != before["source"]:
        raise ValueError("source changed during capture")
    args = [paths["ncc"], "--verify", "--format=json", "--z3", paths["z3"],
            "--timeout-ms", str(SOLVER_MS), source]
    result = run(args, source.parent)
    full = json.loads(result.stdout)
    #v0.16.32 sec2: exit codes carry the conclusion, the gate the merge
    #verdict; only exit 0 pins the gate to "passed", 3 invalidates.
    if (full["mode"] != "standard" or not report_checks(full) or full["assumptions"]
            or full["assumptionCount"] or result.returncode not in (0, 1, 2)
            or (result.returncode == 0 and full["gate"] != "passed")):
        raise ValueError("inconsistent verification report")
    findings, index, remaining = [], None, 2
    for check in report_checks(full):
        status = check["status"]
        if status in ("Verified", "Feasible", "Unreachable"):
            continue
        item = dict(check, reason=check["message"])
        findings.append(item)
        if status != "Failed":
            item["state"] = "warning" if status == "MayWrap" else "unresolved"
            continue
        item.update(state="model_only", reason="replay not requested")
        if "nvm" in paths:
            try:
                if not remaining:
                    raise ValueError("replay budget exhausted")
                remaining -= 1
                if index is None:
                    identity(paths)
                    scan = run([paths["ncc"], "--verification-index", source], source.parent)
                    scan.check_returncode()
                    index = json.loads(scan.stdout)
                replay(raw.decode("utf-8-sig"), item, index, source, paths)
            except (ValueError, KeyError, TypeError, OSError, subprocess.SubprocessError) as error:
                item["reason"] = str(error)
    if before != inputs():
        raise ValueError("inputs changed during verification")
    return dict(version=1, inputs=before, full=full, findings=findings), result.returncode


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for flag in ("source", "ncc", "z3", "output", "nvm"):
        parser.add_argument("--" + flag, type=Path, required=flag != "nvm")
    parser.add_argument("--replay", action="store_true")
    args = parser.parse_args()
    if args.replay != bool(args.nvm):
        parser.error("--replay and --nvm must be supplied together")
    try:
        if args.output.exists() or args.output.suffix.lower() != ".json":
            raise ValueError("expected a new .json output file")
        paths = {k: getattr(args, k).resolve(strict=True) for k in ("ncc", "z3", "nvm") if getattr(args, k)}
        report, code = collect(args.source.resolve(strict=True), paths)
        with args.output.open("x", encoding="utf8") as stream:
            json.dump(report, stream, ensure_ascii=False, indent=2)
        for item in report["findings"]:
            loc = item["location"]
            print(item["target"], item["property"], loc["file"], loc["line"], item["state"], item["values"], item["reason"])
        return code
    except (KeyError, TypeError, ValueError, OSError, subprocess.SubprocessError) as error:
        print(error, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
