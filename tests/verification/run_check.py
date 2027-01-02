"""Run one verification check script with the documented Z3 lookup order."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

SKIP = 77
#Timing benchmarks measure wall clock; a sanitizer tree inflates it by
#an order of magnitude, so their numbers cannot stand on their own. The
#build stamps NLANG_ASAN_TREE on such a tree and these entries skip
#there instead of reporting a meaningless failure (cc
#verification_acceptance_tests).
TIMING_SENSITIVE = {"check_acceptance.py"}
HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]

# Each template is the argv the script's own main() expects. Placeholders
# name the tool the ctest entry supplies; {z3} is located here.
SCRIPTS = {
    "check.py": ["--z3", "{z3}"],
    "check_arrays.py": ["{ncc}", "{z3}", "{nvm}"],
    "check_cli.py": ["{ncc}", "{z3}"],
    "check_boundaries.py": ["{ncc}", "{z3}", "{nvm}"],
    "check_classes.py": ["{ncc}", "{z3}"],
    "check_contract_summary.py": ["{ncc}", "{z3}"],
    "check_stdlib_contracts.py": ["{ncc}", "{z3}"],
    "check_shared_arrays.py": ["{ncc}", "{z3}"],
    "check_audit.py": ["{ncc}", "{nvm}", "{z3}"],
    "check_io_host.py": ["{ncc}", "{z3}", "{nvm}", "{nlang_io}", "{stdlib}"],
    "check_loops.py": ["{ncc}", "{z3}"],
    "check_mutex.py": ["{ncc}", "{z3}"],
    "check_ai_pilot.py": ["{ncc}", "{z3}"],
    "check_callbacks.py": ["{ncc}", "{z3}"],
    "check_preview.py": ["{ncc}", "{z3}"],
    "check_pilot.py": ["{ncc}", "{nvm}", "{z3}"],
    "check_exits.py": ["{ncc}", "{z3}"],
    "check_exceptions.py": ["{ncc}", "{z3}"],
    "check_default_range.py": ["{ncc}", "{z3}"],
    "check_reports.py": ["{ncc}", "{z3}", "{nvm}"],
    "check_runtime.py": ["{ncc}", "{nvm}"],
    "check_impact.py": ["{ncc}", "{z3}"],
    "check_differential.py": ["{ncc}", "{nvm}", "{z3}"],
    "check_interfaces.py": ["{ncc}", "{z3}"],
    "check_project.py": ["{ncc}", "{z3}"],
    "check_project_files.py": ["{ncc}", "{z3}"],
    "check_review.py": ["{ncc}", "{z3}"],
    "check_repair.py": ["{ncc}", "{z3}"],
    "check_agent_rules.py": ["{ncc}", "{z3}"],
    "check_refs.py": ["{ncc}", "{z3}"],
    "check_contract_extras.py": ["{ncc}", "{z3}"],
    "check_strings_containers.py": ["{ncc}", "{z3}"],
    "check_stdlib_selfreview.py": ["{ncc}", "{z3}"],
    "check_counterexample.py": ["{ncc}", "{nvm}", "{z3}"],
    "check_effects.py": ["{ncc}", "{z3}"],
    "check_acceptance.py": ["{ncc}", "{nvm}", "{z3}"],
    "check_targets.py": ["{ncc}", "{z3}"],
    "check_resolution.py": ["{ncc}"],
    "check_generation.py": ["{ncc}", "{z3}"],
}


def find_z3():
    """NLANG_Z3, then the interpreter's own dir/Scripts/bin, then PATH.

    An explicitly set NLANG_Z3 that names no file is authoritative: report
    the miss instead of silently using another solver.
    """
    configured = os.environ.get("NLANG_Z3")
    if configured is not None:
        path = Path(configured)
        return path if path.is_file() else None
    name = "z3.exe" if os.name == "nt" else "z3"
    base = Path(sys.executable).resolve().parent
    for directory in (base, base / "Scripts", base / "bin"):
        candidate = directory / name
        if candidate.is_file():
            return candidate
    found = shutil.which("z3")
    return Path(found) if found else None


def resolve(template, tools):
    args = []
    for item in template:
        if item.startswith("{") and item.endswith("}"):
            key = item[1:-1]
            if key not in tools or tools[key] is None:
                raise ValueError("missing tool path for " + key)
            args.append(str(tools[key]))
        else:
            args.append(item)
    return args


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("script", choices=sorted(SCRIPTS))
    parser.add_argument("--ncc", type=Path)
    parser.add_argument("--nvm", type=Path)
    parser.add_argument("--nlang-io", type=Path)
    parser.add_argument("--stdlib", type=Path)
    args = parser.parse_args()
    template = SCRIPTS[args.script]
    needs_z3 = "{z3}" in template
    z3 = find_z3() if needs_z3 else None
    if needs_z3 and z3 is None:
        print("SKIP %s: z3 not found (NLANG_Z3, interpreter dir/Scripts/bin, PATH)"
              % args.script, file=sys.stderr)
        return SKIP
    if args.script in TIMING_SENSITIVE and os.environ.get("NLANG_ASAN_TREE"):
        print("SKIP %s: wall-clock benchmark on an instrumented tree"
              % args.script, file=sys.stderr)
        return SKIP
    tools = {"ncc": args.ncc, "nvm": args.nvm, "z3": z3,
             "nlang_io": args.nlang_io, "stdlib": args.stdlib}
    try:
        argv = resolve(template, tools)
    except ValueError as error:
        print("ERROR %s: %s" % (args.script, error), file=sys.stderr)
        return 2
    command = [sys.executable, str(HERE / args.script), *argv]
    return subprocess.run(command, cwd=REPO).returncode


if __name__ == "__main__":
    sys.exit(main())
