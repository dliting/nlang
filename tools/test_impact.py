# test_impact.py -- the T0 impact mapper for the tiered gates
# (docs/dev/gate_tiering_design.md). Maps changed source paths onto
# test families via tools/test_families.txt; the union of the matched
# families' selectors is the T0 leg. Conservatism rules:
#   - a changed path no family covers is UNMAPPED -> the caller falls
#     back to full Debug units (never "fewer tests");
#   - a src-matched family with no unit rule is a families-file data
#     bug and reports UNMAPPED too (loud, not silent);
#   - tests/** test files select their own test: the stem minus the
#     `test_` prefix (no ctest entry name carries the `test_` prefix,
#     so the bare stem would match nothing); re.escape keeps regex
#     metacharacters in file names literal;
#   - ignore globs silence paths with no test impact (docs).
#
# Families file format (tools/test_families.txt):
#   family <name> src <glob>
#   family <name> unit <ctest -R regex fragment>
#   family <name> e2e <manifest-name regex fragment>
#   family <name> e2e-uses <source-content regex> (code-only corpus rule)
#   ignore <glob>
#
# The CLI accepts --e2e-dir before the families file when content rules are
# present. Its output regex budget is shared by unit and e2e selectors.
# Output lines: "unit <regex>", "e2e <regex>", "UNMAPPED <path>".
# Exit 0 mapped, 3 unmapped present (caller falls back).

import argparse
import fnmatch
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path, PurePosixPath

sys.path.insert(0, str(Path(__file__).resolve().parent))
from gate_time_table import main_manifest_files


# Lexical starts are scanned once; the handlers skip complete literals or
# comments so comment markers inside literals are never reinterpreted.
_LEXICAL_START_RE = re.compile(r'"|\'|//|/\*')


def code_only(source):
    """Blank literals and comments while preserving code token boundaries."""
    chunks = []
    position = 0
    while True:
        match = _LEXICAL_START_RE.search(source, position)
        if match is None:
            chunks.append(source[position:])
            break
        start = match.start()
        chunks.append(source[position:start])
        marker = match.group()
        if marker == "//":
            end = len(source)
            for newline in ("\r", "\n"):
                newline_position = source.find(newline, start + 2)
                if newline_position >= 0:
                    end = min(end, newline_position)
            chunks.append(" ")
            position = end
            continue
        if marker == "/*":
            end = source.find("*/", start + 2)
            position = len(source) if end < 0 else end + 2
            chunks.append(" ")
            continue
        quote = marker
        cursor = start + 1
        while cursor < len(source):
            if source[cursor] == "\\":
                if cursor + 1 < len(source) \
                        and source[cursor + 1] not in ("\r", "\n"):
                    cursor += 2
                    continue
                break
            if source[cursor] in ("\r", "\n"):
                # Lexer-faithful: literals end at their line, so an
                # unterminated quote must not swallow the next line.
                break
            if source[cursor] == quote:
                cursor += 1
                break
            cursor += 1
        chunks.append(" ")
        position = cursor
    return "".join(chunks)


def _manifest_names(e2e_dir):
    for manifest_path in main_manifest_files(e2e_dir):
        for line in manifest_path.read_text(encoding="utf-8").splitlines():
            fields = line.split()
            if fields and not fields[0].startswith("#"):
                yield fields[0]


def load_corpora(e2e_dir):
    """Load present logical manifest corpora from the split e2e tree."""
    root = Path(e2e_dir)
    corpora = {}
    for name in _manifest_names(root):
        directory = root / name
        single_file = root / (name + ".n")
        if directory.is_dir():
            # The runner checks the directory shape first, so a
            # coexisting entry must be read the way the runner
            # compiles it.
            source_files = sorted(path for path in directory.rglob("*.n")
                                  if path.is_file())
        elif single_file.is_file():
            source_files = [single_file]
        else:
            continue
        corpora[name] = " ".join(path.read_text(
            encoding="utf-8", errors="replace") for path in source_files)
    return corpora


DEFAULT_OUTPUT_REGEX_BUDGET = 30000


@dataclass
class Impact:
    unit_regex: str = ""
    e2e_regex: str = ""
    unmapped: list = field(default_factory=list)
    budget_fallbacks: list = field(default_factory=list)


