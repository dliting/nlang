"""Snippet-suite parsing half: block extraction, exit-code derivation,
and program grouping. Pure text logic, no binaries needed; the
compile+run gate itself lives in test_snippets_audit.py."""
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src"))
from nlang_docs.snippets import (  # noqa: E402
    expected_exit, group_programs, parse_blocks)


def test_parse_blocks_keeps_labels_and_skips_other_fences():
    doc = "text\n```text\nnot nlang\n```\n```nlang\nint main() { return 7; }\n```\n"
    blocks, problems = parse_blocks(doc)
    assert problems == []
    assert len(blocks) == 1
    assert blocks[0].lang == "nlang"
    assert blocks[0].label is None
    assert "return 7;" in blocks[0].code

    labeled, _ = parse_blocks(
        "```nlang modules/main.n\nint main() { return 0; }\n```\n")
    assert labeled[0].label == "modules/main.n"


def test_parse_blocks_reports_unclosed_fence():
    #An unclosed fence swallows the rest of the page in markdown, so the
    #audit must say its scope shrank instead of quietly auditing less.
    doc = ("```nlang\nint main() { return 7; }\n```\n"
           "prose\n```text\nnever closed\n")
    blocks, problems = parse_blocks(doc)
    assert len(blocks) == 1
    assert len(problems) == 1
    assert "line 5" in problems[0]
    assert "not audited" in problems[0]


def test_expected_exit_single_guard_pattern_and_no_main():
    assert expected_exit("int main() { return 7; }") == 7
    #Doc convention: `return 1;` is the failure sentinel, the featured
    #code sits in the self-check guard — several returns derive to the max.
    assert expected_exit(
        "int main() { if (x == 30) { return 30; } return 1; }") == 30
    assert expected_exit("int main() { io.printLine(1); }") == 0
    #helpers without main are skipped by the audit, not derived to 0
    assert expected_exit("int twice(int x) { return x * 2; }") is None
    #a negative return cannot name a process exit code — refuse it
    with pytest.raises(ValueError):
        expected_exit("int main() { return -1; }")
    #a return whose value is not a literal promises no exit code
    assert expected_exit("int f() { return 1; }\nint main() { return f(); }") is None
    assert expected_exit(
        "int main() { if (x) { return 5; } return compute(); }") is None


def test_grouping_labeled_helpers_join_previous_program():
    doc = (
        "```nlang modules/main.n\n"
        "import utils.helper;\nint main() { return 42; }\n"
        "```\n"
        "```nlang modules/helper.n\n"
        "int twice(int x) { return x * 2; }\n"
        "```\n"
        "```nlang modules/utils/helper.n\n"
        "int answer() { return 42; }\n"
        "```\n")
    blocks, _ = parse_blocks(doc)
    programs, fragments, problems = group_programs(blocks)
    assert problems == []
    assert fragments == []
    assert len(programs) == 1
    assert set(programs[0].files) == {
        "modules/main.n", "modules/helper.n", "modules/utils/helper.n"}
    assert programs[0].entry == "modules/main.n"


def test_grouping_bare_helpers_without_program_are_fragments():
    doc = "```nlang\nint twice(int x) { return x * 2; }\n```\n"
    blocks, _ = parse_blocks(doc)
    programs, fragments, problems = group_programs(blocks)
    assert programs == []
    assert fragments == [blocks[0]]
    assert problems == []


def _labeled_block_doc(label, code="int twice(int x) { return x * 2; }\n"):
    return "```nlang %s\n%s```\n" % (label, code)


def test_grouping_refuses_escaping_labels(tmp_path):
    #A <path> label becomes a file under the scratch dir; one that is
    #absolute or climbs out with '..' would write outside it, so the
    #grouping refuses it instead of rewriting the author's path. (The
    #backslash-rooted spelling is a Windows separator attack and has its
    #own win32-only test below — on POSIX a backslash is a legal
    #filename character and the guard must NOT flag it.)
    absolute = str(Path(tmp_path.anchor or "/") / "escape.n")
    cases = [(absolute, "escape.n"),
             ("modules/../helper.n", "'modules/../helper.n'")]
    for label, fragment in cases:
        doc = (_labeled_block_doc("modules/main.n",
                                  "int main() { return 0; }\n")
               + _labeled_block_doc(label))
        programs, fragments, problems = group_programs(parse_blocks(doc)[0])
        assert len(programs) == 1
        assert fragments == []
        assert len(problems) == 1, label
        assert "line 4" in problems[0]
        assert fragment in problems[0]
    #The guard covers entries too, not just helpers.
    doc = _labeled_block_doc(absolute, "int main() { return 0; }\n")
    programs, fragments, problems = group_programs(parse_blocks(doc)[0])
    assert programs == []
    assert fragments == []
    assert len(problems) == 1
    assert "line 1" in problems[0]


