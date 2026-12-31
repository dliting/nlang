"""Record and revalidate a closed set of NLang verification source units."""
from verification_report import report_checks, validate
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET


def fingerprint(path):
    if not path.is_file():
        raise ValueError(f"expected a regular verification input: {path}")
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


IO_REFERENCE_SLOTS = ("nvm", "nlang_io", "io.n", "io.npkg")


def policy_baseline(policy):
    xml = ET.parse(policy).getroot()
    if xml.tag != "verification" or not xml.get("baseline"):
        raise ValueError("expected a verification policy and baseline")
    return (policy.parent / xml.get("baseline")).resolve(strict=True)


def snapshot(root, entry, compiler, solver, nvm, io_ref=None, io_native=None, policy=None):
    files = sorted(root.rglob("*.n"))
    artifacts = sorted(p for pattern in ("*.ncu", "*.npkg")
                       for p in root.rglob(pattern) if p.is_file())
    if entry not in files or any(p.resolve() != p or not p.is_file() for p in files):
        raise ValueError("expected regular source files and an entry under the project root")
    inputs = {"schema": 6, "entry": entry.relative_to(root).as_posix(),
              "sources": {p.relative_to(root).as_posix(): fingerprint(p) for p in files},
              "compiler": fingerprint(compiler), "solver": fingerprint(solver)}
    if artifacts:
        # Imported packs are verification inputs too: the trusted faces a
        # proof consumes live in these binaries, so a swapped artifact
        # voids the record exactly as a source edit would (design §3 T6).
        # Absent artifacts leave the inputs unchanged — additive only.
        inputs["artifacts"] = {p.relative_to(root).as_posix(): fingerprint(p)
                               for p in artifacts}
    if nvm:
        inputs.update({"schema": 7, "runtime": fingerprint(nvm), "boundary_model": "nvm-scheduler-v2"})
    if io_ref:
        inputs.update({"schema": 8, "io_model": "nvm-io-v1",
                       "io_reference": {name: fingerprint(io_ref / name) for name in IO_REFERENCE_SLOTS},
                       "io_native": fingerprint(io_native)})
    if policy:
        inputs.update({"schema": 9, "policy": fingerprint(policy),
                       "baseline": fingerprint(policy_baseline(policy))})
    inputs["mode"] = "strict" if policy else "conditional" if nvm else "standard"
    return inputs


def verify(root, entry, compiler, solver, summary, check, nvm=None, io_ref=None, io_native=None, policy=None):
    current = snapshot(root, entry, compiler, solver, nvm, io_ref, io_native, policy)
    if check:
        old = json.loads(summary.read_text(encoding="utf8"))
        if not isinstance(old, dict) or old.get("inputs") != current:
            raise ValueError("stale verification summary: dependencies or tools changed")
    command = [compiler, "--verify", "--format=json", "--z3", solver]
    if policy:
        command.extend(["--strict", "--policy", policy])
    if nvm:
        command.append("--assume-nvm-boundaries")
    if io_ref:
        command.extend(["--io-reference", io_ref, "--io-native", io_native, "--nvm", nvm])
    for name in current["sources"]:
        if root / name != entry:
            command.extend(["--dependency", root / name])
    # Import discovery anchors on the process cwd (the entry's directory
    # alone is not the search path): run the compiler at the project root
    # so sibling pack artifacts resolve as they would for the user.
    run = subprocess.run([*command, entry], capture_output=True, timeout=300,
                         cwd=root)
    report = json.loads(run.stdout)
    #v0.16.32 sec2: the gate is the merge verdict — the evidence this
    #tool records. Exit codes 1/2 carry conclusion information (assert
    #defects, incomplete sweep functions) that a gate-passed project may
    #legitimately carry; exit 3 (tool error) or a blocked gate refuse.
    if (run.returncode not in (0, 1, 2) or report.get("gate") != "passed"
            or not validate(report)):
        print(json.dumps(report, ensure_ascii=False))
        return 1
    if snapshot(root, entry, compiler, solver, nvm, io_ref, io_native, policy) != current:
        raise ValueError("dependencies changed during verification")
    events = report.get("assumptions")
    if (report.get("mode") != current["mode"] or not isinstance(events, list) or
            report.get("assumptionCount") != len(events) or (events and not nvm) or
            not isinstance(report.get("summary"), dict)):
        raise ValueError("missing or inconsistent verification evidence")
    if check and (not isinstance(old.get("evidence"), dict) or
                  old["evidence"].get("summary") != report.get("summary")):
        raise ValueError("stale verification summary: declaration or call graph changed")
    if check and old["evidence"].get("assumptions") != report.get("assumptions"):
        raise ValueError("stale verification summary: boundary assumptions changed")
    if check and old["evidence"] != report:
        raise ValueError("stale verification summary: gate or verification checks changed")
    if not check:
        with tempfile.NamedTemporaryFile("w", encoding="utf8", dir=summary.parent,
                                         delete=False) as out:
            json.dump({"inputs": current, "evidence": report}, out, indent=2)
        Path(out.name).replace(summary)
    print(f"Verified {len(current['sources'])} source units and {len(report_checks(report))} checks")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["record", "check"])
    for key in ("root", "entry", "ncc", "z3", "summary"):
        parser.add_argument("--" + key, type=Path, required=True)
    parser.add_argument("--strict", action="store_true")
    parser.add_argument("--policy", type=Path)
    parser.add_argument("--assume-nvm-boundaries", action="store_true")
    parser.add_argument("--nvm", type=Path, help="NVM executable to fingerprint for boundary assumptions")
    parser.add_argument("--io-reference", type=Path, help="reviewed NVM and io reference directory")
    parser.add_argument("--io-native", type=Path, help="selected native io library")
    args = parser.parse_args()
    if args.strict != bool(args.policy) or (args.strict and args.assume_nvm_boundaries):
        parser.error("--strict and --policy must be paired without NVM assumptions")
    if bool(args.io_reference) != bool(args.io_native) or (args.io_reference and not args.nvm):
        parser.error("--io-reference and --io-native require each other and --nvm")
    if args.assume_nvm_boundaries != bool(args.nvm):
        parser.error("--assume-nvm-boundaries and --nvm must be supplied together")
    try:
        root = args.root.resolve(strict=True)
        summary = args.summary.resolve()
        nvm = args.nvm.resolve(strict=True) if args.nvm else None
        io_ref = args.io_reference.resolve(strict=True) if args.io_reference else None
        native = args.io_native.resolve(strict=True) if args.io_native else None
        protected = [args.ncc.resolve(), args.z3.resolve(), nvm, native]
        policy = args.policy.absolute() if args.policy else None
        if policy:
            protected.extend((policy.resolve(strict=True), policy_baseline(policy)))
        if io_ref:
            protected.extend((io_ref / name).resolve(strict=True) for name in IO_REFERENCE_SLOTS)
        if summary.suffix != ".json" or summary in protected:
            raise ValueError("expected a dedicated JSON summary path")
        return verify(root, (root / args.entry).resolve(strict=True), args.ncc.resolve(strict=True),
                      args.z3.resolve(strict=True), summary, args.mode == "check", nvm, io_ref, native, policy)
    except (ValueError, OSError, ET.ParseError, subprocess.TimeoutExpired) as exc:
        print(exc, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
