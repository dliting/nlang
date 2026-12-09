# stdlib_module_layout_test.py -- self-test for the stdlib layout checker
# (tools/stdlib_module_layout.py, docs/dev/stdlib_module_split_design.md D-5).
# Pins the two verdict surfaces:
#   --layout   the json and net layouts' per-module line counts and VERDICT
#              (split("\n") counting convention -- the checker's own
#              accounting, one line above the guard's splitlines convention
#              for newline-terminated files), and the json_no_breaks cycle
#              verdict;
#   --tree     the real-tree invariants on synthetic stubs: an acyclic tree
#              passes, a submodule cycle fails, an over-cap file fails unless
#              a source-size-guard pin lifts the effective cap (the only-ever-
#              downward pins are what let per-package close-out batches run --tree on
#              a half-split tree), and same-package namesakes fail while the
#              check stays scoped to the package (cross-package duplicates
#              like math.exp/tensor.exp are legitimate qualified spellings).
# Run: pytest tools/stdlib_module_layout_test.py

import io
import json
import contextlib
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import stdlib_module_layout as layout


def layout_output(*names):
    specs = json.loads((Path(__file__).resolve().parent
                        / "stdlib_split_layouts.json").read_text(encoding="utf-8"))
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        for name in names:
            layout.check(name, specs[name])
    return buf.getvalue()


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


# 1. --layout: the json layout is splittable and its module line accounting
# is pinned (the split("\n") counting convention the spec surveys used; a
# layout edit that
# changes what moves must move these numbers, not silently resize a module).
def test_layout_json_lines_and_verdict():
    out = layout_output("json")
    assert "json=375, json.parse=352" in out
    assert "VERDICT: OK" in out


# 2. --layout: the net layout splits into tcp/udp modules plus a thin root.
def test_layout_net_lines_and_verdict():
    out = layout_output("net")
    assert "net.tcp=437, net.udp=185, net=182" in out
    assert "VERDICT: OK" in out


# 3. --layout: keeping the JsonNumber -> JsonParser reference unbroken makes
# the package import cycle real, and the checker must name the cycle.
def test_layout_json_without_break_reports_cycle():
    out = layout_output("json_no_breaks")
    assert "NOT SPLITTABLE AS PROPOSED" in out
    assert "json.parse -> json" in out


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
