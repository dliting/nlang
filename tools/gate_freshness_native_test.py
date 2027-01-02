"""gate_freshness_native_test.py -- the native-DLL rule's cases of the
freshness self-test corpus. The rule judges the units each DLL is
built from, bound per owning module: where a tree carries the
module's generated project, that project decides which sources those
are; otherwise the module directory's sources and the headers they
reach judge, and a DLL whose module yields no sources, sources
directly under src/native, and DLLs whose name does not spell a
module keep the conservative class bound. A stub repo proves each
resolution form (a public header through its <nlang/...> path, a
same-directory private header, a helper outside src/native through a
relative path) and the exclusion that motivated the rule (a public
header no native unit includes, which the tools compile and the DLLs
do not); two cases read the real tree to prove the walker resolves
the project's own include conventions. Entry point:
gate_freshness_test.py (its TESTS list names these cases).
Stdlib only.
"""
import tempfile
from pathlib import Path

import gate_freshness
from gate_freshness_testutil import (
    REPO, REPO_INPUTS, UNREACHED_HEADER, VENDORED_NATIVE_INCLUDES, check,
    expect_usage_error, make_repo, make_tree, run_check, set_mtime, write)


def _msbuild_project(tree, target, compiles, refs=()):
    """A generated-project stub for one native target: ClCompile
    items plus ProjectReference entries, the shapes the real CMake
    VS generator emits (absolute Includes, refs relative to the
    project file)."""
    items = "".join('<ClCompile Include="%s" />' % item
                    for item in compiles)
    items += "".join('<ProjectReference Include="%s" />' % ref
                     for ref in refs)
    xml = ('<Project xmlns="http://schemas.microsoft.com/developer/'
           'msbuild/2003"><ItemGroup>%s</ItemGroup></Project>' % items)
    return write(tree / "src" / "native" / ("nlang_%s.vcxproj" % target),
                 xml.encode())


def test_compiler_edit_alone_keeps_native_dlls_fresh():
    #The DLL input set is the native units and the headers they reach:
    #folding the full src sweep onto them would redden every tree after
    #any compiler edit and teach people to ignore the preflight. The
    #tools keep the full sweep -- they compile the whole product.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        set_mtime(repo / "src" / "vm" / "vm_core.cpp", 900)
        findings = run_check(repo, ["%s:Debug" % tree])
        check([f for f in findings if "nlang_io.dll" in f] == [],
              "a compiler edit must not stale the DLLs: %r" % findings)
        check(any("ncc.exe" in f for f in findings),
              "the tools must still carry the full sweep: %r" % findings)


def test_stale_native_dll_is_flagged():
    #abi.h is reached from the native unit through its <nlang/...> path.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        set_mtime(tree / "native" / "Debug" / "nlang_io.dll", 100)
        set_mtime(repo / "include" / "nlang" / "abi.h", 300)
        findings = run_check(repo, ["%s:Debug" % tree])
        check(any("nlang_io.dll" in f and "abi.h" in f for f in findings),
              "no finding names the DLL and its input: %r" % findings)


def test_unreached_public_header_edit_keeps_native_dlls_fresh():
    #A public header no native unit includes is not a native input. The
    #2026-11-24 session paid for judging all of include/: one compiler
    #header (BuildEnvironment.h) staled seven DLLs in every tree, and
    #no build refreshes a DLL for a header it does not depend on. The
    #tools compile that header and still carry the finding.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        set_mtime(repo / UNREACHED_HEADER, 900)
        findings = run_check(repo, ["%s:Debug" % tree])
        check([f for f in findings if "nlang_io.dll" in f] == [],
              "a header native code never includes must not stale the "
              "DLLs: %r" % findings)
        check(any("ncc.exe" in f and "ModuleBuilder.h" in f
                  for f in findings),
              "the tools must still carry the finding: %r" % findings)


