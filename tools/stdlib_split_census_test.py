# stdlib_split_census_test.py -- self-test for the split census
# (tools/stdlib_split_census.py). Pins the migration-surface counting
# convention: a file is on the importer surface only if an import that
# admits the package is present AND it spells a moved name, reported in
# three separate columns -- qualified `pkg.name` spellings, of those the
# ones inside string literals (pinned diagnostic texts), and bare-name
# mentions (word-boundary over the raw text, so a qualified or commented
# mention also counts as a bare hit -- an upper bound by design). The
# scanned areas are stdlib/, tests/, examples/ and tools/ including
# `.n.in` configure templates: the Task 6 ruling put the whole repo's
# `.n` corpus in every wave's migration scope, and the http wave's C1
# (six unmigrated examples shipped broken) is why this is a tool property
# and not a per-wave reminder. Files WITHOUT an admitting import that
# spell a moved bare name in code land on a second, separate transitive-
# visibility surface (the web wave's pkg9 red): comments, string literals,
# `x.Name` member access, same-file declarations and names whose home
# module the file already imports (a wildcard import covers bare class
# names but not bare free functions, per the spec 2.7 table) are kept off
# that list, while the declaring submodule home of a moved name is exempt
# as self-declaration noise. The package's own modules (the entry file and
# its submodule directory) never enter the importer surface -- a module
# does not import what it declares -- so stale root-qualified spellings in
# their prose land on a third, review-candidate arm with the qualified
# column's exclusions. The ancestor-wildcard admission rule
# (web.* admits web.form) is pinned directly, and the real layout's home
# convention (fully qualified dotted paths whose files exist and declare
# the moved names) is guarded against the real tree. The comment/string
# stripper is pinned to a single pass in which neither construct's
# delimiters leak into the other.
# Run: pytest tools/stdlib_split_census_test.py
#  or: python -I tools/stdlib_split_census_test.py (prints the GATE line)

import io
import json
import contextlib
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import stdlib_split_census as census


