# acceptance_harvest_test.py -- self-test for the acceptance-example
# harvester (tools/acceptance_harvest.py). Pins the v0.16.33 sec4
# contract: rows come from REAL lines (the emitted provenance comment
# names a file and a line that exists and carries the example literal),
# the target hint is taken only from a fully spelled <target name="...">
# line above the example (a "%s" template line yields no hint), identical
# rows deduplicate to the first provenance with the duplicate counted,
# and the written XML re-parses with each <example> preceded by its
# source comment.
# Run: pytest tools/acceptance_harvest_test.py
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from acceptance_harvest import harvest, write_xml


def make_tree(tmp, files):
    for name, text in files.items():
        path = tmp / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf8")


def test_rows_hints_and_provenance(tmp_path):
    make_tree(tmp_path, {
        "tests/verification/check_demo.py": (
            "POLICY = ('<verification baseline=\"accepted.n\">'\n"
            "          '<target name=\"Int32 twice(Int32 x)\">'\n"
            "          '<example name=\"ok\" inputs=\"5\" expected=\"10\"/>'\n"
            "          '</target></verification>')\n"),
        "tests/e2e/demo_policy.n": (
            "// a policy fragment kept with the corpus\n"
            "<target name=\"Int32 f(Int32 x)\">\n"
            "<example name=\"one\" inputs=\"1\" expected=\"2\"/>\n"
            "</target>\n")})
    result = harvest(tmp_path, ["tests/verification/check_demo.py", "tests/e2e/demo_policy.n"])
    rows = result["rows"]
    assert len(rows) == 2, rows
    first = rows[0]
    assert (first["name"], first["inputs"], first["expected"]) == ("ok", "5", "10"), first
    assert first["source"] == "tests/verification/check_demo.py", first
    assert first["line"] == 3, first
    assert first["hint"] == "Int32 twice(Int32 x)", first
    second = rows[1]
    assert second["hint"] == "Int32 f(Int32 x)" and second["source"].endswith(".n"), second
    assert result["totals"]["rows"] == 2 and result["totals"]["files"] == 2, result["totals"]
    #Every provenance names a real line that carries the literal.
    for row in rows:
        text = (tmp_path / row["source"]).read_text(encoding="utf8").splitlines()
        assert row["line"] <= len(text) and "example" in text[row["line"] - 1], row


def test_template_target_yields_no_hint(tmp_path):
    make_tree(tmp_path, {
        "tests/verification/check_demo.py": (
            "identity = \"Int32 identity(Int32 x)\"\n"
            "policy = ('<verification baseline=\"accepted.n\"><target name=\"%s\">'\n"
            "          '<example name=\"zero\" inputs=\"0\" expected=\"0\"/></target></verification>' % identity)\n")})
    result = harvest(tmp_path, ["tests/verification/check_demo.py"])
    row = result["rows"][0]
    assert row["hint"] is None, row
    assert result["totals"]["hints"] == 0, result["totals"]


def test_duplicates_collapse_to_first_provenance(tmp_path):
    make_tree(tmp_path, {
        "tests/verification/check_demo.py": (
            "'<target name=\"Int32 f(Int32 x)\">'\n"
            "'<example name=\"ok\" inputs=\"5\" expected=\"10\"/>'\n"
            "'<example name=\"ok\" inputs=\"5\" expected=\"10\"/>'\n")})
    result = harvest(tmp_path, ["tests/verification/check_demo.py"])
    assert len(result["rows"]) == 1 and result["totals"]["duplicates"] == 1, result


def test_bad_bytes_fixture_does_not_stop_the_scan(tmp_path):
    #src_not_utf8.n-class fixtures carry deliberate bad bytes; the scan
    #tolerates them and the other files still yield their rows.
    make_tree(tmp_path, {"tests/e2e/src_not_utf8.n": ""})
    (tmp_path / "tests/e2e/src_not_utf8.n").write_bytes(b"// \xd6 bad\nint main() { return 0; }\n")
    make_tree(tmp_path, {
        "tests/verification/check_demo.py": (
            "'<target name=\"Int32 f(Int32 x)\">'\n"
            "'<example name=\"ok\" inputs=\"7\" expected=\"14\"/>'\n")})
    result = harvest(tmp_path, ["tests/e2e/src_not_utf8.n", "tests/verification/check_demo.py"])
    assert result["totals"]["rows"] == 1 and result["totals"]["files"] == 2, result


def test_written_xml_reparses_with_comments(tmp_path):
    make_tree(tmp_path, {
        "tests/verification/check_demo.py": (
            "'<target name=\"Int32 f(Int32 x)\">'\n"
            "'<example name=\"ok\" inputs=\"5\" expected=\"10\"/>'\n")})
    result = harvest(tmp_path, ["tests/verification/check_demo.py"])
    out = tmp_path / "out" / "harvest.xml"
    out.parent.mkdir()
    write_xml(result, out)
    parser = ET.XMLParser(target=ET.TreeBuilder(insert_comments=True))
    root = ET.parse(out, parser=parser).getroot()
    assert root.tag == "harvest" and root.get("schema") == "1"
    children = list(root)
    assert len(children) == 2, children
    comment, example = children
    assert example.tag == "example" and example.get("inputs") == "5"
    assert "check_demo.py:2" in comment.text, comment.text
    #The traceability property holds against the fixture tree itself.
    source, line = comment.text.strip().rsplit(":", 1)
    assert "example" in (tmp_path / source).read_text(encoding="utf8").splitlines()[int(line) - 1]
