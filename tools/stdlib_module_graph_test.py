# stdlib_module_graph_test.py -- self-test for the split-point analysis script
# (design D-7). Runs as a plain script (what the ctest entry does) or under
# pytest. Pins the properties the http split ruling rests on, stated in the
# post-split shape the split delivered: the root module stdlib/http.n parses to
# exactly the ten protocol classes with no free-function region left behind,
# the sub-module stdlib/http/client.n carries HttpClient plus the free-function
# region and is acyclic on its own, and the root's cross-reference graph still
# reproduces the matrix of design section 3.3 (exactly two mutual pairs, one
# seven-class SCC). The regex case proves the script is not http-specific.
# Run: python tools/stdlib_module_graph_test.py
#  or: python -I -m pytest tools/stdlib_module_graph_test.py -q

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from stdlib_module_graph import build_edges, parse_regions, strong_components

REPO_ROOT = Path(__file__).resolve().parents[1]
HTTP_FILE = REPO_ROOT / "stdlib" / "http.n"
CLIENT_FILE = REPO_ROOT / "stdlib" / "http" / "client.n"
REGEX_FILE = REPO_ROOT / "stdlib" / "regex.n"

# The top-level classes of the root module stdlib/http.n, in file order. The
# split moved the eleventh class of the original single file, HttpClient, into
# its own module together with the module's free functions.
ROOT_CLASSES = [
    "HttpException", "HttpHeaders", "HttpRequest", "HttpResponse",
    "HttpParser", "HttpDate", "HttpBodyReader", "HttpConn", "HttpServer",
    "HttpPool",
]
CLIENT_CLASSES = ["HttpClient"]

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


def _multi_components(sccs):
    return [set(comp) for comp in sccs if len(comp) > 1]


def test_root_regions_are_classes_only():
    regions = _regions(HTTP_FILE)
    names = sorted(name for _kind, name, _start, _end in regions)
    assert names == sorted(ROOT_CLASSES), "region set mismatch: %r" % names
    # The split moved every free function out of the root module, so a free
    # region here means source left behind in a module the client face no
    # longer owns.
    kinds = {kind for kind, _name, _start, _end in regions}
    assert kinds == {"class"}, "unexpected region kinds: %r" % sorted(kinds)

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


def test_client_regions_hold_class_and_free_functions():
    regions = _regions(CLIENT_FILE)
    names = sorted(name for _kind, name, _start, _end in regions)
    assert names == sorted(CLIENT_CLASSES + ["free"]), \
        "client region set mismatch: %r" % names
    kinds = {kind for kind, _name, _start, _end in regions}
    assert kinds == {"class", "free"}, "unexpected region kinds: %r" % sorted(kinds)


def test_http_mutual_pairs():
    edges, _sccs = _graph(HTTP_FILE)
    pairs = _mutual_pairs(edges)
    assert pairs == set(HTTP_MUTUAL_PAIRS), "mutual pairs mismatch: %r" % (
        sorted(sorted(p) for p in pairs),)


def test_http_scc_membership():
    edges, sccs = _graph(HTTP_FILE)
    multi = _multi_components(sccs)
    assert HTTP_CORE_SCC in multi, "core SCC missing, got %r" % (
        sorted(sorted(c) for c in multi),)
    assert len(multi) == 1, "expected exactly one multi-element SCC, got %r" % (
        sorted(sorted(c) for c in multi),)
    # The client face is not a node of the root module's graph any more, which
    # is what the split claimed; its own acyclicity is pinned separately.
    assert "HttpClient" not in edges, (
        "HttpClient still belongs to the root module's graph")


def test_client_graph_is_acyclic():
    edges, sccs = _graph(CLIENT_FILE)
    assert not _mutual_pairs(edges), "client module has a mutual pair: %r" % (
        sorted(sorted(p) for p in _mutual_pairs(edges)),)
    assert not _multi_components(sccs), (
        "client module is not a pure consumer, cycles: %r"
        % sorted(sorted(c) for c in _multi_components(sccs)))


def test_regex_graph_nonempty():
    edges, sccs = _graph(REGEX_FILE)
    has_pair = bool(_mutual_pairs(edges))
    has_cluster = any(len(comp) > 1 for comp in sccs)
    assert has_pair or has_cluster, (
        "regex.n produced an empty graph: edges=%r sccs=%r" % (edges, sccs))


TESTS = [
    test_root_regions_are_classes_only,
    test_client_regions_hold_class_and_free_functions,
    test_http_mutual_pairs,
    test_http_scc_membership,
    test_client_graph_is_acyclic,
    test_regex_graph_nonempty,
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
    print("GATE stdlib_module_graph_selftest: %s (%d tests, %d failed)"
          % (verdict, len(TESTS), failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
