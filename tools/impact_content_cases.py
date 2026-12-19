# impact_content_cases.py -- content selection and real-family pins.
# Invoked by test_impact_test.py as part of its existing self-test gate.

import re
from pathlib import Path

from gate_time_table import main_manifest_files
from test_impact import (_parse_families_with_content, compute_impact,
                         load_corpora)

# Checks accumulate failures for the parent script's gate verdict.
__test__ = False


failures = []


def check(cond, msg):
    if not cond:
        failures.append(msg)


def _real_families_text():
    return (Path(__file__).resolve().parent
            / "test_families.txt").read_text(encoding="utf-8")


def _regex_blank(source):
    # Independent of the delivered code_only scanner: plain regex
    # substitutions, so a scanner regression cannot hide behind the
    # census sharing its blind spot.
    text = re.sub(r"/\*.*?\*/", " ", source, flags=re.DOTALL)
    text = re.sub(r"//[^\r\n]*", " ", text)
    text = re.sub(r'"(?:[^"\\\r\n]|\\.)*"', " ", text)
    text = re.sub(r"'(?:[^'\\\r\n]|\\.)*'", " ", text)
    return text


# Census patterns for the construct domains: type words per the naming
# convention (primitives and PascalCase or qualified type names), and a
# closing bracket -- a real instantiation always has one while the
# comparison shapes never do.
_CENSUS_ARG = (r"(?:int|string|float|double|bool|byte|long|short|char"
               r"|void|fp32|fp64|uint|uint8|uint16|uint32|uint64|int8"
               r"|int16|int32|int64|ubyte|ushort|ulong"
               r"|[A-Z_][A-Za-z0-9_]*|func\b"
               r"|[A-Za-z_][A-Za-z0-9_]*\.[A-Za-z_][A-Za-z0-9_]*"
               r"(?:\.[A-Za-z_][A-Za-z0-9_]*)*)")
_CAST_CENSUS = re.compile(r"\bas\b")
_GENERIC_CENSUS = re.compile(
    r"\b(?:(?!func\b)[A-Za-z_][A-Za-z0-9_]*(?:\.[A-Za-z_][A-Za-z0-9_]*)*)"
    r"\s*<\s*(?:out\s+)?" + _CENSUS_ARG
    + r"(?:\s*,\s*" + _CENSUS_ARG + r")*\s*>")


def test_real_content_selection_covers_the_independent_census():
    # Generality tripwire first: every family that declares e2e-uses
    # rules in the real families file must have an independent census
    # in this test -- a future content family without one is a silent
    # recall gap the per-family pins below cannot see.
    families = _real_families_text()
    content_families = set(_parse_families_with_content(families)[4])
    check(content_families == {"cast", "generic_instantiation"},
          "census: the real families file declares content families "
          "%r but this test censuses only cast and generic_instantiation "
          "-- add an independent census for the new family"
          % sorted(content_families))
    # Task 16b review (I-1): the content rules' recall is pinned against
    # an independent enumeration, not a non-emptiness check -- a rule
    # that collapsed to a handful of corpora would pass the latter. The
    # census re-derives both construct domains with the regex blanker
    # and its own patterns; every census member must sit inside the
    # delivered selection. Magnitude bounds (measured 2026-12-06:
    # census 170 cast + 516 generic, selection 698 of which 364 census
    # members arrive only through the content channel) catch a collapse
    # the census patterns themselves might share.
    corpora = load_corpora(Path(__file__).resolve().parent.parent
                           / "tests" / "e2e")
    cast_census = set()
    generic_census = set()
    for name, source in corpora.items():
        blanked = _regex_blank(source)
        if _CAST_CENSUS.search(blanked):
            cast_census.add(name)
        if _GENERIC_CENSUS.search(blanked):
            generic_census.add(name)
    check(len(cast_census) >= 100,
          "census: the cast domain is implausibly small (%d) -- the "
          "census pattern rotted; fix it before trusting this pin"
          % len(cast_census))
    check(len(generic_census) >= 400,
          "census: the generic domain is implausibly small (%d) -- the "
          "census pattern rotted; fix it before trusting this pin"
          % len(generic_census))
    changed = ["src/compiler/CastInfo.cpp",
               "src/compiler/builder/ExprResolverGenericUse.cpp"]
    full = compute_impact(changed, families,
                          corpus_loader=lambda: corpora)
    check(not full.budget_fallbacks,
          "impact: real cast+generic selectors unexpectedly degraded: %r"
          % full.budget_fallbacks)
    check(len(full.unit_regex) + len(full.e2e_regex) <= 30000,
          "impact: real combined selectors exceed default budget")
    selected = {name for name in corpora
                if full.e2e_regex and re.search(full.e2e_regex, name)}
    census = cast_census | generic_census
    missed = sorted(census - selected)
    check(not missed,
          "impact: the content selection lost census members: %r"
          % missed[:10])
    check(len(selected) >= 600,
          "impact: the real content selection collapsed to %d corpora"
          % len(selected))
    static = compute_impact(changed, families, corpus_loader=lambda: {})
    static_selected = {name for name in corpora
                       if static.e2e_regex
                       and re.search(static.e2e_regex, name)}
    check(len(census - static_selected) >= 300,
          "impact: the content channel's census contribution collapsed "
          "to %d" % len(census - static_selected))
    # Blank-sensitive corpora (heavily commented sources) and the
    # qualified-name head form: specific faces the census could stop
    # covering without any count moving.
    for name in ("stdlib_web_multipart_parse",
                 "stdlib_web_multipart_roundtrip",
                 "generic_base_cross_module"):
        check(name in selected,
              "impact: the content selection lost the pinned corpus %s"
              % name)


