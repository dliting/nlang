"""gate_freshness_interpreter.py -- the cached-ctest-interpreter rule of
the batch freshness preflight (gate_freshness.py calls
interpreter_findings for every tree it judges).

The python-driven ctest entries of a gate tree run under the
interpreter CMake cached at configure time (PYTHON3_EXECUTABLE in
CMakeCache.txt, baked into the generated ctest commands). The repo's
scripts use features newer than the machines' base installs -- the
write_text(newline=) form is 3.10+ -- and the toolchain documents the
py313 environment; a tree configured against an older interpreter
reddens those entries mid-batch with TypeErrors no mtime sweep can
see, and tree-to-tree drift (2026-12-01: the gate trees cached base
3.9.18 while the IDE tree and the gate scripts themselves ran py313)
turns the same script green in one tree and red in the next. One
preflight line names the tree and the reconfigure that clears it.
Entries driven through the explicit docs override (NLANG_DOCS_PYTHON)
sit outside the rule -- the docs build is off in every gate tree
today.
Stdlib only.
"""
import re
import subprocess
from pathlib import Path

#The floor the cached interpreter must meet: the py313 environment the
#toolchain documents (AGENTS, 开发环境). Raising it is a toolchain
#decision; lowering it below 3.10 re-admits the defect class above.
MIN_TEST_PYTHON = (3, 13)

CACHED_INTERPRETER = re.compile(
    r"^PYTHON3_EXECUTABLE(?::\w+)?=(.+)$", re.M)


def cached_interpreter(tree):
    """The interpreter the tree's generated ctest commands run, read
    from its CMake cache; None when the cache spells none or cannot be
    read (a tree with no python-driven entries, or a bare directory)."""
    try:
        cache = (Path(tree) / "CMakeCache.txt").read_text(errors="replace")
    except OSError:
        return None
    match = CACHED_INTERPRETER.search(cache)
    return match.group(1) if match else None


def interpreter_version(exe):
    """(major, minor) as the interpreter itself reports them; None when
    the file is gone or refuses to answer. The version is read from the
    process, not from the path: a name like py313 is not evidence."""
    try:
        done = subprocess.run(
            [exe, "-c",
             "import sys; print(sys.version_info[0], sys.version_info[1])"],
            capture_output=True, text=True, timeout=15)
    except (OSError, subprocess.TimeoutExpired):
        return None
    if done.returncode:
        return None
    parts = done.stdout.split()
    if len(parts) < 2:
        return None
    try:
        return int(parts[0]), int(parts[1])
    except ValueError:
        return None


def interpreter_findings(tree):
    """Findings (usually none) for one tree's cached ctest interpreter:
    a version under the documented floor, or an interpreter the machine
    cannot run, is a red -- the batch would die mid-leg on a script the
    interpreter cannot execute."""
    exe = cached_interpreter(tree)
    if exe is None:
        return []
    version = interpreter_version(exe)
    if version is None:
        return ["MISSING %s cached as the ctest interpreter of %s "
                "cannot be run (reconfigure the tree)" % (exe, tree)]
    if version < MIN_TEST_PYTHON:
        return ["STALE %s is the ctest interpreter cached by %s at "
                "%d.%d, below the floor %d.%d (the py313 environment "
                "the toolchain documents; reconfigure with "
                "-UPYTHON3_EXECUTABLE -DPython3_EXECUTABLE=<py313> -- "
                "-U first, the mirror set(CACHE) never rewrites an "
                "existing entry)"
                % (exe, tree, version[0], version[1],
                   MIN_TEST_PYTHON[0], MIN_TEST_PYTHON[1])]
    return []