def stub_corpus():
    """root/stdlib/pv.n is the package root after the split (its only moved
    name lives in the declaring submodule stdlib/pv/sub.n); the importers
    live in all four scanned areas -- stdlib/, tests/, examples/ and
    tools/ (the last as a `.n.in` configure template) -- exactly like the
    real corpus."""
    root = Path(tempfile.mkdtemp())
    (root / "stdlib").mkdir()
    (root / "tests").mkdir()
    (root / "stdlib" / "pv").mkdir()
    (root / "examples").mkdir()
    (root / "tools").mkdir()
    (root / "stdlib" / "pv.n").write_text(
        "class Root {\n}\n"
        "// the Widget kernel moved out: old callers wrote pv.Widget,\n"
        "// the end state spells pv.sub.Widget instead.\n",
        encoding="utf-8")
    (root / "stdlib" / "pv" / "sub.n").write_text(
        "class Widget {\n}\n"
        "// pv.Widget was the spelling before the split landed.\n",
        encoding="utf-8")
    (root / "stdlib" / "consumer.n").write_text(
        "import pv;\nvar w = pv.Widget();\nvar z = pv.Gone();\n",
        encoding="utf-8")
    (root / "tests" / "t1.n").write_text(
        "import pv.*;\nfunction f() {\n"
        "  raise(\"cannot build pv.Widget\");\n}\n", encoding="utf-8")
    (root / "tests" / "t2.n").write_text(
        "var w = Widget();\n", encoding="utf-8")
    (root / "tests" / "t3.n").write_text(
        "// the Widget case\nvar o = other.Widget();\n"
        "raise(\"build Widget\");\n", encoding="utf-8")
    (root / "tests" / "t4.n").write_text(
        "class Gizmo {\n}\nvar g = Gizmo();\n", encoding="utf-8")
    (root / "tests" / "t5.n").write_text(
        "protected static int Gizmo(int a) {\n  return a;\n}\n",
        encoding="utf-8")
    # The end state of a moved name spelled with its full module path:
    # `pv.sub.Widget()` is NOT a stale root spelling even though its
    # first two segments match `pkg.<moved-name-word>` -- the json wave's
    # 70 `json.parse.parse(...)` calls are exactly this shape (the moved
    # free function named `parse` lives in the module `json.parse`, so
    # the module segment is a moved-name word too).
    (root / "tests" / "t6.n").write_text(
        "import pv.sub;\nvar w = pv.sub.Widget();\n", encoding="utf-8")
    # The degenerate collision the real json wave shows: the moved free
    # function `parse` lives in the module `pv.parse`, so the module-
    # qualified END STATE call `pv.parse.parse(...)` starts with the
    # segments `pv.parse` -- `pkg.<moved-name-word>` -- and must not be
    # counted as the stale root spelling `pv.parse(...)` (tests/t8.n).
    (root / "stdlib" / "pv" / "parse.n").write_text(
        "protected int parse(string s) {\n  return 0;\n}\n"
        "protected int parseAll(string s) {\n  return 1;\n}\n",
        encoding="utf-8")
    (root / "tests" / "t7.n").write_text(
        "import pv.parse;\nvar a = pv.parse.parse(\"x\");\n"
        "var b = pv.parse.parseAll(\"x\");\n", encoding="utf-8")
    (root / "tests" / "t8.n").write_text(
        "import pv;\nvar c = pv.parse(\"x\");\n"
        "var d = pv.parseAll(\"x\");\n", encoding="utf-8")
    (root / "stdlib" / "other").mkdir()
    (root / "stdlib" / "other" / "mod.n").write_text(
        "class Helper {\n}\nprotected int Helper2(int x) { return x; }\n",
        encoding="utf-8")
    # A NESTED layout entry: stdlib/other/nested.n (module other.nested)
    # splits into submodules, and its homes are written relative to the
    # entry's own scope `other` -- bare `sibling` means other.sibling,
    # `nested.deep` means other.nested.deep -- exactly like the real
    # web.form entry spelling web.multipart_scan as `multipart_scan`.
    (root / "stdlib" / "other" / "nested").mkdir()
    (root / "stdlib" / "other" / "nested.n").write_text(
        "class Old {\n}\n", encoding="utf-8")
    (root / "stdlib" / "other" / "sibling.n").write_text(
        "class Sibling {\n}\n", encoding="utf-8")
    (root / "stdlib" / "other" / "nested" / "deep.n").write_text(
        "class Nested {\n}\n", encoding="utf-8")
    (root / "tests" / "u4.n").write_text(
        "import other.mod;\nvar h = Helper();\n", encoding="utf-8")
    (root / "tests" / "u5.n").write_text(
        "import other.*;\nclass Thing {\n  Helper h;\n}\n", encoding="utf-8")
    (root / "tests" / "u6.n").write_text(
        "import other.*;\nvar v = Helper2(1);\n", encoding="utf-8")
    (root / "tests" / "u7.n").write_text(
        "import other.sibling;\nvar s = Sibling();\n", encoding="utf-8")
    (root / "tests" / "u8.n").write_text(
        "import other.nested.deep;\nvar n = Nested();\n", encoding="utf-8")
    (root / "examples" / "e1.n").write_text(
        "import pv;\nvar w = pv.Widget();\n", encoding="utf-8")
    (root / "tools" / "srv.n.in").write_text(
        "import pv;\nvar w = Widget();\n", encoding="utf-8")
    layouts = root / "layouts.json"
    layouts.write_text(json.dumps({"pv": {
        "path": "stdlib/pv.n", "root": "pv",
        "moves": {"Widget": "pv.sub", "Gizmo": "pv.sub",
                  "Helper": "other.mod", "Helper2": "other.mod",
                  "parse": "pv.parse", "parseAll": "pv.parse"}},
        "wf": {"path": "stdlib/other/nested.n", "root": "nested",
               "moves": {"Sibling": "sibling",
                         "Nested": "nested.deep"}}}),
        encoding="utf-8")
    return root, layouts


def run_census(root, layouts, package):
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        census.main(["census", "--package", package,
                     "--root", str(root), "--layouts", str(layouts)])
    return buf.getvalue()


