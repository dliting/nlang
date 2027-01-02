"""Harvest acceptance-example candidates for verification policies.

Scans the tracked verification check scripts and the e2e corpus for
<example> literals -- scalar input->expected pairs already exercising a
contract in a test -- and writes them as policy-XML example rows, each
preceded by a source comment (file:line) naming the real test line the
pair came from. The provenance check refuses to write when any comment
misses its line, so traceability is a tool property, not a review step.
The rows are candidates: a policy that adopts them unconfirmed carries
pending="true", which --strict refuses (v0.16.33 sec4). Same corpus
convention as verification_census.py; no solver, pure text.
"""
import argparse
import json
from pathlib import Path
import re
import subprocess
import sys
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
SCHEMA = 1
#One canonical spelling: name, inputs, expected, self-closing -- the
#shape every policy in the tree already uses.
EXAMPLE = re.compile(r'<example\s+name="([^"]*)"\s+inputs="([^"]*)"\s+expected="([^"]*)"\s*/>')
TARGET = re.compile(r'<target name="([^"]*)"')


def corpus(root):
    run = subprocess.run(["git", "-C", str(root), "ls-files", "--",
                          "tests/verification", "tests/e2e"],
                         capture_output=True, text=True, encoding="utf8", timeout=120)
    if run.returncode != 0:
        raise ValueError(run.stderr.strip() or "git ls-files failed")
    files = []
    for line in run.stdout.splitlines():
        if line.startswith("tests/verification/") and re.match(r"check_\w+\.py$", line.split("/")[-1]):
            files.append(line)
        elif line.startswith("tests/e2e/") and line.endswith(".n"):
            files.append(line)
    return files


def harvest(root, files):
    rows = []
    totals = {"files": 0, "rows": 0, "hints": 0, "duplicates": 0}
    seen = set()
    for relative in files:
        path = root / relative
        #errors="replace" like the census corpus readers: fixtures such
        #as src_not_utf8.n carry deliberate bad bytes, and a replaced
        #sequence can never match the ASCII literal regex anyway.
        lines = path.read_text(encoding="utf8", errors="replace").splitlines()
        totals["files"] += 1
        #A target hint attaches when the name is fully spelled; a "%s"
        #template line names the target nowhere, so it yields no hint.
        hint = None
        for number, line in enumerate(lines, 1):
            found = TARGET.search(line)
            if found and "%" not in found.group(1):
                hint = found.group(1)
            found = EXAMPLE.search(line)
            if not found:
                continue
            key = (found.group(2), found.group(3), hint)
            if key in seen:
                totals["duplicates"] += 1
                continue
            seen.add(key)
            rows.append({"name": found.group(1), "inputs": found.group(2),
                         "expected": found.group(3), "hint": hint,
                         "source": relative.replace("\\", "/"), "line": number})
            totals["rows"] += 1
            if hint:
                totals["hints"] += 1
    return {"schema": SCHEMA, "rows": rows, "totals": totals}


def check_provenance(root, rows):
    for row in rows:
        lines = (root / row["source"]).read_text(encoding="utf8", errors="replace").splitlines()
        if row["line"] > len(lines) or "example" not in lines[row["line"] - 1]:
            raise ValueError(f"provenance miss: {row['source']}:{row['line']}")


def write_xml(result, output):
    node = ET.Element("harvest", {"schema": str(SCHEMA)})
    for row in result["rows"]:
        node.append(ET.Comment(f" {row['source']}:{row['line']} "))
        attrs = {"name": row["name"], "inputs": row["inputs"], "expected": row["expected"]}
        if row["hint"]:
            attrs["hint"] = row["hint"]
        ET.SubElement(node, "example", attrs)
    ET.ElementTree(node).write(output, encoding="utf-8", xml_declaration=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--root", type=Path, default=ROOT)
    args = parser.parse_args()
    try:
        if args.output.suffix != ".xml" or args.output.exists():
            raise ValueError("use a new .xml output path")
        root = args.root.resolve()
        files = corpus(root)
        result = harvest(root, files)
        check_provenance(root, result["rows"])
        write_xml(result, args.output)
        print(json.dumps(result["totals"], ensure_ascii=False))
        return 0
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        print(f"harvest error: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
