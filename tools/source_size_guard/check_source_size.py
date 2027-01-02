r"""check_source_size.py -- repository source-size guard.

Rules (spec 2026-09-25 maintainability refactor; the stdlib arm and the
maxLines pin: spec 2026-12-09 stdlib module split, D-4):
  * every scanned file is <= 500 lines, or <= the per-file "maxLines"
    pin registered in the allowlist when one exists (pins only ever go
    down);
  * every C++ function definition is <= 50 lines, where a definition
    starts at a column-0 signature line and ends at the next column-0
    "}".

Scan roots: src/ and include/ (*.cpp/*.h) plus tools/ (*.py) and
stdlib/ (*.n at every depth: stdlib/*.n, stdlib/*/*.n and stdlib/*/*/*.n
-- the shape of gate_freshness.STDLIB_SOURCE_PATTERNS, the sources the
stdlib packages compile). tools/ and stdlib/ carry the file-length rule
only -- see the documented limits below.
Excluded from scanning: src/compiler/generated/, src/3rdparty/, and
the tests/ e2e corpus (a corpus file's length is a property of the
test's content, not maintainability debt).
Allowlist (allowlist.json, same directory): entries
  {"path": "src/vm/VmExecutor.cpp", "function": "ExecuteFunction", "reason": "..."}
skip one function's span rule; entries without BOTH "function" and
"maxLines" skip the whole file's both rules; an integer
  {"path": "stdlib/http.n", "maxLines": 2106, "reason": "..."}
instead pins that file's length ceiling (over the pin is a finding
naming the length and the pin). Pins are only ever lowered or retired
-- the pre-split stdlib baselines sit at the measured file sizes and
each package split lowers its entry, so "split done" stays a
gate-checkable fact. Every entry MUST carry a non-empty reason.

Detection heuristics (documented limits): signatures that end with
"= default;" / "= delete;" / ";" before any "{" are skipped; one-line
definitions are treated as zero-length. The gap between the return
type and the name admits * / & on either side ("Ret *Name(" is the
repo's prevailing pointer-return style and must be measured; the
historical \s+-only separator silently exempted that whole family).
Column-0 style is the repo's prevailing layout; deviations miscount in
BOTH directions -- indented definitions are invisible to the function
rule (undercount), while unbraced col-0 constructs can swallow text up
to the next col-0 "}" (overcount), and a signature whose "{" sits more
than 4 lines down is measured from the 4th line (short by the
difference). The allowlist is the escape hatch for both directions,
and reasons keep it honest. check_source_size_test.py pins the
separator rule. The heuristic is C++-shaped, so .py and .n files are
file-length-checked only -- a Python signature regex is out of scope,
which check_source_size_test.py block 11 pins (a .py full of
brace-shaped text must still yield only the file-line violation), and
a .n member function may span hundreds of lines by design, which the
stdlib tests pin the same way.

Overloads: spans are yielded in order of appearance, so each overload
of a repeated name (e.g. the Access family) is measured separately; an
allowlist entry exempts every same-name function in that one file.

Exit 0 = clean; exit 1 = violations (listed); exit 2 = usage errors.
"""
import json
import re
import sys
from pathlib import Path

FILE_MAX_LINES = 500
FUNC_MAX_LINES = 50
# The function-span rule's suffix scope: the col-0 brace heuristic is
# C++-shaped, so only C++ suffixes enter it (.py and .n files stop at
# the file-length check in check_file).
FUNC_RULE_SUFFIXES = (".cpp", ".h", ".hpp")
SKIP_DIRS = ("generated", "3rdparty")
KEYWORDS = ("if", "for", "while", "switch", "return", "else", "namespace",
            "class", "struct", "enum", "using", "throw", "new", "delete",
            "do", "try", "catch", "extern", "template", "public", "private",
            "protected", "operator")
SIG_RE = re.compile(
    r"^(?:static\s+|constexpr\s+|inline\s+|virtual\s+|explicit\s+)*"
    r"(?:[A-Za-z_][A-Za-z0-9_:,<>\s&*]*?[\s*&]+)?"
    r"((?:[A-Za-z_][A-Za-z0-9_]*::)+~?[A-Za-z_][A-Za-z0-9_]*"
    r"|[A-Za-z_][A-Za-z0-9_]*)\s*\(")


