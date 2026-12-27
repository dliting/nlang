#3.19 for $<PLATFORM_ID in the IDE test wiring; the compiler<->vm
#cycle is resolved by the nlang_core library split (plain link order).
cmake_minimum_required(VERSION 3.19)

#Single version source: the VERSION file feeds project()/CPack, the
#generated nlang_version.h and the docs site. file(READ) does not watch
#its input, so the file must be registered as a re-configure dependency
#explicitly -- otherwise a version bump would not retrigger configure.
set_property(DIRECTORY PROPERTY CMAKE_CONFIGURE_DEPENDS VERSION)
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
    message(FATAL_ERROR "VERSION file missing at the repository root "
        "(it holds the single-source NLang version, e.g. 0.1.0)")
endif()
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" NLANG_VERSION)
string(STRIP "${NLANG_VERSION}" NLANG_VERSION)
if(NOT NLANG_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+([a-z]|\\.[a-z][0-9]+)?$")
    message(FATAL_ERROR "VERSION must be a semantic version (x.y.z with "
        "an optional letter tag or a .fN batch suffix), found: '${NLANG_VERSION}'")
endif()
#project() takes a numeric x.y.z only; the letter tag (a work-version
#marker like 0.13.1a) rides along in the full string for CPack naming
#and the --version output.
string(REGEX MATCH "^[0-9]+\\.[0-9]+\\.[0-9]+" NLANG_VERSION_NUMERIC
    "${NLANG_VERSION}")

# C is enabled for the vendored libvterm (pure C99 static library).
project(NLang VERSION ${NLANG_VERSION_NUMERIC} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# MSVC decodes narrow string literals in the system codepage unless
# told otherwise, silently corrupting UTF-8 sources (e.g. Chinese
# document/UI text pinned by the nide tests). GCC/Clang already
# default to UTF-8, so the flag is only needed there.
if(MSVC)
    add_compile_options(/utf-8)
    #Exception unwinding semantics must hold in every build, including
    #ones that override CMAKE_CXX_FLAGS (e.g. -fsanitize=address): an
    #explicit override replaces CMake's default flags and silently drops
    #this switch, after which destructors are not guaranteed to run
    #during unwinding (C4530). Pinning it here makes that impossible.
    add_compile_options(/EHsc)
    #Macro-argument-count mismatches are warnings on MSVC (C4002 too
    #many, C4003 too few) but hard errors on GCC — the E3 class (a
    #single-arg CHECK file given a two-arg call) shipped because the
    #warning face compiled it and the strict face never saw it.
    #Escalating both to errors makes the MSVC face refuse what the
    #GCC face refuses: per-file macro arity agreement becomes a build
    #invariant on every face. The full-tree build log carries zero
    #existing occurrences, so this lands green.
    add_compile_options(/we4002 /we4003)
endif()

#Generated version header (build tree only, single source: the VERSION
#file; the numeric components come from the numeric prefix so a letter
#tag never reaches MAJOR/MINOR/PATCH). The INTERFACE target carries the
#include dir to the tools.
string(REPLACE "." ";" NLANG_VERSION_LIST "${NLANG_VERSION_NUMERIC}")
list(GET NLANG_VERSION_LIST 0 NLANG_VERSION_MAJOR)
list(GET NLANG_VERSION_LIST 1 NLANG_VERSION_MINOR)
list(GET NLANG_VERSION_LIST 2 NLANG_VERSION_PATCH)
configure_file(cmake/nlang_version.h.in
    ${CMAKE_CURRENT_BINARY_DIR}/generated/nlang_version.h @ONLY)
add_library(nlang_version INTERFACE)
target_include_directories(nlang_version INTERFACE
    ${CMAKE_CURRENT_BINARY_DIR}/generated)

# Options
option(NLANG_ENABLE_LLVM "Enable LLVM code generation backend" OFF)
option(NLANG_BUILD_IDE "Build the NLang IDE (requires Qt5)" OFF)
option(NLANG_BUILD_TESTS "Build tests" OFF)
# Timed soak fixtures (today: the regex ReDoS perf half). Registered on demand
# only: the routine gate legs run the Debug, ASan and IDE trees and judge
# correctness there, while a wall-clock soak belongs to the one configuration
# whose speed the claim is about. CTest's CONFIGS test property cannot express
# that with the Visual Studio generator (measured 2026-11-20: `ctest -C Debug`
# ran a CONFIGS-Release entry anyway), so absence is a configure-time fact.
option(NLANG_PERF_TESTS
       "Register the timed perf soak fixtures (release sweep only)" OFF)
# Full path to makensis.exe for the NSIS installer (leave empty to look it
# up on PATH). Only needed on the machine producing the release packages.
set(NLANG_NSIS_MAKENSIS "" CACHE FILEPATH "Path to makensis.exe for CPack NSIS")

# Python3 for build scripts (optional - used for code generation/post-processing)
# Override with -DPython3_EXECUTABLE=<path> (the FindPython3 input spelling)
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
    set(PYTHON3_EXECUTABLE "${Python3_EXECUTABLE}" CACHE FILEPATH "Python3 interpreter")
    message(STATUS "Python3: ${PYTHON3_EXECUTABLE}")
endif()

# Flex/Bison paths (override with -DFLEX_EXE=... -DBISON_EXE=...)
# On Windows, find_package(FLEX/BISON) often fails because win_flex_bison
# is not on PATH. Users can set these cache variables explicitly.
#find_program owns the cache: pre-seeding an empty `set(... CACHE)` entry
#shadows the whole search on a fresh configure (probe-pinned 2026-12-07:
#PROBE-FLEX_EXE=[] while the control arm finds /usr/bin/flex), so a bare
#PATH install is never found on Linux despite the error text promising
#it. An explicit -D still wins because find_program skips set cache vars.
#win_flex/win_bison lead on Windows so a GnuWin32-era flex (too old for
#--header) cannot shadow a real win_flex; on Linux the win_* names are
#absent and the plain spellings resolve.
find_program(FLEX_EXE NAMES win_flex flex)
find_program(BISON_EXE NAMES win_bison bison)
if(FLEX_EXE)
    message(STATUS "Flex: ${FLEX_EXE}")
endif()
if(BISON_EXE)
    message(STATUS "Bison: ${BISON_EXE}")
endif()

if(NLANG_ENABLE_LLVM)
    find_package(LLVM REQUIRED CONFIG)
    message(STATUS "Using LLVM ${LLVM_PACKAGE_VERSION}")
endif()

if(NLANG_BUILD_IDE)
    #QuickWidgets and PrintSupport are not pulled in transitively by
    #WebEngineWidgets, yet the runtime closure needs their DLLs
    #(Qt5WebEngineWidgets statically imports PrintSupport and delay-
    #loads QuickWidgets; windeployqt's mapping lists both).
    find_package(Qt5 COMPONENTS Core Widgets WebEngineWidgets
        QuickWidgets PrintSupport REQUIRED)

    # QtWebEngine runtime closure for the embedded help browser: the
    # widget DLLs plus the helper process, Chromium resource paks and
    # locales the view launches from the application directory (the
    # layout from "Deploying Qt WebEngine Applications" in the Qt
    # docs; shared by the nide/test POST_BUILD steps and the install
    # rules below).
    set(NLANG_QTWEBENGINE_DLLS
        $<TARGET_FILE:Qt5::WebEngineWidgets>
        $<TARGET_FILE:Qt5::WebEngineCore>
        $<TARGET_FILE:Qt5::Qml>
        $<TARGET_FILE:Qt5::QmlModels>
        $<TARGET_FILE:Qt5::Quick>
        $<TARGET_FILE:Qt5::QuickWidgets>
        $<TARGET_FILE:Qt5::Network>
        $<TARGET_FILE:Qt5::PrintSupport>)
    #WebChannel and Positioning ride the windeployqt WebEngine closure,
    #but a Qt build may omit the modules entirely (the acceptance box's
    #self-built Qt does); their targets then do not exist and even a
    #variable mention of $<TARGET_FILE:...> for them breaks the generate
    #step wherever the list is expanded. Guard by target existence so
    #any conforming Qt configures — a Qt without them ships a
    #WebEngineCore that does not link them either.
    foreach(NLANG_QTWEBENGINE_OPTIONAL WebChannel Positioning)
        if(TARGET Qt5::${NLANG_QTWEBENGINE_OPTIONAL})
            list(APPEND NLANG_QTWEBENGINE_DLLS
                "$<TARGET_FILE:Qt5::${NLANG_QTWEBENGINE_OPTIONAL}>")
        endif()
    endforeach()
    get_filename_component(NLANG_QTWEBENGINE_BIN
        "${Qt5_DIR}/../../../bin" ABSOLUTE)
    get_filename_component(NLANG_QTWEBENGINE_RESOURCES
        "${Qt5_DIR}/../../../resources" ABSOLUTE)
    get_filename_component(NLANG_QTWEBENGINE_LOCALES
        "${Qt5_DIR}/../../../translations/qtwebengine_locales" ABSOLUTE)
    #The helper process follows Qt's debug naming (QtWebEngineProcessd
    #under Debug) while the DLL list above rides $<TARGET_FILE:...> and
    #is config-aware already — splice the suffix per configuration so
    #a Debug build launches the Debug process (the release one beside
    #Debug DLLs fails to load and the help browser dies at startup).
    set(NLANG_QTWEBENGINE_PROCESS
        "${NLANG_QTWEBENGINE_BIN}/QtWebEngineProcess$<$<CONFIG:Debug>:d>.exe")
    # icudtl.dat and the 3 scale-variant paks; the devtools pak stays
    # out (the help viewer opens no DevTools).
    set(NLANG_QTWEBENGINE_RESOURCE_FILES
        "${NLANG_QTWEBENGINE_RESOURCES}/icudtl.dat"
        "${NLANG_QTWEBENGINE_RESOURCES}/qtwebengine_resources.pak"
        "${NLANG_QTWEBENGINE_RESOURCES}/qtwebengine_resources_100p.pak"
        "${NLANG_QTWEBENGINE_RESOURCES}/qtwebengine_resources_200p.pak")
    # Only the UI languages the IDE itself ships.
    set(NLANG_QTWEBENGINE_LOCALE_FILES
        "${NLANG_QTWEBENGINE_LOCALES}/en-US.pak"
        "${NLANG_QTWEBENGINE_LOCALES}/zh-CN.pak")

    # Copy the closure next to a target's executable (DLLs and the
    # helper process beside the exe, paks under resources/, locales
    # under translations/qtwebengine_locales/).
    function(nlang_copy_qtwebengine_runtime target)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${NLANG_QTWEBENGINE_DLLS}
                "${NLANG_QTWEBENGINE_PROCESS}"
                $<TARGET_FILE_DIR:${target}>
            COMMAND ${CMAKE_COMMAND} -E make_directory
                $<TARGET_FILE_DIR:${target}>/resources
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${NLANG_QTWEBENGINE_RESOURCE_FILES}
                $<TARGET_FILE_DIR:${target}>/resources
            COMMAND ${CMAKE_COMMAND} -E make_directory
                $<TARGET_FILE_DIR:${target}>/translations/qtwebengine_locales
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${NLANG_QTWEBENGINE_LOCALE_FILES}
                $<TARGET_FILE_DIR:${target}>/translations/qtwebengine_locales
            VERBATIM)
    endfunction()
endif()


# ---- AddressSanitizer runtime provisioning ----------------------------------
# MSVC links the sanitizer DYNAMIC runtime: the flags carry
# -fsanitize=address as a plain compiler flag, not the EnableASAN project
# property, so MSBuild never copies clang_rt.asan_dynamic-x86_64.dll beside
# linked executables — an instrumented exe in an unprovisioned directory
# dies at load time (0xc0000135). Each executable-creating CMakeLists ends
# with one sweep call (add_custom_command(TARGET ... POST_BUILD) is
# directory-bound, so the sweep cannot run centrally); the recursion below
# covers the directory's whole subtree. cl.exe shares its directory with
# the clang_rt runtime DLLs, so the compiler path is the lookup.
#Both sanitizer runtimes ship beside cl.exe and both are provisioned: a
#Debug-link picks clang_rt.asan_dbg_dynamic-x86_64.dll (the debug-CRT
#sanitizer build the /fsanitize flag path selects for -C Debug) while a
#Release-link picks clang_rt.asan_dynamic-x86_64.dll — the gate legs judge
#both configurations (ctest -C Debug on the ASan tree, the ASan e2e tools),
#so copying only the plain runtime leaves every Debug instrumented exe dead
#at load (0xc0000135, seen 2026-12-18 when the ASan tree's stdlib packing
#step could not start the freshly linked ncc). A Debug-link also imports the
#debug CRT (MSVCP140D, VCRUNTIME140D, VCRUNTIME140_1D, CONCRT140D and
#ucrtbased), which sit in the VC redist debug_nonredist tree and the SDK
#bin, not on a bare shell's PATH; an instrumented tree only runs from a
#shell it was never provisioned for once those are staged beside the exe
#too (placing the sanitizer DLL on PATH alone was found ineffective — the
#ledger note on the 0.13.4-era ASan tree).
function(nlang_copy_asan_runtime target)
    get_filename_component(_asan_bin_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
    foreach(_asan_dll clang_rt.asan_dynamic-x86_64.dll
                      clang_rt.asan_dbg_dynamic-x86_64.dll)
        if(NOT EXISTS "${_asan_bin_dir}/${_asan_dll}")
            message(FATAL_ERROR "AddressSanitizer runtime DLL not found "
                "beside the compiler: ${_asan_bin_dir}/${_asan_dll}")
        endif()
    endforeach()
    if(NOT DEFINED _NLANG_ASAN_DBG_CRT_DIR OR
       NOT EXISTS "${_NLANG_ASAN_DBG_CRT_DIR}" OR
       NOT EXISTS "${_NLANG_ASAN_UCRTBASED}")
        _nlang_locate_asan_debug_crt()
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_asan_bin_dir}/clang_rt.asan_dynamic-x86_64.dll"
            $<TARGET_FILE_DIR:${target}>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_asan_bin_dir}/clang_rt.asan_dbg_dynamic-x86_64.dll"
            $<TARGET_FILE_DIR:${target}>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_NLANG_ASAN_DBG_CRT_DIR}/msvcp140d.dll"
            $<TARGET_FILE_DIR:${target}>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_NLANG_ASAN_DBG_CRT_DIR}/vcruntime140d.dll"
            $<TARGET_FILE_DIR:${target}>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_NLANG_ASAN_DBG_CRT_DIR}/vcruntime140_1d.dll"
            $<TARGET_FILE_DIR:${target}>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_NLANG_ASAN_DBG_CRT_DIR}/concrt140d.dll"
            $<TARGET_FILE_DIR:${target}>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_NLANG_ASAN_UCRTBASED}"
            $<TARGET_FILE_DIR:${target}>
        VERBATIM)