def _norm(path):
    return PurePosixPath(path.replace("\\", "/")).as_posix()


def _validate_rule_fragment(family, kind, fragment):
    try:
        re.compile(fragment)
    except re.error as exc:
        raise ValueError("invalid %s rule for family %s: %r (%s)"
                         % (kind, family, fragment, exc)) from exc
    if re.search(r"\\(?:[1-9][0-9]*|g<[^>]+>)", fragment):
        raise ValueError("unsafe %s rule for family %s: %r "
                         "(backreferences are not allowed)"
                         % (kind, family, fragment))
    if re.search(r"\(\?P<[^>]+>|\(\?<[^=!][^>]*>", fragment):
        raise ValueError("unsafe %s rule for family %s: %r "
                         "(named capture groups are not allowed)"
                         % (kind, family, fragment))
    if re.search(r"\(\?[aiLmsux-]+\)", fragment):
        raise ValueError("unsafe %s rule for family %s: %r "
                         "(global inline flags are not allowed)"
                         % (kind, family, fragment))
    if re.search(r"\(\?\(", fragment):
        raise ValueError("unsafe %s rule for family %s: %r "
                         "(conditional groups are not allowed)"
                         % (kind, family, fragment))
    if re.search(r"\|\||\(\||\|\)|^\||\|$", fragment):
        raise ValueError("unsafe %s rule for family %s: %r "
                         "(empty alternatives are not allowed)"
                         % (kind, family, fragment))


def _merge_rule(mapping, name, fragment):
    previous = mapping.get(name)
    mapping[name] = fragment if previous is None else previous + "|" + fragment


def _parse_families_with_content(text):
    """Parse family rules, retaining content selectors for the mapper."""
    src_rules = []
    ignore_globs = []
    unit_by_family = {}
    e2e_by_family = {}
    content_by_family = {}
    for raw in text.splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        tokens = line.split()
        if tokens[0] == "ignore" and len(tokens) == 2:
            ignore_globs.append(_norm(tokens[1]))
        elif tokens[0] == "family" and len(tokens) == 4 \
                and tokens[2] in ("src", "unit", "e2e", "e2e-uses"):
            name, kind, arg = tokens[1], tokens[2], tokens[3]
            if kind == "src":
                src_rules.append((_norm(arg), name))
            else:
                # unit and e2e fragments splice straight into the ctest
                # -R selector, so every regex kind carries the same
                # safety contract.
                _validate_rule_fragment(name, kind, arg)
                if kind == "unit":
                    _merge_rule(unit_by_family, name, arg)
                elif kind == "e2e":
                    _merge_rule(e2e_by_family, name, arg)
                else:
                    content_by_family.setdefault(name, []).append(arg)
        else:
            raise ValueError("malformed families line: %r" % raw)
    return (src_rules, ignore_globs, unit_by_family, e2e_by_family,
            content_by_family)


def _parse_families(text):
    """Return the legacy four-tuple used by gate-time consumers."""
    return _parse_families_with_content(text)[:4]


def _join_regex_parts(parts):
    return "|".join(sorted(parts))