# 1. Per-file enumeration with the three-way split, area-relative paths,
# admitting-import list, and the totals line (the completion criterion reads
# this total: it must reach zero when the split lands). The examples/ and
# tools/ areas, `.n.in` templates included, count exactly like stdlib/ and
# tests/ -- the http wave's C1 shipped six broken examples this tool never
# looked at.
def test_census_enumerates_migrated_surface():
    root, layouts = stub_corpus()
    out = run_census(root, layouts, "pv")
    assert "  stdlib/consumer.n\n    imports: pv\n" \
           "    qualified moved: 1 (0 in strings) ['Widget']" in out
    assert "  tests/t1.n\n    imports: pv.*\n" \
           "    qualified moved: 1 (1 in strings) ['Widget']\n" \
           "    bare: Widget" in out
    assert "  examples/e1.n\n    imports: pv\n" \
           "    qualified moved: 1 (0 in strings) ['Widget']" in out
    assert "  tools/srv.n.in\n    imports: pv\n    bare: Widget" in out
    # t6.n is on the surface (it imports an admitting module and spells a
    # moved name), but only its end-state module-qualified call and the
    # bare upper bound: no `qualified moved:` line for it.
    assert "  tests/t6.n\n    imports: pv.sub\n    bare: Widget" in out
    assert "  tests/t6.n\n    imports: pv.sub\n    qualified" not in out
    assert "  tests/t7.n\n    imports: pv.parse\n" \
           "    bare: parse, parseAll" in out
    assert "  tests/t7.n\n    imports: pv.parse\n    qualified" not in out
    assert "  tests/t8.n\n    imports: pv\n" \
           "    qualified moved: 2 (0 in strings) ['parse', 'parseAll']" in out
    assert "TOTAL: 7 files, 5 qualified spellings " \
           "(1 inside string literals)" in out
    importerSurf = out.split("TOTAL:")[0]
    assert "stdlib/pv.n" not in importerSurf  # root file: no moved-name spellings
    assert "stdlib/pv/sub.n" not in importerSurf  # declaration home needs no import
    assert out.count("tools/srv.n.in") == 1  # not also on the transitive arm
    assert "tests/t2.n" not in out.split("transitive visibility")[0]


# 2. Transitive visibility: a file that spells a moved bare name with no
# admitting import compiles today only because transitive visibility happens
# to cover it (the web wave's pkg9 red), and breaks when the split retires
# that route. Those files get their own surface, listed apart from the
# importer surface. The arm is a review candidate list, not a verdict -- but
# prose and member access are not visibility, so comments and string
# literals are stripped and a dot-prefixed occurrence (`other.Widget()`)
# does not qualify (tests/t3.n); a file that declares the name itself
# (class Gizmo in tests/t4.n, or a C-style function head
# `protected static int Gizmo(int a)` in tests/t5.n) consumes no
# visibility of it either. An import that admits the name's home module
# covers it: the exact submodule (tests/u4.n `import other.mod;`), or a
# wildcard import when the home declares a class of that name
# (tests/u5.n `import other.*;` + Helper) -- a bare FREE function under a
# wildcard stays on the list (tests/u6.n, the spec 2.7 rule). Only a real
# bare call or type annotation (tests/t2.n) otherwise lands on the list.
def test_census_lists_transitive_surface():
    root, layouts = stub_corpus()
    out = run_census(root, layouts, "pv")
    assert "  tests/t2.n: bare: Widget" in out
    assert "  tests/u6.n: bare: Helper2" in out
    assert "TRANSITIVE: 2 files" in out
    assert "tests/t3.n" not in out  # comment/member/string mentions only
    assert "tests/t4.n" not in out  # declares Gizmo itself: no visibility used
    assert "tests/t5.n" not in out  # C-style declaration head: same
    assert "tests/u4.n" not in out  # exact home import covers the name
    assert "tests/u5.n" not in out  # wildcard covers home-declared class names


# 3. Admission rule: exact root, root wildcard, any submodule exact/wildcard,
# and the ancestor wildcard that lets `import web.*` reach web.form faces.
def test_admission_rule():
    assert census.admits("pv", "pv")
    assert census.admits("pv.*", "pv")
    assert census.admits("pv.sub", "pv")
    assert census.admits("pv.sub.*", "pv")
    assert census.admits("web.*", "web.form")
    assert not census.admits("web", "web.form")
    assert not census.admits("other", "pv")


# 4. The live layout's home convention, guarded against the real tree:
# `moves` homes are dotted module paths written relative to the directory
# the entry's source file lives in (the web entry's `web.router` and the
# web.form entry's `form.body` / bare `multipart_scan` follow one rule --
# stdlib/web/form.n drops its `web` scope), the same rule the census
# resolves to stdlib/<home>.n. Every landed split must therefore have
# each resolved home file exist and declare its moved names. Historical
# alternative entries (the `*_no_breaks`, `*_exception_*` proposal
# variants) are records, not live data, and are read by no tool. Pending
# waves are exempt until they land; drop each key from PENDING_SPLITS as
# its split commits.
PENDING_SPLITS = {"tensor": "Task 11 of the v0.13.18 plan"}