def scanned_files(repo: Path):
    for sub in ("src", "include"):
        for p in sorted((repo / sub).rglob("*.[ch]pp")) \
               + sorted((repo / sub).rglob("*.h")):
            parts = p.relative_to(repo).parts
            if any(d in SKIP_DIRS for d in parts):
                continue
            yield p
    # tools/ Python files carry the file-length rule only (check_file).
    for p in sorted((repo / "tools").rglob("*.py")):
        parts = p.relative_to(repo).parts
        if any(d in SKIP_DIRS for d in parts):
            continue
        yield p
    # stdlib .n sources carry the file-length rule only: the recursive
    # sweep the stdlib packages compile (gate_freshness's
    # STDLIB_SOURCE_PATTERNS shape -- top-level units, each unit's
    # sub-module directories, and third-level members like
    # web/form/body.n). The function-span rule never applies to
    # .n, which check_file's suffix gate enforces.
    for p in sorted((repo / "stdlib").glob("*.n")) \
           + sorted((repo / "stdlib").glob("*/*.n")) \
           + sorted((repo / "stdlib").glob("*/*/*.n")):
        parts = p.relative_to(repo).parts
        if any(d in SKIP_DIRS for d in parts):
            continue
        yield p


def function_spans(lines):
    """Yields (name, start_line_1based, length) for column-0 definitions."""
    i = 0
    in_block_comment = False
    while i < len(lines):
        line = lines[i]
        # Skip block-comment regions: prose like "position (pinned)" in a
        # header comment matches the signature regex and creates phantom
        # functions. Enter on "/*" without a same-line close, exit on "*/".
        if in_block_comment:
            if "*/" in line:
                in_block_comment = False
            i += 1
            continue
        if line.lstrip().startswith("/*"):
            if "*/" not in line:
                in_block_comment = True
            i += 1
            continue
        m = SIG_RE.match(line)
        if m and not line.lstrip().startswith(tuple(k + " " for k in KEYWORDS)) \
           and not line.startswith("//") \
           and not m.group(1).isupper():  # ALL_CAPS = X-macro invocation, not a function
            name = m.group(1)
            # Skip declarations and defaulted/deleted definitions: find the
            # first of ";" or "{" within the next 5 lines (5, not 4 — a
            # 5-line signature is a common declaration shape in the
            # launcher headers, and the break-on-"{" keeps a definition
            # whose "{" sits that deep a definition).
            head = line
            j = i
            while "{" not in head and j < min(i + 5, len(lines)) - 1:
                j += 1
                head += lines[j]
            if ";" in head and "{" not in head.split(";")[0]:
                i += 1
                continue
            # Span ends at the next column-0 closing brace.
            k = j
            while k < len(lines) and not lines[k].startswith("}"):
                k += 1
            yield (name, i + 1, (k - i + 1) if k < len(lines) else 0)
            i = k + 1 if k < len(lines) else i + 1
        else:
            i += 1


def check_file(p: Path, repo: Path, by_file):
    """Violations for one scanned file: the file-length rule for every
    scanned suffix, plus the function-span rule for C++ only (the
    column-0 brace heuristic is not a Python or .n parser, so .py and
    .n files stop after the file-length check). An allowlist entry
    without BOTH "function" and "maxLines" exempts the whole file from
    both rules; an integer "maxLines" instead pins a per-file length
    ceiling (the strictest pin wins if a file ever carries two)."""
    rel = p.relative_to(repo).as_posix()
    entries = by_file.get(rel, [])
    file_exempt = any("function" not in e and "maxLines" not in e
                      for e in entries)
    lines = p.read_text(encoding="utf-8", errors="replace").splitlines()
    out = []
    cap = min((e["maxLines"] for e in entries if "maxLines" in e),
              default=FILE_MAX_LINES)
    if not file_exempt and len(lines) > cap:
        out.append(f"{rel}: file has {len(lines)} lines (> {cap})")
    if file_exempt or p.suffix not in FUNC_RULE_SUFFIXES:
        return out
    exempt_funcs = {e["function"] for e in entries if "function" in e}
    for name, start, length in function_spans(lines):
        if name in exempt_funcs or f"{rel}::{name}" in exempt_funcs:
            continue
        if length > FUNC_MAX_LINES:
            out.append(
                f"{rel}:{start}: function {name} spans {length} lines (> {FUNC_MAX_LINES})")
    return out


def _no_duplicate_keys(pairs):
    #JSON overwrites duplicate keys SILENTLY: an entry whose keys
    #duplicate loses one side (a whole file exemption can vanish with
    #no change to the exempted file). The guard refuses the config.
    seen = set()
    for key, _ in pairs:
        assert key not in seen, f"allowlist key {key!r} duplicated: {pairs}"
        seen.add(key)
    return dict(pairs)


def main():
    here = Path(__file__).resolve().parent
    repo = here.parent.parent
    allow = json.loads((here / "allowlist.json").read_text(encoding="utf-8"),
                       object_pairs_hook=_no_duplicate_keys)
    by_file = {}
    for e in allow:
        assert e.get("reason", "").strip(), f"allowlist entry without reason: {e}"
        by_file.setdefault(e["path"], []).append(e)

    violations = []
    for p in scanned_files(repo):
        violations.extend(check_file(p, repo, by_file))

    if violations:
        print(f"source-size guard: {len(violations)} violation(s)")
        for v in violations:
            print("  " + v)
        sys.exit(1)
    print("source-size guard: clean")


if __name__ == "__main__":
    main()