def test_generic_rule_covers_the_whitespace_form_not_comparisons():
    # Task 16b review (I-4): `Box <int>` is a legal spelling the
    # adjacent-head rule cannot see, while the whitespace comparison
    # shapes must stay out -- the discriminator is the closing bracket
    # a real instantiation always has and a comparison never does.
    corpora = {"box_ws": "Box <int> value;",
               "cmp_plain": "if (a < b) { pause(); }",
               "cmp_word": "while (count < int_max) { step(); }"}
    impact = compute_impact(
        ["src/compiler/builder/ExprResolverGenericUse.cpp"],
        _real_families_text(), corpus_loader=lambda: corpora)
    for name, want in (("box_ws", True), ("cmp_plain", False),
                       ("cmp_word", False)):
        hit = bool(impact.e2e_regex
                   and re.search(impact.e2e_regex, name))
        check(hit == want,
              "impact: whitespace-form coverage wrong for %s (hit=%s, "
              "want=%s)" % (name, hit, want))


def test_parser_rejects_unsafe_content_fragments():
    for fragment in ("[", r"(a)\\1", r"(?P<name>a)", r"(?i)a"):
        try:
            _parse_families_with_content(
                "family cast src src/compiler/CastInfo.cpp\n"
                "family cast e2e-uses " + fragment + "\n")
        except ValueError as exc:
            check("cast" in str(exc) and "e2e-uses" in str(exc),
                  "parser: error must identify the original content rule, "
                  "got %r" % exc)
        else:
            check(False, "parser: unsafe content fragment %r was accepted"
                  % fragment)


def test_parser_rejects_unsafe_name_fragments():
    # Task 16b review (I-3): the unit and e2e kinds are spliced straight
    # into the ctest -R regex, so they carry the same safety contract
    # as e2e-uses fragments: compilable, no backreferences, no capture
    # plumbing, no global flags, no conditional groups, and no empty
    # alternative (an empty branch matches every name and silently
    # selects everything).
    for kind in ("unit", "e2e"):
        for fragment in ("[", r"(a)\\1", r"(?P<name>a)", r"(?i)a",
                         r"(?(1)a)", "a||b", "|a", "a|"):
            try:
                _parse_families_with_content(
                    "family cast src src/compiler/CastInfo.cpp\n"
                    "family cast unit cast_tests\n"
                    "family cast %s %s\n" % (kind, fragment))
            except ValueError as exc:
                check("cast" in str(exc) and kind in str(exc),
                      "parser: error must identify family and kind, "
                      "got %r" % exc)
            else:
                check(False, "parser: unsafe %s fragment %r was accepted"
                      % (kind, fragment))


