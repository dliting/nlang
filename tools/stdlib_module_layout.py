# stdlib_module_layout.py -- validity checking for stdlib module divisions
# (docs/dev/stdlib_module_split_design.md D-5). stdlib_module_graph.py answers
# "which regions may not be separated"; this tool answers the next question,
# "is the division I propose actually splittable", which needs three
# capabilities the analyser lacks: per-function free regions (the analyser
# merges them into one block), the minimum volume the package root must hold,
# and per-module line accounting.
#
# --layout mode checks a proposed division from tools/stdlib_split_layouts.json
# against the four validity conditions:
#   1. the module graph is acyclic (an import cycle is a compile error);
#   2. every module file stays within the per-file size cap;
#   3. every public name moved out of the root gains its new qualified spelling
#      (the user-visible migration list). A layout may list moved names under
#      "protected" to mark the ones the same-package visibility rule could keep
#      package-visible rather than public; they are counted separately because
#      such a name is only written by modules inside the package, so it changes
#      no user spelling;
#   4. no moved name is shadowed by a root namesake (leaf-name collision).
# Line counts here use the checker's own split("\n") counting convention: one
# line above the source-size guard's splitlines convention for
# newline-terminated files.
#
# --tree mode checks the invariants of the stdlib tree as it stands (what the
# per-package close-out batches of the split run):
#   1. the import graph between module files is acyclic (an import of a name
#      resolving only to submodules of a package with no root unit depends on
#      all of them);
#   2. every file stays within its EFFECTIVE size cap: 500 by default, or the
#      source-size guard's maxLines pin for that file when one exists -- the
#      same only-ever-downward pins check_source_size.py enforces, so a half-
#      split tree passes between close-outs while unsplit files stay fenced;
#      the tree counting convention is splitlines, aligned with the guard;
#   3. no two files of the same package (same first module-path segment)
#      declare the same top-level name -- the layout condition 4 at tree
#      scope. Cross-package duplicates (math.exp vs tensor.exp) resolve
#      through qualified spellings and are not failures.
#
# Run:
#   python -I -X utf8 tools/stdlib_module_layout.py --regions stdlib/json.n ...
#   python -I -X utf8 tools/stdlib_module_layout.py --layout tools/stdlib_split_layouts.json [name ...]
#   python -I -X utf8 tools/stdlib_module_layout.py --tree [--root stdlib]

import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import stdlib_module_graph as graph  # noqa: E402
from stdlib_split_census import IMPORT  # noqa: E402

REPO_ROOT = Path(__file__).resolve().parents[1]
LAYOUTS_DEFAULT = REPO_ROOT / "tools" / "stdlib_split_layouts.json"
GUARD_ALLOWLIST_DEFAULT = REPO_ROOT / "tools" / "source_size_guard" \
    / "allowlist.json"

# Mirrors check_source_size.py's default per-file cap (500 lines); the guard
# remains the enforcement point, this tool only mirrors the same rule for
# whole-tree checks and layout proposals.
LINE_CAP = 500

MODIFIER = re.compile(r"^(?:(?:%s)\s+)*" % "|".join(graph.MODIFIERS))
DECL_HEAD = re.compile(r"^(?:(?:%s)\s+)*(class|enum|interface|function)\s+"
                       r"([A-Za-z_][A-Za-z_0-9]*)" % "|".join(graph.MODIFIERS))


def repoPath(rel):
    """Resolve a layout-relative path against the repository root, so the
    checker works regardless of the current directory."""
    path = Path(rel)
    return path if path.is_absolute() else REPO_ROOT / path


