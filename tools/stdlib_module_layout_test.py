# stdlib_module_layout_test.py -- self-test for the stdlib layout checker
# (tools/stdlib_module_layout.py, docs/dev/stdlib_module_split_design.md D-5).
# Pins the two verdict surfaces:
#   --layout   the proposal engine's per-module line accounting, cycle
#              verdict, declared-break relief and root-floor reporting,
#              driven on stub sources written by the tests below (the
#              split("\n") counting convention -- the checker's own
#              accounting, one line above the guard's splitlines convention
#              for newline-terminated files). Stub input is deliberate: the
#              json/net/... entries in stdlib_split_layouts.json become
#              historical records once their split ships (their region names
#              leave the root file, and --layout reports them as dead
#              entries), so pinning live-stdlib numbers reddens this suite
#              at every close-out;
#   --tree     the real-tree invariants on synthetic stubs: an acyclic tree
#              passes, a submodule cycle fails, an over-cap file fails unless
#              a source-size-guard pin lifts the effective cap (the only-ever-
#              downward pins are what let per-package close-out batches run
#              --tree on a half-split tree), and same-package namesakes fail
#              while the check stays scoped to the package (cross-package
#              duplicates like math.exp/tensor.exp are legitimate qualified
#              spellings).
# Run: pytest tools/stdlib_module_layout_test.py

import io
import json
import contextlib
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import stdlib_module_layout as layout


def proposal_output(name, source, spec):
    """Run one proposal check on a stub source: `source` is written to a
    fresh temp dir as x.n (the spec's default root) and checked with
    `spec`; returns the printed report."""
    root = Path(tempfile.mkdtemp())
    (root / "x.n").write_text(source, encoding="utf-8")
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        layout.check(name, dict(spec, path=str(root / "x.n")))
    return buf.getvalue()


# One package root with three top-level names whose references form the
# root <-> module cycle the split must break (Root calls Beta, Beta calls
# Root back) plus a one-way Leaf, all inside the 500-line cap.
CYCLIC_SOURCE = (
    "function Root() {\n"
    "    Beta();\n"
    "}\n"
    "function Beta() {\n"
    "    Root();\n"
    "}\n"
    "function Leaf() {\n"
    "    Beta();\n"
    "}\n")


def stub_tree(files):
    """Write {relative path: text} under a fresh temp dir's stdlib/ and
    return the stdlib dir path."""
    root = Path(tempfile.mkdtemp()) / "stdlib"
    for rel, text in files.items():
        path = root / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
    return root


def tree_text(root, allowlist=None):
    ok, lines = layout.check_tree(root, allowlist)
    return ok, "\n".join(lines)


# 1. --layout: a one-module split whose cycle is broken is splittable, and
# the per-module line accounting is exact (moved regions 3+3 lines, root
# keeps its own 3 lines plus the trailing empty line of the trailing
# newline under the split("\n") convention).
def test_layout_broken_cycle_ok_and_lines_exact():
    out = proposal_output("ok", CYCLIC_SOURCE, {
        "moves": {"Beta": "x.beta", "Leaf": "x.beta"},
        "breaks": [["Beta", "Root"]],
    })
    assert "x.beta=6, x=4" in out
    assert "VERDICT: OK" in out
    assert "root floor: 3 lines (6 before the declared breaks), fits the cap" in out
    assert "root must hold: Root" in out
    assert "root keeps 1 of 3 top-level names: Root" in out
    assert "3b. public names moving out (2): Beta, Leaf" in out


# 2. --layout: splitting into two submodules plus a thin root accounts every
# moved name under its own module and still passes (the net shape).
def test_layout_two_submodules_ok():
    out = proposal_output("two", CYCLIC_SOURCE, {
        "moves": {"Beta": "x.beta", "Leaf": "x.leaf"},
        "breaks": [["Beta", "Root"]],
    })
    assert "x=4, x.beta=3, x.leaf=3" in out
    assert "VERDICT: OK" in out
    assert "x.beta: Beta" in out
    assert "x.leaf: Leaf" in out


# 3. --layout: leaving the Beta -> Root reference unbroken keeps the package
# import cycle real, and the checker must name the cycle and refuse the
# proposal (the json_no_breaks shape).
def test_layout_without_break_reports_cycle():
    out = proposal_output("cyc", CYCLIC_SOURCE, {
        "moves": {"Beta": "x.beta", "Leaf": "x.beta"},
    })
    assert "NOT SPLITTABLE AS PROPOSED" in out
    assert "1. module cycles: x -> x.beta" in out or \
           "1. module cycles: x.beta -> x" in out


