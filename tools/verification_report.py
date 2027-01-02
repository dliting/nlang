"""Common grouped verification report handling for the CLI consumers."""
from collections import Counter, defaultdict


def report_checks(report):
    return [row for group in report["functions"] for row in group["checks"]]


def conclusion(rows):
    #v0.16.32 sec2: a may-fail runtime assert is idiomatic — its Failed
    #row lands in possibleAssertFailures and neither the function nor
    #the overall conclusion counts it as a defect.
    defect = any(row["status"] == "Failed" and row["property"] != "runtime_assert"
                 for row in rows)
    if defect:
        return "defective"
    statuses = {row["status"] for row in rows
                if not (row["status"] == "Failed" and row["property"] == "runtime_assert")}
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
    #v0.16.32 sec2: the merge gate and the verification conclusion are
    #independent, so a passing gate no longer implies a passed
    #conclusion — incompleteness on contract-less sweep functions and
    #may-fail asserts leave the gate open. What a passing gate still
    #rules out is any real Failed row: defects block everywhere.
    if report.get("gate") == "passed" and not rows:
        raise ValueError("invalid passing result")
    if report.get("gate") == "passed" and any(
            row["status"] == "Failed" and row["property"] != "runtime_assert"
            for row in rows):
        raise ValueError("invalid passing result")
    return rows