def parse_units(text):
    """Top-level regions with free functions kept one per region.

    Returns (units, totalLines) where each unit is a dict with name, kind,
    modifier, start and end (1-based inclusive, extended upward over the
    comment block that documents it).
    """
    lines = text.split("\n")
    braceCodes, _refs, startsInBlock = graph._scanLines(lines)
    units = []
    for index, line in enumerate(lines):
        if startsInBlock[index] or line[:1].isspace():
            continue
        code = braceCodes[index]
        if not code.strip():
            continue
        head = DECL_HEAD.match(code)
        if head:
            kind, name = head.group(1), head.group(2)
        elif graph._className(code):
            kind, name = "class", graph._className(code)
        elif graph._functionName(code):
            kind, name = "function", graph._functionName(code)
        else:
            continue
        start = index + 1
        while start > 1:
            above = lines[start - 2].strip()
            if above.startswith(("//", "/*", "*", "*/")):
                start -= 1
                continue
            break
        modifier = "none"
        stripped = MODIFIER.sub("", code.strip())
        for word in graph.MODIFIERS:
            if stripped.startswith(word + " ") or code.strip().startswith(word + " "):
                modifier = word
                break
        # A semicolon-terminated (single-line) declaration ends on its own
        # head line; the upward comment walk must not pull the end back up
        # with the start, or the head line escapes the region (the tensor
        # split's one-line native declarations).
        end = index + 1 if code.strip().endswith(";") else graph._regionEnd(
            braceCodes, index)
        units.append({"name": name, "kind": kind, "modifier": modifier,
                      "start": start, "end": end})
    return units, len(lines)


def unitEdges(units, text):
    """{owner: {referenced: [lines]}} over per-function granularity."""
    lines = text.split("\n")
    _brace, refCodes, _sb = graph._scanLines(lines)
    names = [u["name"] for u in units]
    patterns = {n: re.compile(r"\b%s\b" % re.escape(n)) for n in names}

    def owner(line):
        best = None
        for unit in units:
            if unit["start"] <= line <= unit["end"]:
                if best is None or (unit["end"] - unit["start"]) < \
                        (best["end"] - best["start"]):
                    best = unit
        return best["name"] if best else None

    edges = {}
    for line, code in enumerate(refCodes, 1):
        who = owner(line)
        if who is None:
            continue
        for name in names:
            if name == who or not patterns[name].search(code):
                continue
            edges.setdefault(who, {}).setdefault(name, []).append(line)
    return edges


def reverse(edges):
    """`edges` flipped, so closure() can walk references backward."""
    back = {}
    for source, targets in edges.items():
        for target in targets:
            back.setdefault(target, {}).setdefault(source, [])
    return back


def closure(seeds, edges):
    """Region names reachable from `seeds` through `edges`."""
    seen = set(seeds)
    todo = list(seeds)
    while todo:
        for target in edges.get(todo.pop(), {}):
            if target not in seen:
                seen.add(target)
                todo.append(target)
    return seen


