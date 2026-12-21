"""Run the fixed NLang verification design fixtures. Python 3.9+, no network."""
import argparse
import ctypes
import ctypes.util
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
CASES = json.loads((HERE / "expected.json").read_text(encoding="utf-8"))


def run_library(path):
    # Keep the native solver in a child process so the parent can enforce a timeout.
    name = ctypes.util.find_library("z3") or "libz3.dll"
    z = ctypes.CDLL(name)
    ptr = ctypes.c_void_p
    def fn(suffix, ret, *args):
        f = getattr(z, "Z3_" + suffix)
        f.restype, f.argtypes = ret, args
        return f
    cfg = fn("mk_config", ptr)()
    ctx = fn("mk_context", ptr, ptr)(cfg)
    try:
        source = path.read_text(encoding="utf-8").removesuffix("\n").rstrip()
        if source.endswith("(exit)"):
            source = source[:-6]
        answer = fn("eval_smtlib2_string", ctypes.c_char_p, ptr, ctypes.c_char_p)(
            ctx, source.encode("utf-8"))
        print(answer.decode("utf-8"))
    finally:
        fn("del_context", None, ptr)(ctx)
        fn("del_config", None, ptr)(cfg)


def compare(rows, output):
    values = []
    for line in output.splitlines():
        line = line.strip()
        if not line or re.fullmatch(r'[A-Z0-9/]+ expected (sat|unsat)', line):
            continue
        if line not in ("sat", "unsat", "unknown"):
            raise ValueError("unexpected output: " + line[:160])
        values.append(line)
    if len(values) != len(rows):
        raise ValueError(f"expected {len(rows)} results, got {len(values)}")
    return [f"{key}: expected {want}, got {got}"
            for (key, want), got in zip(rows, values) if want != got]


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--z3", help="Z3 executable path")
    cli.add_argument("--timeout", type=int, default=30, help="seconds per suite")
    cli.add_argument("--lib", choices=CASES, help=argparse.SUPPRESS)
    args = cli.parse_args()
    if args.lib:
        run_library(HERE / "tests" / args.lib)
        return 0
    exe = args.z3 or shutil.which("z3")
    count = 0
    bad = []
    for name, rows in CASES.items():
        source = HERE / "tests" / name
        cmd = ([exe, "-smt2", str(source)] if exe else
               [sys.executable, str(Path(__file__).resolve()), "--lib", name])
        try:
            raw = source.read_text(encoding="utf-8")
            labels = re.findall(r'\(echo "([A-Z0-9/]+) expected (?:un)?sat"\)', raw)
            if name != "arithmetic.smt2" and labels != [k for k, _ in rows]:
                raise ValueError("fixture IDs changed")
            if raw.count("(check-sat)") != len(rows):
                raise ValueError("unexpected check count")
            p = subprocess.run(cmd, timeout=args.timeout, capture_output=True,
                               text=True, encoding="utf-8", errors="replace")
            if p.returncode:
                raise ValueError(f"solver exit {p.returncode}: {(p.stderr or p.stdout)[-240:]}")
            errors = compare(rows, p.stdout)
        except (ValueError, OSError, subprocess.TimeoutExpired) as e:
            print(name, "TOOL ERROR", e, file=sys.stderr)
            return 2
        count += len(rows)
        bad.extend(errors)
        print(name, f"{len(rows)-len(errors)}/{len(rows)}")
    if count != 45:
        print("Incomplete baseline", file=sys.stderr)
        return 2
    if bad:
        print("\n".join(bad[:5]), file=sys.stderr)
        return 1
    print("PASS 45/45 logical queries; NVM and ncc not exercised.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