def test_header_reached_through_a_relative_include_stales_the_dll():
    #A native unit compiles every header it includes, wherever the file
    #lives: a helper outside src/native reached through a relative path
    #is a native input like the unit's own sources.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        set_mtime(repo / "src" / "runtime" / "NativeTimers.h", 900)
        findings = run_check(repo, ["%s:Debug" % tree])
        check(any("nlang_io.dll" in f and "NativeTimers.h" in f
                  for f in findings),
              "no finding names the DLL and the reached helper: %r"
              % findings)


def test_same_dir_native_header_stales_the_dll():
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        set_mtime(repo / "src" / "native" / "io" / "io_slots.h", 900)
        findings = run_check(repo, ["%s:Debug" % tree])
        check(any("nlang_io.dll" in f and "io_slots.h" in f
                  for f in findings),
              "no finding names the DLL and its private header: %r"
              % findings)


def test_real_native_inputs_follow_the_include_lines():
    #The walker must resolve the real tree's conventions, not only the
    #stub's: the native modules reach the VM solely through the host
    #callback header (src/native/CMakeLists.txt), and no compiler header
    #is among their inputs.
    inputs = [Path(path).relative_to(REPO).as_posix()
              for path in gate_freshness.native_inputs(REPO)]
    for header in ("include/nlang/vm/NativeHost.h",
                   "include/nlang/runtime/StackDump.h"):
        check(header in inputs,
              "the native inputs must reach %s: %r" % (header, inputs))
    compiler_headers = [path for path in inputs
                        if path.startswith("include/nlang/compiler/")]
    check(compiler_headers == [],
          "a compiler header is not a native input: %r" % compiler_headers)


def test_real_native_units_have_no_unresolved_project_include():
    #An include the walker cannot resolve is judged as a system header
    #and leaves the rule: the convention is total today except the
    #vendored zlib header, and a new unresolved quoted include must fail
    #here rather than silently drop an input.
    _, unresolved = gate_freshness.include_closure(
        REPO, gate_freshness.native_sources(REPO))
    check(set(unresolved) <= VENDORED_NATIVE_INCLUDES,
          "quoted includes the native rule cannot resolve: %r" % unresolved)


def test_sibling_native_module_edit_keeps_other_modules_fresh():
    #The bound is per module: an edit to fs's unit stales the fs DLL the
    #build will relink, not io's, which no dependency graph refreshes.
    #One bound for the whole class turned every module's own edit into
    #sibling STALE lines the demanded rebuild can never clear.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        set_mtime(write(repo / "include" / "nlang" / "fs_abi.h"), 100)
        fs_unit = write(repo / "src" / "native" / "fs" / "fs_native.cpp",
                        b'#include <nlang/fs_abi.h>\n')
        set_mtime(fs_unit, 900)
        set_mtime(write(tree / "native" / "Debug" / "nlang_fs.dll"), 200)
        findings = run_check(repo, ["%s:Debug" % tree])
        check([f for f in findings if "nlang_io.dll" in f] == [],
              "a sibling module edit must not stale io: %r" % findings)
        check(any("nlang_fs.dll" in f and "fs_native.cpp" in f
                  for f in findings),
              "no finding names the edited module and its DLL: %r"
              % findings)


def test_unbuilt_native_module_keeps_sibling_dlls_fresh():
    #A merge rewrites every merged path, and a module that is not a
    #built artifact of this tree config (the CUDA plugin: never built
    #into a Windows Debug tree) then stamps the whole class stale with
    #no build able to clear it -- the 2026-12-01 T2-lite preflight died
    #on exactly this shape after the third dual-line merge.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        kernels = write(repo / "src" / "native" / "cuda" / "cuda_kernels.h",
                        b'// launch entries\n')
        set_mtime(kernels, 900)
        findings = run_check(repo, ["%s:Debug" % tree])
        check([f for f in findings if ".dll" in f] == [],
              "a source of an unbuilt module must not stale siblings: %r"
              % findings)


