"""gate_freshness_project.py -- the generated-project reader behind the
per-module native-DLL bound (gate_freshness.py calls
project_compiled_sources for each nlang_<module>.dll).

A generated MSBuild project is the build system's own statement of
what this configuration compiles into a target: its ClCompile items
across the ProjectReference closure are exactly the units the build
relinks the DLL for. Reading it keeps a sibling platform's units (net's
*_posix.cpp restamped by a merge checkout) out of the bound and lets
the project's inputs from outside src/native in (StackDump.cpp for
nlang_net, the vendored zlib for nlang_gzip) -- the two shapes that
reddened every tree after the third dual-line merge on 2026-12-01.
Stdlib only.
"""
import os
import xml.etree.ElementTree as ET
from pathlib import Path

#The source extensions generated MSBuild projects compile into a target
#(.def files ride ClCompile too but are not compiled -- filtered by name).
MSBUILD_COMPILED_SUFFIXES = (".cpp", ".cc", ".c")


def _msbuild_items(project, tag):
    """Include attributes of the <tag> items in a generated project,
    namespace-blind; None when the project cannot be read at all."""
    try:
        root = ET.parse(str(project)).getroot()
    except (OSError, ValueError, ET.ParseError):
        return None
    return [element.get("Include") for element in root.iter()
            if element.tag.rpartition("}")[2] == tag
            and element.get("Include")]


def project_compiled_sources(tree, module):
    """The sources the generated project of nlang_<module> compiles into
    the DLL: the target's own ClCompile items, walked across its
    ProjectReference closure (object libraries such as
    nlang_tensor_kernels ride into the link). The project is the build
    system's own statement of what this configuration compiles, so the
    sibling platform's units -- net's *_posix.cpp, restamped by a merge
    checkout but never compiled by a Windows build -- stay out of the
    bound. Returns [] when the tree carries no readable project for the
    module (a stub test, a foreign generator, a module this configuration
    does not build, or a transitively referenced project that cannot
    be read); the caller then falls back to the module glob."""
    project = Path(tree) / "src" / "native" / ("nlang_%s.vcxproj" % module)
    if not project.is_file():
        return []
    pending, seen, sources = [project], set(), []
    while pending:
        path = pending.pop()
        if str(path).lower() in seen:
            continue
        seen.add(str(path).lower())
        compiled = _msbuild_items(path, "ClCompile")
        if compiled is None:
            return []
        #Include values are resolved against the project's own
        #directory exactly as ProjectReference paths are: CMake emits
        #absolute values, and a relative one from any other generator
        #still names the right file.
        sources.extend(str(Path(path.parent, item))
                       for item in compiled
                       if os.path.splitext(item)[1]
                       in MSBUILD_COMPILED_SUFFIXES)
        for ref in _msbuild_items(path, "ProjectReference") or []:
            target = Path(path.parent, ref.replace("\\", os.sep))
            if target.is_file():
                pending.append(target)
    return [item for item in sources if os.path.isfile(item)]
