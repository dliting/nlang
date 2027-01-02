"""gate_freshness_interpreter_test.py -- the cached-ctest-interpreter
rule's cases: the floor check on the tree's cached interpreter, the
at-floor pass, the unrunnable spelling, the no-interpreter tree and the
three-entry cache noise. Entry point: gate_freshness_test.py (its TESTS
list names these cases)."""
import tempfile
from pathlib import Path

import gate_freshness_interpreter
from gate_freshness_testutil import (check, make_repo, make_tree, run_check,
                                     write)

def test_cached_interpreter_below_the_floor_is_flagged():
    #The 2026-12-01 shape: after the third dual-line merge the gate
    #trees cached base 3.9.18 while the repo's python-driven ctest
    #entries use 3.10+ forms (the write_text(newline=) site), and the
    #batch died mid-leg on TypeErrors no mtime rule could see.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        write(tree / "CMakeCache.txt",
              b"PYTHON3_EXECUTABLE:FILEPATH=D:/py/base/python.exe\n")
        real = gate_freshness_interpreter.interpreter_version
        gate_freshness_interpreter.interpreter_version = lambda exe: (3, 9)
        try:
            findings = run_check(repo, ["%s:Debug" % tree])
        finally:
            gate_freshness_interpreter.interpreter_version = real
        check(any("D:/py/base/python.exe" in f and "3.13" in f
                  for f in findings),
              "no finding names the cached interpreter and the floor: %r"
              % findings)


def test_cached_interpreter_at_the_floor_passes():
    #The floor is the py313 the toolchain documents; pin the constant
    #directly so moving it is a deliberate red rather than a tautology
    #with the patched version below.
    check(gate_freshness_interpreter.MIN_TEST_PYTHON == (3, 13),
          "the documented interpreter floor moved: %r"
          % (gate_freshness_interpreter.MIN_TEST_PYTHON,))
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        write(tree / "CMakeCache.txt",
              b"PYTHON3_EXECUTABLE:FILEPATH=D:/py/envs/py313/python.exe\n")
        real = gate_freshness_interpreter.interpreter_version
        gate_freshness_interpreter.interpreter_version = (
            lambda exe: gate_freshness_interpreter.MIN_TEST_PYTHON)
        try:
            findings = run_check(repo, ["%s:Debug" % tree])
        finally:
            gate_freshness_interpreter.interpreter_version = real
        check([f for f in findings if "python.exe" in f] == [],
              "an interpreter at the floor must not be flagged: %r"
              % findings)


def test_unrunnable_cached_interpreter_is_flagged():
    #An interpreter the cache spells but the machine cannot run makes
    #every python-driven entry die at execution: the preflight says so
    #once instead of the legs dying one by one.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        write(tree / "CMakeCache.txt",
              b"PYTHON3_EXECUTABLE:FILEPATH=D:/py/gone/python.exe\n")
        real = gate_freshness_interpreter.interpreter_version
        gate_freshness_interpreter.interpreter_version = lambda exe: None
        try:
            findings = run_check(repo, ["%s:Debug" % tree])
        finally:
            gate_freshness_interpreter.interpreter_version = real
        check(any("D:/py/gone/python.exe" in f for f in findings),
              "no finding names the unrunnable interpreter: %r" % findings)


def test_tree_without_a_cached_interpreter_spells_no_finding():
    #A cache naming no interpreter (a tree with no python-driven
    #entries) is not judged: the rule bites only where the tree claims
    #a ctest interpreter. The two extra lines are spellings every real
    #cache carries alongside the FILEPATH entry (CMake's advanced and
    #unset mirrors); neither may be read as the interpreter.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        write(tree / "CMakeCache.txt",
              b"// cache noise, no interpreter\n"
              b"_Python3_EXECUTABLE:INTERNAL=D:/py/wrong/python.exe\n"
              b"Python3_EXECUTABLE:UNINITIALIZED=D:/py/wrong/python.exe\n")
        findings = run_check(repo, ["%s:Debug" % tree])
        check(findings == [], "the noise-only cache must pass: %r" % findings)


def test_cache_noise_entries_leave_the_filepath_entry_alone():
    #The real caches spell three similar entries at once (verified on
    #the three gate trees); only the uppercase FILEPATH entry lands in
    #the generated ctest commands, so the finding must name it and no
    #other -- a lost case or line anchor would read the decoy instead.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        write(tree / "CMakeCache.txt",
              b"_Python3_EXECUTABLE:INTERNAL=D:/py/wrong/python.exe\n"
              b"PYTHON3_EXECUTABLE:FILEPATH=D:/py/pinned/python.exe\n"
              b"Python3_EXECUTABLE:UNINITIALIZED=D:/py/wrong/python.exe\n")
        real = gate_freshness_interpreter.interpreter_version
        gate_freshness_interpreter.interpreter_version = lambda exe: (3, 9)
        try:
            findings = run_check(repo, ["%s:Debug" % tree])
        finally:
            gate_freshness_interpreter.interpreter_version = real
        named = [f for f in findings if "python.exe" in f]
        check(len(named) == 1 and "D:/py/pinned/python.exe" in named[0]
              and "D:/py/wrong" not in named[0],
              "only the FILEPATH entry may be judged: %r" % findings)
