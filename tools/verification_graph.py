"""Dependency graph for shadow predictions. A graph never authorizes proof reuse."""
from verification_report import report_checks
from collections import Counter, defaultdict, deque
from hashlib import sha256
import json
from pathlib import Path


def canonical(value):
    return json.dumps(value, sort_keys=True, separators=(",", ":"), ensure_ascii=False)


def digest(value):
    return sha256(canonical(value).encode()).hexdigest()


def extract(root, inputs, index):
    if index["version"] != 1:
        raise ValueError("index schema")
    functions = index["functions"]
    files = {root / name: name for name in inputs["sources"]}
    nodes, ids = {}, {}
    ranges = defaultdict(list)
    for i, fn in enumerate(functions):
        at = fn["at"]
        file = files.get(Path(at["file"])) if at else None
        if not file:
            continue
        key = canonical([file, fn["name"], fn["signature"]])
        if key in nodes:
            raise ValueError("ambiguous declaration")
        ids[i] = key
        nodes[key] = dict(file=file, name=fn["name"], line=at["line"], body=None, span=fn["body"],
                          target=fn["target"],
                          opaque=fn["opaque"] or not fn["body"], contracts=fn["contracts"])
        if fn["body"]:
            ranges[file].append((fn["body"], key))
    if not nodes:
        raise ValueError("no project functions")
    for i, key in ids.items():
        calls = functions[i]["calls"]
        nodes[key]["calls"] = sorted({ids[c] for c in calls if c in ids})
        if any(c not in ids for c in calls):
            nodes[key]["opaque"] = True

    context = {}
    for file, expected in inputs["sources"].items():
        data = (root / file).read_bytes()
        if sha256(data).hexdigest() != expected:
            raise ValueError("source changed during indexing")
        # Scanner columns are one-based UTF-8 byte offsets, inclusive at both ends.
        starts = [0]
        for line in data.split(b"\n"):
            starts.append(starts[-1] + len(line) + 1)
        cursor, pieces = 0, []
        for (sl, sc, el, ec), key in sorted(ranges[file]):
            if not (0 < sl <= el < len(starts) and sc > 0 and ec > 0):
                raise ValueError("invalid function location")
            start, end = starts[sl - 1] + sc - 1, starts[el - 1] + ec
            if not (cursor <= start < end <= len(data) and start < starts[sl] and end < starts[el]
                    and data[start:start+1] == b"{" and data[end-1:end] == b"}"):
                raise ValueError("unconfirmed function range")
            pieces.append([sha256(data[cursor:start]).hexdigest(), key])
            nodes[key]["body"] = sha256(data[start:end]).hexdigest()
            if nodes[key]["opaque"]:
                pieces.append(nodes[key]["body"])
            cursor = end
        pieces.append(sha256(data[cursor:]).hexdigest())
        context[file] = digest(pieces)
    return nodes, context


def reverse(*graphs):
    callers = defaultdict(set)
    for nodes in graphs:
        for key, node in nodes.items():
            for target in node["calls"]:
                if target not in nodes:
                    raise ValueError("missing call target")
                callers[target].add(key)
    return callers


def recursive_groups(nodes):
    """Iterative Kosaraju traversal, including singleton self-calls."""
    seen, order = set(), []
    for key in nodes:
        stack = [(key, False)]
        while stack:
            item, done = stack.pop()
            if done:
                order.append(item)
            elif item not in seen:
                seen.add(item)
                stack.append((item, True))
                stack.extend((c, False) for c in nodes[item]["calls"])
    callers, groups = reverse(nodes), []
    for key in reversed(order):
        if key not in seen:
            continue
        work, group = [key], []
        while work:
            item = work.pop()
            if item in seen:
                seen.remove(item)
                group.append(item)
                work.extend(callers[item])
        if len(group) > 1 or key in nodes[key]["calls"]:
            groups.append(sorted(group))
    return sorted(groups)


def changes(old, new):
    before, after = old["nodes"], new["nodes"]
    callers = reverse(before, after)
    reasons, explained = {}, set()
    for key in sorted(before.keys() | after.keys()):
        if key not in before or key not in after:
            reasons[key] = "added" if key in after else "removed"
            continue
        a, b = before[key], after[key]
        if a["body"] != b["body"]:
            explained.add(b["file"])
            reasons[key] = "body"
        elif a["opaque"] or b["opaque"]:
            reasons[key] = "opaque"
        elif a["calls"] != b["calls"]:
            reasons[key] = "binding"
        elif a["contracts"] != b["contracts"]:
            reasons[key] = "contract"
    # A fixed point over both reverse graphs also closes every old and new cycle.
    work = deque(reasons)
    while work:
        item = work.popleft()
        for parent in sorted(callers[item]):
            if parent not in reasons:
                reasons[parent] = "calls " + item
                work.append(parent)
    sources = new["inputs"]["sources"]
    if any(old["inputs"]["sources"].get(f) != h and f not in explained for f, h in sources.items()):
        raise ValueError("unexplained source change")
    return reasons

def targets(report):
    return {n["name"] for n in report["nodes"].values() if n["target"]}


def evidence(report, name, checks=None):
    nodes = {n["name"]: n for n in report["nodes"].values()}
    rows = []
    for check in (report_checks(report["full"]) if checks is None else checks):
        if check["target"] != name:
            continue
        node = nodes[check["function"]]
        site = check["location"]
        if site["file"] and site["file"] != node["file"]:
            raise ValueError("unmapped location")
        anchor = node["line"]

        def offset(line):
            return line - anchor if line else None

        rows.append(canonical([check["function"], check["property"], check["status"],
                               site["file"], offset(site["line"]), site["column"],
                               [offset(n) for n in check["related_lines"]],
                               [[offset(p["line"]), p["truth"]] for p in check["path"]]]))
    return sorted(rows)


def predict(old, new):
    if old["disagreements"] or old["full"]["gate"] != "passed":
        raise ValueError("no successful baseline")
    full = old["full"]
    if full["mode"] != "standard" or full["assumptions"] or full["assumptionCount"]:
        raise ValueError("nonstandard baseline")
    return candidates_for(old, new, report_checks(full))


def candidates_for(old, new, rows):
    for record in (old, new):
        if record.get("index_error"):
            raise ValueError("index unavailable")

    def environment(report):
        return {k: v for k, v in report["inputs"].items() if k != "sources"}

    if environment(old) != environment(new):
        raise ValueError("environment changed")
    if old["context"] != new["context"]:
        raise ValueError("project context changed")
    if recursive_groups(old["nodes"]) != old["groups"]:
        raise ValueError("invalid recursive groups")
    if {c["target"] for c in rows} != targets(old):
        raise ValueError("incomplete target set")
    invalid = changes(old, new)
    names = Counter(n["name"] for n in new["nodes"].values())
    candidates = []
    for key, node in new["nodes"].items():
        name = node["name"]
        if key in invalid or not node["target"] or names[name] != 1:
            continue
        checks = [c for c in rows if c["target"] == name]
        own = {(c["property"], c["status"]) for c in checks if c["function"] == name}
        if (("entry", "Feasible") in own and any(status == "Verified" for _, status in own)
                and all(c["status"] in {"Verified", "Feasible", "Unreachable"} for c in checks)
                and evidence(old, name, checks)):
            candidates.append(name)
        else:
            invalid[key] = "incomplete evidence"
    return dict(candidates=sorted(candidates), invalidated=invalid, fallback=None)
