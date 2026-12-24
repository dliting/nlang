"""Check the pre-annotation baseline with real ncc and nvm processes."""
import argparse
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
PROJECT = ROOT / "examples/hello_project/hello_project.nproj"
TIMEOUT = 15
OUTPUTS = {
    "01_control": ["100", "-1", "-1"],
    "02_short_circuit": ["2"],
    "03_add": ["-2147483648"],
    "04_narrow": ["100", "0"],
    "05_scope": ["4"],
    "06_at": [],
    "07_divide": ["-3"],
    "sub": ["2147483647"],
    "div": ["-2147483648"],
    "neg": ["-3"],
    "short": ["2"],
    "suspend": [],
    "backedge": [],
}


def run(*command, status=0, diagnostics=()):
    process = subprocess.run(command, capture_output=True, timeout=TIMEOUT,
                             text=True, encoding="utf-8", errors="replace")
    if process.returncode != status or any(
            message not in process.stderr + process.stdout for message in diagnostics):
        raise SystemExit(f"{command}: exit {process.returncode}\n{process.stdout}{process.stderr}")
    return process.stdout.splitlines()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ncc", type=Path)
    parser.add_argument("nvm", type=Path)
    args = parser.parse_args()
    scratch = ROOT / "temp"
    scratch.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=scratch) as folder:
        for name, expected in OUTPUTS.items():
            source = HERE / "probes" / f"probe_{name}.n"
            artifact = Path(folder) / source.with_suffix(".ncu").name
            run(args.ncc, "build", source, "-o", artifact)
            if name == "07_divide":
                actual = run(args.nvm, artifact, status=101, diagnostics=("DivByZeroException",))
            else:
                actual = run(args.nvm, artifact)
            if actual != expected:
                raise SystemExit(f"{name}: expected {expected}, got {actual}")
        for guard in ("array_null", "array_bounds"):
            artifact = Path(folder) / f"{guard}.ncu"
            run(args.ncc, "build", HERE.parent / "e2e" / f"{guard}.n", "-o", artifact)
            run(args.nvm, artifact, status=101)
        package = Path(folder) / "hello_project.npkg"
        run(args.ncc, "build", "-p", PROJECT, "-o", package)
        if run(args.nvm, package):
            raise SystemExit("A10: unexpected output from hello_project")
    print(f"PASS: {len(OUTPUTS)} probes, two array guards and A10 hello_project")


if __name__ == "__main__":
    main()