def test_real_families_map_tensor_to_mnist_entries():
    # D-7 backfill: the tensor family in the real tools/test_families.txt
    # must map the native tensor sources to both mnist ctest entries, so
    # a tensor change backfills both mnist entries through the mapping-
    # hit side of the backfill (甲 path), whether or not they sit in the
    # slow set -- D-16 derives membership from the baseline row's
    # seconds, and these two sub-minute entries never do.
    families = _real_families_text()
    impact = compute_impact(["src/native/tensor/TensorCore.cpp"],
                            families)
    check(impact.unmapped == [],
          "impact: src/native/tensor/** must map to the tensor family, "
          "got %r" % (impact.unmapped,))
    check("native_tensor" in impact.unit_regex
          and "mnist_mlp" in impact.unit_regex,
          "impact: the tensor unit rule must carry both entry "
          "fragments, got %r" % impact.unit_regex)


def test_real_families_map_cast_pipeline_sources():
    # Task 16 (v0.13.16): the `as`-cast pipeline -- the cast decision
    # table, the resolver-side acceptance, the box/unbox emission and
    # the VM cast op families -- must map through the real families
    # file: the cast matrix/table unit tests own the semantics, the
    # boxing and cast corpora own the observable faces. The box and
    # outbound-cast VM ops also sit in the stabilizer family: touching
    # them selects BOTH families (the union is the conservative
    # direction), and this pin holds the cast side of that union.
    impact = compute_impact(
        ["src/compiler/CastInfo.cpp",
         "src/compiler/builder/ExprResolverCast.cpp",
         "src/compiler/builder/ExprResolverCastFit.cpp",
         "src/compiler/codegen/EmitExprCast.cpp",
         "src/compiler/codegen/EmitExprCastBox.cpp",
         "src/compiler/codegen/EmitPrimOps.h",
         "src/vm/VmExecutorOpsAsTypeParam.cpp",
         "src/vm/VmExecutorOpsCastEnv.cpp",
         "src/vm/VmExecutorOpsArrayCheck.cpp",
         "src/vm/VmExecutorOpsBox.cpp",
         "src/vm/VmExecutorOpsOutboundCast.cpp"],
        _real_families_text(), corpus_loader=lambda: {})
    check(impact.unmapped == [],
          "impact: the cast pipeline sources must all map, got %r"
          % (impact.unmapped,))
    for fragment in ("primops", "primitivetypes", "array_token",
                     "ref_ops"):
        check(fragment in impact.unit_regex,
              "impact: the cast unit rule must carry the %s cast "
              "matrix/table owner, got %r" % (fragment,
                                              impact.unit_regex))
    for fragment in ("boxed_", "unbox_", "cast", "_as_"):
        check(fragment in impact.e2e_regex,
              "impact: the cast e2e rule must carry the %s corpus "
              "anchor, got %r" % (fragment, impact.e2e_regex))


def _real_manifest_names():
    return [line.split()[0]
            for path in main_manifest_files(
                Path(__file__).resolve().parent.parent / "tests" / "e2e")
            for line in path.read_text(encoding="utf-8").splitlines()
            if line.strip() and not line.strip().startswith("#")]


def test_real_families_cast_rule_selects_every_cast_keyword_corpus():
    # Task 16 review (v0.13.16): a cast is a cross-cutting construct,
    # so its corpora are named after whichever feature casts that
    # round -- the rule cannot enumerate this version's names. It
    # carries the construct's own keywords instead: `cast`, and `as`
    # as a name word. Every keyword-named corpus in the real manifest
    # must be selected, whatever the next version names its corpora.
    keyword = re.compile(r"cast|^as_|_as_|_as$")
    keyword_names = [name for name in _real_manifest_names()
                     if keyword.search(name)]
    check(len(keyword_names) > 0,
          "impact: the real manifest must hold cast/as keyword corpora "
          "(empty census makes this pin vacuous)")
    impact = compute_impact(["src/compiler/CastInfo.cpp"],
                            _real_families_text(), corpus_loader=lambda: {})
    missed = [name for name in keyword_names
              if not re.search(impact.e2e_regex, name)]
    check(not missed,
          "impact: the cast e2e rule must select every cast/as "
          "keyword-named corpus, missed %r" % missed)


