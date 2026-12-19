# test_impact_test.py -- self-test corpus for the T0 impact mapper.
# Pins the conservative mapping contract (gate_tiering_design.md):
# narrow high-confidence src leaves map to families, wide surfaces
# (compiler frontend) stay UNMAPPED so T0 falls back to full Debug
# units, tests/ changes select their own test, ignore globs silence
# no-impact paths, and merged families produce duplicate-free combined
# selectors; the real families file maps the v0.13.16 pipelines while
# its cast e2e rule selects keyword-named corpora and its e2e-uses rule
# selects construct-bearing corpora by code content.
# Run: python test_impact_test.py
# Verdict line: "GATE test_impact_selftest: PASS" (or FAIL), exit
# code follows.

import re
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_impact import (_parse_families, _parse_families_with_content,  # pyright: ignore[reportPrivateUsage]
                         code_only, compute_impact, load_corpora)
from impact_content_cases import run as run_content_tests  # pyright: ignore[reportMissingImports]

# These functions report failures through main(), not pytest assertions.
__test__ = False


def test_code_only_preserves_token_boundaries_and_ignores_literals():
    source = ('"x as Target"; // x as Target\n'
              '/* it\'s */ x as/*c*/Target; '
              'Box</*c*/T>; Box<out/*c*/T>; c = \'x\';\r\n')
    cleaned = code_only(source)
    check(len(re.findall(r"\bas\s+[A-Za-z_]", cleaned)) == 1,
          "code_only: literals/comments must not produce content matches")
    check("asTarget" not in cleaned,
          "code_only: comments must preserve a token boundary")
    check(cleaned.endswith(";\r\n"),
          "code_only: newlines outside masked tokens must be preserved")


def test_code_only_does_not_start_comments_inside_literals():
    source = '"// not a comment /* either */"; x as Target; \'/\\\'\'; y as Other'
    cleaned = code_only(source)
    check(len(re.findall(r"\bas\s+[A-Za-z_]", cleaned)) == 2,
          "code_only: comment markers inside literals must stay literal")


def test_code_only_masks_multiline_comments_as_one_space():
    cleaned = code_only("x/* first\r\nsecond */as Target")
    check(cleaned == "x as Target",
          "code_only: multiline comments must be one space, got %r"
          % cleaned)


def test_code_only_terminates_literals_at_line_end():
    # The lexer ends every literal at its line; an unterminated quote
    # must not swallow the next line's code out of the corpus content.
    cleaned = code_only('a as X; s = "bad\nb as Y;')
    check(len(re.findall(r"\bas\s+[A-Za-z_]", cleaned)) == 2,
          "code_only: an unterminated literal must stop at the line "
          "end, got %r" % cleaned)


def test_load_corpora_uses_manifest_shapes_and_sorted_recursive_files():
    with tempfile.TemporaryDirectory() as temporary:
        e2e_dir = Path(temporary)
        families_dir = e2e_dir / "families"
        families_dir.mkdir()
        (families_dir / "01-main.txt").write_text(
            "alpha 0\nbeta 0\ngamma 0\ndelta 0\n", encoding="utf-8")
        (e2e_dir / "alpha.n").write_text("alpha", encoding="utf-8")
        beta_dir = e2e_dir / "beta"
        (beta_dir / "nested").mkdir(parents=True)
        (beta_dir / "z.n").write_text("z", encoding="utf-8")
        (beta_dir / "nested" / "a.n").write_text("a", encoding="utf-8")
        (beta_dir / "order.txt").write_text("must be ignored", encoding="utf-8")
        delta_dir = e2e_dir / "delta"
        delta_dir.mkdir()
        (delta_dir / "invalid.n").write_bytes(b"ok\xfftail")

        corpora = load_corpora(e2e_dir)
        check(set(corpora) == {"alpha", "beta", "delta"},
              "load_corpora: present manifest entries mismatch: %r"
              % sorted(corpora))
        check(corpora.get("alpha") == "alpha",
              "load_corpora: single-file entry was not loaded")
        check(corpora.get("beta") == "a z",
              "load_corpora: recursive files were not sorted/concatenated: %r"
              % corpora.get("beta"))
        check("�" in corpora.get("delta", ""),
              "load_corpora: invalid UTF-8 must use replacement decoding")