@pytest.mark.skipif(
    sys.platform != "win32",
    reason="the backslash-rooted escape is a Windows separator attack; "
           "POSIX treats a backslash as a legal filename character")
def test_grouping_refuses_backslash_escape_labels():
    doc = (_labeled_block_doc("modules/main.n",
                              "int main() { return 0; }\n")
           + _labeled_block_doc("..\\helper.n"))
    programs, fragments, problems = group_programs(parse_blocks(doc)[0])
    assert len(programs) == 1
    assert fragments == []
    assert len(problems) == 1
    assert "line 4" in problems[0]
    assert "helper.n" in problems[0]


def test_grouping_refuses_duplicate_labels():
    doc = (_labeled_block_doc("modules/main.n", "int main() { return 0; }\n")
           + _labeled_block_doc("modules/helper.n")
           + _labeled_block_doc("modules/helper.n"))
    programs, fragments, problems = group_programs(parse_blocks(doc)[0])
    assert len(programs) == 1
    assert set(programs[0].files) == {
        "modules/main.n", "modules/helper.n"}
    assert fragments == []
    assert len(problems) == 1
    assert "line 7" in problems[0]
    assert "modules/helper.n" in problems[0]
    #Duplicating the entry's own label is the same refusal.
    doc = (_labeled_block_doc("modules/main.n", "int main() { return 0; }\n")
           + _labeled_block_doc("modules/main.n"))
    programs, fragments, problems = group_programs(parse_blocks(doc)[0])
    assert len(programs) == 1
    assert set(programs[0].files) == {"modules/main.n"}
    assert fragments == []
    assert len(problems) == 1
    assert "line 4" in problems[0]


def test_error_quote_attaches_to_preceding_nlang_run():
    doc = ("```nlang lib.n\nint g() { return 1; }\n```\n"
           "```nlang main.n\nimport lib;\nint main() { return g(); }\n```\n"
           "\n```text\nError: boom here\n```\n"
           "```nlang\nint main() { return 0; }\n```\n")
    blocks, problems = parse_blocks(doc)
    assert problems == []
    assert blocks[0].error_quote == ["Error: boom here"]
    assert blocks[1].error_quote == ["Error: boom here"]
    assert blocks[2].error_quote is None


def test_error_quote_not_attached_across_other_fence():
    doc = ("```nlang\nint main() { return 0; }\n```\n"
           "```bash\nls\n```\n"
           "```nlang\nint main() { return 1; }\n```\n"
           "```text\nError: only the last block\n```\n")
    blocks, _ = parse_blocks(doc)
    assert blocks[0].error_quote is None
    assert blocks[1].error_quote == ["Error: only the last block"]


def test_error_quote_not_attached_across_prose_paragraph():
    #A paragraph of prose between fences starts a new example: a
    #runnable program that merely precedes the error example (blank
    #lines and prose away) keeps its fences unclaimed, or the quote
    #would swallow a program it never demonstrated.
    doc = ("```nlang\nint main() { return 3; }\n```\n"
           "```nlang lib.n\nint g() { return 1; }\n```\n"
           "\nSome prose between the fences.\n\n"
           "```nlang main.n\nimport lib;\nint main() { return g(); }\n```\n"
           "\n```text\nError: boom here\n```\n")
    blocks, problems = parse_blocks(doc)
    assert problems == []
    assert blocks[0].error_quote is None
    assert blocks[1].error_quote is None
    assert blocks[2].error_quote == ["Error: boom here"]


def test_bare_mainless_blocks_are_fragments_not_problems():
    doc = "```nlang\nint twice(int x) { return x * 2; }\n```\n"
    blocks, _ = parse_blocks(doc)
    programs, fragments, problems = group_programs(blocks)
    assert programs == []
    assert problems == []
    assert len(fragments) == 1
