# stdlib_module_graph_test.py -- self-test for the split-point analysis script
# (design D-7). Runs as a plain script (what the ctest entry does) or under
# pytest. Pins the engine's cycle-detection contract on a stub source (the
# pre-split http matrix — two mutual pairs plus multi-class SCCs — is history
# now, and a live-tree pin would redden at every later split, the stub rule
# the layout tests adopted), then pins the post-split live shape: the root
# module stdlib/http.n parses to exactly the five message classes and is
# acyclic on its own (the split delivered what design 3.3.1/3.3.2 forced it
# to break), the sub-module stdlib/http/client.n carries HttpClient plus the
# free-function region and stays acyclic, and the regex case proves the
# script is not http-specific. The root's interface region (HttpBodySource)
# is not a graph node: parse_regions tracks class and free regions only.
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

# The top-level classes of the root module stdlib/http.n after the v0.13.18
# split, in file order: the message plane kept at the root. The protocol
# classes (HttpParser, HttpDate's users' connection layer, HttpBodyReader,
# HttpConn, HttpServer, HttpPool) and the earlier HttpClient all live in
# submodules now.
ROOT_CLASSES = [
    "HttpException", "HttpHeaders", "HttpRequest", "HttpResponse", "HttpDate",
]
CLIENT_CLASSES = ["HttpClient"]

# A synthetic source exercising the engine's contract: exactly two mutual
# pairs (design 3.3.1's shape) plus two multi-class SCCs (design 3.3.2's
# shape). The engine must find precisely those, no more and no less.
STUB_SOURCE = """class Alpha {
    Beta b;
}
class Beta {
    Alpha a;
    Gamma g;
}
class Gamma {
    Delta d;
}
class Delta {
    Gamma g;
}
class Eps {
    Zeta z;
}
class Zeta {
    Eta e;
}
class Eta {
    Eps e;
}
"""
STUB_MUTUAL_PAIRS = [
    frozenset(("Alpha", "Beta")),
    frozenset(("Gamma", "Delta")),
]
STUB_COMPONENTS = [
    {"Alpha", "Beta"},
    {"Gamma", "Delta"},
    {"Eps", "Zeta", "Eta"},
]


def _regions(text):
    return parse_regions(text)


def _graph(text):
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


def test_stub_detects_pairs_and_components():
    edges, sccs = _graph(STUB_SOURCE)
    pairs = _mutual_pairs(edges)
    assert pairs == set(STUB_MUTUAL_PAIRS), "stub mutual pairs mismatch: %r" % (
        sorted(sorted(p) for p in pairs),)
    multi = _multi_components(sccs)
    assert sorted(map(sorted, multi)) == sorted(
        sorted(c) for c in STUB_COMPONENTS), "stub SCCs mismatch: %r" % (
        sorted(sorted(c) for c in multi),)


def test_root_regions_are_classes_only():
    regions = _regions(HTTP_FILE.read_text(encoding="utf-8"))
    names = sorted(name for _kind, name, _start, _end in regions)
    assert names == sorted(ROOT_CLASSES), "region set mismatch: %r" % names
    # The split moved every free function and every protocol class out of the
    # root module, so anything but the five message classes here means source
    # left behind in a module the message-plane face no longer owns.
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
    regions = _regions(CLIENT_FILE.read_text(encoding="utf-8"))
    names = sorted(name for _kind, name, _start, _end in regions)
    assert names == sorted(CLIENT_CLASSES + ["free"]), \
        "client region set mismatch: %r" % names
    kinds = {kind for kind, _name, _start, _end in regions}
    assert kinds == {"class", "free"}, "unexpected region kinds: %r" % sorted(kinds)


def test_root_graph_is_acyclic_after_split():
    # The split's whole point: the pre-split root held two mutual pairs and a
    # seven-class SCC (pinned on the stub above); the five breaks must leave
    # the message plane with no cycle of its own.
    edges, sccs = _graph(HTTP_FILE.read_text(encoding="utf-8"))
    assert not _mutual_pairs(edges), "root module has a mutual pair: %r" % (
        sorted(sorted(p) for p in _mutual_pairs(edges)),)
    assert not _multi_components(sccs), (
        "root module is not acyclic, cycles: %r"
        % sorted(sorted(c) for c in _multi_components(sccs)))
    for moved in ("HttpParser", "HttpConn", "HttpServer", "HttpPool",
                  "HttpBodyReader", "HttpClient"):
        assert moved not in edges, "%s still a node of the root graph" % moved


def test_client_graph_is_acyclic():
    edges, sccs = _graph(CLIENT_FILE.read_text(encoding="utf-8"))
    assert not _mutual_pairs(edges), "client module has a mutual pair: %r" % (
        sorted(sorted(p) for p in _mutual_pairs(edges)),)
    assert not _multi_components(sccs), (
        "client module is not a pure consumer, cycles: %r"
        % sorted(sorted(c) for c in _multi_components(sccs)))


def test_regex_graph_nonempty():
    edges, sccs = _graph(REGEX_FILE.read_text(encoding="utf-8"))
    has_pair = bool(_mutual_pairs(edges))
    has_cluster = any(len(comp) > 1 for comp in sccs)
    assert has_pair or has_cluster, (
        "regex.n produced an empty graph: edges=%r sccs=%r" % (edges, sccs))


TESTS = [
    test_stub_detects_pairs_and_components,
    test_root_regions_are_classes_only,
    test_client_regions_hold_class_and_free_functions,
    test_root_graph_is_acyclic_after_split,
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