def test_load_corpora_prefers_directory_when_both_shapes_exist():
    # The runner treats a manifest entry as multi-module the moment a
    # directory exists (run_e2e_tests.py checks isdir first), so the
    # loader must read the same shape or judge content the runner
    # never compiles.
    with tempfile.TemporaryDirectory() as temporary:
        e2e_dir = Path(temporary)
        families_dir = e2e_dir / "families"
        families_dir.mkdir()
        (families_dir / "01-main.txt").write_text(
            "alpha 0\n", encoding="utf-8")
        (e2e_dir / "alpha.n").write_text("single", encoding="utf-8")
        alpha_dir = e2e_dir / "alpha"
        (alpha_dir / "nested").mkdir(parents=True)
        (alpha_dir / "nested" / "mod.n").write_text(
            "directory", encoding="utf-8")
        corpora = load_corpora(e2e_dir)
        check(corpora.get("alpha") == "directory",
              "load_corpora: a coexisting directory must win over the "
              "single file (the runner compiles the directory), got %r"
              % corpora.get("alpha"))


def test_load_corpora_excludes_the_examples_manifest():
    # examples/ corpora are gated by ctest (project_compile/
    # project_run), never by content rules: the examples manifest is
    # not part of the families bundle, so the loader must not read it.
    with tempfile.TemporaryDirectory() as temporary:
        e2e_dir = Path(temporary)
        families_dir = e2e_dir / "families"
        families_dir.mkdir()
        (families_dir / "01-main.txt").write_text(
            "alpha 0\n", encoding="utf-8")
        (e2e_dir / "examples_manifest.txt").write_text(
            "ex_only 0\n", encoding="utf-8")
        (e2e_dir / "alpha.n").write_text("value as Target",
                                         encoding="utf-8")
        (e2e_dir / "ex_only.n").write_text("value as Target",
                                           encoding="utf-8")
        corpora = load_corpora(e2e_dir)
        check(set(corpora) == {"alpha"},
              "load_corpora: the examples manifest must stay outside "
              "the content corpus set, got %r" % sorted(corpora))


FAMILIES = """#family <name> rule <arg>
family serialization src src/vm/IntrinsicsByteStream.cpp
family serialization unit bs_|serial|ncu_package
family serialization e2e ^(bs_|file_)
family concurrency src src/vm/VmExecutorConc*.cpp
family concurrency unit thread|conc|domainlock
family concurrency e2e ^(conc_|carrier)
ignore docs/**
"""

CONTENT_FAMILY = """family cast src src/compiler/CastInfo.cpp
family cast unit cast_tests
family cast e2e cast_
family cast e2e-uses \\bas\\s+[A-Za-z_]
"""


failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)


def test_parser_keeps_compatibility_tuple_and_content_rules():
    parsed = _parse_families(CONTENT_FAMILY)
    extended = _parse_families_with_content(CONTENT_FAMILY)
    check(len(parsed) == 4,
          "parser: compatibility parser must keep four return values")
    check(parsed[2].get("cast") == "cast_tests",
          "parser: unit selector changed in compatibility tuple")
    check(parsed[3].get("cast") == "cast_",
          "parser: e2e selector changed in compatibility tuple")
    check(len(extended) == 5,
          "parser: extended parser must add one content-rule value")
    if len(extended) == 5:
        check(extended[4].get("cast") == [r"\bas\s+[A-Za-z_]"],
              "parser: content selector missing from extended tuple")


