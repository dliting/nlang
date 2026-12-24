"""Record and revalidate a closed set of NLang verification source units."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def fingerprint(path):
    if not path.is_file():
        raise ValueError(f"expected a regular verification input: {path}")
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


IO_REFERENCE_SLOTS = ("nvm", "nlang_io", "io.n", "io.npkg")


def snapshot(root, entry, compiler, solver, nvm, io_ref=None, io_native=None):
    files = sorted(root.rglob("*.n"))
    if entry not in files or any(p.resolve() != p or not p.is_file() for p in files):
        raise ValueError("expected regular source files and an entry under the project root")
    inputs = {"schema": 2, "entry": entry.relative_to(root).as_posix(),
              "sources": {p.relative_to(root).as_posix(): fingerprint(p) for p in files},
              "compiler": fingerprint(compiler), "solver": fingerprint(solver)}
    if nvm:
        inputs.update({"schema": 3, "runtime": fingerprint(nvm), "boundary_model": "nvm-scheduler-v2"})
    if io_ref:
        inputs.update({"schema": 4, "io_model": "nvm-io-v1",
                       "io_reference": {name: fingerprint(io_ref / name) for name in IO_REFERENCE_SLOTS},
                       "io_native": fingerprint(io_native)})
    return inputs


def verify(root, entry, compiler, solver, summary, check, nvm=None, io_ref=None, io_native=None):
    current = snapshot(root, entry, compiler, solver, nvm, io_ref, io_native)
    if check:
        old = json.loads(summary.read_text(encoding="utf8"))
        if not isinstance(old, dict) or old.get("inputs") != current:
            raise ValueError("stale verification summary: dependencies or tools changed")
    command = [compiler, "--verify", "--format=json", "--z3", solver]
    if nvm:
        command.append("--assume-nvm-boundaries")
    if io_ref:
        command.extend(["--io-reference", io_ref, "--io-native", io_native, "--nvm", nvm])
    for name in current["sources"]:
        if root / name != entry:
            command.extend(["--dependency", root / name])
    run = subprocess.run([*command, entry], capture_output=True, timeout=300)
    report = json.loads(run.stdout)
    if run.returncode != 0 or report.get("gate") != "passed" or not report.get("checks"):
        print(json.dumps(report, ensure_ascii=False))
        return 1
    if snapshot(root, entry, compiler, solver, nvm, io_ref, io_native) != current:
        raise ValueError("dependencies changed during verification")
    if check and (not isinstance(old.get("evidence"), dict) or
                  old["evidence"].get("summary") != report.get("summary")):
        raise ValueError("stale verification summary: declaration or call graph changed")
    if check and old["evidence"].get("assumptions") != report.get("assumptions"):
        raise ValueError("stale verification summary: boundary assumptions changed")
    if check and any(old["evidence"].get(key) != report[key] for key in ("gate", "checks")):
        raise ValueError("stale verification summary: gate or verification checks changed")
    if not check:
        with tempfile.NamedTemporaryFile("w", encoding="utf8", dir=summary.parent,
                                         delete=False) as out:
            json.dump({"inputs": current, "evidence": report}, out, indent=2)
        Path(out.name).replace(summary)
    print(f"Verified {len(current['sources'])} source units and {len(report['checks'])} checks")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["record", "check"])
    for key in ("root", "entry", "ncc", "z3", "summary"):
        parser.add_argument("--" + key, type=Path, required=True)
    parser.add_argument("--assume-nvm-boundaries", action="store_true")
    parser.add_argument("--nvm", type=Path, help="NVM executable to fingerprint for boundary assumptions")
    parser.add_argument("--io-reference", type=Path, help="reviewed NVM and io reference directory")
    parser.add_argument("--io-native", type=Path, help="selected native io library")
    args = parser.parse_args()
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
        if io_ref:
            protected.extend((io_ref / name).resolve(strict=True) for name in IO_REFERENCE_SLOTS)
        if summary.suffix != ".json" or summary in protected:
            raise ValueError("expected a dedicated JSON summary path")
        return verify(root, (root / args.entry).resolve(strict=True), args.ncc.resolve(strict=True),
                      args.z3.resolve(strict=True), summary, args.mode == "check", nvm, io_ref, native)
    except (ValueError, OSError, subprocess.TimeoutExpired) as exc:
        print(exc, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
