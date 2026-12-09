"""gate_freshness_package_test.py -- the per-domain stdlib package
rules of the freshness self-test corpus. A generated <domain>.nproj
must have its package in the tree, and the package must be as new as
its newest stdlib source (sub-module sources included, dotted copies
judged at their relative path) and as new as the ncc beside it;
each domain package is judged on its own stamp, one case proves the
directory-driven source sweep reaches a non-web unit's sub-module,
and two prove the sweep and the copy rule reach a two-level-deep
sub-module (D-8 recursive packaging). Entry point:
gate_freshness_test.py (its TESTS list names these cases). Stdlib
only.
"""
import glob
import os
import tempfile
from pathlib import Path

import gate_freshness
from gate_freshness_testutil import (
    check, make_repo, make_tree, run_check, set_mtime, write,
    write_package, write_package_project)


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


def test_non_web_unit_dir_submodule_matches_the_stdlib_sweep():
    #The sweep is directory-driven rather than package-named: a sub-module
    #under any unit directory is a stdlib source (stdlib/http/client.n =
    #module "http.client"), so the pattern set must reach it.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo = tmp / "repo"
        write(repo / "stdlib" / "http" / "client.n")
        hits = []
        for pattern in gate_freshness.STDLIB_SOURCE_PATTERNS:
            hits += glob.glob(str(repo / pattern))
        check(any(os.path.basename(path) == "client.n" for path in hits),
              "the sweep misses a non-web unit's sub-module: %r" % hits)


def test_two_levels_deep_submodule_matches_the_stdlib_sweep():
    #stdlib/web/form/body.n is a package source today (D-8 recursive
    #packaging): the freshness sweep must see it, and a stale one reds.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        set_mtime(write(repo / "stdlib" / "web" / "form" / "body.n"), 500)
        hits = [path
                for pattern in gate_freshness.STDLIB_SOURCE_PATTERNS
                for path in glob.glob(str(repo / pattern))]
        check(any(os.path.basename(path) == "body.n" for path in hits),
              "the sweep misses the two-level sub-module: %r" % hits)
        write_package(tree, mtime=250)
        findings = run_check(repo, ["%s:Debug" % tree])
        check(any("io.npkg" in f and "body.n" in f for f in findings),
              "no finding names the package and the deep source: %r"
              % findings)


def test_deep_submodule_copy_keeps_its_relative_path():
    #The tree copy of stdlib/web/form/body.n lands at
    #<tree>/stdlib/web/form/body.n, not flattened one level up: the
    #rule must demand the copy at the deep relative path, and a fresh
    #copy placed there satisfies it.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        set_mtime(write(repo / "stdlib" / "web" / "form" / "body.n"), 100)
        findings = run_check(repo, ["%s:Debug" % tree])
        deep_copy = str(tree / "stdlib" / "web" / "form" / "body.n")
        check(any("MISSING" in f and deep_copy in f for f in findings),
              "no finding demands the copy at %s: %r"
              % (deep_copy, findings))
        set_mtime(write(tree / "stdlib" / "web" / "form" / "body.n"), 400)
        findings = run_check(repo, ["%s:Debug" % tree])
        check([f for f in findings if "body.n" in f] == [],
              "a fresh deep copy must not be flagged: %r" % findings)
