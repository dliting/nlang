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
#     completion criterion is two zero readings, not one: the QUALIFIED
#     column reaching zero (every stale `pkg.name` spelling migrated -- the
#     per-file bare column can never reach zero, because after the split the
#     intended end state is an admitted submodule import plus a bare name,
#     which is exactly what that column enumerates), and the transitive arm
#     below reaching empty (or every hit reviewed and ruled a false
#     positive).
#   qualified     occurrences of `pkg.name` where name is moved (word-
#                 boundary over the RAW text, so comment mentions count --
#                 the same reading the diagnostics rewrite walk uses),
#                 except in `import` statements (they spell module paths,
#                 not call sites) and except the module-qualified end
#                 state `pkg.<home>.name`, not counted even when its
#                 leading segment spells a moved word
#                 (`json.parse.parse(text)`);
#   in strings    of those, the ones inside double-quoted string literals:
#                 pinned diagnostic texts, rewritten together with native
#                 Raise() texts;
#   bare          moved names appearing as words anywhere (also inside the
#                 qualified spellings): an upper bound by design, since only
#                 unqualified uses need the new import.
# The package's own modules are exempt where the exemption is real: a
# submodule never needs an import for the name it declares. Areas scanned:
# stdlib/, tests/, examples/ and tools/ under --root, `.n.in` configure
# templates included -- the http wave's C1 (six broken examples outside the
# old stdlib+tests scope) is why the whole repo's .n corpus is one surface.
# Files that spell a moved name bare WITHOUT any admitting import land on a
# second, separate transitive-visibility surface: they compile today only
# because transitive visibility happens to cover them (the web wave's pkg9
# red), and a fresh import is what fixes them. This arm reads code text only
# (comments and string literals stripped), ignores dot-prefixed member
# access, same-file declarations and names whose home module the file
# already imports (a wildcard import of the home's package covers bare class
# names but not bare free functions, the spec 2.7 table), so it stays a
# short review-candidate list rather than drowning in prose; resolving which
# candidates truly need the import is the compiler's job, so a non-empty arm
# is triaged by the editor, not auto-cleared. The package's own modules are
# exempt from the importer surface even where they DO spell the old root
# form -- a module never imports what it or its siblings declare -- and the
# same exemption hides them from the migration check, so stale prose inside
# them drifts silently (the tensor root file's crossEntropyLoss comment kept
# spelling `tensor.flatten` after the split shipped, while the census
# reported a clean tree). A third arm lists the old `pkg.name` spellings
# found in the package's own files -- the entry file and its submodule
# directory -- under the qualified column's exclusions; like the transitive
# arm it is a review-candidate list, not a completion criterion.
# Moved names read the "moves"
# dicts of tools/stdlib_split_layouts.json (the layout source of truth),
# never a hard-coded list; homes are dotted module paths relative to the
# entry's own scope (the nested web.form entry spells web.multipart_scan
# as the bare `multipart_scan`), resolved to qualified paths on read.
# Run:
#   python -I -X utf8 tools/stdlib_split_census.py                 (all seven)
#   python -I -X utf8 tools/stdlib_split_census.py --package json  (per file)

import io
import itertools
import json
import re
import sys
from pathlib import Path, PurePosixPath

REPO_ROOT = Path(__file__).resolve().parents[1]
LAYOUTS_DEFAULT = REPO_ROOT / "tools" / "stdlib_split_layouts.json"
AREAS = ("stdlib", "tests", "examples", "tools")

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


def _packageScope(entry):
    """The dotted module scope a layout entry's homes are written
    against: the parent of the entry's source file below stdlib/, so
    stdlib/web/form.n has scope `web` and a stdlib-root file has none."""
    parts = PurePosixPath(entry["path"]).parent.parts
    if parts and parts[0] == "stdlib":
        parts = parts[1:]
    return ".".join(parts)


def _packageMoves(layouts, pkg):
    """The moved-name map of one package with homes resolved to fully
    qualified dotted module paths (the layout writes them relative to the
    entry's scope -- web.form spells web.multipart_scan as the bare
    `multipart_scan`; see _packageScope)."""
    entry = layouts.get(KEYS.get(pkg, pkg))
    if not entry:
        return {}
    scope = _packageScope(entry)
    return {name: (scope + "." + home if scope else home)
            for name, home in entry.get("moves", {}).items()}


def _areaFiles(root, area):
    """Every census-scanned source under one area: `.n` plus `.n.in`
    configure templates, in path order."""
    return itertools.chain(sorted((root / area).rglob("*.n")),
                           sorted((root / area).rglob("*.n.in")))


def _bareNames(moves, text):
    return sorted(n for n in moves
                  if re.search(r"\b%s\b" % re.escape(n), text))


