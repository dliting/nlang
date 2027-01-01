"""The closeout stamp checklist is a script, not a memory item.

Stamping moves VERSION and both specification anchors in one step, so
a hand-edited anchor can no longer lag the stamp (0.16.26 and 0.16.28
both shipped that drift). Verify mode pins the same invariant the
pytest gate checks, plus --expect-changelog for the docs step: both
changelog heads must name the version being closed out (0.16.32
through 0.16.35 shipped without their zh entries).
"""
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
SCRIPT = REPO / "tools" / "stamp_version.py"


def run(args):
    return subprocess.run([sys.executable, "-I", str(SCRIPT)] + args,
                          capture_output=True, text=True)


def make_tree(tmp_path, version="0.16.35"):
    for lang, anchor in (
            ("en", "The specification describes NLang {v}. More prose.\n"),
            ("zh", "本规范描述NLang {v}。更多文字。\n")):
        index = tmp_path / "docs" / "user_manual" / lang / "specification" / "index.md"
        index.parent.mkdir(parents=True)
        index.write_text(anchor.format(v=version), encoding="utf-8", newline="")
    (tmp_path / "VERSION").write_bytes(b"0.16.35\n")
    for name in ("CHANGELOG.md", "CHANGELOG.zh-CN.md"):
        (tmp_path / name).write_text(
            "## [0.16.35] - 2027-01-01\r\n\r\nbody\r\n",
            encoding="utf-8", newline="")
    return tmp_path


def test_stamp_moves_version_and_both_anchors(tmp_path):
    tree = make_tree(tmp_path)
    result = run(["--root", str(tree), "0.16.36"])
    assert result.returncode == 0, result.stderr
    assert (tree / "VERSION").read_bytes() == b"0.16.36\n"
    en = (tree / "docs" / "user_manual" / "en" / "specification" / "index.md").read_text(encoding="utf-8")
    zh = (tree / "docs" / "user_manual" / "zh" / "specification" / "index.md").read_text(encoding="utf-8")
    assert "NLang 0.16.36" in en and "NLang 0.16.35" not in en
    assert "NLang 0.16.36" in zh and "NLang 0.16.35" not in zh


def test_stamp_refuses_when_anchor_missing(tmp_path):
    tree = make_tree(tmp_path)
    index = tree / "docs" / "user_manual" / "zh" / "specification" / "index.md"
    index.write_text("no anchor here\n", encoding="utf-8", newline="")
    result = run(["--root", str(tree), "0.16.36"])
    assert result.returncode == 1


def test_stamp_refuses_bad_version_shape(tmp_path):
    tree = make_tree(tmp_path)
    assert run(["--root", str(tree), "0.16"]).returncode == 1


def test_verify_green_on_consistent_tree(tmp_path):
    tree = make_tree(tmp_path)
    result = run(["--root", str(tree), "--verify", "--expect-changelog"])
    assert result.returncode == 0, result.stdout


def test_verify_red_on_anchor_drift(tmp_path):
    tree = make_tree(tmp_path)
    (tree / "VERSION").write_bytes(b"0.16.36\n")
    assert run(["--root", str(tree), "--verify", "--expect-changelog"]).returncode == 1


def test_verify_red_on_changelog_head_drift(tmp_path):
    tree = make_tree(tmp_path)
    (tree / "CHANGELOG.zh-CN.md").write_text(
        "## [0.16.34] - 2026-12-31\r\n", encoding="utf-8", newline="")
    assert run(["--root", str(tree), "--verify", "--expect-changelog"]).returncode == 1


def test_verify_without_changelog_flag_ignores_heads(tmp_path):
    tree = make_tree(tmp_path)
    (tree / "CHANGELOG.md").write_text("stale head\r\n", encoding="utf-8", newline="")
    assert run(["--root", str(tree), "--verify"]).returncode == 0


def test_live_tree_is_consistent():
    # Every committed tree must pass --verify: the stamp script moves
    # VERSION and both anchors together, so a red live check means a
    # hand stamp missed an anchor (the 0.16.26/0.16.28 failure shape).
    result = run(["--root", str(REPO), "--verify"])
    assert result.returncode == 0, result.stdout