def test_native_dll_without_a_module_falls_back_to_the_class_bound():
    #An artifact no module directory owns keeps the conservative whole-
    #class bound: the per-module rule must never leave a DLL unjudged.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        set_mtime(write(tree / "native" / "Debug" / "nlang_odd.dll"), 200)
        set_mtime(write(repo / "src" / "native" / "math"
                        / "math_native.cpp"), 900)
        findings = run_check(repo, ["%s:Debug" % tree])
        check(any("nlang_odd.dll" in f for f in findings),
              "an unknown-owner DLL must carry the class bound: %r"
              % findings)


def test_shared_native_header_stales_every_module():
    #A source sitting directly under src/native belongs to no module:
    #it keeps the conservative class bound, reddening every DLL.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        set_mtime(write(repo / "src" / "native" / "fs"
                        / "fs_native.cpp"), 100)
        set_mtime(write(tree / "native" / "Debug" / "nlang_fs.dll"), 200)
        set_mtime(write(repo / "src" / "native" / "native_slots.h"), 900)
        findings = run_check(repo, ["%s:Debug" % tree])
        for dll in ("nlang_io.dll", "nlang_fs.dll"):
            check(any(dll in f and "native_slots.h" in f for f in findings),
                  "a shared native header must stale %s: %r" % (dll,
                                                                 findings))


def test_generated_project_decides_which_module_sources_are_inputs():
    #The stub tree carries a generated project naming only the sources
    #this configuration compiles: a sibling platform's unit rests stamped
    #from a merge checkout but no build of this tree ever recompiles it,
    #so it must not age the DLL -- while the compiled unit still must.
    #The real shape: net's *_posix.cpp files restamped by the 2026-12-01
    #merge reddened the preflight on Windows trees that do not build them.
    project = ('<Project xmlns="http://schemas.microsoft.com/developer/'
               'msbuild/2003"><ItemGroup><ClCompile Include="{unit}" />'
               '</ItemGroup></Project>')
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        unit = repo / "src" / "native" / "fs" / "fs_windows.cpp"
        posix = repo / "src" / "native" / "fs" / "fs_posix.cpp"
        set_mtime(write(unit), 100)
        set_mtime(write(posix), 100)
        set_mtime(write(tree / "native" / "Debug" / "nlang_fs.dll"), 200)
        proj_text = project.replace(
            "{unit}", unit.as_posix().replace("\\", "/"))
        set_mtime(write(tree / "src" / "native" / "nlang_fs.vcxproj",
                        proj_text.encode()), 150)
        findings = run_check(repo, ["%s:Debug" % tree])
        check([f for f in findings if "nlang_fs.dll" in f] == [],
              "a source the project does not compile must not stale: %r"
              % findings)
        set_mtime(posix, 900)
        findings = run_check(repo, ["%s:Debug" % tree])
        check([f for f in findings if "nlang_fs.dll" in f] == [],
              "a restamped non-compiled source must not stale: %r"
              % findings)
        set_mtime(unit, 900)
        findings = run_check(repo, ["%s:Debug" % tree])
        check(any("nlang_fs.dll" in f and "fs_windows.cpp" in f
                  for f in findings),
              "the compiled unit's edit must stale its DLL: %r" % findings)


def test_project_reference_closure_ages_the_dll():
    #Object libraries ride into the module DLL through ProjectReference
    #(nlang_tensor_kernels into nlang_tensor is the real shape): the
    #closure walk must pull the referenced project's compiled sources
    #into the bound, resolved relative to the project file.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        unit = repo / "src" / "native" / "fs" / "fs_windows.cpp"
        kernel = repo / "src" / "native" / "fs" / "fs_kernels.cpp"
        set_mtime(write(unit), 100)
        set_mtime(write(kernel), 100)
        set_mtime(write(tree / "native" / "Debug" / "nlang_fs.dll"), 200)
        set_mtime(_msbuild_project(
            tree, "fs", [unit.as_posix()],
            ["nlang_fs_kernels.vcxproj"]), 150)
        set_mtime(_msbuild_project(
            tree, "fs_kernels", [kernel.as_posix()]), 150)
        findings = run_check(repo, ["%s:Debug" % tree])
        check([f for f in findings if "nlang_fs.dll" in f] == [],
              "fresh closure sources must not stale: %r" % findings)
        set_mtime(kernel, 900)
        findings = run_check(repo, ["%s:Debug" % tree])
        check(any("nlang_fs.dll" in f and "fs_kernels.cpp" in f
                  for f in findings),
              "an object-library source in the closure must age the "
              "bound: %r" % findings)