def _codeText(text):
    """The text with comments and string literals blanked out in ONE
    pass, so neither construct's delimiters leak into the other: the
    `//` of a URL string is not a comment start (a regex line-comment
    pass first would blank the rest of the line and drop real code --
    under-listing the transitive arm), and a `"` inside a comment is
    not a string start. Blanking keeps every newline so per-line
    reading stays aligned with the raw file; string literals stay
    single-line (the regex convention this tool has always used)."""
    out = []
    i, n = 0, len(text)
    while i < n:
        if text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append("".join(c if c == "\n" else " "
                               for c in text[i:j]))
            i = j
        elif text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j  # keep the newline itself
            out.append(" " * (j - i))
            i = j
        elif text[i] == '"':
            j = i + 1
            while j < n and text[j] not in '"\n':
                j += 1
            j = min(j + 1, n)  # consume the closing quote if any
            out.append(" " * (j - i))
            i = j
        else:
            out.append(text[i])
            i += 1
    return "".join(out)


# A declaration of the name in the same file means its bare occurrences
# resolve locally, consuming no visibility of the moved name -- test corpora
# routinely declare their own `class App`. Two declaration shapes: the
# keyword form (class/enum/interface) and the C-style head of a function or
# method (`[modifiers] ReturnType name(`), which the language's free
# functions, methods and ctors-adjacent heads all start a line with. The
# modifier set is the grammar's (nlang.y AccessType + NodeFlag: the
# access keywords plus const/static/virtual/native -- a native binding's
# head, `protected native int _tcpAccept(int handle, ...)`, is exactly the
# shape the net package homes declare).
_MODS = r"(?:(?:public|protected|private|static|const|virtual|native)\s+)*"


def _declares(code, name):
    esc = re.escape(name)
    return (re.search(r"(?m)^\s*" + _MODS +
                      r"(?:class|function|func|enum|interface)\s+%s\b" % esc,
                      code)
            or re.search(r"(?m)^\s*" + _MODS +
                         r"[A-Za-z_][\w<>\[\],]*\s+%s\s*\(" % esc,
                         code)) is not None


def _bareUses(moves, text):
    """Moved names spelled in code (not comments/strings) at a position an
    unqualified use would occupy: `other.Name` member access and a
    same-file declaration are excluded -- neither consumes visibility of
    the moved name."""
    code = _codeText(text)
    return sorted(n for n in moves
                  if re.search(r"(?<![.\w])%s\b" % re.escape(n), code)
                  and not _declares(code, n))


def _endState(moves, importPath, text, m):
    """Whether the qualified match `pkg.X` at m is the full module-qualified
    call `pkg.<home>.name` rather than a stale root spelling: X also opens
    some moved name's home path, and the text right after m completes that
    path plus the name itself -- the json wave's `json.parse.parse(text)`,
    where the moved free function `parse` lives in the module `json.parse`
    and the module segment spells a moved name too."""
    prefix = importPath + "."
    seg = m.group(1)
    rest = text[m.end():]
    for name, home in moves.items():
        if not home.startswith(prefix):
            continue
        tail = home[len(prefix):].split(".")
        if tail[0] != seg:
            continue
        if re.match(r"\.%s\b" % re.escape(".".join(tail[1:] + [name])),
                    rest):
            return True
    return False


def _scan(root, layouts, pkg):
    """Yield (posix, imports, movedQual, qualStrings, bare) per surface file
    of `pkg`, in area-then-path order, package's own root file excluded."""
    moves = _packageMoves(layouts, pkg)
    importPath = pkg
    own = "stdlib/%s.n" % pkg.replace(".", "/")
    qual = re.compile(r"\b%s\.(\w+)" % re.escape(importPath))
    for area in AREAS:
        for path in _areaFiles(root, area):
            posix = path.relative_to(root).as_posix()
            if posix == own:
                continue
            text = io.open(path, encoding="utf-8", errors="replace").read()
            imports = set("%s%s" % (m.group(1), m.group(2) or "")
                          for m in IMPORT.finditer(text))
            rel = sorted(i for i in imports if admits(i, pkg))
            if not rel:
                continue
            # Import statements spell module paths, never a stale root
            # spelling: `import json.parse;` must not land in the
            # qualified column (the migration's own end-state import is
            # what puts the module segment on screen).
            qualText = IMPORT.sub(" ", text)
            movedQual = [m.group(1) for m in qual.finditer(qualText)
                         if m.group(1) in moves
                         and not _endState(moves, importPath, qualText, m)]
            strings = re.findall(r'"[^"\n]*"', text)
            qualStrings = sum(1 for s in strings
                              for m in qual.finditer(s)
                              if m.group(1) in moves
                              and not _endState(moves, importPath, s, m))
            bare = _bareNames(moves, text)
            if not movedQual and not bare:
                continue
            yield posix, rel, movedQual, qualStrings, bare