def test_content_rules_are_lazy_and_add_escaped_anchored_names():
    calls = []

    def loader():
        calls.append(True)
        return {
            "z.name": "\"x as LiteralOnly\"",
            "a+name": "value as Target",
            "plain": "value + other",
        }

    impact = compute_impact(["src/compiler/CastInfo.cpp"], CONTENT_FAMILY,
                            corpus_loader=loader)
    check(len(calls) == 1,
          "impact: content loader must run once for a matched family")
    check(re.fullmatch(impact.e2e_regex, "a+name") is not None,
          "impact: content hit must be selected with an anchored escaped name")
    check(re.fullmatch(impact.e2e_regex, "z.name") is None,
          "impact: literal-only corpus must not be selected by content")
    check(re.fullmatch(impact.e2e_regex, "plain") is None,
          "impact: non-matching corpus must not be selected by content")


def test_content_loader_is_not_called_without_a_content_family():
    calls = []

    def loader():
        calls.append(True)
        return {"unused": "value as Target"}

    compute_impact(["src/vm/IntrinsicsByteStream.cpp"], FAMILIES,
                   corpus_loader=loader)
    check(calls == [],
          "impact: loader must remain lazy when no content family matches")


def test_content_family_requires_a_loader():
    try:
        compute_impact(["src/compiler/CastInfo.cpp"], CONTENT_FAMILY)
    except ValueError as exc:
        message = str(exc)
        check("corpus_loader" in message,
              "impact: missing loader error must name corpus_loader")
        check("cast" in message,
              "impact: missing loader error must name the family, "
              "got %r" % message)
        check("e2e-uses" in message and "\\bas" in message,
              "impact: missing loader error must quote the offending "
              "rule, got %r" % message)
    else:
        check(False, "impact: content family without loader must fail "
              "loudly")
def test_budget_drops_content_before_e2e_and_unit():
    families = ("family huge src src/compiler/CastInfo.cpp\n"
                "family huge unit unit_selector\n"
                "family huge e2e named_\n"
                "family huge e2e-uses x\n")
    corpora = {"content_%03d" % index: "x"
               for index in range(20)}
    impact = compute_impact(
        ["src/compiler/CastInfo.cpp"], families,
        corpus_loader=lambda: corpora, output_regex_budget=100)
    check(impact.e2e_regex == "named_",
          "budget: first fallback must discard only content names, got %r"
          % impact.e2e_regex)
    check(impact.unit_regex == "unit_selector",
          "budget: content fallback must retain unit selector")
    check([item["level"] for item in impact.budget_fallbacks] == [1],
          "budget: expected level-one fallback, got %r"
          % impact.budget_fallbacks)


def test_budget_can_drop_e2e_then_use_unit_dot():
    families = ("family huge src src/compiler/CastInfo.cpp\n"
                "family huge unit " + "u" * 80 + "\n"
                "family huge e2e " + "e" * 80 + "\n")
    impact = compute_impact(["src/compiler/CastInfo.cpp"], families,
                            output_regex_budget=20)
    check(impact.e2e_regex == "",
          "budget: second fallback must remove e2e selector")
    check(impact.unit_regex == ".",
          "budget: third fallback must use unit dot selector")
    check([item["level"] for item in impact.budget_fallbacks] == [2, 3],
          "budget: fallback order must be e2e then unit, got %r"
          % impact.budget_fallbacks)
    check(len(impact.unit_regex) + len(impact.e2e_regex) <= 20,
          "budget: final selectors must fit the injected budget")


def test_budget_must_be_at_least_one():
    # The ladder ends at the one-character dot selector; a budget below
    # one cannot be satisfied by anything and would degrade every
    # mapping round, so it is a caller bug and must fail loudly.
    try:
        compute_impact(["src/vm/IntrinsicsByteStream.cpp"], FAMILIES,
                       output_regex_budget=0)
    except ValueError as exc:
        check("budget" in str(exc),
              "impact: a nonpositive budget must be rejected naming the "
              "budget, got %r" % exc)
    else:
        check(False, "impact: output_regex_budget < 1 must fail loudly")


