# stdlib_module_graph.py -- split-point analysis for one nlang source file
# (docs/dev/http_pkg_split_design.md D-7). It parses the top-level declaration
# regions of a library unit automatically (no hard-coded line tables), counts
# which top-level names each region references, and reports the cross-reference
# matrix, the mutual-reference pairs and the strongly connected components
# (SCCs) a module split would inherit: mutually referencing types must stay in
# one module, and only regions outside every SCC are split candidates.
# Reference counts are per line, matching the matrix of design section 3.3.
# Run: python -I tools/stdlib_module_graph.py stdlib/http.n

import re
import sys
from pathlib import Path

# Declaration modifiers that may occupy column 0 in front of the real keyword
# (the keyword set of src/compiler/grammar/nlang.y).
MODIFIERS = ("const", "native", "private", "protected", "public", "static",
             "virtual")

# A top-level class declaration: modifiers, `class`, then the type name.
CLASS_DECL = re.compile(
    r"^(?:(?:%s)\s+)*class\s+([A-Za-z_][A-Za-z_0-9]*)" % "|".join(MODIFIERS))

# The declared name of a top-level function: the identifier that the parameter
# list's opening parenthesis follows.
PARAM_LIST = re.compile(r"\b([A-Za-z_][A-Za-z_0-9]*)\s*\(")

# The free-function declarations of a unit merge into one region, because a
# split moves them together with (or apart from) the classes as a block; the
# merged region's name is the section label the design matrix uses.
FREE_REGION_NAME = "free"
FREE_REGION_KIND = "free"
CLASS_REGION_KIND = "class"


def _scanLines(lines):
    """Blank out comments and literal bodies, line by line.

    Returns (braceCode, refCode, startsInBlockComment) per line. braceCode is
    what braces may be counted on: `//` and `/* */` comment text and every
    string or character literal body become spaces, so a brace inside a
    message or an interpolation cannot move the nesting depth. refCode keeps
    the line as written minus its `//` tail, which is what the reference
    counts read, so a name inside a message still registers on that line.
    """
    braceCodes = []
    refCodes = []
    startsInBlock = []
    inBlock = False
    for line in lines:
        startsInBlock.append(inBlock)
        chars = []
        commentAt = None
        pos = 0
        size = len(line)
        while pos < size:
            ch = line[pos]
            if inBlock:
                if line.startswith("*/", pos):
                    inBlock = False
                    pos += 2
                else:
                    pos += 1
                continue
            if line.startswith("//", pos):
                commentAt = pos
                break
            if line.startswith("/*", pos):
                inBlock = True
                pos += 2
                continue
            if ch in ('"', "'"):
                pos += 1
                while pos < size:
                    if line[pos] == "\\":
                        pos += 2
                        continue
                    if line[pos] == ch:
                        pos += 1
                        break
                    pos += 1
                chars.append(" ")
                continue
            chars.append(ch)
            pos += 1
        braceCodes.append("".join(chars))
        refCodes.append(line if commentAt is None else line[:commentAt])
    return braceCodes, refCodes, startsInBlock


def _regionEnd(braceCodes, start):
    """Return the 1-based line the declaration opened at `start` closes on."""
    depth = 0
    opened = False
    for index in range(start, len(braceCodes)):
        for ch in braceCodes[index]:
            if ch == "{":
                depth += 1
                opened = True
            elif ch == "}":
                depth -= 1
        if opened and depth <= 0:
            return index + 1
    return start + 1


def _className(code):
    """The class name declared on a masked column-0 line, else None."""
    match = CLASS_DECL.match(code)
    return match.group(1) if match else None


def _functionName(code):
    """The name declared by a masked column-0 function line, else None.

    A column-0 variable declaration initialized by a call (`Type name = f();`)
    also has a parenthesis, so an assignment sign ahead of the parameter list
    disqualifies the line: it names a value, not a splittable unit.
    """
    match = PARAM_LIST.search(code)
    if not match:
        return None
    if "=" in code[:match.start()]:
        return None
    return match.group(1)