def check(name, spec):
    """Report the four conditions for one proposed layout; True if all hold.

    Units are tracked at name granularity: all overloads of one top-level name
    share one module (at a call site they are one callable surface), so a size
    or a move addressed by name covers every overload of that name.
    """
    path = repoPath(spec["path"])
    text = path.read_text(encoding="utf-8")
    units, total = parse_units(text)
    byNames = {}
    for unit in units:
        byNames.setdefault(unit["name"], []).append(unit)
    span = lambda group: sum(u["end"] - u["start"] + 1
                             for n in set(group) for u in byNames.get(n, []))
    root = spec.get("root", path.stem)
    moves = spec.get("moves", {})
    unknown = sorted(set(moves) - set(byNames))
    if unknown:
        print("== %s: unknown region names in the layout: %s"
              % (name, ", ".join(unknown)))
        return False

    rawEdges = unitEdges(units, text)
    edges = rawEdges
    for source, target in (tuple(b) for b in spec.get("breaks", [])):
        if target in edges.get(source, {}):
            edges = dict(edges)
            edges[source] = {k: v for k, v in edges[source].items()
                             if k != target}
        else:
            print("== %s: declared break %s -> %s is not an edge today"
                  % (name, source, target))
            return False

    module = {u["name"]: moves.get(u["name"], root) for u in units}
    movedLines = span(moves)
    size = {root: total - movedLines}
    for unit in units:
        if unit["name"] in moves:
            mod = module[unit["name"]]
            size[mod] = size.get(mod, 0) + unit["end"] - unit["start"] + 1

    modEdges = {}
    for source, targets in edges.items():
        for target in targets:
            if module[source] != module[target]:
                modEdges.setdefault(module[source], set()).add(module[target])
    cycles = [c for c in graph.strong_components(
        {k: {t: [] for t in v} for k, v in modEdges.items()},
        sorted(set(module.values()))) if len(c) > 1]

    rootNames = sorted({u["name"] for u in units if module[u["name"]] == root})
    floorUnits = sorted(closure(rootNames, edges)
                        & closure(rootNames, reverse(edges)))
    floorLines = span(floorUnits)
    floorRawLines = span(closure(rootNames, rawEdges)
                         & closure(rootNames, reverse(rawEdges)))
    closureLines = span(closure(rootNames, edges))

    movedNames = {u["name"] for u in units if u["name"] in moves}
    protected = set(spec.get("protected", []))
    stray = sorted(protected - movedNames)
    if stray:
        print("== %s: protected names are not moved names: %s"
              % (name, ", ".join(stray)))
        return False
    publicMoved = sorted(movedNames - protected)
    privateMoved = sorted(u["name"] for u in units
                          if u["name"] in moves and u["modifier"] == "private")
    siblingNames = set()
    for rel in spec.get("siblings", []):
        sUnits, _ = parse_units(repoPath(rel).read_text(encoding="utf-8"))
        siblingNames |= {u["name"] for u in sUnits}
    shadow = sorted(set(rootNames) & siblingNames)

    print("== %s (%s, %d lines)" % (name, path, total))
    print("   2. module lines:", ", ".join(
        "%s=%d%s" % (m, size[m], " OVER" if size[m] > LINE_CAP else "")
        for m in sorted(size, key=lambda m: -size[m])))
    print("   1. module cycles:",
          "; ".join(" -> ".join(c) for c in cycles) if cycles else "none")
    print("   3. root floor: %d lines (%d before the declared breaks), %s the cap"
          % (floorLines, floorRawLines,
             "fits" if floorLines <= LINE_CAP else "OVER"))
    print("      root must hold: %s" % (", ".join(floorUnits) or "-"))
    print("      root closure if it could import no submodule: %d lines"
          % closureLines)
    print("      root keeps %d of %d top-level names: %s"
          % (len(rootNames), len(byNames), ", ".join(rootNames)))
    print("   3b. public names moving out (%d): %s"
          % (len(publicMoved), ", ".join(publicMoved) if publicMoved else "-"))
    print("      package-protected on move (%d): %s"
          % (len(protected), ", ".join(sorted(protected)) if protected else "-"))
    print("      private names moving out (%d): %s"
          % (len(privateMoved), ", ".join(privateMoved) if privateMoved else "-"))
    print("   4. namesake collisions with sibling modules:",
          ", ".join(shadow) if shadow else "none")
    for mod in sorted(set(module.values())):
        if mod == root:
            continue
        print("      %s: %s" % (mod, ", ".join(sorted(
            {u["name"] for u in units if module[u["name"]] == mod}))))
    verdict = (not cycles and max(size.values()) <= LINE_CAP and not shadow)
    print("   VERDICT:", "OK" if verdict else "NOT SPLITTABLE AS PROPOSED")
    print()
    return verdict


def modulePathOf(path, root):
    """Dotted module name of a stdlib file relative to `root` (the layout
    source-of-truth convention): stdlib/web/form.n under stdlib/ ->
    "web.form"."""
    rel = path.relative_to(root)
    return ".".join(rel.with_suffix("").parts)


def effectiveCaps(root, allowlistPath):
    """{module: cap} override from the source-size guard's maxLines pins.
    A pin path resolves either against the repo root (the guard's own
    repo-relative keys, `stdlib/http.n`) or against `root` (what a stub
    allowlist uses, `q/big.n`); the first reading that names an existing
    file under `root` wins, so pins for other trees never leak in and an
    absent allowlist leaves every file on the default cap."""
    caps = {}
    if not allowlistPath or not Path(allowlistPath).is_file():
        return caps
    try:
        entries = json.loads(Path(allowlistPath).read_text(encoding="utf-8"))
    except (json.JSONDecodeError, OSError):
        return caps
    rootR = Path(root).resolve()
    for entry in entries if isinstance(entries, list) else []:
        if not isinstance(entry, dict) or "maxLines" not in entry \
                or "path" not in entry:
            continue
        for candidate in (REPO_ROOT / entry["path"], rootR / entry["path"]):
            resolved = candidate.resolve()
            if not resolved.is_file():
                continue
            try:
                resolved.relative_to(rootR)
            except ValueError:
                continue
            caps[modulePathOf(resolved, rootR)] = entry["maxLines"]
            break
    return caps


