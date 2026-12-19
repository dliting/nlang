# check_source_size_test.py -- self-test corpus for the guard's
# signature detection and scan scope. Pins the separator rule the span
# heuristic depends on: a pointer/reference return may bind its * or &
# to either side ("Ret *Name(" is the repo's prevailing definition
# style and MUST be measured; a miss here silently exempts a whole
# function family from the <=50-line rule). Also pins the scan roots
# (src, include, the tools/ Python files and the stdlib .n sources),
# the file-only carve-out for .py and .n (the column-0 brace heuristic
# is C++-shaped; a .n member function may span hundreds of lines by
# design), the allowlist's per-file "maxLines" pin (a ceiling that only
# ever goes down; a finding over the pin names the length and the pin),
# and the tests/e2e corpus staying outside the sweep. The numbered
# blocks run at import in both run modes; the pytest-shaped blocks
# (12-15) additionally run under pytest, and the __main__ block at the
# bottom plays the test runner for a direct run. Run either way:
#   python check_source_size_test.py
#   pytest tools/source_size_guard/check_source_size_test.py
# Verdict line: "GATE source_size_guard_selftest: PASS" (or FAIL),
# exit code follows. Per the ctest-override lesson the sentinel is
# computed from the assertions themselves, never printed unconditionally.

import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from check_source_size import check_file, function_spans, scanned_files


def make_unit(signature, body_lines):
    """A synthetic column-0 definition: signature, brace within 4 lines,
    body, closing brace."""
    return ([signature, "{"] + body_lines + ["}"])


def spans_of(lines):
    return list(function_spans(lines))


failures = []

def expect(label, lines, want_name, want_start, want_length):
    got = [(n, s, l) for n, s, l in spans_of(lines) if n == want_name]
    if len(got) != 1:
        failures.append("%s: expected exactly one span for %r, got %r"
                        % (label, want_name, got))
        return
    _, start, length = got[0]
    if start != want_start or length != want_length:
        failures.append("%s: expected (start %d, length %d), got (%d, %d)"
                        % (label, want_start, want_length, start, length))


def expect_absent(label, lines, want_name):
    got = [n for n, _, _ in spans_of(lines) if n == want_name]
    if got:
        failures.append("%s: %r must not be detected, got spans %r"
                        % (label, want_name, got))


def check(condition, message):
    """Raise on failure so both run modes see the verdict: pytest turns
    the AssertionError into a red test, and the __main__ block at the
    bottom folds the same exceptions into the failure list the sentinel
    is computed from. The legacy expect()/expect_absent() corpus blocks
    (1-11 below) run at import; on failure their sys.exit aborts the
    session during collection, so under pytest they surface only as a
    collection error, never as per-test red."""
    if not condition:
        raise AssertionError(message)


# 1. THE HOLE: pointer return glued to the qualified name — the repo's
# prevailing definition style. Must be detected with the exact span.
expect("glued-pointer-qualified",
       make_unit("SnField *ExprResolveAccessor::ResolveIt(",
                 ["    return nullptr;"]),
       "ExprResolveAccessor::ResolveIt", 1, 4)

# 2. Plain value return keeps working.
expect("plain-qualified",
       make_unit("void Builder::Emit(const SnField &f)",
                 ["    (void)f;"]),
       "Builder::Emit", 1, 4)

# 3. Star bound to the return type instead (historical style).
expect("star-on-return-type",
       make_unit("static const char* Pick(const std::string &name)",
                 ["    return name.c_str();"]),
       "Pick", 1, 4)

# 4. Reference return glued to the name.
expect("reference-glued",
       make_unit("SnField &Pool::At(size_t i)",
                 ["    return m_Items[i];"]),
       "Pool::At", 1, 4)

# 5. Rvalue-reference return.
expect("rvalue-ref",
       make_unit("std::string &&Sink::Take()",
                 ["    return std::move(m_S);"]),
       "Sink::Take", 1, 4)

# 6. Spaces on both sides of the star.
expect("star-both-sides",
       make_unit("SnField * Resolver::Find(const std::string &n)",
                 ["    return nullptr;"]),
       "Resolver::Find", 1, 4)

# 7. Declarations (semicolon head) stay invisible.
expect_absent("declaration-skipped",
              ["SnField *Pool::At(size_t i);"],
              "Pool::At")

# 8. Keyword heads never phantom-match even with the wider separator.
expect_absent("namespace-head",
              ["namespace nlang", "{", "}"],
              "nlang")
expect_absent("if-head",
              ["if (ready)", "{", "    Run();", "}"],
              "ready")

# 9. An ALL-CAPS X-macro invocation stays invisible.
expect_absent("x-macro-invocation",
              ["OPCODE_LIST(X)"],
              "OPCODE_LIST")

