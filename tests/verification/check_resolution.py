"""Regression and corpus checks for failed operand type resolution."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def main():
    if os.name == "nt":
        import ctypes
        ctypes.windll.kernel32.SetErrorMode(3)
    compiler = Path(sys.argv[1]).resolve()
    examples = ("stdlib/regex/charset.n", "stdlib/web/form/body.n")
    probes = [
        "Missing f(int[] a) { return a[0]; }",
        "int f(Missing a) { return a[0]; }",
        "Missing f(List<int> a) { int x = a[0]; }",
        "int f(int[] a) { return a[missing]; }",
        "int f() { return missing[0]; }",
        "int f(int[] a) { return a[0,1]; }",
        "Missing f(int[] a) { return a[false]; }",
        "Missing f(int[] a) { return a[0][0]; }",
        "Missing f(int[] a) { return a[1.5]; }",
        "int f(int[] a) { return a[unknown()]; }",
        "import MissingPackage;\nint f(int[] a) { return a[0]; }",
        "int f(Missing[] a) { return a[0]; }",
        "int f(int[] a) { return a[unknown.field]; }",
    ]
    with tempfile.TemporaryDirectory(dir=ROOT / "temp") as tmp:
        probe = Path(tmp) / "probe.n"

        def run(path, verify=False, negative=True):
            args = ["--verify", "--format=json", path] if verify else [
                "build", path, "-o", Path(tmp) / "unit.ncu"]
            result = subprocess.run([compiler, *args], cwd=ROOT, timeout=60, capture_output=True)
            log = result.stderr + result.stdout
            assert result.returncode in (0, 1) and b"internal crash" not in log, (
                path, result.returncode, log[:250])
            if result.returncode:
                assert b"Error:" in log and b"internal crash" not in log.lower(), (path, log[:240])
            if negative:
                assert result.returncode == 1, (path, log[:240])
            return log

        for code in probes:
            probe.write_text(code, encoding="utf8")
            for mode in (False, True):
                try:
                    run(probe, mode)
                except AssertionError as error:
                    raise AssertionError(code) from error
        for name, diagnostic in zip(examples, (b"RENode", b"FormData")):
            for mode in (False, True):
                assert diagnostic in run(name, mode)
        print(f"{len(probes)} probes and both original files passed build and verify error checks", flush=True)
        if "--corpus" in sys.argv:
            files = subprocess.check_output(["git", "ls-files", "-z", "examples/*.n", "stdlib/*.n"],
                                            cwd=ROOT).decode().strip("\0").split("\0")
            for name in files:
                run(name, negative=False)
            print(f"{len(files)} source units checked without crashes")


if __name__ == "__main__":
    main()