def check_tree(root, allowlist=None):
    """Check the three tree invariants; return (ok, reportLines).

    `root` is the stdlib directory; `allowlist` overrides the source-size
    guard's allowlist path (None uses the repo guard file). Import edges to
    targets outside the tree (language builtins) are ignored; a package
    import whose exact module does not exist binds every module under it,
    which is the shape a rootless package would take.
    """
    root = Path(root)
    modules = sorted(root.rglob("*.n"))
    names = {modulePathOf(p, root): p for p in modules}
    edges = {}
    for path in modules:
        source = modulePathOf(path, root)
        text = path.read_text(encoding="utf-8", errors="replace")
        for target, _star in IMPORT.findall(text):
            if target in names:
                edges.setdefault(source, set()).add(target)
            else:
                below = {m for m in names if m.startswith(target + ".")}
                if below:
                    edges.setdefault(source, set()).update(below)
    cycles = [c for c in graph.strong_components(
        {k: {t: [] for t in v} for k, v in edges.items()}, sorted(names))
        if len(c) > 1]

    # splitlines counting convention, aligned with the source-size guard
    # (see header).
    lengths = {modulePathOf(p, root):
               len(p.read_text(encoding="utf-8", errors="replace")
                   .splitlines()) for p in modules}
    caps = effectiveCaps(root, allowlist or GUARD_ALLOWLIST_DEFAULT)
    over = sorted("%s=%d > %d" % (m, lengths[m], caps.get(m, LINE_CAP))
                  for m in names if lengths[m] > caps.get(m, LINE_CAP))

    declared = {}
    for module, path in names.items():
        units, _total = parse_units(
            path.read_text(encoding="utf-8", errors="replace"))
        for unit in units:
            declared.setdefault(unit["name"], set()).add(module)
    collisions = []
    for name in sorted(declared):
        files = sorted(declared[name])
        if len(files) < 2:
            continue
        if len({m.split(".")[0] for m in files}) > 1:
            continue  # cross-package duplicate: qualified spellings resolve it
        collisions.append("names '%s' in %s" % (name, ", ".join(files)))

    lines = ["== tree %s (%d modules)" % (root.as_posix(), len(names)),
             "   import cycles: " + ("; ".join(
                 " -> ".join(sorted(c) + [sorted(c)[0]]) for c in cycles)
                 if cycles else "none"),
             "   namesake collisions (same package): " + ("; ".join(
                 collisions) if collisions else "none"),
             "   lines over effective cap: " + ("; ".join(over) if over
                                                 else "none"),
             "   VERDICT: " + ("OK" if not cycles and not collisions
                               and not over else "NOT VALID")]
    return not (cycles or collisions or over), lines


def main(argv):
    if "--tree" in argv:
        rest = argv[argv.index("--tree") + 1:]
        root = Path("stdlib")
        allowlist = None
        index = 0
        while index < len(rest):
            flag = rest[index]
            if flag == "--root":
                index += 1
                root = Path(rest[index])
            elif flag == "--allowlist":
                index += 1
                allowlist = Path(rest[index])
            else:
                sys.stderr.write("unknown argument %r\n" % flag)
                return 2
            index += 1
        ok, lines = check_tree(root, allowlist)
        print("\n".join(lines))
        return 0 if ok else 1
    if "--regions" in argv:
        for rel in argv[argv.index("--regions") + 1:]:
            text = repoPath(rel).read_text(encoding="utf-8")
            units, total = parse_units(text)
            edges = unitEdges(units, text)
            print("== %s (%d lines, %d units)" % (rel, total, len(units)))
            for unit in sorted(units, key=lambda u: u["start"]):
                refs = ", ".join(sorted(edges.get(unit["name"], {})))
                print("   %-28s %-9s %-9s %4d..%-4d %3d  -> %s"
                      % (unit["name"], unit["kind"], unit["modifier"],
                         unit["start"], unit["end"],
                         unit["end"] - unit["start"] + 1, refs or "-"))
            print()
        return 0
    if "--layout" in argv:
        rest = argv[argv.index("--layout") + 1:]
        specPath = repoPath(rest[0]) if rest else LAYOUTS_DEFAULT
        wanted = rest[1:]
        if rest and not repoPath(rest[0]).is_file():
            specPath = LAYOUTS_DEFAULT
            wanted = rest
        specs = json.loads(Path(specPath).read_text(encoding="utf-8"))
        for name, spec in specs.items():
            if wanted and name not in wanted:
                continue
            check(name, spec)
        return 0
    sys.stderr.write(__doc__ or "")
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