def parse_regions(text):
    """Return the splittable top-level regions of one source file.

    Each element is (kind, name, startLine, endLine) with 1-based inclusive
    bounds. Only column-0 declarations start a region, nested types and
    functions stay inside the region that owns them, and every top-level
    function declaration merges into one `"free"` region. File-level imports
    and variable declarations belong to no region: they are not units a split
    could move on their own.
    """
    lines = text.split("\n")
    braceCodes, _refCodes, startsInBlock = _scanLines(lines)

    classRegions = []
    freeSpans = []
    for index, line in enumerate(lines):
        if startsInBlock[index] or line[:1].isspace():
            continue
        code = braceCodes[index]
        if not code.strip():
            continue
        name = _className(code)
        if name:
            classRegions.append(
                (CLASS_REGION_KIND, name, index + 1, _regionEnd(braceCodes, index)))
            continue
        if _functionName(code):
            freeSpans.append((index + 1, _regionEnd(braceCodes, index)))

    regions = classRegions
    if freeSpans:
        regions.append((FREE_REGION_KIND, FREE_REGION_NAME, freeSpans[0][0],
                        max(end for _start, end in freeSpans)))
    return regions


def _owner(regions, line):
    """The region owning a line; class regions win over the merged free one."""
    for kind, name, start, end in regions:
        if kind == CLASS_REGION_KIND and start <= line <= end:
            return name
    for kind, name, start, end in regions:
        if kind == FREE_REGION_KIND and start <= line <= end:
            return name
    return None


def build_edges(regions, text):
    """Count, per region, the lines referencing every other region's name.

    Returns {owner: {referencedName: [lineNumber, ...]}}. A name counts once
    per line, so the counts are line counts, matching design section 3.3.
    """
    lines = text.split("\n")
    _braceCodes, refCodes, _startsInBlock = _scanLines(lines)
    names = [name for _kind, name, _start, _end in regions]
    patterns = {name: re.compile(r"\b%s\b" % re.escape(name)) for name in names}

    edges = {}
    for line, code in enumerate(refCodes, 1):
        owner = _owner(regions, line)
        if owner is None:
            continue
        for name in names:
            if name == owner or not patterns[name].search(code):
                continue
            edges.setdefault(owner, {}).setdefault(name, []).append(line)
    return edges


def strong_components(edges, nodes):
    """Tarjan's SCC over `edges`, visiting `nodes` in the given order."""
    index = {}
    low = {}
    stack = []
    onStack = set()
    components = []
    counter = [0]

    def visit(node):
        index[node] = low[node] = counter[0]
        counter[0] += 1
        stack.append(node)
        onStack.add(node)
        for target in edges.get(node, {}):
            if target not in index:
                visit(target)
                low[node] = min(low[node], low[target])
            elif target in onStack:
                low[node] = min(low[node], index[target])
        if low[node] == index[node]:
            component = []
            while True:
                member = stack.pop()
                onStack.discard(member)
                component.append(member)
                if member == node:
                    break
            components.append(component)

    for node in nodes:
        if node not in index:
            visit(node)
    return components


def main(argv):
    if len(argv) != 2:
        sys.stderr.write("usage: %s <file.n>\n" % Path(argv[0]).name)
        return 2
    text = Path(argv[1]).read_text(encoding="utf-8")
    regions = parse_regions(text)
    edges = build_edges(regions, text)
    names = [name for _kind, name, _start, _end in regions]

    for _kind, name, _start, _end in regions:
        refs = edges.get(name, {})
        detail = ", ".join("%s(%d)" % (ref, len(refLines))
                           for ref, refLines in sorted(refs.items()))
        print("%s -> %s" % (name, detail if detail else "(none)"))

    print("\nmutual pairs (must share one file):")
    for first in names:
        for second in names:
            if first < second and second in edges.get(first, {}) \
                    and first in edges.get(second, {}):
                print("  %s <-> %s   e.g. %s@%s  %s@%s" % (
                    first, second, first, edges[first][second][:3],
                    second, edges[second][first][:3]))

    components = strong_components(edges, names)
    print("\nSCCs (classes that cannot be separated across files):")
    for component in components:
        if len(component) > 1:
            print("  {" + ", ".join(component) + "}")
    clustered = {name for component in components if len(component) > 1
                 for name in component}
    for name in names:
        if name not in clustered:
            print("  {%s} (solo)" % name)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