endfunction()

#Locate the debug CRT a Debug-link of an instrumented exe imports: the
#MSVCP140D family lives in <VC>/Redist/MSVC/<ver>/debug_nonredist/<arch>/
#Microsoft.VC*DebugCRT, found by walking the compiler path up to its VC
#component (the fixed count of steps under VC depends on the host/target
#pair and the toolset version, so the walk stops on the directory name
#instead); ucrtbased.dll lives in <Kits>/bin/<sdk ver>/<arch>/ucrt, with
#the kits root taken from the VS-generator variable and falling back to
#the Installed Roots registry key (the variable came back empty on the
#2026-12-18 VS2019 configure). Versioned directories sort newest-wins.
#The result is cached INTERNAL so the lookup runs once per configure, not
#once per executable target.
function(_nlang_locate_asan_debug_crt)
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(_asan_arch x64)
    else()
        set(_asan_arch x86)
    endif()
    set(_asan_up "${CMAKE_CXX_COMPILER}")
    set(_asan_vc "")
    while(NOT _asan_up STREQUAL "")
        get_filename_component(_asan_next "${_asan_up}" DIRECTORY)
        get_filename_component(_asan_name "${_asan_next}" NAME)
        if(_asan_name STREQUAL "VC")
            set(_asan_vc "${_asan_next}")
            break()
        endif()
        if(_asan_next STREQUAL _asan_up)
            break()
        endif()
        set(_asan_up "${_asan_next}")
    endwhile()
    if(_asan_vc)
        file(GLOB _asan_crt_dirs
            "${_asan_vc}/Redist/MSVC/*/debug_nonredist/${_asan_arch}/Microsoft.VC*DebugCRT")
    endif()
    set(_asan_kits "${CMAKE_WINDOWS_KITS_10_DIR}")
    if(NOT _asan_kits)
        execute_process(COMMAND reg query
            "HKLM\\SOFTWARE\\Microsoft\\Windows Kits\\Installed Roots"
            /v KitsRoot10
            OUTPUT_VARIABLE _asan_reg ERROR_QUIET
            OUTPUT_STRIP_TRAILING_WHITESPACE)
        string(REGEX MATCH "KitsRoot10[ \t]+REG_SZ[ \t]+[^\r\n]+"
            _asan_hit "${_asan_reg}")
        string(REGEX REPLACE "^KitsRoot10[ \t]+REG_SZ[ \t]+" ""
            _asan_kits "${_asan_hit}")
        string(REGEX REPLACE "[/\\\\]+$" "" _asan_kits "${_asan_kits}")
    endif()
    file(TO_CMAKE_PATH "${_asan_kits}" _asan_kits)
    file(GLOB _asan_ucrt_bases "${_asan_kits}/bin/*/${_asan_arch}/ucrt/ucrtbased.dll")
    list(SORT _asan_crt_dirs)
    list(REVERSE _asan_crt_dirs)
    list(SORT _asan_ucrt_bases)
    list(REVERSE _asan_ucrt_bases)
    if(NOT _asan_crt_dirs OR NOT _asan_ucrt_bases)
        message(FATAL_ERROR
            "debug CRT for the AddressSanitizer Debug link not found "
            "(vc dir: ${_asan_vc}; kits root: ${_asan_kits})")
    endif()
    list(GET _asan_crt_dirs 0 _asan_crt_dir)
    list(GET _asan_ucrt_bases 0 _asan_ucrt_based)
    set(_NLANG_ASAN_DBG_CRT_DIR "${_asan_crt_dir}" CACHE INTERNAL
        "VC debug CRT directory for ASan trees" FORCE)
    set(_NLANG_ASAN_UCRTBASED "${_asan_ucrt_based}" CACHE INTERNAL
        "ucrtbased.dll for ASan trees" FORCE)
