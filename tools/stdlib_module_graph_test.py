# stdlib_module_graph_test.py -- pytest corpus for the split-point analysis
# script (design D-7). Pins the two properties the http split ruling rests on:
# the auto-parsed top-level region set covers every splittable unit of
# stdlib/http.n, and the derived cross-reference graph reproduces the measured
# matrix of design section 3.3 (exactly two mutual pairs, one seven-class SCC,
# HttpClient a pure consumer). The regex case proves the script is not
# http-specific. Run: python -I -m pytest tools/stdlib_module_graph_test.py -q

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from stdlib_module_graph import build_edges, parse_regions, strong_components

REPO_ROOT = Path(__file__).resolve().parents[1]
HTTP_FILE = REPO_ROOT / "stdlib" / "http.n"
REGEX_FILE = REPO_ROOT / "stdlib" / "regex.n"

# The eleven top-level classes of stdlib/http.n, in file order.
HTTP_CLASSES = [
    "HttpException", "HttpHeaders", "HttpRequest", "HttpResponse",
    "HttpParser", "HttpDate", "HttpBodyReader", "HttpConn", "HttpServer",
    "HttpPool", "HttpClient",
]

# The SCC design 3.3.2 names as the inseparable core, plus the two mutual
# pairs of design 3.3.1 that force their members into one module.
HTTP_CORE_SCC = {
    "HttpRequest", "HttpResponse", "HttpParser", "HttpBodyReader", "HttpConn",
    "HttpServer", "HttpPool",
}
HTTP_MUTUAL_PAIRS = [
    frozenset(("HttpBodyReader", "HttpConn")),
    frozenset(("HttpConn", "HttpServer")),
]


def _regions(path):
    return parse_regions(path.read_text(encoding="utf-8"))


def _graph(path):
    text = path.read_text(encoding="utf-8")
    regions = parse_regions(text)
    edges = build_edges(regions, text)
    nodes = [name for _kind, name, _start, _end in regions]
    return edges, strong_components(edges, nodes)


def _mutual_pairs(edges):
    pairs = set()
    for a, refs in edges.items():
        for b in refs:
            if a != b and b in edges and a in edges[b]:
                pairs.add(frozenset((a, b)))
    return pairs


def test_regions_cover_all_top_level_decls():
    regions = _regions(HTTP_FILE)
    kinds = {kind for kind, _name, _start, _end in regions}
    assert kinds == {"class", "free"}, "unexpected region kinds: %r" % sorted(kinds)

    names = sorted(name for _kind, name, _start, _end in regions)
    assert names == sorted(HTTP_CLASSES + ["free"]), "region set mismatch: %r" % names

    # Every region must be a non-empty span, and no class may nest inside
    # another: nesting would mean the brace matcher lost a closing brace and
    # the reference counts would silently double-attribute lines.
    spans = [(start, end) for _kind, _name, start, end in regions]
    assert all(start <= end for start, end in spans), "inverted span: %r" % spans
    classSpans = [(start, end)
                  for kind, _name, start, end in regions if kind == "class"]
    for i, first in enumerate(classSpans):
        for second in classSpans[i + 1:]:
            disjoint = first[1] < second[0] or second[1] < first[0]
            assert disjoint, "nested class spans %r / %r" % (first, second)


def test_http_mutual_pairs():
    edges, _sccs = _graph(HTTP_FILE)
    pairs = _mutual_pairs(edges)
    assert pairs == set(HTTP_MUTUAL_PAIRS), "mutual pairs mismatch: %r" % (
        sorted(sorted(p) for p in pairs),)


def test_http_scc_membership():
    _edges, sccs = _graph(HTTP_FILE)
    multi = [set(comp) for comp in sccs if len(comp) > 1]
    assert HTTP_CORE_SCC in multi, "core SCC missing, got %r" % (
        sorted(sorted(c) for c in multi),)
    assert len(multi) == 1, "expected exactly one multi-element SCC, got %r" % (
        sorted(sorted(c) for c in multi),)
    assert all("HttpClient" not in comp for comp in multi), (
        "HttpClient must be a pure consumer, found in %r" % multi)


def test_regex_graph_nonempty():
    edges, sccs = _graph(REGEX_FILE)
    has_pair = bool(_mutual_pairs(edges))
    has_cluster = any(len(comp) > 1 for comp in sccs)
    assert has_pair or has_cluster, (
        "regex.n produced an empty graph: edges=%r sccs=%r" % (edges, sccs))