def test_landed_homes_exist_and_declare_their_names():
    layouts = json.loads(
        census.LAYOUTS_DEFAULT.read_text(encoding="utf-8"))
    failures = []
    for pkg in sorted(census.KEYS):
        if pkg in PENDING_SPLITS:
            continue
        for name, home in sorted(census._packageMoves(layouts, pkg).items()):
            path = census.REPO_ROOT / ("stdlib/%s.n"
                                       % home.replace(".", "/"))
            if not path.is_file():
                failures.append("%s: %s -> missing %s"
                                % (pkg, name, path.relative_to(
                                    census.REPO_ROOT).as_posix()))
                continue
            code = census._codeText(path.read_text(encoding="utf-8"))
            if not census._declares(code, name):
                failures.append("%s: %s not declared in %s"
                                % (pkg, name, home))
    assert not failures, "\n".join(failures)


# 5. Nested-entry scope: a layout entry for a package that lives inside
# another package (stdlib/other/nested.n, the real web.form shape) writes
# its homes relative to that entry's scope -- `sibling` is other.sibling,
# `nested.deep` is other.nested.deep. A file importing the resolved home
# already is the migration end state and must not land on the transitive
# arm because the layout spelled the home without its scope prefix
# (tests/u7.n, tests/u8.n).
def test_nested_entry_home_scope():
    root, layouts = stub_corpus()
    out = run_census(root, layouts, "wf")
    assert "TOTAL: 0 files" in out
    assert "TRANSITIVE: 0 files" in out
    assert "tests/u7.n" not in out
    assert "tests/u8.n" not in out


# 6. _codeText strips comments and string literals in ONE pass, each
# construct taking precedence over the other's delimiters: the `//` inside
# a URL string must not comment out the rest of the line (a bare moved-name
# call after the string would vanish and under-list the transitive arm --
# the exact consumer loss the arm exists to catch), a `"` inside a comment
# must not start a phantom string, and blanking must keep the line count
# so per-line reading stays aligned with the raw file.
def test_codetext_single_pass_stripping():
    src = ('var u = "http://x"; var w = Widget();\n'
           '/* block "quote\n more */ var z = Gizmo();\n'
           '// comment "phantom string\nvar y = Helper2();\n')
    code = census._codeText(src)
    assert "Widget" in code      # the // inside the string is not a comment
    assert "Gizmo" in code
    assert "Helper2" in code
    assert "http:" not in code   # string contents blanked
    assert "quote" not in code   # block comment blanked
    assert "phantom" not in code  # line comment blanked
    assert code.count("\n") == src.count("\n")


# 7. Own-file stale spellings: the package's own modules are exempt from
# the importer surface (a module never imports what it or its siblings
# declare), and that exemption also hides them from the migration check --
# when the tensor split landed, its root file's crossEntropyLoss comment
# kept pointing at `tensor.flatten` while the census reported a clean
# tree. The tool therefore lists old root-qualified `pkg.name` spellings
# found in the package's own files (the entry file and its submodule
# directory alike), with the qualified column's exclusions: import
# statements and the end-state `pkg.<home>.name` spelling. Like the
# transitive arm this is a review-candidate list, not a completion
# criterion.
def test_census_lists_own_file_stale_spellings():
    root, layouts = stub_corpus()
    out = run_census(root, layouts, "pv")
    assert "  stdlib/pv.n: Widget" in out
    assert "  stdlib/pv/sub.n: Widget" in out
    assert "OWN-MENTIONS: 2 files" in out
    # a clean own file is not listed:
    assert "stdlib/pv/parse.n" not in out


TESTS = [
    test_census_enumerates_migrated_surface,
    test_census_lists_transitive_surface,
    test_admission_rule,
    test_landed_homes_exist_and_declare_their_names,
    test_nested_entry_home_scope,
    test_codetext_single_pass_stripping,
    test_census_lists_own_file_stale_spellings,
]


def main():
    failures = 0
    for test in TESTS:
        try:
            test()
        except AssertionError as err:
            failures += 1
            print("FAIL %s: %s" % (test.__name__, err))
        except Exception as err:  #an unexpected crash is a failure too
            failures += 1
            print("ERROR %s: %r" % (test.__name__, err))
    verdict = "PASS" if failures == 0 else "FAIL"
    print("GATE stdlib_split_census_selftest: %s (%d tests, %d failed)"
          % (verdict, len(TESTS), failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