def compute_impact(changed_paths, families_text, corpus_loader=None,
                   output_regex_budget=DEFAULT_OUTPUT_REGEX_BUDGET):
    if output_regex_budget < 1:
        raise ValueError("output_regex_budget must be at least 1, got %d"
                         % output_regex_budget)
    (src_rules, ignore_globs, unit_by_family, e2e_by_family,
     content_by_family) = _parse_families_with_content(families_text)
    unit_parts = set()
    static_e2e_parts = set()
    matched_families = set()
    unmapped = []
    for raw_path in changed_paths:
        path = _norm(raw_path)
        if any(fnmatch.fnmatch(path, glob) for glob in ignore_globs):
            continue
        #tests/** test sources select their own test: the stem minus the
        #`test_` prefix (no ctest entry name carries the `test_` prefix,
        #so the bare stem would select zero tests); re.escape keeps
        #regex metacharacters in file names literal.
        if path.startswith("tests/"):
            stem = Path(path).stem
            if stem.startswith("test_"):
                # No ctest entry name carries the `test_` prefix (the
                # whole CMakeLists has no `add_test(NAME test_*` row;
                # e.g. test_cast_chain.cpp registers as
                # `cast_chain_tests`), so the bare stem would select
                # nothing. re.escape keeps regex metacharacters in
                # file names literal.
                unit_parts.add(re.escape(stem[len("test_"):]))
                continue
        families = {name for glob, name in src_rules
                    if fnmatch.fnmatch(path, glob)}
        if not families or \
                not any(name in unit_by_family for name in families):
            #No covering family, or a covering family that declares no
            #unit rule (families-file data bug): fall back conservatively.
            unmapped.append(raw_path)
            continue
        matched_families |= families
    for name in matched_families:
        unit_parts.add(unit_by_family[name])
        if name in e2e_by_family:
            static_e2e_parts.add(e2e_by_family[name])

    content_e2e_parts = set()
    content_families = sorted(set(matched_families) & set(content_by_family))
    if content_families:
        if corpus_loader is None:
            offenders = "; ".join(
                "%s %r" % (name, rule)
                for name in content_families
                for rule in content_by_family[name])
            raise ValueError("corpus_loader is required for e2e-uses "
                             "rules: %s" % offenders)
        corpora = corpus_loader()
        content_names = set()
        for name in content_families:
            rules = content_by_family[name]
            for corpus_name, source in corpora.items():
                source_code = code_only(source)
                if any(re.search(rule, source_code) for rule in rules):
                    content_names.add(corpus_name)
        if content_names:
            escaped_names = sorted(re.escape(name) for name in content_names)
            content_e2e_parts.add("^(?:%s)$" % "|".join(escaped_names))

    unit_regex = _join_regex_parts(unit_parts)
    e2e_regex = _join_regex_parts(static_e2e_parts | content_e2e_parts)
    budget_fallbacks = []
    if len(unit_regex) + len(e2e_regex) > output_regex_budget \
            and content_e2e_parts:
        budget_fallbacks.append({"output": "e2e", "level": 1,
                                "length": len(e2e_regex)})
        e2e_regex = _join_regex_parts(static_e2e_parts)
    if len(unit_regex) + len(e2e_regex) > output_regex_budget \
            and e2e_regex:
        budget_fallbacks.append({"output": "e2e", "level": 2,
                                "length": len(e2e_regex)})
        e2e_regex = ""
    if len(unit_regex) + len(e2e_regex) > output_regex_budget:
        budget_fallbacks.append({"output": "unit", "level": 3,
                                "length": len(unit_regex)})
        unit_regex = "."
    return Impact(unit_regex, e2e_regex, unmapped, budget_fallbacks)


def main():
    # The tier captures the unit/e2e regex lines through bash command
    # substitution, which keeps carriage returns; a CR that reaches a
    # ctest -R argv silently changes the regex (a CR-anchored last
    # alternative matches no entry name). The machine-readable channel
    # answers with LF line endings whatever the platform's text mode.
    if hasattr(sys.stdout, "reconfigure"):
        # In-process tests swap sys.stdout for a StringIO, which
        # normalizes line endings on its own.
        sys.stdout.reconfigure(newline="\n")
    parser = argparse.ArgumentParser(
        description="Map changed paths to tiered test selectors")
    parser.add_argument("--e2e-dir", default=None,
                        help="e2e corpus root for e2e-uses rules")
    parser.add_argument("families_file")
    parser.add_argument("changed_paths", nargs="+")
    args = parser.parse_args()
    try:
        families_text = Path(args.families_file).read_text(encoding="utf-8")
        loader = ((lambda: load_corpora(args.e2e_dir))
                  if args.e2e_dir else None)
        impact = compute_impact(args.changed_paths, families_text,
                                corpus_loader=loader)
    except (OSError, ValueError) as exc:
        print("ERROR: %s" % exc, file=sys.stderr)
        return 2
    if impact.unit_regex:
        print("unit %s" % impact.unit_regex)
    if impact.e2e_regex:
        print("e2e %s" % impact.e2e_regex)
    for fallback in impact.budget_fallbacks:
        print("WARNING: regex budget fallback output=%s level=%d "
              "original_length=%d" %
              (fallback["output"], fallback["level"],
               fallback["length"]), file=sys.stderr)
    for path in impact.unmapped:
        print("UNMAPPED %s" % path)
    if impact.unmapped:
        return 3
    return 0


if __name__ == "__main__":
    sys.exit(main())