def test_real_families_map_generic_instantiation_sources():
    # Task 16 (v0.13.16): the generic-instantiation descriptor pipeline
    # -- type-argument spelling and classification, descriptor row
    # production and the runtime descriptor ops -- must map through the
    # real families file: the descriptor-side unit tests own the
    # semantics, the generic corpus (cross-unit loading included) owns
    # the observable faces.
    impact = compute_impact(
        ["src/compiler/builder/ExprResolverGenericUse.cpp",
         "src/compiler/builder/ExprResolverTypeArgs.cpp",
         "src/compiler/builder/TypeArgInference.cpp",
         "src/compiler/builder/TypeArgSpelling.cpp",
         "src/core/CanonicalArgSpelling.cpp",
         "src/core/GenericInstDescriptor.cpp",
         "src/core/GenericInstSpelling.cpp",
         "src/compiler/codegen/DescriptorSpelling.cpp",
         "src/vm/VmExecutorOpsDescriptor.cpp"],
        _real_families_text(), corpus_loader=lambda: {})
    check(impact.unmapped == [],
          "impact: the generic-instantiation sources must all map, "
          "got %r" % (impact.unmapped,))
    for fragment in ("generic_runtime_info", "func_records",
                     "proj_generic"):
        check(fragment in impact.unit_regex,
              "impact: the generic unit rule must carry the %s "
              "descriptor-side owner, got %r"
              % (fragment, impact.unit_regex))
    for fragment in ("generic", "cross_unit"):
        check(fragment in impact.e2e_regex,
              "impact: the generic e2e rule must carry the %s corpus "
              "anchor, got %r" % (fragment, impact.e2e_regex))


def test_real_families_keep_shared_throats_unmapped():
    # Task 16 (v0.13.16): the curation rule's other half -- shared
    # throats stay OUT so their edits conservatively fall back to the
    # full Debug unit suite. The grammar, the VM/Backend/resolver
    # umbrella headers, the module loader and the wire TypeDesc
    # grammar are exactly those: one edit can reach any face, so a
    # narrow family selection would under-test them.
    impact = compute_impact(
        ["src/compiler/grammar/nlang.y",
         "src/vm/VmExecutor.h",
         "src/compiler/codegen/VmBackend.h",
         "src/compiler/builder/ExprResolver.h",
         "src/core/ModuleLoader.cpp",
         "src/core/TypeDesc.cpp",
         "src/vm/VmExecutorOps.cpp"],
        _real_families_text(), corpus_loader=lambda: {})
    check(impact.unmapped == [
        "src/compiler/grammar/nlang.y",
        "src/vm/VmExecutor.h",
        "src/compiler/codegen/VmBackend.h",
        "src/compiler/builder/ExprResolver.h",
        "src/core/ModuleLoader.cpp",
        "src/core/TypeDesc.cpp",
        "src/vm/VmExecutorOps.cpp"],
        "impact: the shared throats must stay unmapped (conservative "
        "full-suite fallback), got %r" % (impact.unmapped,))


def test_real_families_map_struct_serialization_header():
    # Task 16: the struct serialization header joins its three siblings
    # in the serialization family (the split's only missing member --
    # a struct-serialization edit must re-run the serialization
    # corpus, not fall back silently).
    impact = compute_impact(["src/vm/VmExecutorSerStruct.h"],
                            _real_families_text(), corpus_loader=lambda: {})
    check(impact.unmapped == [],
          "impact: VmExecutorSerStruct.h must map to the serialization "
          "family, got %r" % (impact.unmapped,))
    check("serial" in impact.unit_regex,
          "impact: the serialization unit rule must carry, got %r"
          % impact.unit_regex)


def run():
    failures.clear()
    test_real_content_selection_covers_the_independent_census()
    test_generic_rule_covers_the_whitespace_form_not_comparisons()
    test_parser_rejects_unsafe_content_fragments()
    test_parser_rejects_unsafe_name_fragments()
    test_real_families_map_tensor_to_mnist_entries()
    test_real_families_map_cast_pipeline_sources()
    test_real_families_cast_rule_selects_every_cast_keyword_corpus()
    test_real_families_map_generic_instantiation_sources()
    test_real_families_keep_shared_throats_unmapped()
    test_real_families_map_struct_serialization_header()
    return failures