def test_project_input_outside_src_native_ages_the_dll():
    #The project names the module's real input graph, which reaches
    #beyond the module directory: StackDump.cpp rides nlang_net and
    #the vendored zlib rides nlang_gzip through their projects'
    #ClCompile items. The bound follows the project, not the glob.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        helper = repo / "src" / "runtime" / "fs_helper.cpp"
        set_mtime(write(helper), 100)
        set_mtime(write(tree / "native" / "Debug" / "nlang_fs.dll"), 200)
        set_mtime(_msbuild_project(
            tree, "fs", [helper.as_posix()]), 150)
        findings = run_check(repo, ["%s:Debug" % tree])
        check([f for f in findings if "nlang_fs.dll" in f] == [],
              "a fresh out-of-tree input must not stale: %r" % findings)
        set_mtime(helper, 900)
        findings = run_check(repo, ["%s:Debug" % tree])
        check(any("nlang_fs.dll" in f and "fs_helper.cpp" in f
                  for f in findings),
              "a project input outside src/native must age the bound: %r"
              % findings)


def test_orphan_module_dll_falls_back_to_the_class_bound():
    #A DLL spelling a module whose sources are gone (directory
    #deleted, artifact left in the tree) has an unknown input graph:
    #the shared under-src/native sources must not guess it narrower
    #than the whole native class.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        set_mtime(write(tree / "native" / "Debug" / "nlang_fs.dll"), 200)
        set_mtime(write(repo / "src" / "native" / "native_slots.h"), 100)
        findings = run_check(repo, ["%s:Debug" % tree])
        check([f for f in findings if "nlang_fs.dll" in f] == [],
              "a fresh class must not stale the orphan: %r" % findings)
        set_mtime(repo / "src" / "native" / "io" / "io_native.cpp", 900)
        findings = run_check(repo, ["%s:Debug" % tree])
        check(any("nlang_fs.dll" in f and "io_native.cpp" in f
                  for f in findings),
              "a sibling module edit must age the orphan on the class "
              "bound: %r" % findings)


def test_dll_name_without_the_module_prefix_keeps_the_class_bound():
    #An artifact whose name does not spell a module at all (no
    #nlang_ prefix) is judged by the class bound too: an unknown
    #input graph is never guessed narrower than the whole native
    #class -- nlang_odd below still spells a module name.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo, tree = make_repo(tmp / "repo"), make_tree(tmp / "tree")
        set_mtime(write(tree / "native" / "Debug" / "web.dll"), 200)
        findings = run_check(repo, ["%s:Debug" % tree])
        check([f for f in findings if "web.dll" in f] == [],
              "a fresh class must not stale the unnamed DLL: %r"
              % findings)
        set_mtime(repo / "src" / "native" / "io" / "io_native.cpp", 900)
        findings = run_check(repo, ["%s:Debug" % tree])
        check(any("web.dll" in f for f in findings),
              "the class bound must age an unspellable DLL: %r"
              % findings)


def test_repo_without_native_units_is_a_usage_error():
    #Without the units the native rule has nothing to judge and the DLLs
    #would pass on the VERSION bound alone: refusing is the only honest
    #verdict, as for the other empty sweeps.
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        repo = tmp / "repo"
        for rel in REPO_INPUTS:
            write(repo / rel)
        expect_usage_error(
            lambda: gate_freshness.check(
                repo, [gate_freshness.TreeSpec(str(tmp / "tree"),
                                               "Debug", False)]),
            "a repo without native units")
