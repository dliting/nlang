"""gate_freshness_package_test.py -- the stdlib rules' cases of the
freshness self-test corpus: the per-tree package-copy rule (every repo
stdlib source must exist in the tree as a same-or-newer copy, dotted
sub-modules at their relative path) and the compiled-package rule (a
generated <domain>.nproj demands its package, and the package must be
as new as both the newest stdlib source and the ncc beside it). Entry
point: gate_freshness_test.py (its TESTS list names these cases).
Stdlib only.
"""
import tempfile
from pathlib import Path

from gate_freshness_testutil import (check, make_repo, make_tree, run_check,
                                     set_mtime, write, write_package,
                                     write_package_project)


def test_missing_stdlib_copy_is_flagged():
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo = make_repo(tmp / "repo")
        tree = make_tree(tmp / "tree", stdlib=False)
        findings = run_check(repo, ["%s:Debug" % tree])
        check(any("util.n" in f for f in findings),
              "no finding names the missing copy: %r" % findings)


def test_stale_stdlib_copy_is_flagged():
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        set_mtime(tree / "stdlib" / "util.n", 100)
        set_mtime(repo / "stdlib" / "util.n", 150)
        findings = run_check(repo, ["%s:Debug" % tree])
        check(any("util.n" in f for f in findings),
              "no finding names the stale copy: %r" % findings)


def test_stdlib_edit_alone_keeps_tools_fresh():
    #The package rule carries stdlib (the runner's documented lesson:
    #stdlib is not a tool input -- mixing it in pressured no-op tool
    #rebuilds and once invited a timestamp-forging touch).
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        set_mtime(repo / "stdlib" / "util.n", 500)
        findings = run_check(repo, ["%s:Debug" % tree])
        check([f for f in findings
               if "ncc.exe" in f or "nlang_io.dll" in f] == [],
              "a stdlib edit must not stale the tools: %r" % findings)


def test_stale_stdlib_package_vs_source_is_flagged():
    #The compiled package is judged the way the e2e runner judges it:
    #older than the newest stdlib source means the edit missed the
    #package (a full sweep ran green against a stale one on 2026-10-31).
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        write_package(tree, mtime=50)
        findings = run_check(repo, ["%s:Debug" % tree])
        check(any("io.npkg" in f and "util.n" in f for f in findings),
              "no finding names the package and its source: %r" % findings)


def test_stdlib_package_older_than_ncc_is_flagged():
    #A package older than the ncc beside it was packed by a superseded
    #compiler -- the runner's rule verbatim, hoisted to the preflight.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        write_package(tree, mtime=150)
        set_mtime(tree / "src" / "tools" / "ncc" / "Debug" / "ncc.exe", 300)
        findings = run_check(repo, ["%s:Debug" % tree])
        check(any("io.npkg" in f and "ncc.exe" in f for f in findings),
              "no finding names the package and the ncc: %r" % findings)


def test_fresh_stdlib_package_is_not_flagged():
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        write_package(tree, mtime=400)
        findings = run_check(repo, ["%s:Debug" % tree])
        check([f for f in findings if ".npkg" in f] == [],
              "a fresh package must not be flagged: %r" % findings)


def test_missing_stdlib_package_is_flagged():
    #The tree's generated projects name its package set: a project
    #without its package means the packing target has not run since the
    #configure, and every import of that domain would fail at load time.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        write_package_project(tree)
        findings = run_check(repo, ["%s:Debug" % tree])
        check(any("MISSING" in f and "io.npkg" in f for f in findings),
              "no finding names the missing package: %r" % findings)


def test_one_stale_domain_package_is_flagged_on_its_own():
    #The packages are always rebuilt together, but each is judged on
    #its own stamp: a fresh one must not cover for a stale sibling.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        write_package(tree, "io", mtime=400)
        write_package(tree, "web", mtime=50)
        findings = run_check(repo, ["%s:Debug" % tree])
        check(any("web.npkg" in f and "util.n" in f for f in findings),
              "no finding names the stale package: %r" % findings)
        check([f for f in findings if "io.npkg" in f] == [],
              "the fresh package must not be flagged: %r" % findings)


def test_submodule_stdlib_copy_keeps_its_relative_path():
    #A dotted sub-module (stdlib/web/static.n = module "web.static")
    #lives under its unit's directory; the tree's copy is judged at the
    #same relative path, not flattened next to the top-level units.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        set_mtime(write(repo / "stdlib" / "web" / "static.n"), 150)
        findings = run_check(repo, ["%s:Debug" % tree])
        missing = [f for f in findings
                   if "MISSING" in f and "static.n" in f
                   and "web" in f]
        check(missing != [],
              "no finding names the missing sub-module copy: %r" % findings)


def test_submodule_stdlib_edit_stales_the_packages():
    #A sub-module source is a package input like any other unit: the
    #newest stdlib source bounds the packages with it included.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        set_mtime(write(repo / "stdlib" / "web" / "static.n"), 500)
        write_package(tree, mtime=250)
        findings = run_check(repo, ["%s:Debug" % tree])
        check(any("io.npkg" in f and "static.n" in f for f in findings),
              "no finding names the package and the sub-module: %r"
              % findings)