def test_cli_loads_content_corpora_from_explicit_e2e_dir():
    with tempfile.TemporaryDirectory() as temporary:
        root = Path(temporary)
        (root / "families").mkdir()
        (root / "families" / "01-main.txt").write_text(
            "alpha 0\n", encoding="utf-8")
        (root / "alpha.n").write_text("value as Target", encoding="utf-8")
        families_path = root / "rules.txt"
        families_path.write_text(CONTENT_FAMILY, encoding="utf-8")
        command = [sys.executable, "-I",
                   str(Path(__file__).with_name("test_impact.py")),
                   "--e2e-dir", str(root), str(families_path),
                   "src/compiler/CastInfo.cpp"]
        completed = subprocess.run(command, capture_output=True, text=True,
                                   check=False)
        check(completed.returncode == 0,
              "cli: explicit e2e directory must succeed, got rc=%d stderr=%r"
              % (completed.returncode, completed.stderr))
        check("alpha" in completed.stdout,
              "cli: content-selected corpus missing from stdout: %r"
              % completed.stdout)


def test_cli_rejects_content_mapping_without_e2e_dir():
    with tempfile.TemporaryDirectory() as temporary:
        families_path = Path(temporary) / "rules.txt"
        families_path.write_text(CONTENT_FAMILY, encoding="utf-8")
        command = [sys.executable, "-I",
                   str(Path(__file__).with_name("test_impact.py")),
                   str(families_path), "src/compiler/CastInfo.cpp"]
        completed = subprocess.run(command, capture_output=True, text=True,
                                   check=False)
        check(completed.returncode == 2,
              "cli: missing e2e directory must return usage rc=2, got %d"
              % completed.returncode)
        check("corpus_loader" in completed.stderr,
              "cli: missing e2e directory error must name corpus_loader, got %r"
              % completed.stderr)


def test_cli_reports_budget_fallback_warning():
    # The CLI answers with the machine-readable budget channel: the
    # level-3 unit degradation prints a WARNING on stderr while the
    # selector line stays stdout-clean for bash command substitution.
    with tempfile.TemporaryDirectory() as temporary:
        root = Path(temporary)
        families_path = root / "rules.txt"
        families_path.write_text(
            "family huge src src/compiler/CastInfo.cpp\n"
            "family huge unit " + "u" * 30001 + "\n",
            encoding="utf-8")
        command = [sys.executable, "-I",
                   str(Path(__file__).with_name("test_impact.py")),
                   str(families_path), "src/compiler/CastInfo.cpp"]
        completed = subprocess.run(command, capture_output=True, text=True,
                                  check=False)
        check(completed.returncode == 0,
              "cli: the budget fallback run must still map (rc=%d): %r"
              % (completed.returncode, completed.stderr))
        check("WARNING: regex budget fallback output=unit level=3"
              in completed.stderr,
              "cli: the budget fallback must warn on stderr, got %r"
              % completed.stderr)
        check("unit ." in completed.stdout,
              "cli: the level-3 fallback must print the conservative "
              "dot selector, got %r" % completed.stdout)


def test_tests_stem_is_escaped_in_the_unit_selector():
    # Task 16b review (I-3); merged-tree ruling: the stem joins the
    # selector with the `test_` prefix stripped (no ctest entry name
    # carries that prefix -- e.g. test_cast_chain.cpp registers as
    # `cast_chain_tests`) and regex metacharacters escaped, or the -R
    # selector silently matches a different entry set (or fails to
    # compile and degrades the whole round).
    impact = compute_impact(["tests/odd/test_a+b.cpp"], FAMILIES)
    check(impact.unit_regex == re.escape("a+b"),
          "impact: the tests/ stem must join the selector escaped, got %r"
          % impact.unit_regex)


