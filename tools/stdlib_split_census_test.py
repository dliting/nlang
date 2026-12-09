# stdlib_split_census_test.py -- self-test for the split census
# (tools/stdlib_split_census.py). Pins the migration-surface counting
# convention: a file is
# on the surface only if an import that admits the package is present AND it
# spells a moved name, reported in three separate columns -- qualified
# `pkg.name` spellings, of those the ones inside string literals (pinned
# diagnostic texts), and bare-name mentions (word-boundary over the raw text,
# so a qualified or commented mention also counts as a bare hit -- an upper
# bound by design). Files without an admitting import are off the surface
# even when they mention the name, and the package's own source file is
# excluded from its own census. The ancestor-wildcard admission rule
# (web.* admits web.form) is pinned directly.
# Run: pytest tools/stdlib_split_census_test.py

import io
import json
import contextlib
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import stdlib_split_census as census


def stub_corpus():
    """root/stdlib/pv.n is the package itself; the importers live in
    stdlib/ and tests/ exactly like the real corpus areas."""
    root = Path(tempfile.mkdtemp())
    (root / "stdlib").mkdir()
    (root / "tests").mkdir()
    (root / "stdlib" / "pv.n").write_text(
        "class Widget {\n}\n", encoding="utf-8")
    (root / "stdlib" / "consumer.n").write_text(
        "import pv;\nvar w = pv.Widget();\nvar z = pv.Gone();\n",
        encoding="utf-8")
    (root / "tests" / "t1.n").write_text(
        "import pv.*;\nfunction f() {\n"
        "  raise(\"cannot build pv.Widget\");\n}\n", encoding="utf-8")
    (root / "tests" / "t2.n").write_text(
        "var w = Widget();\n", encoding="utf-8")
    layouts = root / "layouts.json"
    layouts.write_text(json.dumps({"pv": {
        "path": "stdlib/pv.n", "root": "pv",
        "moves": {"Widget": "pv.sub"}}}), encoding="utf-8")
    return root, layouts


def run_census(root, layouts, package):
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        census.main(["census", "--package", package,
                     "--root", str(root), "--layouts", str(layouts)])
    return buf.getvalue()


# 1. Per-file enumeration with the three-way split, area-relative paths,
# admitting-import list, and the totals line (the completion criterion reads
# this total: it must reach zero when the split lands).
def test_census_enumerates_migrated_surface():
    root, layouts = stub_corpus()
    out = run_census(root, layouts, "pv")
    assert "  stdlib/consumer.n\n    imports: pv\n" \
           "    qualified moved: 1 (0 in strings) ['Widget']" in out
    assert "  tests/t1.n\n    imports: pv.*\n" \
           "    qualified moved: 1 (1 in strings) ['Widget']\n" \
           "    bare: Widget" in out
    assert "TOTAL: 2 files, 2 qualified spellings " \
           "(1 inside string literals)" in out
    assert "stdlib/pv.n" not in out  # the package's own file is excluded
    assert "tests/t2.n" not in out  # mentions without import: off surface


# 2. Admission rule: exact root, root wildcard, any submodule exact/wildcard,
# and the ancestor wildcard that lets `import web.*` reach web.form faces.
def test_admission_rule():
    assert census.admits("pv", "pv")
    assert census.admits("pv.*", "pv")
    assert census.admits("pv.sub", "pv")
    assert census.admits("pv.sub.*", "pv")
    assert census.admits("web.*", "web.form")
    assert not census.admits("web", "web.form")
    assert not census.admits("other", "pv")
