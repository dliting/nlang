"""Common grouped verification report handling for the CLI consumers."""
from collections import Counter, defaultdict


def report_checks(report):
    return [row for group in report["functions"] for row in group["checks"]]


def conclusion(rows):
    statuses = {row["status"] for row in rows}
    if "Failed" in statuses:
        return "defective"
    if statuses - {"Verified", "Feasible", "Unreachable", "MayWrap"}:
        return "incomplete"
    return "passed"


def grouped(rows):
    groups = defaultdict(list)
    totals = Counter(Verified=0, Failed=0, Unknown=0, Unsupported=0)
    for row in rows:
        groups[row["function"]].append(row)
        totals[row["status"]] += 1
    return dict(functions=[dict(function=name, conclusion=conclusion(checks), checks=checks)
                           for name, checks in sorted(groups.items())], totals=dict(totals))


def validate(report):
    if "checks" in report:
        raise ValueError("unexpected flat verification report")
    rows = report_checks(report)
    expected = grouped(rows)
    if any(not row["category"] or not isinstance(row["message"], str) for row in rows):
        raise ValueError("missing diagnostic metadata")
    if (sorted(report["functions"], key=lambda group: group["function"]) != expected["functions"]
            or report["totals"] != expected["totals"]):
        raise ValueError("inconsistent verification report")
    if report.get("gate") == "passed" and (not rows or conclusion(rows) != "passed"):
        raise ValueError("invalid passing result")
    return rows