endfunction()

#Attach the provisioning to every executable target created in dir.
#(add_custom_command(TARGET ...) is directory-bound, so the call lives in
#the CMakeLists that creates the targets, not a central sweep.) No-op on
#non-MSVC trees and builds without the sanitizer flag.
function(_nlang_sweep_asan_runtime dir)
    if(NOT MSVC OR NOT CMAKE_CXX_FLAGS MATCHES "fsanitize=address")
        return()
    endif()
    get_property(_targets DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(_t IN LISTS _targets)
        get_property(_type TARGET ${_t} PROPERTY TYPE)
        if(_type STREQUAL "EXECUTABLE")
            nlang_copy_asan_runtime(${_t})
        endif()
    endforeach()

endfunction()

# Subdirectories
add_subdirectory(src/runtime)
add_subdirectory(src/langservice)
#nlang_core first among the two-layer consumers: compiler and vm both
#depend on it, never on each other (library layering split).
add_subdirectory(src/core)
add_subdirectory(src/compiler)
add_subdirectory(src/vm)
add_subdirectory(src/embed)
#C++ example hosts link nlang_embed; the .n examples ship via the
#install(DIRECTORY examples/) rule further down.
add_subdirectory(examples)
add_subdirectory(src/3rdparty/tinyxml2)
#nlang_pkg (v0.16.25 package manager) after tinyxml2 which it links, and
#before the tools that consume it (ncc/nvm link it from Task 3 on).
add_subdirectory(src/pkg)
add_subdirectory(src/tools/ncc)
add_subdirectory(src/tools/nvm)
#npkg (v0.16.25 package manager) after nvm: nlang_pkg is already on the
#tree above; npkg consumes it plus core and the generated version lib.
add_subdirectory(src/tools/npkg)
add_subdirectory(src/tools/ndisasm)
add_subdirectory(src/tools/ndb)
add_subdirectory(src/tools/nlang)

if(NLANG_BUILD_IDE)
    #libvterm is only consumed by nide (terminal emulation), so it sits
    #inside the IDE gate and costs nothing in tool-only builds.
    add_subdirectory(src/3rdparty/libvterm)
    add_subdirectory(src/tools/nide)
endif()
# Native stdlib modules are added after the tools so their POST_BUILD step can
# deploy each module into every host tool's output directory.
add_subdirectory(src/native)

# --- Standard library packages (phase 6) -------------------------------------
# Bootstrap the stdlib packages with the just-built ncc: the library sources
# are copied into the build tree's stdlib dir — which doubles as the
# compile-time stdlib source dir every tool resolves via FindStdLibDir
# (walk-up from the executable directory finds this copy first in every
# build-tree layout) — and one generated .nproj per domain builds its units
# project-mode, so each <domain>.npkg carries one member per unit
# (docs/dev/package_artifact_design.md, D4). A unit importing another
# domain's unit resolves it from this same dir as a library module: the
# import stays a slot in the importing member and the run-time search path
# finds the callee in its own package (nloader -> nlink; design section 5).
# The target is ALWAYS-run on purpose: no stamp means no staleness hole when
# only ncc changed (the packs are cheap and byte-deterministic). Targeted
# builds of a single tool skip it — run a full build (or this target) before
# running anything that imports the standard library.
set(NLANG_STDLIB_BUILD_DIR ${CMAKE_BINARY_DIR}/stdlib)
file(MAKE_DIRECTORY ${NLANG_STDLIB_BUILD_DIR})
# ONE source list drives the build-tree copy (the install rule ships the
# whole stdlib/ directory and is list-free by construction): a new
# stdlib/<name>.n lands in the build tree without remembering the copy
# site — compile-time resolution reads this copy, and it shadows the
# source tree. Which package a unit rides in is the domain table below.
# CONFIGURE_DEPENDS: cmake re-runs (and the list
# refreshes) whenever the glob result changes, so adding or removing a
# stdlib source needs no manual reconfigure. copy_if_different never
# DELETES: removing a stdlib source leaves its stale copy in the build-tree
# dir, still shadowing the source tree (consumers compile against a
# signature the packages no longer ship) — delete the stale copy from the
# build-tree stdlib dir by hand after a source removal.
#The prelude sources (lang.n, containers.n) are compile-time-inline only —
#the compiler embeds them — and ride in no package; the build-tree COPY
#keeps both files: the stdlib dir is the FindStdLibDir hit and the disk
#copy is the canonical prelude source for compile-time resolution.
file(GLOB NLANG_STDLIB_UNIT_SOURCES CONFIGURE_DEPENDS
    ${PROJECT_SOURCE_DIR}/stdlib/*.n)
#<domain>.npkg -> the units making up its member table (spec D4). Named,
#not globbed: this table is where a unit's package is decided, and it maps
#one-to-one onto the spec's.
set(NLANG_STDLIB_DOMAINS
    concurrent io math fs tensor net http url system gzip regex json web)
set(NLANG_STDLIB_CONCURRENT_UNITS concurrent thread)
set(NLANG_STDLIB_IO_UNITS io)
set(NLANG_STDLIB_MATH_UNITS math)
set(NLANG_STDLIB_FS_UNITS fs)
set(NLANG_STDLIB_TENSOR_UNITS tensor)
set(NLANG_STDLIB_NET_UNITS net)
set(NLANG_STDLIB_HTTP_UNITS http)
set(NLANG_STDLIB_URL_UNITS url)
set(NLANG_STDLIB_SYSTEM_UNITS system)
set(NLANG_STDLIB_GZIP_UNITS gzip)
set(NLANG_STDLIB_REGEX_UNITS regex)
set(NLANG_STDLIB_JSON_UNITS json)
set(NLANG_STDLIB_WEB_UNITS web)
set(NLANG_STDLIB_PACKAGES "")
set(NLANG_STDLIB_PACKAGE_COMMANDS
    #A build tree that predates the split still holds the monolithic
    #package and project; cmake never deletes old outputs, so the
    #always-run target clears both (idempotent).
    COMMAND ${CMAKE_COMMAND} -E remove
        ${NLANG_STDLIB_BUILD_DIR}/stdlib.npkg
        ${NLANG_STDLIB_BUILD_DIR}/stdlib.nproj
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${NLANG_STDLIB_UNIT_SOURCES}
        ${NLANG_STDLIB_BUILD_DIR})
#A unit's dotted sub-modules live at any depth under stdlib/<unit>/: the
#module path is the source path relative to the stdlib root, dotted, so the
#copy lands at that relative path and the nproj registers it (D-8 widened
#the old one-level shape: stdlib/web/form/body.n is module "web.form.body").
#Directory-driven: no per-package branch, so http (and any third-party
#multi-level layout) needs no CMake edit. The two freshness mirrors
#(gate_freshness.py, run_e2e_tests.py) spell the depth out in patterns
#because glob's "*" does not cross separators — a new deepest shape needs
#one more arm there, a collection-tool extension point, not a language
#limit.
foreach(domain IN LISTS NLANG_STDLIB_DOMAINS)
    string(TOUPPER ${domain} DOMAIN)
    #One string argument, not two: a multi-value set() joins with ";" and
    #the separator would land between the XML declaration and the root
    #element (tinyxml2 happens to tolerate the stray text node).
    set(nproj "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<Project name=\"${domain}\">\n  <Sources>\n")
    foreach(unit IN LISTS NLANG_STDLIB_${DOMAIN}_UNITS)
        string(APPEND nproj "    <File path=\"${unit}.n\"/>\n")
        file(GLOB_RECURSE NLANG_STDLIB_SUBMODULE_SOURCES CONFIGURE_DEPENDS
            ${PROJECT_SOURCE_DIR}/stdlib/${unit}/*.n)
        #The nproj paths resolve against the nproj's own dir (the build-tree
        #stdlib dir), so the unit's copies are queued here — ahead of this
        #domain's pack command in the target's command list. make_directory
        #is idempotent, so one command per file covers every depth without
        #queueing a directory nobody copies into.
        foreach(submodule IN LISTS NLANG_STDLIB_SUBMODULE_SOURCES)
            file(RELATIVE_PATH rel "${PROJECT_SOURCE_DIR}/stdlib"
                "${submodule}")
            get_filename_component(dest_dir
                "${NLANG_STDLIB_BUILD_DIR}/${rel}" DIRECTORY)
            list(APPEND NLANG_STDLIB_PACKAGE_COMMANDS
                COMMAND ${CMAKE_COMMAND} -E make_directory ${dest_dir}
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    ${submodule}
                    ${NLANG_STDLIB_BUILD_DIR}/${rel})
            string(APPEND nproj
                "    <File path=\"${rel}\"/>\n")
        endforeach()
    endforeach()
    string(APPEND nproj "  </Sources>\n</Project>\n")
    file(WRITE ${NLANG_STDLIB_BUILD_DIR}/${domain}.nproj "${nproj}")
    list(APPEND NLANG_STDLIB_PACKAGES ${NLANG_STDLIB_BUILD_DIR}/${domain}.npkg)
    list(APPEND NLANG_STDLIB_PACKAGE_COMMANDS
        COMMAND $<TARGET_FILE:ncc> build -p
            ${NLANG_STDLIB_BUILD_DIR}/${domain}.nproj
            -o ${NLANG_STDLIB_BUILD_DIR}/${domain}.npkg)
endforeach()
add_custom_target(nlang_stdlib_package ALL
    ${NLANG_STDLIB_PACKAGE_COMMANDS}
    DEPENDS ncc
    COMMENT "Packing the stdlib domain packages"
    VERBATIM)


# --- Documentation site (nlang-docs subproject) -----------------------------
# Defined BEFORE add_subdirectory(tests): test targets hook a dependency on
# nlang_docs via if(TARGET nlang_docs), which only sees targets defined at
# that point.
option(NLANG_BUILD_DOCS
    "Build the mkdocs documentation site (needs the pinned Python env)"
    ON)
#v0.16.27 deferred-settlement item 2: the pytest gate is decoupled from
#the mkdocs site build. The suite needs python+pytest and the built
#ncc/nvm only; chaining it to NLANG_BUILD_DOCS left every non-Windows
#face blind to spec-anchor drift (0.16.26 shipped through that gap).
option(NLANG_DOCS_TESTS
    "Register the nlang_docs_pytest ctest gate (needs pytest importable)"
    ON)
#Interpreter default: the CMake-found Python, not the bare "python"
#alias — a bare alias that does not exist (or lacks pytest) silently
#dropped the pytest-based ctest entries at configure time (the runner
#timing-gate entry was never registered on a whole machine class, so
#its defects had no gate exposure). An explicit cache value still wins.
#Bare names inside if() that are undefined expand to the literal token,
#not to "", so `if(NLANG_DOCS_PYTHON STREQUAL "")` is false on a fresh
#cache and the interpreter stayed unset (the docs probe then ran an
#empty command line). Quoted expansion dereferences undefined to "".
if("${NLANG_DOCS_PYTHON}" STREQUAL "")
    set(NLANG_DOCS_PYTHON "${PYTHON3_EXECUTABLE}" CACHE STRING
        "Python interpreter for the docs target (py313's python.exe)"
        FORCE)
elseif("${NLANG_DOCS_PYTHON}" STREQUAL "python" AND
        NOT "${PYTHON3_EXECUTABLE}" STREQUAL "")
    set(NLANG_DOCS_PYTHON "${PYTHON3_EXECUTABLE}" CACHE STRING
        "Python interpreter for the docs target (py313's python.exe)"
        FORCE)
endif()
set(NLANG_DOCS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/tools/nlang-docs)
#The subproject is invoked without installing it (offline builds must
#not need pip): its src/ goes through PYTHONPATH.
set(NLANG_DOCS_RUN
    ${CMAKE_COMMAND} -E env
    PYTHONPATH=${NLANG_DOCS_DIR}/src
    ${NLANG_DOCS_PYTHON} -m nlang_docs)
if(NLANG_BUILD_DOCS)
    #Fail fast with a pointed hint instead of a Python stack trace at
    #build time when the pinned env is missing.
    execute_process(
        COMMAND ${NLANG_DOCS_PYTHON} -m mkdocs --version
        RESULT_VARIABLE NLANG_DOCS_PROBE
        OUTPUT_QUIET ERROR_QUIET)
    if(NOT NLANG_DOCS_PROBE EQUAL 0)
        message(FATAL_ERROR
            "NLANG_BUILD_DOCS needs the nlang-docs pipeline runnable via "
            "'${NLANG_DOCS_PYTHON}': pip install -r "
            "tools/docs-requirements.txt "
            "(or configure with -DNLANG_BUILD_DOCS=OFF)")
    endif()
    file(GLOB_RECURSE NLANG_DOC_PAGES CONFIGURE_DEPENDS
        ${CMAKE_CURRENT_SOURCE_DIR}/docs/user_manual/zh/*.md
        ${CMAKE_CURRENT_SOURCE_DIR}/docs/user_manual/en/*.md)
    #ALL + no OUTPUT: every build reruns the pipeline once (seconds of
    #Python startup, accepted; add a stamp file if it ever becomes a
    #pain). Each language tree is its own mkdocs build (strict + offline
    #search + snippet audit), merged under site/{zh,en}; the static
    #landing page becomes site/index.html (two links + a
    #navigator.language jump, all file:// friendly).
    add_custom_target(nlang_docs ALL
        #Start every run from a clean site root, so stale artifacts of
        #an earlier layout cannot survive into the tree that the
        #install(DIRECTORY docs/site/) rule ships. Build-time cleanup
        #(inside the target's command list): configure-time file()
        #would only run on re-configure, leaving incremental builds
        #with the stale tree.
        COMMAND ${CMAKE_COMMAND} -E remove_directory
                ${CMAKE_CURRENT_BINARY_DIR}/docs/site
        COMMAND ${NLANG_DOCS_RUN} build
                --config ${CMAKE_CURRENT_SOURCE_DIR}/docs/mkdocs.zh.yml
                --site-dir ${CMAKE_CURRENT_BINARY_DIR}/docs/site/zh
                #The 4th build stage audits the manual tree's snippets
                #by compiling+running them with the tree's own tools,
                #so a language change that breaks a documented snippet
                #fails the docs build.
                --ncc $<TARGET_FILE:ncc>
                --nvm $<TARGET_FILE:nvm>
                #The trees cross-link each other, so their pages only
                #resolve once BOTH are built: defer the site audits
                #until after the second build (see the check commands).
                --defer-site-audit
        COMMAND ${NLANG_DOCS_RUN} build
                --config ${CMAKE_CURRENT_SOURCE_DIR}/docs/mkdocs.en.yml
                --site-dir ${CMAKE_CURRENT_BINARY_DIR}/docs/site/en
                --ncc $<TARGET_FILE:ncc>
                --nvm $<TARGET_FILE:nvm>
                --defer-site-audit
        COMMAND ${NLANG_DOCS_RUN} check
                --site-dir ${CMAKE_CURRENT_BINARY_DIR}/docs/site/zh
                --config ${CMAKE_CURRENT_SOURCE_DIR}/docs/mkdocs.zh.yml
        COMMAND ${NLANG_DOCS_RUN} check
                --site-dir ${CMAKE_CURRENT_BINARY_DIR}/docs/site/en
                --config ${CMAKE_CURRENT_SOURCE_DIR}/docs/mkdocs.en.yml
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${NLANG_DOCS_DIR}/src/nlang_docs/data/landing.html
                ${CMAKE_CURRENT_BINARY_DIR}/docs/site/index.html
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/docs/mkdocs.base.yml
                ${CMAKE_CURRENT_SOURCE_DIR}/docs/mkdocs.zh.yml
                ${CMAKE_CURRENT_SOURCE_DIR}/docs/mkdocs.en.yml
                ${NLANG_DOC_PAGES}
                ${NLANG_DOCS_DIR}/src/nlang_docs/cli.py
                ${NLANG_DOCS_DIR}/src/nlang_docs/linkcheck.py
                ${NLANG_DOCS_DIR}/src/nlang_docs/offline_search.py
                ${NLANG_DOCS_DIR}/src/nlang_docs/snippets.py
                ${NLANG_DOCS_DIR}/src/nlang_docs/data/landing.html
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "nlang-docs: building + auditing bilingual docs site"
        VERBATIM)
    # The snippet audit compiles manual programs with $<TARGET_FILE:ncc>,
    # which resolves `import io` through the build-tree stdlib package.
    # Without this edge a parallel build can schedule the audit while the
    # (always-run) stdlib pack is still refreshing after an ncc rebuild,
    # and every importing snippet fails with "Module 'io' not found".
    # The audit also RUNS the built nvm against the native modules, so it
    # must wait for the tools and the module aggregate (see
    # src/native/CMakeLists.txt) — without these edges a contract change
    # (e.g. a new required export) lets the audit execute a half-rebuilt
    # tree and fail, which MSBuild then reports as an MSB8066 docs
    # "flake" while silently skipping still-pending targets.
    add_dependencies(nlang_docs ncc nvm nlang_stdlib_package
        nlang_native_modules)
    # The package ships the generated site, not the markdown sources.
    install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/docs/site/
            DESTINATION docs/site)
endif()

if(NLANG_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()


# ---- Install rules & release packaging -------------------------------------
# The release package is a self-contained layout mirroring the proven nide
# deploy dir (nide_deploy_check): every executable and the Qt runtime live
# together in bin/, because nide invokes ncc/nvm from its own directory.
# Build packages from the IDE tree (NLANG_BUILD_IDE=ON, which contains all
# tools) with:  cpack -C Release -B <release_dir>
install(TARGETS ncc nvm ndisasm ndb nlang npkg embed_host RUNTIME DESTINATION bin)

# Standard library declarations, installed at the top level next to bin/ so
# FindStdLibDir (which walks up from the executable's directory) resolves them
# in the installed layout: prefix/bin/ncc -> prefix/stdlib.
install(DIRECTORY stdlib/ DESTINATION stdlib
    FILES_MATCHING PATTERN "*.n")
# The packed standard library (built into the build tree's stdlib dir by
# the nlang_stdlib_package bootstrap) ships beside the .n declarations —
# executors resolve stdlib unit imports from it at load time (phase 6).
install(FILES ${NLANG_STDLIB_PACKAGES} DESTINATION stdlib)

if(NLANG_BUILD_IDE)
    install(TARGETS nide RUNTIME DESTINATION bin)
    if(WIN32)
        # install(TARGETS) cannot carry imported Qt DLLs; $<TARGET_FILE:...> is
        # the documented idiom for shipping prebuilt runtime dependencies.
        # The whole Qt runtime closure below is the Windows deploy shape.
        install(FILES
            $<TARGET_FILE:Qt5::Core>
            $<TARGET_FILE:Qt5::Gui>
            $<TARGET_FILE:Qt5::Widgets>
            DESTINATION bin)
        # Ship only the default platform plugin — the Qt plugins dir also
        # carries debug variants (qwindowsd.dll etc.) that don't belong in a
        # release package. "*d.dll"-style excludes are unsafe (qdirect2d.dll
        # is a release name), so whitelist the one file we need.
        install(DIRECTORY "${Qt5_DIR}/../../../plugins/platforms/"
            DESTINATION bin/platforms
            FILES_MATCHING PATTERN "qwindows.dll")
        # QtWebEngine runtime for the embedded help browser (closure
        # defined next to find_package(Qt5) above).
        install(FILES ${NLANG_QTWEBENGINE_DLLS} "${NLANG_QTWEBENGINE_PROCESS}"
            DESTINATION bin)
        install(FILES ${NLANG_QTWEBENGINE_RESOURCE_FILES}
            DESTINATION bin/resources)
        install(FILES ${NLANG_QTWEBENGINE_LOCALE_FILES}
            DESTINATION bin/translations/qtwebengine_locales)
    elseif(UNIX)
        #The Linux deploy shape: same beside-exe layout as Windows (the
        #IDE resolves ncc/nvm/ndb from its own directory), with the
        #shared-library names and Qt paths of a prefix-installed Qt —
        #the helper process lives in libexec/ and Chromium's paks in
        #resources/ (self-built Qt prefix layout; apt puts them under
        #share/qt5 instead). The tools themselves install through the
        #unconditional install(TARGETS) above.
        install(FILES
            $<TARGET_FILE:Qt5::Core>
            $<TARGET_FILE:Qt5::Gui>
            $<TARGET_FILE:Qt5::Widgets>
            DESTINATION bin)
        install(FILES ${NLANG_QTWEBENGINE_DLLS}
            DESTINATION bin)
        get_filename_component(NLANG_QT_PREFIX
            "${Qt5_DIR}/../../.." ABSOLUTE)
        install(FILES "${NLANG_QT_PREFIX}/libexec/QtWebEngineProcess"
            DESTINATION libexec)
        install(FILES ${NLANG_QTWEBENGINE_RESOURCE_FILES}
            DESTINATION resources)
        install(FILES ${NLANG_QTWEBENGINE_LOCALE_FILES}
            DESTINATION translations/qtwebengine_locales)
        #The whole platforms directory (offscreen + xcb): the offscreen
        #plugin is what the deployment check's probes run under.
        install(DIRECTORY "${NLANG_QT_PREFIX}/plugins/platforms"
            DESTINATION plugins)
        #The dlopen'd native modules ride beside the executables in the
        #deployed layout (same reason the Windows check hand-assembles
        #them from NATIVE_DLL_DIR).
        install(DIRECTORY "${CMAKE_BINARY_DIR}/native/"
            DESTINATION bin
            FILES_MATCHING PATTERN "libnlang_*.so*")
        #Qt resolves a prefix-relative qt.conf beside the executable;
        #pin plugins/resources to the layout instead of the dev Qt.
        install(CODE
            "file(WRITE \"\${CMAKE_INSTALL_PREFIX}/bin/qt.conf\"
                \"[Paths]\\nPrefix=..\\n\")")
    endif()
endif()

install(DIRECTORY examples/ DESTINATION examples)
install(FILES LICENSE README.md README.zh-CN.md CHANGELOG.md
        CHANGELOG.zh-CN.md DESTINATION .)

set(CPACK_PACKAGE_NAME "NLang")
set(CPACK_PACKAGE_VENDOR "NLang Project")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY
    "NLang scripting language compiler, virtual machine and IDE")
set(CPACK_PACKAGE_VERSION "${NLANG_VERSION}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "NLang")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")

if(WIN32)
    set(CPACK_GENERATOR "ZIP;NSIS")
    # One deterministic file name for both generators (zip / installer).
    set(CPACK_PACKAGE_FILE_NAME "NLang-${NLANG_VERSION}-win64")
    set(CPACK_NSIS_INSTALL_ROOT "$PROGRAMFILES64")
    set(CPACK_NSIS_DISPLAY_NAME "NLang ${NLANG_VERSION}")
    set(CPACK_NSIS_PACKAGE_NAME "NLang ${NLANG_VERSION}")
    # A release before the per-domain split installed the monolithic
    # stdlib/stdlib.npkg; beside the domain packages it would offer every
    # stdlib unit twice, so an in-place upgrade removes it.
    set(CPACK_NSIS_EXTRA_INSTALL_COMMANDS
        "Delete \"$INSTDIR\\stdlib\\stdlib.npkg\"")
    if(NLANG_NSIS_MAKENSIS)
        # CPACK_NSIS_EXECUTABLE exists since CMake 3.21; on older CMake the
        # option would silently fall back to a PATH lookup of makensis.
        if(CMAKE_VERSION VERSION_LESS 3.21)
            message(WARNING "NLANG_NSIS_MAKENSIS requires CMake 3.21+ "
                "(CPACK_NSIS_EXECUTABLE); it will be ignored by this CMake")
        endif()
        set(CPACK_NSIS_EXECUTABLE "${NLANG_NSIS_MAKENSIS}")
    endif()
    if(NLANG_BUILD_IDE)
        # Start Menu shortcut; executables are in the default bin/ dir.
        set(CPACK_PACKAGE_EXECUTABLES "nide;NLang IDE")
    endif()
elseif(UNIX)
    #The portable-archive counterpart of the Windows zip: the same
    #install layout, unpack-and-run. TGZ over XZ for the widest tar
    #compatibility; the premise is a prefix-installed Qt (see the
    #install rules' Linux arm). DEB rides the same install rules and
    #claims no runtime dependencies of its own (libstdc++ ships with
    #the system); Debian policy lowercases the package name, so the
    #binary package is "nlang" while the file names keep the NLang
    #spelling and the win64-symmetric linux-x64 tag.
    set(CPACK_GENERATOR "TGZ;DEB")
    set(CPACK_PACKAGE_FILE_NAME "NLang-${NLANG_VERSION}-linux-x64")
    set(CPACK_DEBIAN_PACKAGE_NAME "nlang")
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "NLang Project <maintainer@nlang>")
endif()
# Values with quotes (the NSIS extra install commands) must reach cpack
# verbatim: without this the config file writes them unescaped and the
# CMake parser reading it back eats the quotes.
set(CPACK_VERBATIM_VARIABLES ON)

include(CPack)
