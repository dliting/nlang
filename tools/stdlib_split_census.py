# stdlib_split_census.py -- per-package migration-surface census for the
# stdlib module split (docs/dev/stdlib_module_split_design.md). It merges the
# two review-phase prototypes (temp/t15_import_census.py import-shape counts,
# temp/t36_corpus_lists.py importer-filtered lists) under one definition each.
#
# Counting convention (state it before comparing numbers -- spec 2.6 quotes
# "importer file counts", a different and larger count):
#   migration surface = files that BOTH carry an import admitting the package
#     (root exact `import pkg;`, root wildcard `import pkg.*;`, any submodule
#     exact/wildcard, or the ancestor wildcard `web.*` admitting `web.form`)
#     AND spell a name the layout moves out of that package root. The census
#     completion criterion is this surface reaching zero for a package.
#   qualified     occurrences of `pkg.name` where name is moved (word-
#                 boundary over the RAW text, so comment mentions count --
#                 the same reading the diagnostics rewrite walk uses);
#   in strings    of those, the ones inside double-quoted string literals:
#                 pinned diagnostic texts, rewritten together with native
#                 Raise() texts;
#   bare          moved names appearing as words anywhere (also inside the
#                 qualified spellings): an upper bound by design, since only
#                 unqualified uses need the new import.
# The package's own source file is excluded from its own census. Areas
# scanned: stdlib/ and tests/ under --root. Moved names read the "moves"
# dicts of tools/stdlib_split_layouts.json (the layout source of truth),
# never a hard-coded list.
# Run:
#   python -I -X utf8 tools/stdlib_split_census.py                 (all seven)
#   python -I -X utf8 tools/stdlib_split_census.py --package json  (per file)

import io
import json
import re
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[1]
LAYOUTS_DEFAULT = REPO_ROOT / "tools" / "stdlib_split_layouts.json"
AREAS = ("stdlib", "tests")

# Import statement shape; also read by stdlib_module_layout.py's --tree mode.
IMPORT = re.compile(r"^\s*import\s+([A-Za-z_][A-Za-z_0-9.]*?)\s*(\.\*)?\s*;",
                    re.M)

# The seven packages of this wave, each mapped to the layout entry in
# stdlib_split_layouts.json whose "moves" dict lists its out-of-root names.
KEYS = {"json": "json", "net": "net", "web": "web", "web.form": "form",
        "regex": "regex", "http": "http", "tensor": "tensor"}


def admits(importPath, pkg):
    """Imports that put pkg's modules on the importer's face."""
    if importPath == pkg or importPath == pkg + ".*":
        return True
    if importPath.startswith(pkg + "."):
        return True
    # ancestor wildcard: web.* admits web.form.*
    head = pkg.split(".")[0]
    return importPath == head + ".*"


def _packageMoves(layouts, pkg):
    """The moved-name map of one package, read from its layout entry."""
    entry = layouts.get(KEYS.get(pkg, pkg))
    return entry["moves"] if entry and "moves" in entry else {}


def _scan(root, layouts, pkg):
    """Yield (posix, imports, movedQual, qualStrings, bare) per surface file
    of `pkg`, in stdlib-then-tests path order, package's own file excluded."""
    moves = _packageMoves(layouts, pkg)
    importPath = pkg
    own = "stdlib/%s.n" % pkg.replace(".", "/")
    qual = re.compile(r"\b%s\.(\w+)" % re.escape(importPath))
    for area in AREAS:
        for path in sorted((root / area).rglob("*.n")):
            posix = path.relative_to(root).as_posix()
            if posix == own:
                continue
            text = io.open(path, encoding="utf-8", errors="replace").read()
            imports = set("%s%s" % (m.group(1), m.group(2) or "")
                          for m in IMPORT.finditer(text))
            rel = sorted(i for i in imports if admits(i, pkg))
            if not rel:
                continue
            movedQual = [m.group(1) for m in qual.finditer(text)
                         if m.group(1) in moves]
            strings = re.findall(r'"[^"\n]*"', text)
            qualStrings = sum(1 for s in strings
                              for m in qual.finditer(s)
                              if m.group(1) in moves)
            bare = sorted(set(n for n in moves
                              if re.search(r"\b%s\b" % re.escape(n), text)))
            if not movedQual and not bare:
                continue
            yield posix, rel, movedQual, qualStrings, bare


def census_package(root, layouts, pkg, out=print):
    """Print the per-file migration-surface enumeration for one package."""
    out("== %s (%d moved names)" % (pkg, len(_packageMoves(layouts, pkg))))
    totalQual = totalQualStrings = files = 0
    for posix, rel, movedQual, qualStrings, bare in _scan(root, layouts, pkg):
        files += 1
        totalQual += len(movedQual)
        totalQualStrings += qualStrings
        out("  %s" % posix)
        out("    imports: %s" % ", ".join(rel))
        if movedQual:
            out("    qualified moved: %d (%d in strings) %s"
                % (len(movedQual), qualStrings, sorted(set(movedQual))))
        if bare:
            out("    bare: %s" % ", ".join(bare))
    out("  TOTAL: %d files, %d qualified spellings "
        "(%d inside string literals)" % (files, totalQual, totalQualStrings))
    out("")


def main(argv):
    argv = argv[1:]
    root = Path(".")
    layoutsPath = LAYOUTS_DEFAULT
    package = None
    index = 0
    while index < len(argv):
        flag = argv[index]
        if flag in ("--root", "--layouts"):
            index += 1
            value = Path(argv[index])
            if flag == "--root":
                root = value
            else:
                layoutsPath = value
        elif flag == "--package":
            index += 1
            package = argv[index]
        else:
            sys.stderr.write("unknown argument %r\n" % flag)
            return 2
        index += 1
    layouts = json.loads(Path(layoutsPath).read_text(encoding="utf-8"))
    if package:
        census_package(root, layouts, package)
    else:
        for pkg in sorted(KEYS):
            census_package(root, layouts, pkg)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