# 10. Overloads of one name are measured separately (span ordering).
overloads = (
    ["SnField *Pool::Get(int i)", "{", "    return nullptr;", "}",
     "SnField *Pool::Get(const std::string &n)", "{",
     "    return nullptr;", "}"])
got = [(n, s, l) for n, s, l in spans_of(overloads) if n == "Pool::Get"]
if len(got) != 2 or [s for _, s, _ in got] != [1, 5]:
    failures.append("overloads: expected two spans starting 1 and 5, got %r"
                    % (got,))

# 11. Scan scope and the documented .py carve-out: a Python file under
# the tools/ root must be scanned (the 500-line file bound now covers
# tools/), and must be reported for the file-line rule ONLY. The
# column-0 brace heuristic is C++-shaped, so on this 501-line file the
# longish() def would measure a 500-line phantom span -- a function
# violation must never fire for .py (the guard header's
# documented-limits paragraph keeps the Python signature regex out of
# scope instead).
with tempfile.TemporaryDirectory() as scratch:
    scope_repo = Path(scratch)
    (scope_repo / "src").mkdir()
    (scope_repo / "tools").mkdir()
    (scope_repo / "src" / "tiny.h").write_text("#pragma once\n",
                                               encoding="utf-8")
    big_py = scope_repo / "tools" / "big.py"
    big_py.write_text("import sys\ndef longish():\n    value = {\n"
                      + "    # pad\n" * 497 + "}\n", encoding="utf-8")
    scanned = sorted(p.relative_to(scope_repo).as_posix()
                     for p in scanned_files(scope_repo))
    if "tools/big.py" not in scanned:
        failures.append("scope: scanned_files must yield tools/big.py, "
                        "got %r" % scanned)
    else:
        found = check_file(big_py, scope_repo, {})
        if found != ["tools/big.py: file has 501 lines (> 500)"]:
            failures.append("scope: tools/big.py must yield exactly the "
                            "file-line violation, got %r" % (found,))

# 12-15. The stdlib arm and the maxLines pin (spec 2026-12-09 stdlib
# module split, D-4): the stdlib package sweep -- top-level units, each
# unit's sub-module dirs, and third-level members (gate_freshness's
# three-arm STDLIB_SOURCE_PATTERNS shape) -- joins the file-length
# rule, the allowlist's optional "maxLines" pins a per-file ceiling
# that only ever goes down, and the tests/ e2e corpus stays outside the
# sweep. Unlike blocks 1-11 these are pytest-shaped (check() raises),
# so pytest reports each red on its own; the __main__ block at the
# bottom folds the same verdicts into the sentinel for direct runs.


def test_stdlib_source_files_are_scanned():
    #stdlib/*.n, stdlib/*/*.n and stdlib/*/*/*.n join the file-length
    #rule; a .n file
    #never trips the function-span rule (member functions spanning
    #hundreds of lines are normal there). The col-0 brace-shaped
    #"handler" below would phantom-fire the <=50-line span rule if the
    #suffix gate ever regressed.
    with tempfile.TemporaryDirectory() as scratch:
        repo = Path(scratch)
        (repo / "stdlib" / "web").mkdir(parents=True)
        top = repo / "stdlib" / "big.n"
        # 1 signature line + 499 body lines + 1 col-0 close = 501 lines
        # and one 501-line phantom span.
        top.write_text("handler() {\n" + "    pass\n" * 499 + "}\n",
                       encoding="utf-8")
        sub = repo / "stdlib" / "web" / "huge.n"
        sub.write_text("# pad\n" * 501, encoding="utf-8")
        # A third-level member (the D-8 depth this split wave created:
        # web/form/body.n): a two-level sweep silently lets it through.
        (repo / "stdlib" / "web" / "form").mkdir(parents=True)
        deep = repo / "stdlib" / "web" / "form" / "deep.n"
        deep.write_text("# pad\n" * 501, encoding="utf-8")
        scanned = sorted(p.relative_to(repo).as_posix()
                         for p in scanned_files(repo))
        check("stdlib/big.n" in scanned and "stdlib/web/huge.n" in scanned,
              "scanned_files must yield both stdlib globs, got %r" % scanned)
        check("stdlib/web/form/deep.n" in scanned,
              "scanned_files must yield the third-level stdlib glob, "
              "got %r" % scanned)
        found = check_file(deep, repo, {})
        check(found == ["stdlib/web/form/deep.n: file has 501 lines (> 500)"],
              "a third-level .n member must yield exactly the file-line "
              "violation, got %r" % (found,))
        found = check_file(top, repo, {})
        check(found == ["stdlib/big.n: file has 501 lines (> 500)"],
              "a .n file must yield exactly the file-line violation, "
              "got %r" % (found,))
        found = check_file(sub, repo, {})
        check(found == ["stdlib/web/huge.n: file has 501 lines (> 500)"],
              "the sub-module .n must yield exactly the file-line "
              "violation, got %r" % (found,))