# 4. --tree: a package whose submodules import the root (never the other way
# around) is acyclic, within cap and shadow-free: OK.
def test_tree_acyclic_stub_passes():
    root = stub_tree({
        "x.n": "import x.y;\nfunction Root() {\n}\n",
        "x/y.n": "function Alpha() {\n}\n",
        "x/z.n": "import x.y;\nfunction Beta() {\n}\n",
    })
    ok, text = tree_text(root)
    assert ok, text
    assert "import cycles: none" in text
    assert "namesake collisions (same package): none" in text
    assert "VERDICT: OK" in text


# 5. --tree: a cycle among submodule files fails, and the SCC is named.
def test_tree_submodule_cycle_fails():
    root = stub_tree({
        "p.n": "function Root() {\n}\n",
        "p/a.n": "import p.b;\nfunction A() {\n}\n",
        "p/b.n": "import p.c;\nfunction B() {\n}\n",
        "p/c.n": "import p.a;\nfunction C() {\n}\n",
    })
    ok, text = tree_text(root)
    assert not ok
    assert "p.a -> p.b -> p.c -> p.a" in text
    assert "VERDICT: NOT VALID" in text


# 6. --tree: with no guard pin in play, 500 lines is the effective cap.
def test_tree_over_default_cap_fails():
    big = "function Big() {\n" + ("  var a = 1;\n" * 598) + "}\n"
    root = stub_tree({
        "q.n": "function Root() {\n}\n",
        "q/big.n": big,
    })
    ok, text = tree_text(root)
    assert not ok
    assert "q.big=600 > 500" in text
    assert "VERDICT: NOT VALID" in text


# 7. --tree: the effective cap follows the source-size guard: an allowlist
# pin above 500 admits a half-split file until its package lands.
def test_tree_guard_pin_admits_over_cap_file():
    big = "function Big() {\n" + ("  var a = 1;\n" * 598) + "}\n"
    root = stub_tree({
        "q.n": "function Root() {\n}\n",
        "q/big.n": big,
    })
    scratch = root.parent / "allowlist.json"
    scratch.write_text(json.dumps(
        [{"path": "q/big.n", "maxLines": 700, "reason": "pin"}]),
        encoding="utf-8")
    ok, text = tree_text(root, scratch)
    assert ok, text
    assert "lines over effective cap: none" in text


# 8. --tree: two files of the same package (root segment) declaring the same
# top-level name is the namesake shadowing the layout condition 4 forbids.
def test_tree_same_package_namesake_fails():
    root = stub_tree({
        "r.n": "function Alpha() {\n}\n",
        "r/s.n": "function Alpha() {\n}\n",
    })
    ok, text = tree_text(root)
    assert not ok
    assert "names 'Alpha' in r, r.s" in text
    assert "VERDICT: NOT VALID" in text


# 9. --tree: the same name in two different packages is not a failure --
# qualified spelling resolves it, and math.exp/tensor.exp ship today.
def test_tree_cross_package_duplicate_is_not_a_failure():
    root = stub_tree({
        "m.n": "function shared() {\n}\n",
        "t.n": "function shared() {\n}\n",
    })
    ok, text = tree_text(root)
    assert ok, text
    assert "namesake collisions (same package): none" in text


# 10. parse_units ranges: a single-line (semicolon-terminated) declaration
# documented by a comment block must span its OWN head line, not stop at the
# extended comment start. The tensor split moves ~130 one-line native
# declarations; with end pinned at the extended start, every such head leaked
# into the wrong side of the split while the declaration-name self-checks on
# the moved file kept passing (the unit was named by the head line's text
# regardless of its span).
def test_parse_units_semicolon_head_covers_its_own_line():
    source = ("// doc for decl one\n"
              "native int declOne(int a);\n"
              "\n"
              "// doc for decl two\n"
              "native int declTwo(int a);\n")
    units, _total = layout.parse_units(source)
    names = [u["name"] for u in units]
    assert names == ["declOne", "declTwo"], names
    byName = {u["name"]: u for u in units}
    assert (byName["declOne"]["start"], byName["declOne"]["end"]) == (1, 2)
    assert (byName["declTwo"]["start"], byName["declTwo"]["end"]) == (4, 5)
    # An undecorated semicolon head is unchanged: one line, exact.
    units, _ = layout.parse_units("native int plain(int a);\n")
    assert (units[0]["start"], units[0]["end"]) == (1, 1)
