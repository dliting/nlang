"""Record and revalidate a closed set of NLang verification source units."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def fingerprint(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def snapshot(root, entry, compiler, solver, nvm):
    files = sorted(root.rglob("*.n"))
    if entry not in files or any(p.resolve() != p or not p.is_file() for p in files):
        raise ValueError("expected regular source files and an entry under the project root")
    inputs = {"schema": 2, "entry": entry.relative_to(root).as_posix(),
              "sources": {p.relative_to(root).as_posix(): fingerprint(p) for p in files},
              "compiler": fingerprint(compiler), "solver": fingerprint(solver)}
    if nvm:
        inputs.update({"schema": 3, "runtime": fingerprint(nvm), "boundary_model": "nvm-scheduler-v1"})
    return inputs


def verify(root, entry, compiler, solver, summary, check, nvm=None):
    current = snapshot(root, entry, compiler, solver, nvm)
    if check:
        old = json.loads(summary.read_text(encoding="utf8"))
        if not isinstance(old, dict) or old.get("inputs") != current:
            raise ValueError("stale verification summary: dependencies or tools changed")
    command = [compiler, "--verify", "--format=json", "--z3", solver]
    if nvm:
        command.append("--assume-nvm-boundaries")
    for name in current["sources"]:
        if root / name != entry:
            command.extend(["--dependency", root / name])
    run = subprocess.run([*command, entry], capture_output=True, timeout=300)
    report = json.loads(run.stdout)
    if run.returncode != 0 or report.get("gate") != "passed" or not report.get("checks"):
        print(json.dumps(report, ensure_ascii=False))
        return 1
    if snapshot(root, entry, compiler, solver, nvm) != current:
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
    args = parser.parse_args()
    if args.assume_nvm_boundaries != bool(args.nvm):
        parser.error("--assume-nvm-boundaries and --nvm must be supplied together")
    try:
        root = args.root.resolve(strict=True)
        summary = args.summary.resolve()
        nvm = args.nvm.resolve(strict=True) if args.nvm else None
        if summary.suffix != ".json" or summary in (args.ncc.resolve(), args.z3.resolve(), nvm):
            raise ValueError("expected a dedicated JSON summary path")
        return verify(root, (root / args.entry).resolve(strict=True), args.ncc.resolve(strict=True),
                      args.z3.resolve(strict=True), summary, args.mode == "check", nvm)
    except (ValueError, OSError, subprocess.TimeoutExpired) as exc:
        print(exc, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