def test_max_lines_cap_pins_a_file_even_under_the_default_cap():
    #an allowlist entry with "maxLines": 400 reds a 450-line file that
    #the 500-line rule alone would pass: the cap is only-ever-downward,
    #and the entry must not read as a whole-file exemption.
    with tempfile.TemporaryDirectory() as scratch:
        repo = Path(scratch)
        (repo / "stdlib").mkdir(parents=True)
        pinned = repo / "stdlib" / "pinned.n"
        pinned.write_text("# pad\n" * 450, encoding="utf-8")
        by_file = {"stdlib/pinned.n": [
            {"path": "stdlib/pinned.n", "maxLines": 400,
             "reason": "test stub: a pin below the default cap"}]}
        found = check_file(pinned, repo, by_file)
        check(found == ["stdlib/pinned.n: file has 450 lines (> 400)"],
              "the maxLines pin must red an under-default-cap file "
              "naming both numbers, got %r" % (found,))


def test_max_lines_cap_below_current_length_is_a_finding():
    #a 600-line file whose entry says maxLines=500 is a finding naming
    #both numbers -- and a file exactly at its pin stays clean: the pin
    #is a ceiling (the seven stdlib baseline entries sit at their
    #measured sizes, so a >= comparison would redden the whole arm).
    with tempfile.TemporaryDirectory() as scratch:
        repo = Path(scratch)
        (repo / "stdlib").mkdir(parents=True)
        over = repo / "stdlib" / "over.n"
        over.write_text("# pad\n" * 600, encoding="utf-8")
        at_pin = repo / "stdlib" / "at_pin.n"
        at_pin.write_text("# pad\n" * 420, encoding="utf-8")
        by_file = {"stdlib/over.n": [
                       {"path": "stdlib/over.n", "maxLines": 500,
                        "reason": "test stub: pin at the default cap"}],
                   "stdlib/at_pin.n": [
                       {"path": "stdlib/at_pin.n", "maxLines": 420,
                        "reason": "test stub: pin at the file's own size"}]}
        found = check_file(over, repo, by_file)
        check(found == ["stdlib/over.n: file has 600 lines (> 500)"],
              "a file over its maxLines pin must be a finding naming "
              "both numbers, got %r" % (found,))
        found = check_file(at_pin, repo, by_file)
        check(found == [],
              "a file exactly at its pin must stay clean, got %r"
              % (found,))


def test_stdlib_corpus_files_are_not_scanned():
    #tests/e2e/*.n stays outside the sweep: corpus length is a property
    #of the test's content, not maintainability debt. The stdlib anchor
    #in the same stub keeps the negative half honest (a sweep yielding
    #nothing would also yield no corpus file).
    with tempfile.TemporaryDirectory() as scratch:
        repo = Path(scratch)
        (repo / "stdlib").mkdir(parents=True)
        (repo / "tests" / "e2e").mkdir(parents=True)
        (repo / "stdlib" / "seen.n").write_text("# unit\n",
                                                 encoding="utf-8")
        corpus = repo / "tests" / "e2e" / "corpus.n"
        corpus.write_text("# pad\n" * 501, encoding="utf-8")
        scanned = sorted(p.relative_to(repo).as_posix()
                         for p in scanned_files(repo))
        check("stdlib/seen.n" in scanned,
              "the stdlib anchor must be in the sweep, got %r" % scanned)
        check("tests/e2e/corpus.n" not in scanned,
              "the tests/e2e corpus must stay outside the sweep, got %r"
              % scanned)

# The four pytest-shaped blocks above have no runner when this file is
# executed directly, so this block plays that runner: it folds their
# verdicts into the shared failure list before the sentinel is
# computed, keeping the sentinel computed from every assertion in the
# corpus in both run modes. Under pytest this module is imported (the
# blocks above run, this one is skipped by the __main__ guard) and
# pytest itself runs the test_* functions.
if __name__ == "__main__":
    for test in (test_stdlib_source_files_are_scanned,
                 test_max_lines_cap_pins_a_file_even_under_the_default_cap,
                 test_max_lines_cap_below_current_length_is_a_finding,
                 test_stdlib_corpus_files_are_not_scanned):
        try:
            test()
        except AssertionError as err:
            failures.append("%s: %s" % (test.__name__, err))

if failures:
    print("source_size_guard selftest: %d failure(s)" % len(failures))
    for f in failures:
        print("  " + f)
    print("GATE source_size_guard_selftest: FAIL")
    sys.exit(1)
print("GATE source_size_guard_selftest: PASS")