def _homeDeclaresClass(root, homePosix, name):
    """Whether the home module file declares `name` as a class (wildcard
    imports put bare CLASS names on the face, but bare free functions still
    need their own import -- the spec 2.7 admission table)."""
    path = root / homePosix
    if not path.is_file():
        return False
    code = _codeText(io.open(path, encoding="utf-8", errors="replace").read())
    return re.search(r"(?m)^\s*" + _MODS + r"class\s+%s\b"
                     % re.escape(name), code) is not None


def _covered(imports, moves, name, root):
    """Whether the file's own imports already put `name` on its face."""
    home = moves[name]
    if home in imports or (home + ".*") in imports:
        return True
    head = home.split(".")[0]
    if (head + ".*") in imports:
        return _homeDeclaresClass(
            root, "stdlib/%s.n" % home.replace(".", "/"), name)
    return False


def _transitive(root, layouts, pkg):
    """Yield (posix, bare) per file that spells a moved name bare while
    carrying NO import admitting pkg: today it compiles only because
    transitive visibility happens to cover the name, and the split retires
    that route. A name whose own home module is imported (exact or
    wildcard-covered) is listed nowhere -- that import is already the
    migration end state. The submodule declaring a name is exempt for that
    name: it spells its own class without importing itself."""
    moves = _packageMoves(layouts, pkg)
    homes = dict((name, "stdlib/%s.n" % home.replace(".", "/"))
                 for name, home in moves.items())
    for area in AREAS:
        for path in _areaFiles(root, area):
            posix = path.relative_to(root).as_posix()
            text = io.open(path, encoding="utf-8", errors="replace").read()
            imports = set("%s%s" % (m.group(1), m.group(2) or "")
                          for m in IMPORT.finditer(text))
            if any(admits(i, pkg) for i in imports):
                continue
            bare = [n for n in _bareUses(moves, text)
                    if homes[n] != posix and not _covered(imports, moves, n,
                                                          root)]
            if not bare:
                continue
            yield posix, bare


def _ownFiles(root, layouts, pkg):
    """The package's own module files: the layout entry's source file and
    every module below it (stdlib/tensor.n plus stdlib/tensor/**.n for
    tensor). These never enter the importer surface -- a module does not
    import what it or its siblings declare -- which is why stale root
    spellings inside them need their own arm."""
    entry = layouts.get(KEYS.get(pkg, pkg))
    if not entry:
        return []
    entryPath = PurePosixPath(entry["path"])
    files = []
    entryFile = root / entryPath
    if entryFile.is_file():
        files.append(entryFile)
    subDir = root / entryPath.parent / entryPath.stem
    if subDir.is_dir():
        files.extend(sorted(itertools.chain(subDir.rglob("*.n"),
                                            subDir.rglob("*.n.in"))))
    return files


def _homeMentions(root, layouts, pkg):
    """Yield (posix, names) per own file of `pkg` still spelling the old
    root-qualified `pkg.name` of a moved name -- prose and code inside the
    package itself, invisible to the importer surface (the tensor split's
    stale `tensor.flatten` comment is the motivating drift). Same reading
    as the qualified column: word-boundary over the raw text so comment
    mentions count, import statements excluded (they spell module paths),
    and the end-state `pkg.<home>.name` spelling not counted."""
    moves = _packageMoves(layouts, pkg)
    qual = re.compile(r"\b%s\.(\w+)" % re.escape(pkg))
    for path in _ownFiles(root, layouts, pkg):
        posix = path.relative_to(root).as_posix()
        text = io.open(path, encoding="utf-8", errors="replace").read()
        qualText = IMPORT.sub(" ", text)
        names = sorted({m.group(1) for m in qual.finditer(qualText)
                        if m.group(1) in moves
                        and not _endState(moves, pkg, qualText, m)})
        if names:
            yield posix, names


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
    transFiles = 0
    out("  transitive visibility (no admitting import, bare spellings):")
    for posix, bare in _transitive(root, layouts, pkg):
        transFiles += 1
        out("  %s: bare: %s" % (posix, ", ".join(bare)))
    out("  TRANSITIVE: %d files" % transFiles)
    ownFiles = 0
    out("  own-file mentions (package's own modules, stale `pkg.name` "
        "spellings):")
    for posix, names in _homeMentions(root, layouts, pkg):
        ownFiles += 1
        out("  %s: %s" % (posix, ", ".join(names)))
    out("  OWN-MENTIONS: %d files" % ownFiles)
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
