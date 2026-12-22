"""Exercise encoding and process errors, optionally replay real Z3 counterexamples."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("probe", type=Path)
    parser.add_argument("protocol", type=Path)
    parser.add_argument("stdlib", type=Path)
    parser.add_argument("--z3", type=Path)
    parser.add_argument("--ncc", type=Path)
    parser.add_argument("--nvm", type=Path)
    args = parser.parse_args()
    tools = (args.z3, args.ncc, args.nvm)
    if any(tools) and not all(tools):
        parser.error("--z3, --ncc and --nvm must be supplied together")
    scratch = HERE.parents[1] / "temp"
    scratch.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="solver replay ", dir=scratch) as directory:
        source = Path(directory) / "replay.n"
        # The copied protocol executable needs its original runtime search path.
        env = os.environ.copy()
        if os.name == "nt":
            env["PATH"] = str(args.protocol.resolve().parent) + os.pathsep + env.get("PATH", "")
        subprocess.run([args.probe, HERE / "solver.n", args.stdlib, args.z3 or "-",
                        args.protocol, source], check=True, timeout=150, env=env)
        if args.z3:
            artifact = source.with_suffix(".ncu")
            subprocess.run([args.ncc, "build", source, "-o", artifact], check=True, timeout=15)
            subprocess.run([args.nvm, artifact], check=True, timeout=15)


if __name__ == "__main__":
    main()