def test_leaf_file_maps_to_family():
    impact = compute_impact(
        ["src/vm/IntrinsicsByteStream.cpp"], FAMILIES)
    check(impact.unmapped == [],
          "impact: mapped leaf must not be unmapped, got %r"
          % impact.unmapped)
    check("bs_|serial|ncu_package" == impact.unit_regex,
          "impact: unit selector wrong, got %r" % impact.unit_regex)
    check("^(bs_|file_)" == impact.e2e_regex,
          "impact: e2e selector wrong, got %r" % impact.e2e_regex)


def test_unknown_src_is_unmapped():
    impact = compute_impact(["src/foo/Whatever.cpp"], FAMILIES)
    check(impact.unmapped == ["src/foo/Whatever.cpp"],
          "impact: unknown src must be unmapped, got %r" % impact.unmapped)


def test_tests_file_selects_own_test():
    impact = compute_impact(
        ["tests/test_vm/test_stabilize_copy.cpp"], FAMILIES)
    check(impact.unmapped == [], "impact: tests/ file must map")
    check(impact.unit_regex == "stabilize_copy",
          "impact: tests/ file must select its ctest entry core, got %r"
          % impact.unit_regex)


def test_families_merge_without_duplicates():
    impact = compute_impact(
        ["src/vm/IntrinsicsByteStream.cpp",
         "src/vm/VmExecutorConcPoll.cpp"], FAMILIES)
    check(impact.unit_regex.count("conc") == 1,
          "impact: merged unit regex must dedupe, got %r"
          % impact.unit_regex)


def test_ignore_glob_silences_path():
    impact = compute_impact(["docs/user_manual/zh/x.md"], FAMILIES)
    check(impact.unmapped == [],
          "impact: ignored path must not be unmapped")
    check(impact.unit_regex == "" and impact.e2e_regex == "",
          "impact: ignored path must contribute nothing")


def test_family_without_unit_rule_is_unmapped():
    broken = FAMILIES + "family ghost src src/vm/Ghost.cpp\n"
    impact = compute_impact(["src/vm/Ghost.cpp"], broken)
    check(impact.unmapped == ["src/vm/Ghost.cpp"],
          "impact: a src-matched family with no unit rule is a data "
          "bug and must fall back, got %r" % impact.unmapped)


def main():
    test_code_only_preserves_token_boundaries_and_ignores_literals()
    test_code_only_does_not_start_comments_inside_literals()
    test_code_only_masks_multiline_comments_as_one_space()
    test_code_only_terminates_literals_at_line_end()
    test_load_corpora_uses_manifest_shapes_and_sorted_recursive_files()
    test_load_corpora_prefers_directory_when_both_shapes_exist()
    test_load_corpora_excludes_the_examples_manifest()
    test_content_rules_are_lazy_and_add_escaped_anchored_names()
    test_content_loader_is_not_called_without_a_content_family()
    test_content_family_requires_a_loader()
    test_budget_drops_content_before_e2e_and_unit()
    test_budget_can_drop_e2e_then_use_unit_dot()
    test_budget_must_be_at_least_one()
    test_cli_loads_content_corpora_from_explicit_e2e_dir()
    test_cli_rejects_content_mapping_without_e2e_dir()
    test_cli_reports_budget_fallback_warning()
    test_parser_keeps_compatibility_tuple_and_content_rules()
    test_tests_stem_is_escaped_in_the_unit_selector()
    test_leaf_file_maps_to_family()
    test_unknown_src_is_unmapped()
    test_tests_file_selects_own_test()
    test_families_merge_without_duplicates()
    test_ignore_glob_silences_path()
    test_family_without_unit_rule_is_unmapped()
    failures.extend(run_content_tests())
    if failures:
        for f in failures:
            print("FAIL: %s" % f)
        print("GATE test_impact_selftest: FAIL (%d)" % len(failures))
        return 1
    print("GATE test_impact_selftest: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
