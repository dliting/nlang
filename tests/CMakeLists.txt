# Stdlib dir every STDLIB_DIR-defining test compiles and loads against:
# the BUILD-TREE copy (root CMakeLists "Standard library package") — the
# same dir the tools resolve via FindStdLibDir. It carries the library
# sources for compile-time signature resolution AND the per-domain
# packages (<domain>.npkg) for the load-time closure (NcuLoader search
# dirs), so tests resolve stdlib exactly like production instead of half
# source-tree, half nowhere.
# Each such test calls nlang_stdlib_test() at its definition site,
# ordering it after the package producer so targeted builds work on a
# fresh build tree too.
set(NLANG_TEST_STDLIB_DIR ${CMAKE_BINARY_DIR}/stdlib)

# Tests that compile or load against NLANG_TEST_STDLIB_DIR call this
# helper right after their target definition: it orders the build after
# nlang_stdlib_package, the producer of the dir's sources and packages,
# so a targeted build of just the test still sees a populated dir on a
# fresh tree (full builds always pack first). Kept as a per-test call at
# the definition site -- the former centralized list at the end of this
# file kept drifting when new tests were added.
function(nlang_stdlib_test target)
    add_dependencies(${target} nlang_stdlib_package)
endfunction()

# Neutral + tree-private scratch root for every test process. The
# file-based tests use std::filesystem::temp_directory_path() /
# "nlang_test_<X>" scratch dirs with FIXED names, so two build trees'
# ctest suites running concurrently (the norm in parallel gate sweeps)
# race on the same scratch files — test_nd_resolve's stress red made
# this explicit (19/20 concurrent same-test pairs failed; isolated
# TEMP roots: all green). std::filesystem::temp_directory_path()
# resolves TMP/TEMP on Windows, so stamping each test separates the
# trees; the same MD5 rides the wrapper environment as
# NLANG_TEST_TREE_TOKEN, so a test process can derive a per-tree
# identity (the nide tests' QSettings application name, D-12) instead
# of guessing which tree launched it. The root must also stay NEUTRAL:
# tests walk UP from it
# (FindStdLibDir absence cases, the docs bare-build dev-label fallback)
# and must not hit a stdlib dir or the repo VERSION file — which rules
# out any path inside the source or build trees. The system temp dir is
# the neutral base; a per-tree MD5 of the binary dir keeps concurrent
# trees apart beneath it. Within one tree ctest runs serially and the
# per-test-file dir names already differ. The wrapper covers every
# add_test site in this file (including the qtest helper) without
# touching 133 registrations. Forwarding through ${ARGV} re-splits
# escaped semicolons in COMMAND items, so no add_test call may pass a
# multi-path -D with \; — hand the test script a single directory or
# file instead (the nide_deploy_check native-DLL loss made this
# explicit: only the first of four paths reached the probe).
string(MD5 NLANG_TEST_SCRATCH_TOKEN "${CMAKE_BINARY_DIR}")
#The base comes from the environment, not from a platform guess:
#Windows hosts carry TEMP (and TMP), POSIX hosts carry TMPDIR. The
#CMake-side base and the per-test TMP/TEMP/TMPDIR below resolve to one
#scratch root, so std::filesystem::temp_directory_path (TMP/TEMP on
#Windows, TMPDIR under libstdc++) lands per-tree on every host —
#reading only $ENV{TEMP} left a Linux configure building the path on an
#empty base and dying in file(MAKE_DIRECTORY) over /nlang_test_scratch
#with a permission error.
if(NOT "$ENV{TEMP}" STREQUAL "")
    set(NLANG_TEMP_BASE "$ENV{TEMP}")
elseif(NOT "$ENV{TMP}" STREQUAL "")
    set(NLANG_TEMP_BASE "$ENV{TMP}")
elseif(WIN32)
    message(FATAL_ERROR
        "the test scratch base needs TEMP or TMP in the configure environment")
else()
    set(NLANG_TEMP_BASE "/tmp")
endif()
set(NLANG_TEST_SCRATCH_ROOT
    "${NLANG_TEMP_BASE}/nlang_test_scratch_${NLANG_TEST_SCRATCH_TOKEN}")
file(MAKE_DIRECTORY "${NLANG_TEST_SCRATCH_ROOT}")

# Merge-style ENVIRONMENT setter: every NEW test-environment write goes
# through it, because a bare set_tests_properties(... ENVIRONMENT ...)
# replaces the whole property and would clobber the scratch TMP/TEMP the
# add_test wrapper below installs. It reads what is already attached, then
# replaces a same-variable entry or appends the new VAR=value pair, so a
# later site extends an earlier one instead of overwriting the whole list
# (D-12 item 2). The 13 bare sites that roster named are all migrated, so
# no bare ENVIRONMENT write remains; the env-merge probe in
# tools/gate_time_selftest.sh re-reads this file's registrations from the
# configured tree and keeps that count at zero (a regression arrives with
# the offending entry named, not as a silent TMP loss).
function(nlang_test_env name)
    # get_property(TEST) returns an empty value for an unset property (the
    # documented behaviour), so an entry with no ENVIRONMENT yet merges
    # against an empty list.
    get_property(merged TEST ${name} PROPERTY ENVIRONMENT)
    foreach(pair IN LISTS ARGN)
        string(FIND "${pair}" "=" sep_pos)
        if(sep_pos LESS 0)
            message(FATAL_ERROR
                "nlang_test_env(${name}): ${pair} is not VAR=value")
        endif()
        string(SUBSTRING "${pair}" 0 ${sep_pos} pair_var)
        foreach(item IN LISTS merged)
            if(item MATCHES "^${pair_var}=")
                list(REMOVE_ITEM merged "${item}")
            endif()
        endforeach()
        list(APPEND merged "${pair}")
    endforeach()
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "${merged}")
endfunction()
function(add_test)
    _add_test(${ARGV})
    # Derived watchdog cap (gate timing design D-2): the generated
    # gate_time_thresholds.cmake included below defines one
    # GATE_TIMEOUT_<name> variable per entry that has a reference row,
    # with names sanitizing every character outside [A-Za-z0-9_] to '_'
    # exactly as tools/gate_time_check.py emit-cmake does. An entry with
    # no variable here stays unmanaged and falls to the leg's ctest
    # --timeout fallback (the ownership split stated in
    # tools/gate_tier.sh). The same generated file defines one
    # GATE_RESOURCE_<name> variable per entry listed in the claim roster
    # (tools/gate_tiers.txt claim lines, D-11), holding the resource
    # names that entry holds; ctest never runs tests sharing a
    # RESOURCE_LOCK concurrently, so the window-launching families
    # serialize inside one parallel ctest process (gate.sh --claim
    # covers concurrency between legs). The sanitized key serves both
    # lookups.
    string(REGEX REPLACE "[^A-Za-z0-9_]" "_" nlang_gate_entry_key
        "${ARGV1}")
    if(DEFINED GATE_TIMEOUT_${nlang_gate_entry_key})
        set_tests_properties(${ARGV1} PROPERTIES
            TIMEOUT "${GATE_TIMEOUT_${nlang_gate_entry_key}}")
    endif()
    if(DEFINED GATE_RESOURCE_${nlang_gate_entry_key})
        # Unquoted expansion: RESOURCE_LOCK is a list property, and the
        # unquoted variable hands over one element per claim name.
        set_tests_properties(${ARGV1} PROPERTIES
            RESOURCE_LOCK ${GATE_RESOURCE_${nlang_gate_entry_key}})
    endif()
    nlang_test_env(${ARGV1}
        TMP=${NLANG_TEST_SCRATCH_ROOT} TEMP=${NLANG_TEST_SCRATCH_ROOT}
        #TMPDIR is the POSIX twin of TMP/TEMP: std::filesystem
        #temp_directory_path and the C library temp names read it, so
        #without this pair the per-tree scratch separation only exists
        #on Windows hosts. Windows ignores the variable outright.
        TMPDIR=${NLANG_TEST_SCRATCH_ROOT}
        NLANG_TEST_TREE_TOKEN=${NLANG_TEST_SCRATCH_TOKEN}
        # Native-member extraction cache root (NcuPackageCache.cpp): every
        # test process that opens a package with native members extracts
        # there — never into the real per-user cache.
        NLANG_PKG_CACHE_ROOT=${NLANG_TEST_SCRATCH_ROOT}/pkg-cache)
endfunction()

# Derived ctest TIMEOUT watchdog caps (gate timing design D-1/D-2): the
# configure step runs tools/gate_time_check.py emit-cmake over the
# committed reference table tests/gate_time_reference.txt and includes the
# generated file, which gives the add_test wrapper above one
# GATE_TIMEOUT_<name> variable per row-holding entry. The config-key
# predicate and the cap generation live in gate_time_keys.cmake -- the
# single site, shared verbatim with the gate_time_selftest.sh stub
# fixture (R-20) -- and that file documents the design branches.
if(Python3_FOUND)
    set(NLANG_GATE_PYTHON "${Python3_EXECUTABLE}")
    include("${CMAKE_CURRENT_LIST_DIR}/gate_time_keys.cmake")
endif()


# Shared test facilities (test_support/test_scratch.h) are reached as
# "test_support/…": one directory-scope include path for every test target
# here, instead of a per-target line for each of the ~100 targets that
# compile sources into a scratch directory. No header name in tests/ itself
# collides with a src/include header, so no lookup order is disturbed.
include_directories(${CMAKE_CURRENT_SOURCE_DIR})

# Scratch-directory helper tests: the contract the suite's temp-file users
# rely on (distinct names, per-process root, contents kept across calls).
# Needs nothing but <filesystem>, so it links no nlang library.
add_executable(test_scratch
    test_support/test_scratch.cpp
)

add_test(NAME scratch_tests COMMAND test_scratch)

add_executable(test_vm
    test_vm/test_vm.cpp
)

target_include_directories(test_vm
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_vm
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
)

add_test(NAME vm_tests COMMAND test_vm)

# v0.13.23 Task 5: cause-chain walk helpers (cycle guard, chain-tail
# append) exercised directly against a raw cell heap — the free
# functions are unit-testable without a compiled module.
add_executable(test_exception_unwind
    test_vm/test_exception_unwind.cpp
)

target_include_directories(test_exception_unwind
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_exception_unwind
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
)

add_test(NAME exception_unwind COMMAND test_exception_unwind)

# v0.12.6 lazy static initialization: emitter-shape assertions on real
# compiled images (initializer-less fast path vs synthesized $staticInit).
add_executable(test_static_init
    test_vm/test_static_init.cpp
)

target_include_directories(test_static_init
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_static_init
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
)

add_test(NAME static_init_tests COMMAND test_static_init)

# nlink unit tests: synthetic per-unit module images drive the load-time
# linker (peer merge, slot resolution, operand remap) — no codegen, no I/O.
# The src/compiler dir covers builder/SymbolSlots.hpp, the producer side of
# the placeholder-slot contract (header-only; no nlang_compiler symbols).
add_executable(test_nculinker
    test_vm/test_nculinker.cpp
)
target_include_directories(test_nculinker
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/src/compiler
        ${PROJECT_SOURCE_DIR}/include
        #ModuleRegistry.h includes public compiler headers by bare name
        #(same export nlang_compiler itself uses).
        ${PROJECT_SOURCE_DIR}/include/nlang/compiler
)
target_link_libraries(test_nculinker
    PRIVATE
        nlang_vm
        nlang_core
        nlang_runtime
)
add_test(NAME nculinker_tests COMMAND test_nculinker)

# nloader unit tests: synthetic .ncu images and .npkg archives drive the
# runtime closure loader — entry selection, eager discovery from the
# symbol-import tables, member location precedence and the one-shot
# diagnostics contract. No codegen, no linking (nlink has its own suite).
add_executable(test_nculoader
    test_vm/test_nculoader.cpp
)
target_include_directories(test_nculoader
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_nculoader
    PRIVATE
        nlang_vm
        nlang_core
        nlang_runtime
)
add_test(NAME nculoader_tests COMMAND test_nculoader)

# NativeHost ABI unit tests: mock host verifies the C ABI function table and
# the header-only C++ wrappers. No VM/shared library needed.
add_executable(test_native_abi
    test_vm/test_native_abi.cpp
)
target_include_directories(test_native_abi
    PRIVATE
        ${PROJECT_SOURCE_DIR}/include
)
add_test(NAME native_abi_tests COMMAND test_native_abi)

# NativeLibraryLoader fixture shared modules (real DLLs loaded by the test).
add_library(nlang_sample SHARED
    fixtures/native/sample/sample_native.cpp
)
target_include_directories(nlang_sample PRIVATE ${PROJECT_SOURCE_DIR}/include)

add_library(nlang_badabi SHARED
    fixtures/native/badabi/badabi_native.cpp
)
target_include_directories(nlang_badabi PRIVATE ${PROJECT_SOURCE_DIR}/include)

add_library(nlang_noentry SHARED
    fixtures/native/noentry/noentry_native.cpp
)
target_include_directories(nlang_noentry PRIVATE ${PROJECT_SOURCE_DIR}/include)

add_library(nlang_noprobe SHARED
    fixtures/native/noprobe/noprobe_native.cpp
)
target_include_directories(nlang_noprobe PRIVATE ${PROJECT_SOURCE_DIR}/include)

add_library(nlang_badreturn SHARED
    fixtures/native/badreturn/badreturn_native.cpp
)
target_include_directories(nlang_badreturn PRIVATE ${PROJECT_SOURCE_DIR}/include)

# NativeLibraryLoader unit tests: real discovery/loading of the fixtures.
add_executable(test_native_loader
    test_vm/test_native_loader.cpp
)
target_include_directories(test_native_loader
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_native_loader
    PRIVATE nlang_vm nlang_core
)
target_compile_definitions(test_native_loader
    PRIVATE
        FIXTURE_DIR="$<TARGET_FILE_DIR:nlang_sample>"
)
add_dependencies(test_native_loader nlang_sample nlang_badabi
    nlang_noentry nlang_noprobe nlang_badreturn nlang_io)
add_test(NAME native_loader_tests COMMAND test_native_loader)

# LibrarySearchPath (header-only, pure STL) unit tests: layered ordering,
# environment splitting, normalization and de-duplication. No library link.
add_executable(test_library_search_path
    test_vm/test_library_search_path.cpp
)
target_include_directories(test_library_search_path
    PRIVATE ${PROJECT_SOURCE_DIR}/include
)
add_test(NAME library_search_path_tests COMMAND test_library_search_path)

# NativeHost callback integration tests: real compile+run exercising every
# host callback through in-process registered natives.
add_executable(test_native_host
    test_vm/test_native_host.cpp
)
target_include_directories(test_native_host
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_native_host
    PRIVATE
        nlang_vm nlang_core nlang_compiler nlang_runtime nlang_langservice
)
nlang_stdlib_test(test_native_host)
target_compile_definitions(test_native_host
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)
add_test(NAME native_host_tests COMMAND test_native_host)

# Subscript over a type-less base (v0.16.21): a failed signature
# (unresolved return type) leaves parameters untyped, and the subscript
# must reject by name at the resolution entry instead of crashing in
# ArrayInstantiationElem -- the charset.n / body.n standalone-compile
# regression.
add_executable(test_subscript_unresolved_base
    test_compiler/test_subscript_unresolved_base.cpp
)
target_include_directories(test_subscript_unresolved_base
    PRIVATE
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_subscript_unresolved_base
    PRIVATE
        nlang_compiler nlang_runtime nlang_core
)
nlang_stdlib_test(test_subscript_unresolved_base)
target_compile_definitions(test_subscript_unresolved_base
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)
add_test(NAME subscript_unresolved_base_tests COMMAND test_subscript_unresolved_base)

# Input-side unit tests: InputLineSource (injected FILE*) and TokenView
# (scripted line source) — slicing logic and EOF semantics, no executor.
add_executable(test_io_input
    test_vm/test_io_input.cpp
)
target_include_directories(test_io_input
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_io_input
    PRIVATE nlang_vm nlang_core nlang_runtime
)
add_test(NAME io_input_tests COMMAND test_io_input)

# Third-party native library fixture (a real DLL shipped inside a package).
add_library(nlang_mylib SHARED
    fixtures/native/mylib/mylib_native.cpp
)
target_include_directories(nlang_mylib PRIVATE ${PROJECT_SOURCE_DIR}/include)

# Mixed-library fixture: a second namespace/DLL so the in-process test can
# load two native packages in one process (Windows maps images by base name).
add_library(nlang_mixlib SHARED
    fixtures/native/mixlib/mixlib_native.cpp
)
target_include_directories(nlang_mixlib PRIVATE ${PROJECT_SOURCE_DIR}/include)

# Package-native probe fixture: records its own load into a mark file
# (PKGPROBE_ATTACH_MARK) at attach and answers a self-path probe, so the
# e2e corpus can tell "the module mapped into the process" apart from
# "the file merely extracted to the package cache".
add_library(nlang_pkgprobe SHARED
    fixtures/native/pkgprobe/pkgprobe_native.cpp
)
target_include_directories(nlang_pkgprobe PRIVATE ${PROJECT_SOURCE_DIR}/include)

# Third-party library integration tests: a package dir holding mylib.n and
# the nlang_mylib.dll fixture, imported and run through the same path as the
# standard library (real compile + real run).
add_executable(test_thirdparty
    test_vm/test_thirdparty.cpp
)
target_include_directories(test_thirdparty
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_thirdparty
    PRIVATE
        nlang_vm nlang_core nlang_compiler nlang_runtime nlang_langservice
)
nlang_stdlib_test(test_thirdparty)
target_compile_definitions(test_thirdparty
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
        FIXTURE_DIR="$<TARGET_FILE_DIR:nlang_mylib>"
        MYLIB_DLL_NAME="$<TARGET_FILE_NAME:nlang_mylib>"
        MIXLIB_DLL_NAME="$<TARGET_FILE_NAME:nlang_mixlib>"
        MIX_SOURCE_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/fixtures/native/mixlib"
)
add_dependencies(test_thirdparty nlang_mylib nlang_mixlib)
add_test(NAME thirdparty_tests COMMAND test_thirdparty)
add_executable(test_library_source
    test_vm/test_library_source.cpp
)
# .npkg container unit tests (phase 6 Task 2): writer/reader round trip,
# determinism, duplicate/checksum/magic/version rejections.
add_executable(test_ncu_package
    test_vm/test_ncu_package.cpp
)
target_link_libraries(test_ncu_package
    PRIVATE
        nlang_vm nlang_core nlang_runtime
)
add_test(NAME ncu_package_tests COMMAND test_ncu_package)
target_include_directories(test_library_source
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_library_source
    PRIVATE
        nlang_vm nlang_core nlang_compiler nlang_runtime nlang_langservice
)
nlang_stdlib_test(test_library_source)
target_compile_definitions(test_library_source
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)
add_test(NAME library_source_tests COMMAND test_library_source)

# Per-unit codegen + nlink integration tests (phase 6 Step 3/4): multi-file
# programs compiled per translation unit, linked from the unit images, and
# really executed — every cross-unit reference goes through a placeholder
# slot resolved by NcuLinker.
add_executable(test_perunit
    test_vm/test_perunit.cpp
)
target_include_directories(test_perunit
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_perunit
    PRIVATE
        nlang_vm nlang_core nlang_compiler nlang_runtime nlang_langservice
)
nlang_stdlib_test(test_perunit)
target_compile_definitions(test_perunit
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)
add_test(NAME perunit_tests COMMAND test_perunit)

# ncc end-to-end test for a third-party native package: assemble a package
# directory holding the declaration (mylib.n), an example program
# (use_mylib.n) and the nlang_mylib.dll fixture, then compile and run through
# ncc with the package on the import path. The in-process thirdparty_tests
# above drives ModuleBuilder/VmExecutor directly; this one covers the CLI's
# native search wiring in main.cpp.
set(mylib_pkg_dir ${CMAKE_BINARY_DIR}/e2e_out/mylib_pkg)
#Phase 6: the library ships as a compiled unit beside its source — consumer
#builds keep inlining mylib.n for signatures, but its code joins the
#consumer's run-time closure from mylib.ncu (nothing is baked into the
#consumer artifact anymore). One build step here feeds every ncc/nvm/ndb
#entry below that consumes the package dir.
add_custom_target(nlang_mylib_pkg ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory ${mylib_pkg_dir}
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${PROJECT_SOURCE_DIR}/tests/fixtures/native/mylib/mylib.n
        ${PROJECT_SOURCE_DIR}/tests/fixtures/native/mylib/use_mylib.n
        ${mylib_pkg_dir}
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:nlang_mylib>
        ${mylib_pkg_dir}
    COMMAND $<TARGET_FILE:ncc> build ${mylib_pkg_dir}/mylib.n
        -o ${mylib_pkg_dir}/mylib.ncu
    DEPENDS ncc nlang_mylib
    VERBATIM)
#Parallel-build ordering: the stdlib bootstrap populates the build-tree
#stdlib dir this build resolves first (FindStdLibDir). Harmless today
#(mylib.n imports nothing), but a future fixture library importing the
#stdlib would race the bootstrap without this edge.
add_dependencies(nlang_mylib_pkg nlang_stdlib_package)

add_test(NAME ncc_thirdparty_run
    COMMAND ncc
        ${mylib_pkg_dir}/use_mylib.n
        -I ${mylib_pkg_dir}
        -o ${CMAKE_BINARY_DIR}/e2e_out/use_mylib.ncu)
set_tests_properties(ncc_thirdparty_run PROPERTIES
    PASS_REGULAR_EXPRESSION "hello, world")

# --- Default / environment search-path coverage (no -I) ---
# Base layer: the example, its mylib.n and the DLL all sit in the package
# (the source's own dir), so no -I is needed.
add_test(NAME ncc_thirdparty_default_run
    COMMAND ncc
        ${mylib_pkg_dir}/use_mylib.n
        -o ${CMAKE_BINARY_DIR}/e2e_out/default_run.ncu)
set_tests_properties(ncc_thirdparty_default_run PROPERTIES
    PASS_REGULAR_EXPRESSION "hello, world")

# Environment layer: a source copy with NO package beside it; the package is
# reached only through NLANG_PATH (single dir — ';' is CMake's list separator;
# multi-path splitting is covered by the unit tests).
set(env_src_dir ${CMAKE_BINARY_DIR}/e2e_out/env_src)
add_custom_target(nlang_mylib_env_src ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory ${env_src_dir}
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${PROJECT_SOURCE_DIR}/tests/fixtures/native/mylib/use_mylib.n
        ${env_src_dir}
    VERBATIM)
add_test(NAME ncc_thirdparty_env_run
    COMMAND ncc
        ${env_src_dir}/use_mylib.n
        -o ${CMAKE_BINARY_DIR}/e2e_out/env_run.ncu)
set_tests_properties(ncc_thirdparty_env_run PROPERTIES
    PASS_REGULAR_EXPRESSION "hello, world"
    DEPENDS nlang_mylib_env_src)
nlang_test_env(ncc_thirdparty_env_run NLANG_PATH=${mylib_pkg_dir})

# --- --verbose search-path observability (compile and run forms) ---
# The (-I) attribution line proves the resolved search listing was
# printed; the run itself still completes normally (the no-flag
# companion ncc_thirdparty_run pins the run outcome, and the e2e
# verbose_search_path entry pins print-then-proceed for the family).
add_test(NAME ncc_verbose_search_path
    COMMAND ncc
        ${mylib_pkg_dir}/use_mylib.n
        -I ${mylib_pkg_dir}
        --verbose
        -o ${CMAKE_BINARY_DIR}/e2e_out/verbose_run.ncu)
set_tests_properties(ncc_verbose_search_path PROPERTIES
    PASS_REGULAR_EXPRESSION "\\(-I\\)"
    DEPENDS nlang_mylib_pkg)

# The `ncc run` form composes its own search path (module dir base).
add_test(NAME ncc_run_verbose_search_path
    COMMAND ncc
        run
        ${CMAKE_BINARY_DIR}/e2e_out/use_mylib.ncu
        -I ${mylib_pkg_dir}
        --verbose)
set_tests_properties(ncc_run_verbose_search_path PROPERTIES
    PASS_REGULAR_EXPRESSION "\\(-I\\)"
    DEPENDS ncc_thirdparty_run)

# -v is the short form of --verbose; each tool parses its own command
# line, so each parse site gets one pin: the e2e verbose_short_flag and
# dbg_verbose_short entries cover nvm and ndb's shared CLI/machine
# parse, and these two cover ncc's separate main and `run` loops (run
# outcomes are pinned by the no-flag companions).
add_test(NAME ncc_run_verbose_short
    COMMAND ncc
        run
        ${CMAKE_BINARY_DIR}/e2e_out/use_mylib.ncu
        -I ${mylib_pkg_dir}
        -v)
set_tests_properties(ncc_run_verbose_short PROPERTIES
    PASS_REGULAR_EXPRESSION "\\(-I\\)"
    DEPENDS ncc_thirdparty_run)

# The compile form parses -v in ncc's main loop (the e2e verbose_short_flag
# entry pins nvm's parse and dbg_verbose_short pins ndb's shared one).
add_test(NAME ncc_verbose_short
    COMMAND ncc
        ${mylib_pkg_dir}/use_mylib.n
        -I ${mylib_pkg_dir}
        -v
        -o ${CMAKE_BINARY_DIR}/e2e_out/verbose_short.ncu)
set_tests_properties(ncc_verbose_short PROPERTIES
    PASS_REGULAR_EXPRESSION "\\(-I\\)"
    DEPENDS nlang_mylib_pkg)

# nvm native search: -I (DLL off-module) and the default module-dir search.
# A Python harness builds the module first (ctest regexes cannot sequence
# steps or copy the DLL beside the module).
if(Python3_FOUND)
    add_test(NAME nvm_native_paths
        COMMAND ${PYTHON3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/check_nvm_native.py
            $<TARGET_FILE:ncc> $<TARGET_FILE:nvm>
            ${mylib_pkg_dir} ${CMAKE_BINARY_DIR}/e2e_out)

    # ndb --machine: the third-party DLL reached via -I, driven by `run`.
    add_test(NAME ndb_native_machine
        COMMAND ${PYTHON3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/check_ndb_native.py
            $<TARGET_FILE:ncc> $<TARGET_FILE:ndb>
            ${mylib_pkg_dir} ${CMAKE_BINARY_DIR}/e2e_out)
endif()

# Phase 11 stdlib unit tests: in-process compile+run of real .n sources
# via ModuleBuilder (temp .ncu round-trip) + VmExecutor.
add_executable(test_stdlib
    test_vm/test_stdlib.cpp
)

target_include_directories(test_stdlib
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_stdlib
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
        nlang_langservice
)
nlang_stdlib_test(test_stdlib)
target_compile_definitions(test_stdlib
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME stdlib_tests COMMAND test_stdlib)

# stdlib distribution layout: one package per domain, read through the
# real NcuPackageReader (member tables = the domain's unit lists).
add_executable(test_stdlib_layout
    test_vm/test_stdlib_layout.cpp
)

target_link_libraries(test_stdlib_layout
    PRIVATE
        nlang_vm
        nlang_runtime
)
nlang_stdlib_test(test_stdlib_layout)
target_compile_definitions(test_stdlib_layout
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME stdlib_layout COMMAND test_stdlib_layout)

# NativeHost ABI v7 array-access tests: real VmExecutor + bare-name
# in-process natives exercising getArrayView/newArray end to end
# (test_native_abi covers the mock-table face, this the real-VM face).
add_executable(test_native_array_abi
    test_vm/test_native_array_abi.cpp
)

target_include_directories(test_native_array_abi
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_native_array_abi
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
        nlang_langservice
)
nlang_stdlib_test(test_native_array_abi)
target_compile_definitions(test_native_array_abi
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME native_array_abi_tests COMMAND test_native_array_abi)

# 0.14.24: the pre-registered array-type row space — two-program stream
# round trips across modules (the reader declares none of the written
# shapes), the struct-row strictness face, and the exact whitelist-reject
# diagnostic.
add_executable(test_array_row_space
    test_vm/test_array_row_space.cpp
)

target_include_directories(test_array_row_space
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_array_row_space
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
        nlang_langservice
)
nlang_stdlib_test(test_array_row_space)
target_compile_definitions(test_array_row_space
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME array_row_space_tests COMMAND test_array_row_space)

# v0.12.7 Task 8: RTK_ArrayView view records — layout, creation
# validation matrix, depth-one folding, and the GC edge (direct
# AllocViewOnHeap calls against a real executor).
add_executable(test_array_view_record
    test_vm/test_array_view_record.cpp
)

# v0.13.1 Task 4: object-side instantiation descriptors (the parallel
# array + OP_New descIdx + load-time interning), compile+execute in-process.
add_executable(test_generic_runtime_info
    test_vm/test_generic_runtime_info.cpp
)

target_include_directories(test_generic_runtime_info
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_generic_runtime_info
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
        nlang_langservice
)
nlang_stdlib_test(test_generic_runtime_info)
target_compile_definitions(test_generic_runtime_info
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME generic_runtime_info_tests COMMAND test_generic_runtime_info)

# OP_CheckCast's superclass-chain walk: a subclass declared before the
# builtins lands on class row 0 and must still walk to its base — the
# row-0 sentinel pin (plain and generic bases, plus the control leg).
add_executable(test_cast_chain
    test_vm/test_cast_chain.cpp
)

target_include_directories(test_cast_chain
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_cast_chain
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
        nlang_langservice
)
nlang_stdlib_test(test_cast_chain)
target_compile_definitions(test_cast_chain
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME cast_chain_tests COMMAND test_cast_chain)

# lambda/closure plan Task 5: 4-slot function records + the MakeFunc
# descIdx pairing (NCU v2.23), compile+execute in-process; the heap
# stays inspectable so the record cells pin the ABI.
add_executable(test_func_records
    test_vm/test_func_records.cpp
)

target_include_directories(test_func_records
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_func_records
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
        nlang_langservice
)
nlang_stdlib_test(test_func_records)
target_compile_definitions(test_func_records
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME func_records_tests COMMAND test_func_records)

# v0.13.9 phase ②: the record-stabilization write primitive
# (OP_CopyStructInPlace / CopyStructInPlace), compile+execute
# in-process; allocation pins read HeapAllocCountForTests.
add_executable(test_stabilize_copy
    test_vm/test_stabilize_copy.cpp
)

target_include_directories(test_stabilize_copy
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_stabilize_copy
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
        nlang_langservice
)
nlang_stdlib_test(test_stabilize_copy)
target_compile_definitions(test_stabilize_copy
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME stabilize_copy_tests COMMAND test_stabilize_copy)

# v0.13.9 phase ③ Task 3: the byref slot representation and its opcode
# family (OP_RefOf*/OP_RefHandle/OP_LoadRef/OP_StoreRef), real-compiled
# modules + bytecode-tail surgery; the GC-survival pin exercises the
# band-mask rooting of a byref slot through allocation churn.
add_executable(test_ref_ops
    test_vm/test_ref_ops.cpp
)

target_include_directories(test_ref_ops
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        #VmBackend.h (the EvalSlotClassOfKind pin) lives in
        #src/compiler/codegen since the layering split; its private
        #builder/ includes resolve inside that tree.
        ${PROJECT_SOURCE_DIR}/src/compiler
        ${PROJECT_SOURCE_DIR}/src/compiler/codegen
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_ref_ops
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
        nlang_langservice
)
nlang_stdlib_test(test_ref_ops)
target_compile_definitions(test_ref_ops
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME ref_ops_tests COMMAND test_ref_ops)

# v0.13.9 phase 3 Task 12 (D14): interface runtime-kind classification
# pins. Two tiers: the storage tier (interface slots hold class handles —
# RTK_Class in locals/fields) and the identity tier (RTK_Interface in
# TypeDesc channels and arrayTypes rows, indexed by the interfaces table).
# Byte pins over real-compiled modules; the survival runs are the
# interface_*_gc_survives e2e family.
add_executable(test_interface_rtk_gc
    test_vm/test_interface_rtk_gc.cpp
)

target_include_directories(test_interface_rtk_gc
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        #VmBackend.h (the RuntimeTypeKind/EvalSlotClassOfKind pins) lives
        #in src/compiler/codegen since the layering split — same as
        #test_ref_ops.
        ${PROJECT_SOURCE_DIR}/src/compiler
        ${PROJECT_SOURCE_DIR}/src/compiler/codegen
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_interface_rtk_gc
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
        nlang_langservice
)
nlang_stdlib_test(test_interface_rtk_gc)
target_compile_definitions(test_interface_rtk_gc
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME interface_rtk_gc_tests COMMAND test_interface_rtk_gc)

# 0.13.10 Task 8: display capture-field kind pins — a &-capture display
# field declares RTK_ByrefBase (the class mark phase's base-handle
# label), a promoted capture keeps RTK_Promoted, a value capture keeps
# its declared kind. Byte pins over real-compiled modules; the survival
# runs are tests/e2e/lambda_capture_gc_survive.n.
add_executable(test_display_capture_kinds
    test_vm/test_display_capture_kinds.cpp
)

target_include_directories(test_display_capture_kinds
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/src/compiler
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_display_capture_kinds
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
        nlang_langservice
)
nlang_stdlib_test(test_display_capture_kinds)
target_compile_definitions(test_display_capture_kinds
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME display_capture_kinds_tests COMMAND test_display_capture_kinds)

# v0.13.9 phase ③ Task 4: scalar/string local promotion — a &-bound local
# or value formal gets its storage compiled into one stable boxed record
# (activation-lifetime GC root). Real-compiled modules, no surgery: the
# pins are source-level behavior plus heap-allocation counts.
add_executable(test_promote_local
    test_vm/test_promote_local.cpp
)

target_include_directories(test_promote_local
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        #VmExecutor's build chain pulls compiler-side headers, same as
        #test_ref_ops above.
        ${PROJECT_SOURCE_DIR}/src/compiler
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_promote_local
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
        nlang_langservice
)
nlang_stdlib_test(test_promote_local)
target_compile_definitions(test_promote_local
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME promote_local_tests COMMAND test_promote_local)

# v0.13.9 phase ③ Task 5: & parameters and reference bindings — write-
# through to the caller's local/field/element, struct & formals without
# deep copy, rvalue bindings legal with writes lost, exception partial-
# write visibility, f(x,x) aliasing, argument-side box suppression.
add_executable(test_ref_params
    test_vm/test_ref_params.cpp
)

target_include_directories(test_ref_params
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/src/compiler
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_ref_params
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
        nlang_langservice
)
nlang_stdlib_test(test_ref_params)
target_compile_definitions(test_ref_params
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME ref_params_tests COMMAND test_ref_params)

target_include_directories(test_array_view_record
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_array_view_record
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
        nlang_langservice
)
nlang_stdlib_test(test_array_view_record)
target_compile_definitions(test_array_view_record
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME array_view_record_tests COMMAND test_array_view_record)

# Stage-2 task 1: rank-carrying array type tokens (comma suffix grammar,
# jagged gate preservation, generic-argument acceptance).
add_executable(test_nd_tokens
    test_vm/test_nd_tokens.cpp
)

target_include_directories(test_nd_tokens
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_nd_tokens
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
        nlang_langservice
)
nlang_stdlib_test(test_nd_tokens)
target_compile_definitions(test_nd_tokens
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME nd_tokens_tests COMMAND test_nd_tokens)

# Stage-2 task 2: comma index lists and ND creation resolution.
add_executable(test_nd_resolve
    test_vm/test_nd_resolve.cpp
)

target_include_directories(test_nd_resolve
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_nd_resolve
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
        nlang_langservice
)
nlang_stdlib_test(test_nd_resolve)
target_compile_definitions(test_nd_resolve
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME nd_resolve_tests COMMAND test_nd_resolve)

#The decl-comma reject soak dominates this file (everything else is
#seconds), so it runs as its own ctest entry via --stress: routine
#sweeps exclude it by name (slow tests run at commit time only) and the
#full suite covers both entries. --stress selects ONLY the soak — the
#two entries are a partition, not a superset. The round count follows
#the D-8 rounds axis: the reference rows price ref_work=100 for the
#plain trees and 30 for the ASan tree, so the registration hands the
#test that count through NLANG_TEST_ROUNDS; the test self-reports
#rounds=<n> on stdout and check-budget cross-checks it against the
#row's reference work times the run's work factor, which catches a
#registration or table that stopped steering the loop. The sanitizer
#predicate spells fsanitize=address exactly as the config-key branch
#in tests/gate_time_keys.cmake does. Wall clock stays priced by the
#per-config reference columns: the watchdog cap derives from
#tests/gate_time_reference.txt like every other entry's (the derived-caps
#block at the top of this file), no hand-picked ceiling.
add_test(NAME nd_resolve_stress_tests COMMAND test_nd_resolve --stress)
if(CMAKE_CXX_FLAGS MATCHES "fsanitize=address")
    nlang_test_env(nd_resolve_stress_tests NLANG_TEST_ROUNDS=30)
else()
    nlang_test_env(nd_resolve_stress_tests NLANG_TEST_ROUNDS=100)
endif()

# Stride-table integrity: every opcode resolves to an extent in
# [1, 9] (the rewrite regression — inline-braced constexpr rows
# silently failed to match under MSVC).
add_executable(test_stride_table
    test_vm/test_stride_table.cpp
)

target_include_directories(test_stride_table
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_stride_table
    PRIVATE
        nlang_vm
        nlang_core
        nlang_runtime
)

add_test(NAME stride_table_tests COMMAND test_stride_table)

# 0.9.11 D2 struct constructor unit tests (console suite): in-process
# compile+run pinning that the ctor runs on explicit construction calls
# only, never on bare declarations (test_stdlib's runSource shape).
add_executable(test_struct_ctor
    test_vm/test_struct_ctor.cpp
)

target_include_directories(test_struct_ctor
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_struct_ctor
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
)
nlang_stdlib_test(test_struct_ctor)
target_compile_definitions(test_struct_ctor
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME struct_ctor_tests COMMAND test_struct_ctor)

# 0.9.11 D4 struct field initializer unit tests (console suite):
# in-process compile+run pinning that field defaults apply at every
# allocation (bare decl, array elements, nested fields), brace/ctor
# stores override them, deep copy never re-applies them, and created
# string defaults survive GC pressure (test_struct_ctor's runSource
# shape + test_strings' SetGcStressThresholds hook).
add_executable(test_struct_field_init
    test_vm/test_struct_field_init.cpp
)

target_include_directories(test_struct_field_init
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_struct_field_init
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
)
nlang_stdlib_test(test_struct_field_init)
target_compile_definitions(test_struct_field_init
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME struct_field_init_tests COMMAND test_struct_field_init)

# 0.9.12 T1 VmClassLayout unit tests (console suite): hand-built
# CompiledClass records (no codegen, no linking) pinning that the
# runtime instance-field layout view mirrors the records field-for-field
# while the producer still ships flattened arrays (T2 switches Build to
# the base-first chain join).
add_executable(test_class_layout
    test_vm/test_class_layout.cpp
)

target_include_directories(test_class_layout
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_class_layout
    PRIVATE
        nlang_vm
        nlang_core
        nlang_runtime
)

add_test(NAME class_layout_tests COMMAND test_class_layout)

# Generic instance array-type-arg unit tests (console suite).
# In-process ModuleBuilder compile of real .n sources, asserting the
# key split (List<int> vs List<int[]> create distinct classes) and the
# interned SnArrayTypeToken carried in the type-arg slots.
add_executable(test_array_flags
    test_compiler/test_array_flags.cpp
)

target_include_directories(test_array_flags
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/compiler
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_array_flags
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
)

add_test(NAME array_flags_tests COMMAND test_array_flags)

# v0.13.7 Task 15: per-function bytecode size limit. The executor's jump
# operands are absolute in-function uint16 pcs, so a function whose
# bytecode reaches 64 KiB silently wraps its branch targets; the backend
# must reject it with a named diagnostic.
add_executable(test_function_size
    test_compiler/test_function_size.cpp
)

target_include_directories(test_function_size
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/compiler
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_function_size
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
)

add_test(NAME function_size_tests COMMAND test_function_size)

# v0.12.6 Task 8 (D13): import-cycle detection unit tests. Pure edge-graph
# coverage — both spec §8 forms need stale images no ordinary compilation
# can produce, so the unit test feeds the graph directly (see the test
# file header).
add_executable(test_import_cycle
    test_compiler/test_import_cycle.cpp
)

target_include_directories(test_import_cycle
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/compiler
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_import_cycle
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
)

add_test(NAME import_cycle_tests COMMAND test_import_cycle)

# v2.3 ExprDesc default-expression grammar drift guards (console suite).
# Real compile -> .ncu write -> load round-trip decoded by an INDEPENDENT
# hand-rolled reader (writer/reader co-drift cannot pass), the producer
# fold/RTK_Unfoldable boundary, SynthDefaultExpr malformed-stream rejects
# and the ExprDesc.h link-time remap (NcuLinker's corrupt-image gate).
# src/compiler/builder covers CompiledModuleDefaultSupport.hpp (internal
# header chain, shallow — see the test file header).
add_executable(test_default_exprdesc
    test_compiler/test_default_exprdesc.cpp
)

target_include_directories(test_default_exprdesc
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/compiler/builder
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_default_exprdesc
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
)

add_test(NAME default_exprdesc_tests COMMAND test_default_exprdesc)

# 0.7.3 B: interned array type token unit tests (console suite). Drives
# BuildEnvironment::InternArrayTypeToken hash-consing identity and the
# GetCastInfo array matrix directly — the token has no tree writers yet.
add_executable(test_array_token
    test_compiler/test_array_token.cpp
)

target_include_directories(test_array_token
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_array_token
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
)

add_test(NAME array_token_tests COMMAND test_array_token)

# BuildEnvironment library-index unit tests: a stdlib dir loads the
# declaration index; an empty dir leaves it empty.
add_executable(test_library_index
    test_compiler/test_library_index.cpp
)
target_include_directories(test_library_index
    PRIVATE
        ${PROJECT_SOURCE_DIR}/include
        ${PROJECT_SOURCE_DIR}/tests
)
target_link_libraries(test_library_index
    PRIVATE
        nlang_compiler
        nlang_runtime
)
nlang_stdlib_test(test_library_index)
target_compile_definitions(test_library_index
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)
add_test(NAME library_index_tests COMMAND test_library_index)

# 0.7.5 basic types: scalar primitive registry unit tests (console
# suite). Pins the registry as the single source of truth — row order,
# slot widths, RTK allocation (0/1 + 10..19), kind/rtk round-trips, Rn
# singleton wiring, derived predicates and the post-expansion NK layout.
add_executable(test_primitivetypes
    test_compiler/test_primitivetypes.cpp
)

target_include_directories(test_primitivetypes
    PRIVATE
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_primitivetypes
    PRIVATE
        nlang_runtime
        nlang_compiler
        nlang_vm
        nlang_core
)

add_test(NAME primitivetypes_tests COMMAND test_primitivetypes)

# 0.7.5 kind-immediate opcode family unit tests (console suite). Three
# layers: dispatch-table drives (kAddTable etc. on byte buffers — ops x
# all 12 registry kinds), the Rn formatters OP_Prim_to_str calls, and
# real compiled .n sources for handler guards (div/mod-zero messages,
# scalar+string concat end-to-end).
add_executable(test_primops
    test_vm/test_primops.cpp
)

target_include_directories(test_primops
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_primops
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
)
nlang_stdlib_test(test_primops)
target_compile_definitions(test_primops
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME primops_tests COMMAND test_primops)

# 并发 K1 单元测试（帧栈机/调度/挂起/根集）：真实 .n 源码编译 + 真实
# 执行，harness 形态同 test_primops Layer 3，随切片增长。
add_executable(test_threads
    test_vm/test_threads.cpp
)
target_include_directories(test_threads
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_threads
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
)
nlang_stdlib_test(test_threads)
target_compile_definitions(test_threads
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME threads_tests COMMAND test_threads)

# K6 Task 1: GC stop-the-world rendezvous protocol white-box tests
# (real threads; no compiler/stdlib involvement).
add_executable(test_gcworldstop
    test_vm/test_gcworldstop.cpp
)
target_include_directories(test_gcworldstop
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_gcworldstop
    PRIVATE
        nlang_vm
        nlang_core
)

add_test(NAME gcworldstop_tests COMMAND test_gcworldstop)

# K8 Task 1: domain lock set (mutual exclusion, nesting markers, order
# tripwire, overlap, telemetry) — real threads, no executor.
add_executable(test_domainlocks
    test_vm/test_domainlocks.cpp
)
target_include_directories(test_domainlocks
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_domainlocks
    PRIVATE
        nlang_vm
        nlang_core
)

add_test(NAME domainlocks_tests COMMAND test_domainlocks)

# v0.13.0 net task 6: the net sources left nlang_vm for the nlang_net
# module; the unit tests compile them directly instead of reaching them
# through the VM link. StackDump.cpp rides along so net_slots.cpp's
# NLANG_ASSERT resolves in Debug builds (the module does the same).
set(NLANG_NET_MODULE_TEST_SOURCES
    ${PROJECT_SOURCE_DIR}/src/native/net/net_slots.cpp
    ${PROJECT_SOURCE_DIR}/src/runtime/StackDump.cpp)
if(WIN32)
    list(APPEND NLANG_NET_MODULE_TEST_SOURCES
        ${PROJECT_SOURCE_DIR}/src/native/net/net_platform_windows.cpp
        ${PROJECT_SOURCE_DIR}/src/native/net/net_platform_icmp_windows.cpp)
else()
    list(APPEND NLANG_NET_MODULE_TEST_SOURCES
        ${PROJECT_SOURCE_DIR}/src/native/net/net_platform_posix.cpp
        ${PROJECT_SOURCE_DIR}/src/native/net/net_platform_icmp_posix.cpp)
endif()

# v0.13.0 net: the OS socket abstraction contract (loopback TCP/UDP,
# numeric resolution, unprivileged ICMP echo) — no VM.
add_executable(test_net_platform
    test_vm/test_net_platform.cpp
    ${NLANG_NET_MODULE_TEST_SOURCES}
)
target_include_directories(test_net_platform
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/native
        ${PROJECT_SOURCE_DIR}/include
)
if(WIN32)
    target_link_libraries(test_net_platform PRIVATE ws2_32 iphlpapi)
endif()

add_test(NAME net_platform_tests COMMAND test_net_platform)

# v0.13.0 net: the per-executor socket slot table (generation-tagged
# handles, close-waits-for-waiters fd lifetime) — no VM.
add_executable(test_net_slots
    test_vm/test_net_slots.cpp
    ${NLANG_NET_MODULE_TEST_SOURCES}
)
target_include_directories(test_net_slots
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/native
        ${PROJECT_SOURCE_DIR}/include
)
if(WIN32)
    target_link_libraries(test_net_slots PRIVATE ws2_32 iphlpapi)
endif()

add_test(NAME net_slots_tests COMMAND test_net_slots)

# v0.13.0 net: the scheduler IO parking contract (poller wake, deadline
# wake, close-side wake) — in-process scheduler; the socket helpers it
# drives are the module's platform sources compiled in beside it.
add_executable(test_net_scheduler
    test_vm/test_net_scheduler.cpp
    ${NLANG_NET_MODULE_TEST_SOURCES}
)
target_include_directories(test_net_scheduler
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/native
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_net_scheduler
    PRIVATE
        nlang_vm
        nlang_core
)
if(WIN32)
    target_link_libraries(test_net_scheduler PRIVATE ws2_32 iphlpapi)
endif()

add_test(NAME net_scheduler_tests COMMAND test_net_scheduler)

# Final review I2: the claim-adopt critical section (a fresh call never
# adopts a foreign context's direction claim) — the net parking TUs
# compiled in beside the table, no VM process.
add_executable(test_net_adopt
    test_vm/test_net_adopt.cpp
    ${PROJECT_SOURCE_DIR}/src/native/net/net_tcp.cpp
    ${PROJECT_SOURCE_DIR}/src/native/net/net_options.cpp
    ${PROJECT_SOURCE_DIR}/src/native/net/net_state.cpp
    ${PROJECT_SOURCE_DIR}/src/native/net/net_jobs.cpp
    ${NLANG_NET_MODULE_TEST_SOURCES}
)
target_include_directories(test_net_adopt
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/native
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_net_adopt
    PRIVATE
        nlang_vm
        nlang_core
)
if(WIN32)
    target_link_libraries(test_net_adopt PRIVATE ws2_32 iphlpapi)
endif()

add_test(NAME net_adopt_tests COMMAND test_net_adopt)

# Final review I4: the job table's adoption rule (a released record is
# never re-adopted by FindOwn) — the table with its completion paths,
# no VM.
add_executable(test_net_jobs
    test_vm/test_net_jobs.cpp
    ${PROJECT_SOURCE_DIR}/src/native/net/net_jobs.cpp
    ${PROJECT_SOURCE_DIR}/src/native/net/net_state.cpp
    ${NLANG_NET_MODULE_TEST_SOURCES}
)
target_include_directories(test_net_jobs
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/native
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_net_jobs
    PRIVATE
        nlang_vm
        nlang_core
)
if(WIN32)
    target_link_libraries(test_net_jobs PRIVATE ws2_32 iphlpapi)
endif()

add_test(NAME net_jobs_tests COMMAND test_net_jobs)

# External review I3: the ping helper's bounded echo slice (a pool
# worker is never held by one job; a slice timeout re-arms while the
# script deadline allows) — the pure verdicts, no VM.
add_executable(test_net_icmp
    test_vm/test_net_icmp.cpp
    ${PROJECT_SOURCE_DIR}/src/native/net/net_icmp.cpp
    ${PROJECT_SOURCE_DIR}/src/native/net/net_tcp.cpp
    ${PROJECT_SOURCE_DIR}/src/native/net/net_options.cpp
    ${PROJECT_SOURCE_DIR}/src/native/net/net_state.cpp
    ${PROJECT_SOURCE_DIR}/src/native/net/net_jobs.cpp
    ${NLANG_NET_MODULE_TEST_SOURCES}
)
target_include_directories(test_net_icmp
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/native
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_net_icmp
    PRIVATE
        nlang_vm
        nlang_core
)
if(WIN32)
    target_link_libraries(test_net_icmp PRIVATE ws2_32 iphlpapi)
endif()

add_test(NAME net_icmp_tests COMMAND test_net_icmp)

# v0.13.0 net task 6: per-executor module state — two executors in one
# process run net bytecode through the nlang_net module and create
# independent handles; teardown closes the fds they left open.
add_executable(test_module_state
    test_vm/test_module_state.cpp
)
target_include_directories(test_module_state
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_module_state
    PRIVATE
        nlang_vm nlang_core nlang_compiler nlang_runtime nlang_langservice
)
nlang_stdlib_test(test_module_state)
add_dependencies(test_module_state nlang_net)
target_compile_definitions(test_module_state
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME module_state_tests COMMAND test_module_state)

# v0.13.0 net task 5: the generic native worker pool (ABI v11 submitWork
# engine) — runs/joins, two-level priority, lazy start.
add_executable(test_work_pool
    test_vm/test_work_pool.cpp
)
target_include_directories(test_work_pool
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_work_pool
    PRIVATE
        nlang_vm
        nlang_core
)

add_test(NAME work_pool_tests COMMAND test_work_pool)

# K8 Task 2: chunked block storage (stable element addresses, atomic size
# publication) — real threads for the read/growth overlap contract.
add_executable(test_chunkedarray
    test_vm/test_chunkedarray.cpp
)
target_include_directories(test_chunkedarray
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_chunkedarray
    PRIVATE
        nlang_vm
        nlang_core
)

add_test(NAME chunkedarray_tests COMMAND test_chunkedarray)

# K8 Task 3: sharded free lists (own-shard lock-free pop, Growth-locked
# block refill, sweep redistribution) — real threads for uniqueness.
add_executable(test_shardalloc
    test_vm/test_shardalloc.cpp
)
target_include_directories(test_shardalloc
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_shardalloc
    PRIVATE
        nlang_vm
        nlang_core
)

add_test(NAME shardalloc_tests COMMAND test_shardalloc)

# K3 task 5: stdlib concurrent package (pure-NLang WaitGroup/Semaphore)
# behavior tests — same harness shape as test_threads.
add_executable(test_stdlib_concurrency
    test_vm/test_stdlib_concurrency.cpp
)
target_include_directories(test_stdlib_concurrency
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_stdlib_concurrency
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
)
nlang_stdlib_test(test_stdlib_concurrency)
target_compile_definitions(test_stdlib_concurrency
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME stdlib_concurrency_tests COMMAND test_stdlib_concurrency)

# builtin-decls phase 2: binding-table consistency guard for the declared
# generic prelude classes (List/Dict/Channel/Future) — stamped intrinsic
# records, the two-ctor Channel surface, the ctor-less Future, and the
# unbounded channel ctor contract.
add_executable(test_builtin_binding
    test_vm/test_builtin_binding.cpp
)
target_include_directories(test_builtin_binding
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/src/compiler
        #VmBackend.h moved to src/compiler/codegen with the layering split.
        ${PROJECT_SOURCE_DIR}/src/compiler/codegen
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_builtin_binding
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
)
nlang_stdlib_test(test_builtin_binding)
target_compile_definitions(test_builtin_binding
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME builtin_binding_tests COMMAND test_builtin_binding)

# ndb debugger unit tests: .ncu v1.9 sourceFile, B.1 imported locals,
# debug hooks, read-only view, DebugSessionController session semantics,
# ndb CLI adapter formats, machine-mode line protocol. DebugSession.cpp,
# DebugSessionInspect.cpp, MachineFrontEnd.cpp and SourceCache.cpp are
# compiled into the test
# (the tool's main.cpp is not) so the sessions can be driven with string
# streams.
add_executable(test_debugger
    test_vm/test_debugger.cpp
    test_vm/test_debugger_common.cpp
    test_vm/test_debugger_format.cpp
    test_vm/test_ncu_ref_sig.cpp
    test_vm/test_debugger_gc.cpp
    test_vm/test_debugger_hooks.cpp
    test_vm/test_debugger_linepc.cpp
    test_vm/test_debugger_session.cpp
    test_vm/test_debugger_controller.cpp
    test_vm/test_debugger_machine.cpp
    test_vm/test_debugger_refs.cpp
    test_vm/test_debugger_multicontext.cpp
    test_vm/test_debugger_k7.cpp
    test_vm/test_backtrace.cpp
    test_vm/test_debug_position_probes.cpp
    test_vm/test_disassembler_table.cpp
    test_vm/test_debugger_linetable.cpp
    test_vm/test_debugger_positions.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/ndb/DebugSession.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/ndb/DebugSessionInspect.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/ndb/MachineFrontEnd.cpp
    ${PROJECT_SOURCE_DIR}/src/tools/ndb/SourceCache.cpp
)

target_include_directories(test_debugger
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/src/tools/ndb
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_debugger
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
)
nlang_stdlib_test(test_debugger)
target_compile_definitions(test_debugger
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME debugger_tests COMMAND test_debugger)

# String object store + GC unit tests: in-process ModuleBuilder compile
# of real .n sources + VmExecutor runs with white-box GC observers
# (SetGcStressThresholds / LiveStringObjectCount).
add_executable(test_strings
    test_vm/test_strings.cpp
)
target_include_directories(test_strings
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_strings
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
)
add_test(NAME string_gc_tests COMMAND test_strings)

# ScriptScanner location tests (compiler-mode column tracking).
add_executable(test_scanner
    test_compiler/test_scanner.cpp
)

target_link_libraries(test_scanner
    PRIVATE
        nlang_compiler
        nlang_runtime
)

add_test(NAME scanner_tests COMMAND test_scanner)

# AST container model tests (Phase 13 Step 0.5): dual-storage invariant
# for the former out-of-list slots + DetachChild semantics.
add_executable(test_ast_containment
    test_compiler/test_ast_containment.cpp
)

target_link_libraries(test_ast_containment
    PRIVATE
        nlang_compiler
        nlang_runtime
)

add_test(NAME ast_containment_tests COMMAND test_ast_containment)

# Lambda cover-grammar parse tests (lambda/closure plan Task 2): the
# unified-prefix split, SnLambdaExpr node shapes, and the ParenPrefix
# post-check rejections.
add_executable(test_lambda_parse
    test_compiler/test_lambda_parse.cpp
)

target_link_libraries(test_lambda_parse
    PRIVATE
        nlang_compiler
        nlang_runtime
)

add_test(NAME lambda_parse_tests COMMAND test_lambda_parse)

add_executable(test_parser_corpus test_compiler/test_parser_corpus.cpp)
target_link_libraries(test_parser_corpus PRIVATE nlang_compiler nlang_runtime)
# Keep generated scratch trees (tests/temp) out of the source corpus.
add_test(NAME parser_corpus_tests COMMAND test_parser_corpus
    examples stdlib tests/e2e tests/fixtures tests/verification)
set_tests_properties(parser_corpus_tests PROPERTIES
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" TIMEOUT 180)

# v0.16.29 de-singleton: the current-tree slot and guard mechanics in
# isolation (design docs/dev/ast_desingleton_v01629_design.md §1.3) —
# nesting/save-restore on both faces, the Release empty-slot fallback,
# and the Release out-of-order restoration shape (the Debug face of
# the detector is the guard destructor's assert; the Debug cases here
# stay on legal orders so the assert stays silent).
add_executable(test_current_tree
    test_compiler/test_current_tree.cpp
)
target_link_libraries(test_current_tree
    PRIVATE
        nlang_compiler
        nlang_runtime
)
add_test(NAME current_tree_tests COMMAND test_current_tree)

if(PYTHON3_EXECUTABLE)
    add_test(NAME glr_matrix_tests COMMAND ${PYTHON3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/test_compiler/check_glr_matrix.py
        $<TARGET_FILE:test_parser_corpus>)
endif()

# v0.13.23 exception-surface grammar tests: defer statement shapes and
# rejections, catch alternative type lists with when-filters, and the
# reserved-word occupancy diagnostics (parse only — Tasks 3-4 own the
# resolver and codegen legs).
add_executable(test_exception_grammar
    test_compiler/test_exception_grammar.cpp
)

target_link_libraries(test_exception_grammar
    PRIVATE
        nlang_compiler
        nlang_runtime
)

add_test(NAME exception_grammar_tests COMMAND test_exception_grammar)

# Script-mode wrap unit tests (v0.9.1): entry synthesis driven in
# process through the real build -> load -> link pipeline; entry
# selection/signature asserted on the linked function table, the two
# rejection paths on their diagnostic text.
add_executable(test_script_wrap
    test_compiler/test_script_wrap.cpp
)

target_include_directories(test_script_wrap
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_script_wrap
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
)

target_compile_definitions(test_script_wrap
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME script_wrap_tests COMMAND test_script_wrap)

# Null-literal actual binding unit tests (v0.13.13b D-2): accept arms
# for class/interface/function-typed formals, the distance ladder
# (int and array overloads keep winning, same-kind reference overloads
# tie), and the diagnostic guards around the null bypass.
add_executable(test_null_actual
    test_compiler/test_null_actual.cpp
)

target_include_directories(test_null_actual
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_null_actual
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
)

target_compile_definitions(test_null_actual
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

add_test(NAME null_actual_tests COMMAND test_null_actual)

# Foldable-member-ref field-initializer unit tests (v0.13.13b D-3):
# accept arms rewrite the ref to the target constant's literal on the
# merged tree, reject arms keep the constant-expression diagnostic, the
# cross-class private arm reports the access-family line, and the
# interface guard arm stays on the runtime channel.
add_executable(test_field_init_fold
    test_compiler/test_field_init_fold.cpp
)

target_include_directories(test_field_init_fold
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_field_init_fold
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
)

target_compile_definitions(test_field_init_fold
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

nlang_stdlib_test(test_field_init_fold)

add_test(NAME field_init_fold_tests COMMAND test_field_init_fold)

# Module-variable unit tests (v0.13.13b D-1): the holder-class tree
# shape ($mod_ prefix, NF_Static|NF_ModuleVar fields), the no-entry
# promotion, the redundant static / effective const spellings, the
# variable x function and variable x variable conflict diagnostics, and
# the legal variable x type-name coexistence.
add_executable(test_module_var
    test_compiler/test_module_var.cpp
)

target_include_directories(test_module_var
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(test_module_var
    PRIVATE
        nlang_vm
        nlang_core
        nlang_compiler
        nlang_runtime
)

target_compile_definitions(test_module_var
    PRIVATE
        STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
)

nlang_stdlib_test(test_module_var)

add_test(NAME module_var_tests COMMAND test_module_var)

# Package-manager unit tests (v0.16.25): one small executable per pkg
# unit file, each linking the library under test (nlang_pkg itself
# carries core via its PUBLIC link face and tinyxml2 PRIVATE). The
# scratch helper (test_support/test_scratch.h) is header-only inline.
foreach(pkg_test test_version_range test_manifest test_projectfile
                test_lockfile test_registry test_resolver)
    add_executable(test_pkg_${pkg_test} test_npkg/${pkg_test}.cpp)
    target_link_libraries(test_pkg_${pkg_test}
        PRIVATE nlang_pkg nlang_core tinyxml2)
    add_test(NAME pkg_${pkg_test}_tests COMMAND test_pkg_${pkg_test})
endforeach()

# IDE ProjectModel unit tests (Phase 10 Step 1).
# Requires Qt5 (Core + Test) — only built when IDE is enabled.
if(NLANG_BUILD_IDE)
    find_package(Qt5Test REQUIRED)
    set(CMAKE_AUTOMOC ON)

    # Qt Test's plain-text output never reaches stdout on this machine
    # (verified with a minimal official-Qt test app: zero bytes even on
    # a deliberate FAIL), so a failing test gives ctest nothing to show.
    # Every Qt test also writes its full log to qtest_logs/<name>.txt;
    # read that file after any failure.
    file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/qtest_logs)
    #The qtest_progress wrapper kills its child tree this many seconds
    #before the entry's ctest TIMEOUT fires, so ctest still records the
    #kill as a clean timeout of the wrapper (exit 124).
    set(QTEST_WRAPPER_HEADROOM_S 10)
    function(nlang_add_qtest name target)
        #Cap ownership (gate timing design D-2): an entry with a
        #reference row inherits its derived TIMEOUT from the add_test
        #wrapper, and this helper only keeps its own --timeout under
        #that cap. The hand-computed ceiling (explicit third argument,
        #else the house 3-minute rule, else 600 s in an instrumented
        #tree) is the fallback for a row-less entry, where the wrapper
        #attaches no TIMEOUT and this function sets the ceiling itself.
        string(REGEX REPLACE "[^A-Za-z0-9_]" "_" nlang_qtest_cap_key
            "${name}")
        if(DEFINED GATE_TIMEOUT_${nlang_qtest_cap_key})
            set(nlang_qtest_derived TRUE)
            set(ceiling "${GATE_TIMEOUT_${nlang_qtest_cap_key}}")
        else()
            set(nlang_qtest_derived FALSE)
            #Optional third argument: the per-entry ceiling in seconds
            #(default is the house 3-minute rule).
            set(default_ceiling 180)
            set(ceiling ${default_ceiling})
            set(ceiling_given FALSE)
            if(ARGC GREATER 2)
                set(ceiling ${ARGV2})
                set(ceiling_given TRUE)
            endif()
            #The house rule is a Debug-tree measurement. The address
            #sanitizer multiplies these families' wall time by 2.7x-8.7x
            #(measured on the 2026-11-20 merge batch:
            #module_import_tests 25.6 s Debug against 183.3 s
            #instrumented, generic_decl_tests 10.8 s against 94.5 s), so
            #a Debug-sized fallback ceiling leaves an instrumented tree
            #no headroom and flakes without pointing at a regression.
            #That leg judges memory errors and timing regressions are
            #judged in the Debug tree, so its ceiling only has to bound
            #a hung child; 600 s is 3.3x the heaviest instrumented
            #family measured today. A ceiling written out per family is
            #a measurement of that family, so it stands as given. (The
            #sanitizer test is the same predicate
            #_nlang_sweep_asan_runtime uses to recognise an instrumented
            #tree.)
            if(NOT ceiling_given AND
                    CMAKE_CXX_FLAGS MATCHES "fsanitize=address")
                set(ceiling 600)
            endif()
        endif()
        # ctest honors a fractional TIMEOUT (the derived caps carry
        # fractional seconds) but math() parses integers only, so the
        # wrapper headroom comes off the floor of the cap: the wrapper
        # then leads ctest's kill by headroom..headroom+1 s, never by
        # less. Integer fallback ceilings are unaffected.
        string(REGEX REPLACE "\\.[0-9]*$" "" nlang_qtest_wrapper_base
            "${ceiling}")
        math(EXPR wrapper_ceiling
            "${nlang_qtest_wrapper_base} - ${QTEST_WRAPPER_HEADROOM_S}")
        #Run through tools/qtest_progress.py: it mirrors the -o result
        #log with a timestamp per completed test function, so a hung
        #run shows exactly which function was in flight. The wrapper
        #kills the child tree just under the ctest ceiling (a stuck
        #nvm/ndb debug child cannot outlive the suite) and exits 124.
        #The inline budget judgment (D-5) prices this entry from the
        #table at run time under the tree's enumeration key (the first
        #of the config-key set minus its ctest- prefix): the timed
        #sweep's own reference column, matching the seconds the leg's
        #post-hoc checker compares against. A row-less entry keeps a
        #visible "no reference row" note from the wrapper and stays
        #under the --timeout watchdog alone.
        set(nlang_qtest_gate_args "")
        if(NLANG_GATE_TIMEOUT_KEYS)
            list(GET NLANG_GATE_TIMEOUT_KEYS 0 nlang_qtest_config_key)
            string(REGEX REPLACE "^ctest-" "" nlang_qtest_config
                "${nlang_qtest_config_key}")
            set(nlang_qtest_gate_args
                --table "${PROJECT_SOURCE_DIR}/tests/gate_time_reference.txt"
                --config ${nlang_qtest_config} --entry ${name})
        endif()
        add_test(NAME ${name}
            COMMAND ${Python3_EXECUTABLE}
                ${PROJECT_SOURCE_DIR}/tools/qtest_progress.py
                --qtest-log ${CMAKE_CURRENT_BINARY_DIR}/qtest_logs/${name}.txt
                --progress-log
                    ${CMAKE_CURRENT_BINARY_DIR}/qtest_logs/${name}.progress.log
                --timeout ${wrapper_ceiling}
                ${nlang_qtest_gate_args}
                -- $<TARGET_FILE:${target}>)
        if(NOT nlang_qtest_derived)
            set_tests_properties(${name} PROPERTIES TIMEOUT ${ceiling})
        endif()
        if(UNIX)
            #Headless hosts have no display server: the offscreen QPA
            #renders widgets into an off-screen buffer and finds its
            #plugin inside the Qt install prefix. Windows keeps the
            #real windows platform -- the offscreen platform has no
            #deployed fonts there and crashes QMessageBox layout.
            #set_tests_properties REPLACES the ENVIRONMENT property, so
            #this must go through the merge helper: a raw set here would
            #evict the scratch pairs (TMP/TEMP/TMPDIR/tree token/pkg
            #cache) the add_test wrapper merged in a step earlier --
            #which on the Linux box silently stripped 33 qtest entries
            #of their per-tree scratch and failed mainwindow_tests'
            #tree-token assertion.
            nlang_test_env(${name} QT_QPA_PLATFORM=offscreen)
        endif()
    endfunction()

    # Import syntax unit tests (module import visibility): grammar-level
    # acceptance of the identifier-path / wildcard import forms, driven
    # in-process through ModuleBuilder. Public headers only, so the
    # nlang_compiler PUBLIC include dirs cover the includes.
    add_executable(test_import_parse
        test_compiler/test_import_parse.cpp
    )
    target_link_libraries(test_import_parse
        PRIVATE
            nlang_compiler
            nlang_runtime
            nlang_vm
            nlang_core
            Qt5::Test
    )
    nlang_stdlib_test(test_import_parse)
    target_compile_definitions(test_import_parse
        PRIVATE
            STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
    )
    if(WIN32)
        add_custom_command(TARGET test_import_parse POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_import_parse>)
    endif()
    nlang_add_qtest(import_parse_tests test_import_parse)

    # Generic class declaration grammar tests (promise-select Task 1):
    # in-process through ModuleBuilder, same shape as test_import_parse.
    add_executable(test_generic_decl
        test_compiler/test_generic_decl.cpp
    )
    #src/compiler: builder/ModuleRegistry.h (the second-build-seam test
    #reads Registry().SyntheticBuiltins(); same internal-header reach as
    #test_array_flags).
    target_include_directories(test_generic_decl
        PRIVATE
            ${PROJECT_SOURCE_DIR}/src/compiler
    )
    target_link_libraries(test_generic_decl
        PRIVATE
            nlang_compiler
            nlang_runtime
            nlang_vm
            nlang_core
            Qt5::Test
    )
    nlang_stdlib_test(test_generic_decl)
    target_compile_definitions(test_generic_decl
        PRIVATE
            STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
    )
    if(WIN32)
        add_custom_command(TARGET test_generic_decl POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_generic_decl>)
    endif()
    nlang_add_qtest(generic_decl_tests test_generic_decl)

    # Access prefixes on top-level type declarations (0.13.8 item 5
    # Task 2): in-process through ModuleBuilder, same shape as
    # test_generic_decl.
    add_executable(test_type_access_prefix
        test_compiler/test_type_access_prefix.cpp
    )
    #src/compiler: builder/ModuleRegistry.h reach (same internal-header
    #shape as test_generic_decl).
    target_include_directories(test_type_access_prefix
        PRIVATE
            ${PROJECT_SOURCE_DIR}/src/compiler
    )
    target_link_libraries(test_type_access_prefix
        PRIVATE
            nlang_compiler
            nlang_runtime
            nlang_vm
            nlang_core
            Qt5::Test
    )
    nlang_stdlib_test(test_type_access_prefix)
    target_compile_definitions(test_type_access_prefix
        PRIVATE
            STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
    )
    if(WIN32)
        add_custom_command(TARGET test_type_access_prefix POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_type_access_prefix>)
    endif()
    nlang_add_qtest(type_access_prefix_tests test_type_access_prefix)

    # The & declarator mark on declarations (v0.13.9 phase 3 Task 1):
    # local/formal/return/foreach & positions and the func-type & arg at
    # the parse layer. Same in-process shape as test_type_access_prefix.
    add_executable(test_ref_declarator
        test_compiler/test_ref_declarator.cpp
    )
    #src/compiler: builder/ModuleRegistry.h reach (same internal-header
    #shape as test_type_access_prefix).
    target_include_directories(test_ref_declarator
        PRIVATE
            ${PROJECT_SOURCE_DIR}/src/compiler
    )
    target_link_libraries(test_ref_declarator
        PRIVATE
            nlang_compiler
            nlang_runtime
            nlang_vm
            nlang_core
            Qt5::Test
    )
    nlang_stdlib_test(test_ref_declarator)
    target_compile_definitions(test_ref_declarator
        PRIVATE
            STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
    )
    if(WIN32)
        add_custom_command(TARGET test_ref_declarator POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_ref_declarator>)
    endif()
    nlang_add_qtest(ref_declarator_tests test_ref_declarator)

    # The reference-binding contract (v0.13.9 phase 3 Task 2): named
    # diagnostics, bindable positions, identity no-op downgrades and the
    # IsRefNoOpType hook. Same in-process shape as test_ref_declarator.
    add_executable(test_ref_binding
        test_compiler/test_ref_binding.cpp
    )
    target_include_directories(test_ref_binding
        PRIVATE
            ${PROJECT_SOURCE_DIR}/src/compiler
    )
    target_link_libraries(test_ref_binding
        PRIVATE
            nlang_compiler
            nlang_runtime
            nlang_vm
            nlang_core
            Qt5::Test
    )
    nlang_stdlib_test(test_ref_binding)
    target_compile_definitions(test_ref_binding
        PRIVATE
            STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
    )
    if(WIN32)
        add_custom_command(TARGET test_ref_binding POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_ref_binding>)
    endif()
    nlang_add_qtest(ref_binding_tests test_ref_binding)

    # Const-aggregate declaration marker tests (v0.12.4 Task 1): the
    # `const class` / `const struct` prefix, marker propagation through
    # inheritance. Same in-process shape as test_generic_decl.
    add_executable(test_const_decl
        test_compiler/test_const_decl.cpp
    )
    target_link_libraries(test_const_decl
        PRIVATE
            nlang_compiler
            nlang_runtime
            nlang_vm
            nlang_core
            Qt5::Test
    )
    nlang_stdlib_test(test_const_decl)
    target_compile_definitions(test_const_decl
        PRIVATE
            STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
    )
    if(WIN32)
        add_custom_command(TARGET test_const_decl POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_const_decl>)
    endif()
    nlang_add_qtest(const_decl_tests test_const_decl)

    # Generic instantiation descriptor unit tests (v0.12.3 Task 3): pure
    # C++ coverage of GenericInstDescriptor — canonical name, intern
    # identity, nested/array arguments. No compilation, so no stdlib
    # deployment needed.
    add_executable(test_generic_descriptor
        test_vm/test_generic_descriptor.cpp
    )
    target_include_directories(test_generic_descriptor
        PRIVATE
            ${PROJECT_SOURCE_DIR}/src/vm
            ${PROJECT_SOURCE_DIR}/src/compiler
    )
    target_link_libraries(test_generic_descriptor
        PRIVATE
            nlang_vm
            nlang_core
            nlang_compiler
            nlang_runtime
            Qt5::Test
    )
    nlang_add_qtest(generic_descriptor_tests test_generic_descriptor)

    # Descriptor two-key contract (0.13.8 Task 7): row keys stay bare
    # under erasure while descriptor spellings carry the producing
    # package. Builds two same-named packages in-process and walks the
    # main unit's emitted descriptor rows (needs stdlib for List<int>).
    add_executable(test_descriptor_spelling
        test_vm/test_descriptor_spelling.cpp
    )
    target_include_directories(test_descriptor_spelling
        PRIVATE
            ${PROJECT_SOURCE_DIR}/src/vm
            ${PROJECT_SOURCE_DIR}/src/core
            ${PROJECT_SOURCE_DIR}/src/compiler
    )
    target_link_libraries(test_descriptor_spelling
        PRIVATE
            nlang_compiler
            nlang_runtime
            nlang_vm
            nlang_core
            Qt5::Test
    )
    nlang_stdlib_test(test_descriptor_spelling)
    target_compile_definitions(test_descriptor_spelling
        PRIVATE
            STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
    )
    if(WIN32)
        add_custom_command(TARGET test_descriptor_spelling POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_descriptor_spelling>)
    endif()
    nlang_add_qtest(descriptor_spelling_tests test_descriptor_spelling)

    # Type-parameter slot-kind unit tests (v0.12.3 Task 4): the RTK_TypeParam
    # label, the placeholder node predicate and the compile-time kind
    # emission + the .ncu byte round-trip. Links the compiler for the
    # registry/AST create and the vm for VmBackend::RuntimeTypeKind (same
    # three-lib shape as test_generic_decl).
    add_executable(test_generic_typeparam_gc
        test_vm/test_generic_typeparam_gc.cpp
    )
    target_include_directories(test_generic_typeparam_gc
        PRIVATE
            ${PROJECT_SOURCE_DIR}/src/vm
            #VmBackend.h (incl. its builder/BindingTable.h reach) lives
            #in src/compiler/codegen since the layering split — same
            #internal-header reach as test_builtin_binding.
            ${PROJECT_SOURCE_DIR}/src/compiler
            ${PROJECT_SOURCE_DIR}/src/compiler/codegen
    )
    target_link_libraries(test_generic_typeparam_gc
        PRIVATE
            nlang_compiler
            nlang_runtime
            nlang_vm
            nlang_core
            Qt5::Test
    )
    nlang_add_qtest(generic_typeparam_gc_tests test_generic_typeparam_gc)

    # Prelude String/Array face declarations (v0.12.2 Task 1): in-process
    # ModuleBuilder coverage of the two declaration classes — member
    # counts, Object-chain exclusion (spec D10), and intrinsic-channel
    # stamping of the declared records (same internal-header reach as
    # test_generic_decl, plus builder/ExprResolver.h for
    # FindPreludeClassDecl).
    add_executable(test_prelude_faces
        test_compiler/test_prelude_faces.cpp
    )
    target_include_directories(test_prelude_faces
        PRIVATE
            ${PROJECT_SOURCE_DIR}/src/compiler
    )
    target_link_libraries(test_prelude_faces
        PRIVATE
            nlang_compiler
            nlang_runtime
            nlang_vm
            nlang_core
            Qt5::Test
    )
    nlang_stdlib_test(test_prelude_faces)
    target_compile_definitions(test_prelude_faces
        PRIVATE
            STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
    )
    if(WIN32)
        add_custom_command(TARGET test_prelude_faces POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_prelude_faces>)
    endif()
    nlang_add_qtest(prelude_faces_tests test_prelude_faces)

    # Builtin-surface coverage gate (v0.12.7 Task 8.5): every class
    # the C++ side certifies as a builtin must carry a real .n
    # declaration in the standard library — the stream classes in io
    # with the full 18-method family, and every handle/face name
    # somewhere in the imported packages. A new builtin row without a
    # declaration face fails here by name.
    add_executable(test_builtin_surface_coverage
        test_compiler/test_builtin_surface_coverage.cpp
    )
    target_include_directories(test_builtin_surface_coverage
        PRIVATE
            ${PROJECT_SOURCE_DIR}/src/compiler
    )
    target_link_libraries(test_builtin_surface_coverage
        PRIVATE
            nlang_compiler
            nlang_runtime
            nlang_vm
            nlang_core
            Qt5::Test
    )
    nlang_stdlib_test(test_builtin_surface_coverage)
    target_compile_definitions(test_builtin_surface_coverage
        PRIVATE
            STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
    )
    if(WIN32)
        add_custom_command(TARGET test_builtin_surface_coverage POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_builtin_surface_coverage>)
    endif()
    nlang_add_qtest(builtin_surface_coverage_tests
        test_builtin_surface_coverage)

    # Module registry unit tests (module import visibility Task 2):
    # per-TU module path computation relative to the project root, the
    # single-file stem fallback and the reserved segment gate, driven
    # in-process through ModuleBuilder (plus one internal header, see
    # the include dir below).
    add_executable(test_module_import
        test_compiler/test_module_import.cpp
    )
    #ModuleRegistry.h lives in the compiler's internal builder dir and
    #VmExecutor.h in the vm's src dir (opaque in the public headers);
    #ModuleLoader.h is a public core header.
    target_include_directories(test_module_import
        PRIVATE
            ${PROJECT_SOURCE_DIR}/src/compiler
            ${PROJECT_SOURCE_DIR}/src/vm
            ${PROJECT_SOURCE_DIR}/src/core
    )
    target_link_libraries(test_module_import
        PRIVATE
            nlang_compiler
            nlang_runtime
            nlang_vm
            nlang_core
            Qt5::Test
    )
    nlang_stdlib_test(test_module_import)
    target_compile_definitions(test_module_import
        PRIVATE
            STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
    )
    if(WIN32)
        add_custom_command(TARGET test_module_import POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_module_import>)
    endif()
    nlang_add_qtest(module_import_tests test_module_import)

    # Array-valued type property unit tests (array redesign B Task 1):
    # IsArrayValued() is stamped at resolver binding tails from the
    # declared/bound type, so each expression shape (identifier, member
    # field, new-array, array-returning call, container element read,
    # container subscript) carries the property the old shape-inference
    # predicate computed post hoc. Driven in-process through
    # ModuleBuilder; the src include dirs cover later tasks reading the
    # built .ncu back through ModuleLoader.
    add_executable(test_array_property
        test_compiler/test_array_property.cpp
    )
    target_include_directories(test_array_property
        PRIVATE
            ${PROJECT_SOURCE_DIR}/src/compiler
            ${PROJECT_SOURCE_DIR}/src/vm
            ${PROJECT_SOURCE_DIR}/src/core
    )
    target_link_libraries(test_array_property
        PRIVATE
            nlang_compiler
            nlang_runtime
            nlang_vm
            nlang_core
            Qt5::Test
    )
    nlang_stdlib_test(test_array_property)
    target_compile_definitions(test_array_property
        PRIVATE
            STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
    )
    if(WIN32)
        add_custom_command(TARGET test_array_property POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_array_property>)
    endif()
    nlang_add_qtest(array_property_tests test_array_property)

    # v0.13.21 Task 1: struct row layout table — the CompiledStruct row
    # carries per-field cell offsets/widths and the record's total cell
    # count; the uniform phase pins today's byte-for-byte layout and the
    # compaction task pins the quota engine here. Driven in-process
    # through ModuleBuilder; the built .ncu is re-read via ModuleLoader
    # so the assertions describe the loaded module.
    add_executable(test_struct_row_layout
        test_compiler/test_struct_row_layout.cpp
    )
    target_include_directories(test_struct_row_layout
        PRIVATE
            ${PROJECT_SOURCE_DIR}/src/compiler
            ${PROJECT_SOURCE_DIR}/src/vm
            ${PROJECT_SOURCE_DIR}/src/core
    )
    target_link_libraries(test_struct_row_layout
        PRIVATE
            nlang_compiler
            nlang_runtime
            nlang_vm
            nlang_core
            Qt5::Test
    )
    nlang_stdlib_test(test_struct_row_layout)
    target_compile_definitions(test_struct_row_layout
        PRIVATE
            STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
    )
    if(WIN32)
        add_custom_command(TARGET test_struct_row_layout POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_struct_row_layout>)
    endif()
    nlang_add_qtest(struct_row_layout_tests test_struct_row_layout)

    # Statement-level diagnostic behavior unit tests (0.8.3 func batch):
    # pin that local-decl initializer errors are reported ONCE — the
    # decomposition inserts an AssignStmt mid-walk and the paragraph
    # walk revisits it, so every error exit of Access(SnAssignStmt) must
    # flag NF_Resolved. Each case asserts the diagnostic COUNT (the e2e
    # manifest only does substring-existence, which cannot catch a
    # double-report regression).
    add_executable(test_statement_diag
        test_compiler/test_statement_diag.cpp
    )
    #nlang_core is required at link time (nlang_compiler references the
    #core module-loader / bytecode-spelling symbols in the build path) —
    #same shape as test_array_property.
    target_link_libraries(test_statement_diag
        PRIVATE
            nlang_compiler
            nlang_runtime
            nlang_vm
            nlang_core
            Qt5::Test
    )
    if(WIN32)
        add_custom_command(TARGET test_statement_diag POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_statement_diag>)
    endif()
    nlang_add_qtest(statement_diag_tests test_statement_diag)

    #Lambda parameter-shape gate (lambda/closure plan Task 3): asserts
    #the raw-expression rejection diagnostic COUNT through the real
    #ModuleBuilder pipeline (the decomposed local-decl revisit is the
    #double-report trap), and the parse-layer rejections of the
    #default-value / '<'-led spellings.
    add_executable(test_lambda_params
        test_compiler/test_lambda_params.cpp
    )
    target_link_libraries(test_lambda_params
        PRIVATE
            nlang_compiler
            nlang_runtime
            nlang_vm
            nlang_core
            Qt5::Test
    )
    if(WIN32)
        add_custom_command(TARGET test_lambda_params POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_lambda_params>)
    endif()
    nlang_add_qtest(lambda_param_tests test_lambda_params)

    #Lambda typing through the expected-type channel (lambda/closure
    #plan Task 4): asserts the resolution artifacts on the tree (NF_Resolved,
    #the stamped func<...> instantiation, one param descriptor per
    #parameter) and the typing diagnostic COUNTS through the real
    #ModuleBuilder pipeline. The emission seam ("NLang backend") stays
    #filtered until Tasks 5-7 light the lowering up.
    add_executable(test_lambda_typing
        test_compiler/test_lambda_typing.cpp
    )
    target_link_libraries(test_lambda_typing
        PRIVATE
            nlang_compiler
            nlang_runtime
            nlang_vm
            nlang_core
            Qt5::Test
    )
    if(WIN32)
        add_custom_command(TARGET test_lambda_typing POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_lambda_typing>)
    endif()
    nlang_add_qtest(lambda_typing_tests test_lambda_typing)

    #Display synthesis and capture promotion (lambda/closure plan
    #Task 6): asserts the synthesis artifacts on the tree — the display
    #class field sets (captured name, & base+offset pair, $this, $outer
    #chase), the shared-display identity across sibling lambdas, the
    #recursive self-capture, and the static-context this reject that the
    #redirect must not swallow.
    add_executable(test_lambda_capture
        test_compiler/test_lambda_capture.cpp
    )
    target_link_libraries(test_lambda_capture
        PRIVATE
            nlang_compiler
            nlang_runtime
            nlang_vm
            nlang_core
            Qt5::Test
    )
    if(WIN32)
        add_custom_command(TARGET test_lambda_capture POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_lambda_capture>)
    endif()
    nlang_add_qtest(lambda_capture_tests test_lambda_capture)

    #Override-signature / interface-contract diagnostics (P1): asserts
    #diagnostic COUNTS (the e2e manifest only does substring existence)
    #and the alias type-node identity fact the signature predicate sits on.
    add_executable(test_method_contracts
        test_compiler/test_method_contracts.cpp
    )
    target_link_libraries(test_method_contracts
        PRIVATE
            nlang_compiler
            nlang_runtime
            nlang_vm
            nlang_core
            Qt5::Test
    )
    if(WIN32)
        add_custom_command(TARGET test_method_contracts POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_method_contracts>)
    endif()
    nlang_add_qtest(method_contracts_tests test_method_contracts)

    add_executable(test_projectmodel
        test_nide/test_projectmodel.cpp
    )
    target_link_libraries(test_projectmodel
        PRIVATE
            nide_projectmodel
            Qt5::Test
    )
    # ctest runs the test exe directly; the Qt runtime DLLs must sit next
    # to it (windeployqt would also work but needs a Qt tools install).
    # Qt5::Gui is a hard dependency since SolutionTreeModel joined the
    # library (QStandardItemModel).
    if(WIN32)
        add_custom_command(TARGET test_projectmodel POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Gui>
                $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_projectmodel>)
    endif()
    nlang_add_qtest(projectmodel_tests test_projectmodel)

    # IDE solution tree model unit tests (Phase 10 Step 4). The library
    # links Qt5::Gui (QStandardItemModel), which transitively defines
    # QT_GUI_LIB -- a plain QTEST_MAIN would then create a QGuiApplication
    # and demand a platform plugin. QTEST_GUILESS_MAIN pins QCoreApplication.
    add_executable(test_solutiontreemodel
        test_nide/test_solutiontreemodel.cpp
    )
    target_link_libraries(test_solutiontreemodel
        PRIVATE
            nide_projectmodel
            Qt5::Test
    )
    if(WIN32)
        add_custom_command(TARGET test_solutiontreemodel POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Gui>
                $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_solutiontreemodel>)
    endif()
    nlang_add_qtest(solutiontreemodel_tests test_solutiontreemodel)

    # RecentStore unit tests: pure state, no widgets.
    add_executable(test_recentstore
        test_nide/test_recentstore.cpp
    )
    target_link_libraries(test_recentstore
        PRIVATE
            nide_recent
            Qt5::Test
    )
    if(WIN32)
        add_custom_command(TARGET test_recentstore POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_recentstore>)
    endif()
    nlang_add_qtest(recentstore_tests test_recentstore)

    # SettingsStore unit tests: pure state + resolvers, no widgets.
    add_executable(test_settingsstore
        test_nide/test_settingsstore.cpp
    )
    target_link_libraries(test_settingsstore
        PRIVATE
            nide_settings
            Qt5::Test
    )
    if(WIN32)
        add_custom_command(TARGET test_settingsstore POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_settingsstore>)
    endif()
    nlang_add_qtest(settingsstore_tests test_settingsstore)

    # SearchPathArgs unit tests: pure functions turning project + global
    # library paths into -I arguments, no widgets.
    add_executable(test_searchpathargs
        test_nide/test_searchpathargs.cpp
    )
    target_link_libraries(test_searchpathargs
        PRIVATE
            nide_projectmodel
            Qt5::Test
    )
    if(WIN32)
        add_custom_command(TARGET test_searchpathargs POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_searchpathargs>)
    endif()
    nlang_add_qtest(searchpathargs_tests test_searchpathargs)

    # Debug-protocol codec unit tests: the Qt-side mirror of the engine
    # codec (MachineFrontEnd.h documents the wire format; nide_debug
    # deliberately reimplements it, and the identical vectors in
    # tests/test_vm/test_debugger.cpp keep the two sides from drifting).
    add_executable(test_debug_protocol
        test_nide/test_debug_protocol.cpp
    )
    target_link_libraries(test_debug_protocol
        PRIVATE
            nide_debug
            Qt5::Test
    )
    if(WIN32)
        add_custom_command(TARGET test_debug_protocol POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_debug_protocol>)
    endif()
    nlang_add_qtest(debug_protocol_tests test_debug_protocol)

    # DebugClient session tests: a real `ndb --machine` child plus a
    # real .ncu built by real ncc (no mocks; the real-tools pattern of
    # test_mainwindow). The tool paths arrive as compile definitions --
    # generator expressions, so forward slashes QProcess accepts as-is.
    add_executable(test_debug_client
        test_nide/test_debug_client.cpp
    )
    target_compile_definitions(test_debug_client
        PRIVATE
            NDB_EXE="$<TARGET_FILE:ndb>"
            NCC_EXE="$<TARGET_FILE:ncc>"
    )
    target_link_libraries(test_debug_client
        PRIVATE
            nide_debug
            Qt5::Test
    )
    add_dependencies(test_debug_client ndb ncc)
    if(WIN32)
        add_custom_command(TARGET test_debug_client POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_debug_client>)
    endif()
    nlang_add_qtest(debug_client_tests test_debug_client)

    # IDE editor unit tests (Phase 10 Step 2). Widget tests instantiate
    # QApplication, which needs a Qt platform plugin even without showing
    # windows -- point QPA at the Qt install's plugins/platforms.
    find_package(Qt5Widgets REQUIRED)
    add_executable(test_editor
        test_nide/test_editor.cpp
    )
    target_link_libraries(test_editor
        PRIVATE
            nide_editor
            Qt5::Test
    )
    if(WIN32)
        add_custom_command(TARGET test_editor POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Gui>
                $<TARGET_FILE:Qt5::Widgets> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_editor>)
    endif()
    get_filename_component(QT_PLATFORM_PLUGINS_DIR "${Qt5_DIR}/../../../plugins/platforms" ABSOLUTE)
    nlang_add_qtest(editor_tests test_editor)
    nlang_test_env(editor_tests
        QT_QPA_PLATFORM_PLUGIN_PATH=${QT_PLATFORM_PLUGINS_DIR})

    # Syntax highlighter unit tests (Phase 10 Step 3).
    add_executable(test_syntaxhighlighter
        test_nide/test_syntaxhighlighter.cpp
    )
    target_link_libraries(test_syntaxhighlighter
        PRIVATE
            nide_editor
            Qt5::Test
    )
    if(WIN32)
        add_custom_command(TARGET test_syntaxhighlighter POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Gui>
                $<TARGET_FILE:Qt5::Widgets> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_syntaxhighlighter>)
    endif()
    nlang_add_qtest(syntaxhighlighter_tests test_syntaxhighlighter)
    nlang_test_env(syntaxhighlighter_tests
        QT_QPA_PLATFORM_PLUGIN_PATH=${QT_PLATFORM_PLUGINS_DIR})

    # Compile-log browser unit tests (Phase 10 Step 5). Widget test:
    # same QApplication/QPA harness as the editor tests.
    add_executable(test_compilelogbrowser
        test_nide/test_compilelogbrowser.cpp
    )
    target_link_libraries(test_compilelogbrowser
        PRIVATE
            nide_compilelog
            Qt5::Test
    )
    if(WIN32)
        add_custom_command(TARGET test_compilelogbrowser POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Gui>
                $<TARGET_FILE:Qt5::Widgets> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_compilelogbrowser>)
    endif()
    nlang_add_qtest(compilelogbrowser_tests test_compilelogbrowser)
    nlang_test_env(compilelogbrowser_tests
        QT_QPA_PLATFORM_PLUGIN_PATH=${QT_PLATFORM_PLUGINS_DIR})

    # Run-error browser unit tests (v0.8.5): same harness shape as the
    # compile-log browser tests.
    add_executable(test_runerrorbrowser
        test_nide/test_runerrorbrowser.cpp
    )
    target_link_libraries(test_runerrorbrowser
        PRIVATE
            nide_compilelog
            Qt5::Test
    )
    if(WIN32)
        add_custom_command(TARGET test_runerrorbrowser POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Gui>
                $<TARGET_FILE:Qt5::Widgets> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_runerrorbrowser>)
    endif()
    nlang_add_qtest(runerrorbrowser_tests test_runerrorbrowser)
    nlang_test_env(runerrorbrowser_tests
        QT_QPA_PLATFORM_PLUGIN_PATH=${QT_PLATFORM_PLUGINS_DIR})

    # Dialog unit tests (Phase 10 Step 6). Widget tests driving modal
    # exec() loops via zero-timeout timers; same QApplication/QPA
    # harness as the editor tests.
    add_executable(test_dialogs
        test_nide/test_dialogs.cpp
    )
    target_link_libraries(test_dialogs
        PRIVATE
            nide_dialogs
            Qt5::Test
    )
    if(WIN32)
        add_custom_command(TARGET test_dialogs POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Gui>
                $<TARGET_FILE:Qt5::Widgets> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_dialogs>)
    endif()
    nlang_add_qtest(dialogs_tests test_dialogs)
    nlang_test_env(dialogs_tests
        QT_QPA_PLATFORM_PLUGIN_PATH=${QT_PLATFORM_PLUGINS_DIR})

    # Main-window integration tests (Phase 10 Step 7). These drive the
    # real modal flows (file dialogs, message boxes) and run the real
    # ncc/nvm/ndb for build, run and debug, so all three exes are copied
    # next to the test binary (MainWindow resolves them in the
    # application directory via toolPath -- no compile definitions).
    # The file dialogs need AA_DontUseNativeDialogs (set in the test) to
    # be drivable as QFileDialog widgets. Same QApplication/windows-
    # platform harness as the dialog tests (the offscreen platform has
    # no deployed fonts and crashes in QMessageBox layout).
    add_executable(test_mainwindow
        test_nide/test_mainwindow.cpp
    )
    target_link_libraries(test_mainwindow
        PRIVATE
            nide_mainwindow
            nlang_version  # NLANG_VERSION macro for the About-version test
            Qt5::Test
    )
    add_dependencies(test_mainwindow ncc nvm ndb)
    #The help-page test walks up to <build>/docs/site, so the site must
    #exist first. Guarded: NLANG_BUILD_DOCS=OFF defines no such target,
    #and the root CMakeLists defines it before this directory is added.
    if(TARGET nlang_docs)
        add_dependencies(test_mainwindow nlang_docs)
    endif()
#mnist_ddp: the v0.14.13 multi-GPU acceptance program (multi_gpu_design
#§8) — mnist_mlp's same units and hyperparameters, each mini-batch split
#into one shard per device, shard gradients allreduced by mean. The
#skip contract: fewer than two devices and the program reports the
#census shortfall on stderr and exits 90, which SKIP_RETURN_CODE turns
#into a ctest Skip (the Windows fleet is single-device; the program
#never trains there — the real double-run gate is tools/gate_multigpu.sh
#on the 2×4090 box). Like mnist_mlp_run the watchdog cap rides the
#reference-table derivation, not a hand-written ceiling: a literal
#TIMEOUT here would override the cap the add_test wrapper installs and
#break guard five (the old 300 s hand ceiling predated the table).
add_test(NAME mnist_ddp_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/examples/mnist_mlp/mnist_ddp.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/mnist_ddp.npkg)
add_test(NAME mnist_ddp_run
    COMMAND nvm ${CMAKE_BINARY_DIR}/e2e_out/mnist_ddp.npkg)
set_tests_properties(mnist_ddp_run PROPERTIES
    DEPENDS mnist_ddp_compile
    WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/examples/mnist_mlp
    SKIP_RETURN_CODE 90)
    if(WIN32)
        add_custom_command(TARGET test_mainwindow POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Gui>
                $<TARGET_FILE:Qt5::Widgets> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_mainwindow>)
        add_custom_command(TARGET test_mainwindow POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:ncc> $<TARGET_FILE:nvm> $<TARGET_FILE:ndb>
                $<TARGET_FILE_DIR:test_mainwindow>)
        #The embedded help browser spawns its QtWebEngine helper from
        #the test exe's directory (see nide's POST_BUILD note).
        nlang_copy_qtwebengine_runtime(test_mainwindow)
    endif()
    if(UNIX)
        #The tools must sit beside the test binary (toolPath() resolves
        #them from the executable's own directory); the Qt runtime
        #resolves through the install prefix here.
        add_custom_command(TARGET test_mainwindow POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:ncc> $<TARGET_FILE:nvm> $<TARGET_FILE:ndb>
                $<TARGET_FILE_DIR:test_mainwindow>)
    endif()
    # House rule is a 3-minute ceiling, but this suite is the one
    # entry that drives dozens of real ncc/nvm/ndb child sessions;
    # on a loaded machine (e.g. right after a full rebuild, when
    # every child spawn is AV-rescanned) it needs well over 3
    # minutes. The ceiling's only job is to sit above the slowest
    # legitimate run (a true hang never exits, so any ceiling
    # catches it, and the progress wrapper reports per-function
    # timing live, so a long ceiling hides nothing). Measured
    # 2026-10-31: 341s solo; under machine load three QTRY-heavy
    # debug tests each took 88-119s and the suite blew past 470s —
    # 15 minutes leaves honest headroom for the loaded case.
    nlang_add_qtest(mainwindow_tests test_mainwindow 900)
    nlang_test_env(mainwindow_tests
        QT_QPA_PLATFORM_PLUGIN_PATH=${QT_PLATFORM_PLUGINS_DIR})

    # Deployment self-containment check (Phase 10 Step 9). Runs a
    # curated five-test probe subset from a scratch copy of the nide
    # build output with the plugin path cleared (empty env entry: no
    # extra search path) and a qt.conf pinning Qt to the copy -- one
    # test per resolution class (Qt stack, stdlib, ncc/nvm, PTY, ndb)
    # must resolve purely from the copy. See nide_deploy_check.cmake
    # for the division of concerns vs the full in-tree suite.
    # The script's inner bound must stay inside the entry's own watchdog
    # cap: a bound sitting behind the cap can never fire, because ctest
    # kills first and the failure then arrives with the unreadable log the
    # script's bound exists to avoid. A static number cannot serve every
    # tree (the ctest-IDE row prices the cap at the 120 s floor while the
    # ctest-ASan row prices it at 164.5 s), so when this tree's table has a
    # row for the entry, derive the bound from the generated cap: the
    # script's outer backstop sits at PROBE_TIMEOUT + 25 and ctest needs a
    # final 10 s of its own, hence the 35 s headroom below the cap. The
    # floor stops a tiny reference row from producing a self-killing inner
    # bound; it mirrors MIN_CAP_S in tools/gate_time_table.py. A tree with
    # no row here passes no bound: the script's default applies and the
    # entry stays under the leg's flat --timeout fallback.
    set(NLANG_DEPLOY_PROBE_HEADROOM_S 35)
    set(NLANG_DEPLOY_PROBE_FLOOR_S 60)
    set(NLANG_DEPLOY_PROBE_ARGS "")
    if(DEFINED GATE_TIMEOUT_nide_deploy_check)
        # Floor the generated cap (its repr is a float, e.g. 164.5) before
        # subtracting: the bound is handed to the script as an integer.
        string(REGEX REPLACE "\\..*$" "" nlang_deploy_cap_seconds
            "${GATE_TIMEOUT_nide_deploy_check}")
        math(EXPR nlang_deploy_probe_timeout
            "${nlang_deploy_cap_seconds} - ${NLANG_DEPLOY_PROBE_HEADROOM_S}")
        if(nlang_deploy_probe_timeout LESS ${NLANG_DEPLOY_PROBE_FLOOR_S})
            set(nlang_deploy_probe_timeout ${NLANG_DEPLOY_PROBE_FLOOR_S})
        endif()
        set(NLANG_DEPLOY_PROBE_ARGS
            -DPROBE_TIMEOUT=${nlang_deploy_probe_timeout})
    endif()
    add_test(NAME nide_deploy_check
        COMMAND ${CMAKE_COMMAND}
            $<$<PLATFORM_ID:Windows>:-DDEPLOY_DIR=$<TARGET_FILE_DIR:nide>>
            -DTEST_EXE=$<TARGET_FILE:test_mainwindow>
            -DQT_TEST_DLL=$<TARGET_FILE:Qt5::Test>
            $<$<PLATFORM_ID:Windows>:-DNATIVE_DLL_DIR=$<TARGET_FILE_DIR:nlang_math>>
            $<$<NOT:$<PLATFORM_ID:Windows>>:-DBUILD_DIR=${CMAKE_BINARY_DIR}>
            -DSTDLIB_DIR=${NLANG_TEST_STDLIB_DIR}
            #Scratch nested 9 levels under <build>/tests: the loader's
            #build-tree fallback walks up at most 8, so it cannot rescue
            #the check from <build>/native — resolution must come from
            #the copied install-form layout (the property under test).
            -DCHECK_DIR=${CMAKE_CURRENT_BINARY_DIR}/nide_deploy_check/c1/c2/c3/c4/c5/c6/c7/c8
            -DPYTHON3_EXE=${PYTHON3_EXECUTABLE}
            -DQTEST_PROGRESS=${PROJECT_SOURCE_DIR}/tools/qtest_progress.py
            ${NLANG_DEPLOY_PROBE_ARGS}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/test_nide/nide_deploy_check.cmake)
    nlang_test_env(nide_deploy_check QT_QPA_PLATFORM_PLUGIN_PATH=)

    # Library search-path end-to-end tests: a global library dir is indexed
    # and offered in completion and built via -I; a project <ImportPaths>
    # feeds the same path. Real ncc/nvm/ndb (no mocks).
    add_executable(test_searchpath_integration
        test_nide/test_searchpath_integration.cpp
    )
    target_link_libraries(test_searchpath_integration
        PRIVATE
            nide_mainwindow
            Qt5::Test
    )
    add_dependencies(test_searchpath_integration ncc nvm ndb)
    if(WIN32)
        add_custom_command(TARGET test_searchpath_integration POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Gui>
                $<TARGET_FILE:Qt5::Widgets> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_searchpath_integration>)
        add_custom_command(TARGET test_searchpath_integration POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:ncc> $<TARGET_FILE:nvm> $<TARGET_FILE:ndb>
                $<TARGET_FILE_DIR:test_searchpath_integration>)
    endif()
    if(UNIX)
        #The tools must sit beside the test binary (toolPath() resolves
        #them from the executable's own directory); the Qt runtime
        #resolves through the install prefix here.
        add_custom_command(TARGET test_searchpath_integration POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:ncc> $<TARGET_FILE:nvm> $<TARGET_FILE:ndb>
                $<TARGET_FILE_DIR:test_searchpath_integration>)
    endif()
    nlang_add_qtest(searchpath_integration_tests test_searchpath_integration)
    nlang_test_env(searchpath_integration_tests
        QT_QPA_PLATFORM_PLUGIN_PATH=${QT_PLATFORM_PLUGINS_DIR})

    # Embedded terminal unit tests: emulator over vendored libvterm,
    # widget input/render model, pty backend with real child processes.
    add_executable(test_terminal
        test_nide/test_terminal.cpp
    )
    target_link_libraries(test_terminal
        PRIVATE
            nide_mainwindow
            Qt5::Test
    )
    if(WIN32)
        add_custom_command(TARGET test_terminal POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:Qt5::Core> $<TARGET_FILE:Qt5::Gui>
                $<TARGET_FILE:Qt5::Widgets> $<TARGET_FILE:Qt5::Test>
                $<TARGET_FILE_DIR:test_terminal>)
    endif()
    nlang_add_qtest(terminal_tests test_terminal)
    #The TIMEOUT cap comes from this entry's derived reference-row cap
    #like every other qtest entry's; only the platform plugin path is
    #specific to this test.
    nlang_test_env(terminal_tests
        QT_QPA_PLATFORM_PLUGIN_PATH=${QT_PLATFORM_PLUGINS_DIR})
endif()

# Version single-source guard: each tool's --version must echo the
# repository VERSION file (the configure-time value is passed in), so a
# bumped VERSION that missed a rebuild -- or a hardcoded copy -- fails
# here. A Python script asserts exit code AND exact output (ctest regex
# properties cannot check the exit code).
if(Python3_FOUND)
    add_test(NAME version_ncc
        COMMAND ${PYTHON3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/check_version.py
            $<TARGET_FILE:ncc> ncc ${NLANG_VERSION})
    add_test(NAME version_nvm
        COMMAND ${PYTHON3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/check_version.py
            $<TARGET_FILE:nvm> nvm ${NLANG_VERSION})
    add_test(NAME version_ndisasm
        COMMAND ${PYTHON3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/check_version.py
            $<TARGET_FILE:ndisasm> ndisasm ${NLANG_VERSION})
    add_test(NAME version_ndb
        COMMAND ${PYTHON3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/check_version.py
            $<TARGET_FILE:ndb> ndb ${NLANG_VERSION})
    add_test(NAME version_nlang
        COMMAND ${PYTHON3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/check_version.py
            $<TARGET_FILE:nlang> nlang ${NLANG_VERSION})
    # nvm flag-position guard: --gc-stress=N must parse from any
    # argument position, with the module exit code unchanged.
    add_test(NAME nvm_gc_stress_position
        COMMAND ${PYTHON3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/check_nvm_gc_stress.py
            $<TARGET_FILE:nvm> $<TARGET_FILE:ncc>)
    # K2 slice 6: --carriers=N is parity-neutral for a spawn-free program
    # and refuses out-of-range values with an explicit diagnostic.
    add_test(NAME nvm_carriers_flag
        COMMAND ${PYTHON3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/check_nvm_carriers.py
            $<TARGET_FILE:nvm> $<TARGET_FILE:ncc>)
    # nlang script runner: the three behavior faces of the tool (script
    # mode end to end incl. the D3 empty-script mapping, -c inline
    # statements incl. the non-ASCII wide-argv path, and the CLI
    # rejection surface). One checker, one ctest entry per face.
    foreach(nlang_case IN ITEMS run_script c_inline cli_rejects)
        add_test(NAME nlang_${nlang_case}
            COMMAND ${PYTHON3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/check_nlang_tool.py
                ${nlang_case} $<TARGET_FILE:nlang>)
    endforeach()
    # v0.13.23: host-level death forms beyond the e2e manifests'
    # exit-code-only channel (the runner cannot pin report text). One
    # checker, one ctest entry per form; the checker takes all three
    # run-capable tools because its cases straddle nlang, nvm and ncc.
    foreach(exit_case IN ITEMS filter_recursion nloader_failed
            no_entry_artifact ncc_compile_fail ncc_run_uncaught
            nlang_run_channel)
        add_test(NAME exitcodes_${exit_case}
            COMMAND ${PYTHON3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/check_exit_codes.py
                ${exit_case} $<TARGET_FILE:nlang> $<TARGET_FILE:nvm>
                $<TARGET_FILE:ncc>)
    endforeach()
    # .ncu byte-reproducibility guard: the same compiler and source must
    # yield identical module bytes on every run (regression net for the
    # uninitialized class-field access serialization bug). The v2.33
    # floor arms ride nvm: outdated .ncu/.npkg stamps must be refused
    # (v0.13.23 Task 11).
    add_test(NAME ncu_determinism
        COMMAND ${PYTHON3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/check_ncu_determinism.py
            $<TARGET_FILE:ncc> $<TARGET_FILE:nvm>)
    # v0.13.23 Task 12: break-on-throw must stay silent inside an
    # exception unwinding window (deferred tail drain / catch-filter
    # evaluation); real ncc build + real ndb --machine session, the
    # verdict from the machine event stream (v0.13.23 spec D-10).
    add_test(NAME ndb_throw_pause
        COMMAND ${PYTHON3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/check_ndb_throw_pause.py
            $<TARGET_FILE:ncc> $<TARGET_FILE:ndb>)
    # Phase 4c guard: no hardcoded standard library may return to the VM
    # (signature table, math/io/fs intrinsic families, their id blocks).
    add_test(NAME no_builtin_stdlib
        COMMAND ${PYTHON3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/check_no_builtin_stdlib.py)
    # langservice: index real stdlib/*.n, resolve / complete / locate.
    add_executable(test_langservice
        test_langservice/test_symbol_index.cpp
        test_langservice/test_symbol_type_members.cpp
    )
    target_link_libraries(test_langservice
        PRIVATE
            nlang_langservice
    )
    nlang_stdlib_test(test_langservice)
    target_compile_definitions(test_langservice
        PRIVATE
            STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}"
    )
    add_test(NAME langservice_tests COMMAND test_langservice)
    # UTF-8 path guard: the CLI executables' UTF-8 active code page
    # (manifest) must survive argv ingestion, file I/O, and echo — a
    # mixed CJK+emoji directory covers both the mojibake and the
    # '?'-destruction layer.
    add_test(NAME cli_utf8_paths
        COMMAND ${PYTHON3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/check_cli_utf8_paths.py
            $<TARGET_FILE:ncc> $<TARGET_FILE:nvm>
            $<TARGET_FILE:ndisasm> $<TARGET_FILE:ndb>
            ${CMAKE_BINARY_DIR})
    # .nproj UTF-8 contract guard: legacy-encoded project files are
    # rejected with a named UTF-8 error (UTF-8 BOM accepted and
    # skipped; UTF-16 gets a dedicated hint).
    add_test(NAME nproj_utf8
        COMMAND ${PYTHON3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/check_nproj_utf8.py
            $<TARGET_FILE:ncc> ${CMAKE_BINARY_DIR})
    # Source-size guard: hand-written sources stay <=500 lines per file
    # and <=50 lines per function; registered exceptions live in
    # tools/source_size_guard/allowlist.json, each with a reason.
    add_test(NAME source_size_guard
        COMMAND ${PYTHON3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/../tools/source_size_guard/check_source_size.py)
endif()

# End-to-end test: compile-only (exits 0)
add_test(NAME e2e_compile
    COMMAND ncc build ${PROJECT_SOURCE_DIR}/examples/hello.n)

# Project-mode compile: multi-source .nproj via -p (output redirected into
# the build tree so the source tree stays clean). Project mode packs the
# .npkg; no .ncu is written (phase 6 artifact flip).
add_test(NAME project_compile
    COMMAND ncc build -p ${PROJECT_SOURCE_DIR}/examples/hello_project/hello_project.nproj
    -o ${CMAKE_CURRENT_BINARY_DIR}/hello_project.npkg)

# CLI guardrails: a trailing option without a value and -p combined with a
# positional source must fail with the exact diagnostic (PASS_REGULAR_
# EXPRESSION matches override the nonzero exit — and a crash would not
# match the text).
add_test(NAME ncc_flag_no_value COMMAND ncc build -p)
set_tests_properties(ncc_flag_no_value PROPERTIES
    PASS_REGULAR_EXPRESSION "option -p requires a value")
add_test(NAME ncc_p_conflict COMMAND ncc build -p ${PROJECT_SOURCE_DIR}/examples/hello_project/hello_project.nproj ${PROJECT_SOURCE_DIR}/examples/hello.n)
set_tests_properties(ncc_p_conflict PROPERTIES
    PASS_REGULAR_EXPRESSION "cannot be combined with")

# Project-mode compile+run: exercises the full -p path including loading
# the redirected output (the .npkg through the closure loader + link).
# main() maps the cross-file result to 0/1, so a clean pass means
# utils.n's addBoth(40, 2) really returned 42.
add_test(NAME project_run
    COMMAND ncc -p ${PROJECT_SOURCE_DIR}/examples/hello_project/hello_project.nproj
    -o ${CMAKE_CURRENT_BINARY_DIR}/hello_project_run.npkg)

# Library demo (per-unit artifacts): the library unit compiles on its
# own first (build form -- a library has no entry point); the consumer
# then resolves signatures from the source directory at compile time
# and loads mylib.ncu from -I at run time. All artifacts stay in the
# build tree; ncc's compile+run form doubles as the run gate.
add_test(NAME libdemo_compile
    COMMAND ncc build ${PROJECT_SOURCE_DIR}/examples/libdemo/mylib.n
        -o ${CMAKE_CURRENT_BINARY_DIR}/mylib.ncu)
add_test(NAME libdemo_run
    COMMAND ncc ${PROJECT_SOURCE_DIR}/examples/libdemo/main.n
        -I ${CMAKE_CURRENT_BINARY_DIR}
        -I ${PROJECT_SOURCE_DIR}/examples/libdemo
        -o ${CMAKE_CURRENT_BINARY_DIR}/main_run.ncu)
set_tests_properties(libdemo_run
    PROPERTIES DEPENDS libdemo_compile)

#--- Module import visibility matrix (module import visibility Task 10) --
#Project-mode fixtures in tests/e2e/proj_*: the e2e runner gates only
#single-file and order.txt layouts, so .nproj projects are ctest-only.
#Success projects compile then run (run DEPENDS compile); failure
#projects pin their rejection text with PASS_REGULAR_EXPRESSION (same
#crash-safe pattern as ncc_flag_no_value above: the match overrides the
#nonzero exit, and a crash would print no diagnostic). Run entries rely
#on the same override, so their fixtures self-check BEFORE printing: a
#wrong value exits 9 with empty stdout and the regex cannot match.
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/e2e_out)

#Recursive wildcard + explicit imports mixed; the fixture self-checks
#3/4/5 before printing (one line per imported module).
add_test(NAME proj_import_visibility_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_import_visibility/proj_import_visibility.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_import_visibility.npkg)
add_test(NAME proj_import_visibility_run
    COMMAND nvm ${CMAKE_BINARY_DIR}/e2e_out/proj_import_visibility.npkg)
set_tests_properties(proj_import_visibility_run PROPERTIES
    DEPENDS proj_import_visibility_compile
    PASS_REGULAR_EXPRESSION "3")

#v0.12.7 name-resolution matrix (docs/dev/name_resolution_design.md):
#qualified names are absolute module paths (the my.* wildcard never
#aliases foo→my.foo); an explicit import admits the module's members to
#the bare pool (V1); different-shape same-name imports merge. The
#fixture self-checks every value before returning 0.
add_test(NAME proj_name_visibility_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_name_visibility/proj_name_visibility.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_name_visibility.npkg)
add_test(NAME proj_name_visibility_run
    COMMAND nvm ${CMAKE_BINARY_DIR}/e2e_out/proj_name_visibility.npkg)
set_tests_properties(proj_name_visibility_run PROPERTIES
    DEPENDS proj_name_visibility_compile
    PASS_REGULAR_EXPRESSION "name-visibility-ok")

#v0.12.7 V1: bare use of an explicitly imported library package from a
#SUBDIRECTORY translation unit — visibility follows the import, never
#the caller's directory (the pre-fix ""-directory coincidence rejected
#exactly this).
add_test(NAME proj_bare_import_sub_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_bare_import_sub/proj_bare_import_sub.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_bare_import_sub.npkg)
add_test(NAME proj_bare_import_sub_run
    COMMAND nvm ${CMAKE_BINARY_DIR}/e2e_out/proj_bare_import_sub.npkg)
set_tests_properties(proj_bare_import_sub_run PROPERTIES
    DEPENDS proj_bare_import_sub_compile
    PASS_REGULAR_EXPRESSION "bare-after-import")

#v0.13.18 D-2: top-level protected members of a package-internal module
#(pv.inner) resolve for a same-package sibling module (pv) on the
#qualified and the unqualified spelling alike, and the load-time linker
#runs their bodies across the boundary. The fixture self-checks every
#value before printing the sentinel, so the regex cannot pass on a wrong
#one (the match overrides the exit code).
add_test(NAME proj_xacc_protected_same_package_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_xacc_protected_same_package/proj_xacc_protected_same_package.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_xacc_protected_same_package.npkg)
add_test(NAME proj_xacc_protected_same_package_run
    COMMAND nvm ${CMAKE_BINARY_DIR}/e2e_out/proj_xacc_protected_same_package.npkg)
set_tests_properties(proj_xacc_protected_same_package_run PROPERTIES
    DEPENDS proj_xacc_protected_same_package_compile
    PASS_REGULAR_EXPRESSION "protected-same-package-ok")

#v0.13.18 W1+W2 (net split walls): a package sub-directory module may
#DECLARE natives (host resolves the fully qualified key lazily at call
#time; unregistered keys never load, so the corpus calls only plain
#functions), and its own class body reaches the module-scope protected
#on the bare and the self-import-qualified spelling alike. The fixture
#self-checks the value (42) before printing, so the regex cannot pass
#on a wrong one (the match overrides the exit code).
add_test(NAME proj_native_submodule_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_native_submodule/proj_native_submodule.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_native_submodule.npkg)
add_test(NAME proj_native_submodule_run
    COMMAND nvm ${CMAKE_BINARY_DIR}/e2e_out/proj_native_submodule.npkg)
set_tests_properties(proj_native_submodule_run PROPERTIES
    DEPENDS proj_native_submodule_compile
    PASS_REGULAR_EXPRESSION "native-submodule-ok")

#v0.12.7 V4: two explicitly imported modules provide the same-shape bare
#name — an equal-distance tie is a use-site ambiguity error naming BOTH
#providers and the qualified escape, never a silent pick.
add_test(NAME proj_ambiguous_bare_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_ambiguous_bare/proj_ambiguous_bare.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_ambiguous_bare.npkg)
set_tests_properties(proj_ambiguous_bare_compile PROPERTIES
    PASS_REGULAR_EXPRESSION "module 'alpha.dup' and module 'beta.dup'")

#0.9.0 Phase A: qualified constructor call without `new`
#(shapes.Point(2, 3)). The fixture self-checks the field sum (5) BEFORE
#printing, so the regex cannot pass on a wrong value (the match
#overrides the exit code).
add_test(NAME proj_qualified_ctor_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_qualified_ctor/proj_qualified_ctor.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_qualified_ctor.npkg)
add_test(NAME proj_qualified_ctor_run
    COMMAND nvm ${CMAKE_BINARY_DIR}/e2e_out/proj_qualified_ctor.npkg)
set_tests_properties(proj_qualified_ctor_run PROPERTIES
    DEPENDS proj_qualified_ctor_compile
    PASS_REGULAR_EXPRESSION "6")

#v0.12.3 dictionary model: a user template declared in one unit of a
#project and instantiated from another. The template row registers in
#its owning unit's image; the consumer's references are cross-unit
#import slots resolved by the load-time linker — one implementation
#serves both Box<int> and Box<string>. Self-check before printing (the
#regex overrides the exit code).
add_test(NAME proj_generic_cross_unit_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_generic_cross_unit/proj_generic_cross_unit.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_generic_cross_unit.npkg)
add_test(NAME proj_generic_cross_unit_run
    COMMAND nvm ${CMAKE_BINARY_DIR}/e2e_out/proj_generic_cross_unit.npkg)
set_tests_properties(proj_generic_cross_unit_run PROPERTIES
    DEPENDS proj_generic_cross_unit_compile
    PASS_REGULAR_EXPRESSION "4")

#v0.13.1 D7: sourceless template consumption — the producer unit is
#distributed as a library .npkg only (no .n source on any search path),
#and the consumer instantiates Box<int>/Box<string> against the
#rebuilt stub: the class record must carry isTemplate + typeParamNames,
#the T-typed signatures their ordinal leaves. kind() reads the
#receiver's runtime descriptor through boxlib's own bytecode. The lib
#member packs without an entry record (the loader's single-member rule);
#the consumer compile AND run both need -I at the artifact dir (the
#import slots name the package; the runtime search path locates it).
#Self-check before printing (the regex overrides the exit code).
add_test(NAME proj_generic_sourceless_lib_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_generic_sourceless/lib/boxlib.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/boxlib.npkg)
add_test(NAME proj_generic_sourceless_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_generic_sourceless/app/main.nproj
        -I ${CMAKE_BINARY_DIR}/e2e_out
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_generic_sourceless.npkg)
add_test(NAME proj_generic_sourceless_run
    COMMAND nvm ${CMAKE_BINARY_DIR}/e2e_out/proj_generic_sourceless.npkg
        -I ${CMAKE_BINARY_DIR}/e2e_out)
set_tests_properties(proj_generic_sourceless_compile PROPERTIES
    DEPENDS proj_generic_sourceless_lib_compile)
set_tests_properties(proj_generic_sourceless_run PROPERTIES
    DEPENDS proj_generic_sourceless_compile
    PASS_REGULAR_EXPRESSION "4")

#F1 package-artifact corpus: a Python driver uses the real ncc/nvm tools
#inside one isolated scratch tree. It covers a multi-member library package,
#dotted and wildcard imports, transitive closure, source-before-artifact
#selection across directories, source/artifact behavior and diagnostic parity,
#and first-artifact-directory precedence.
if(Python3_FOUND)
    #Like every other e2e driver, run under the CMake-found interpreter
    #(${PYTHON3_EXECUTABLE}); ${NLANG_DOCS_PYTHON} defaults to the bare
    #"python" alias, which is not resolvable on every host. The working
    #directory is a neutral scratch dir, not the default build/tests:
    #on a single-config POSIX tree that directory IS the probe
    #library's build location (build-ide/tests/libnlang_pkgprobe.so),
    #and nvm's "." system search then answered from the build tree
    #instead of the package cache — on Windows the multi-config
    #Debug/ subdirectory keeps "." clean, which is why only the box
    #saw it.
    file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/e2e_out")
    add_test(NAME pkg_artifact_imports
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/e2e_out
        COMMAND ${PYTHON3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tests/e2e/pkg_artifact_imports/run.py
            $<TARGET_FILE:ncc>
            $<TARGET_FILE:nvm>
            $<TARGET_FILE:nlang_pkgprobe>
            ${CMAKE_BINARY_DIR}/e2e_out)
endif()

#v0.16.25 package-manager corpus: a Python driver exercises publish ->
#install -> build -> run with the real npkg/ncc/nvm inside one isolated
#scratch tree (docs/dev/package_manager_design.md section 5).
if(Python3_FOUND)
    add_test(NAME pkg_manager
        COMMAND ${NLANG_DOCS_PYTHON}
            ${PROJECT_SOURCE_DIR}/tests/e2e/pkg_manager/run.py
            $<TARGET_FILE:ncc>
            $<TARGET_FILE:nvm>
            $<TARGET_FILE:npkg>
            ${CMAKE_BINARY_DIR}/e2e_out)
endif()

#Concurrency import redesign F11: the Channel init-list arm must find
#the template row through the alias (ClassSlotFor), not the current
#unit's image — in a .nproj build the row lives in the owning unit's
#image (post-redesign: concurrent's). Declaration-position
#`Channel<int> pipe = [];` inside a library unit, consumed from main.
#Self-check before printing (the regex overrides the exit code).
add_test(NAME proj_channel_initlist_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_channel_initlist/proj_channel_initlist.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_channel_initlist.npkg)
add_test(NAME proj_channel_initlist_run
    COMMAND nvm ${CMAKE_BINARY_DIR}/e2e_out/proj_channel_initlist.npkg)
set_tests_properties(proj_channel_initlist_run PROPERTIES
    DEPENDS proj_channel_initlist_compile
    PASS_REGULAR_EXPRESSION "7")

#Concurrency import redesign: project-mode consumption of the moved
#classes through library units (import concurrent / import thread inside
#the unit, package-qualified free-function calls from main). Self-check
#before printing (the regex overrides the exit code).
add_test(NAME proj_concurrent_pkg_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_concurrent_pkg/proj_concurrent_pkg.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_concurrent_pkg.npkg)
add_test(NAME proj_concurrent_pkg_run
    COMMAND nvm ${CMAKE_BINARY_DIR}/e2e_out/proj_concurrent_pkg.npkg)
set_tests_properties(proj_concurrent_pkg_run PROPERTIES
    DEPENDS proj_concurrent_pkg_compile
    PASS_REGULAR_EXPRESSION "7")

add_test(NAME proj_thread_pkg_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_thread_pkg/proj_thread_pkg.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_thread_pkg.npkg)
add_test(NAME proj_thread_pkg_run
    COMMAND nvm ${CMAKE_BINARY_DIR}/e2e_out/proj_thread_pkg.npkg)
set_tests_properties(proj_thread_pkg_run PROPERTIES
    DEPENDS proj_thread_pkg_compile
    PASS_REGULAR_EXPRESSION "42")

#0.9.0 review follow-up: a diagnosed module-qualified failure (the
#generic-name hint, function-not-found) marks the member resolved; an
#enclosing member access must degrade to a clean compile failure, not
#an ncc crash. PASS pins the primary diagnostic (also printed before
#the crash), FAIL the crash banner — the pair separates the clean
#failure from the 0xC0000005 exit the null-field deref produced.
add_test(NAME proj_qual_generic_hint_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_qual_generic_hint/proj_qual_generic_hint.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_qual_generic_hint.npkg)
set_tests_properties(proj_qual_generic_hint_compile PROPERTIES
    PASS_REGULAR_EXPRESSION "cannot be constructed by bare name"
    FAIL_REGULAR_EXPRESSION "internal crash")

add_test(NAME proj_qual_fail_chain_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_qual_fail_chain/proj_qual_fail_chain.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_qual_fail_chain.npkg)
set_tests_properties(proj_qual_fail_chain_compile PROPERTIES
    PASS_REGULAR_EXPRESSION "does not exist"
    FAIL_REGULAR_EXPRESSION "internal crash")

#Void-support gap: member access on a void call result (the bare
#spelling is the e2e void_result_member entry; both route through the
#same guard in Access(SnMemberExpr&)).
add_test(NAME proj_void_result_member_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_void_result_member/proj_void_result_member.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_void_result_member.npkg)
set_tests_properties(proj_void_result_member_compile PROPERTIES
    PASS_REGULAR_EXPRESSION "cannot access a member of the result of void"
    FAIL_REGULAR_EXPRESSION "internal crash")

#D7: a same-directory function is reachable bare AND qualified; the
#fixture self-checks both forms agree (7) before printing.
add_test(NAME proj_same_dir_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_same_dir/proj_same_dir.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_same_dir.npkg)
add_test(NAME proj_same_dir_run
    COMMAND nvm ${CMAKE_BINARY_DIR}/e2e_out/proj_same_dir.npkg)
set_tests_properties(proj_same_dir_run PROPERTIES
    DEPENDS proj_same_dir_compile
    PASS_REGULAR_EXPRESSION "7")

#Phase 5 D13 gate: ndisasm -func filters by the TABLE KEY, which is now
#package-qualified — the project free function f in extra.n is keyed
#"extra.f". Before the key change this printed nothing (bare "f" no
#longer exists); the output assertion (not the exit code: -func misses
#exit 0) is what makes the spelling change loud. The trailing space
#separates the key from a hypothetical "extra.fx". Consumes the
#per-unit proj_same_dir.npkg produced above (ndisasm iterates package
#members in the raw view; no new fixture, no new artifact).
add_test(NAME ndisasm_qualified_func_name
    COMMAND $<TARGET_FILE:ndisasm> -func extra.f
        ${CMAKE_BINARY_DIR}/e2e_out/proj_same_dir.npkg)
set_tests_properties(ndisasm_qualified_func_name PROPERTIES
    DEPENDS proj_same_dir_compile
    PASS_REGULAR_EXPRESSION "function extra\\.f ")

#Duplicate and overlapping imports (exact repeat + exact/wildcard
#overlap) are idempotent: the project compiles clean.
add_test(NAME proj_dup_import_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_dup_import/proj_dup_import.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_dup_import.npkg)

#D11 executed: the wildcard's union reaches the EXACT root module
#(utils.f, main lives in app/ so D7 cannot mask it) and the recursive
#prefix (utils.helper.help); the fixture self-checks both values before
#printing, so a wrong value exits 9 with empty output.
add_test(NAME proj_wildcard_exact_union_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_wildcard_exact_union/proj_wildcard_exact_union.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_wildcard_exact_union.npkg)
add_test(NAME proj_wildcard_exact_union_run
    COMMAND nvm ${CMAKE_BINARY_DIR}/e2e_out/proj_wildcard_exact_union.npkg)
set_tests_properties(proj_wildcard_exact_union_run PROPERTIES
    DEPENDS proj_wildcard_exact_union_compile
    PASS_REGULAR_EXPRESSION "6")

#Phase 6: project-mode builds pack the .npkg (one member per unit, the
#entry record naming the entry unit and function) even when a library
#unit (helper.n) leads the source list, and the package runs under nvm
#as a first-class artifact through the closure loader + load-time link.
#Tool-chain coverage only (the in-process pin is test_perunit shape 12):
#ncc and nvm as real subprocesses, exactly how users build and run
#program packages.
add_test(NAME proj_pkg_run_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_pkg_run/proj_pkg_run.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_pkg_run.npkg)
add_test(NAME proj_pkg_run_run
    COMMAND nvm ${CMAKE_BINARY_DIR}/e2e_out/proj_pkg_run.npkg)
set_tests_properties(proj_pkg_run_run PROPERTIES
    DEPENDS proj_pkg_run_compile
    PASS_REGULAR_EXPRESSION "42")

#Spec section 7 row 1: a known module path this TU did not import.
add_test(NAME proj_not_imported_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_not_imported/proj_not_imported.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_not_imported.npkg)
set_tests_properties(proj_not_imported_compile PROPERTIES
    PASS_REGULAR_EXPRESSION "is not imported")

#Spec section 7: the bare pool never spans directories.
add_test(NAME proj_bare_cross_dir_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_bare_cross_dir/proj_bare_cross_dir.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_bare_cross_dir.npkg)
set_tests_properties(proj_bare_cross_dir_compile PROPERTIES
    PASS_REGULAR_EXPRESSION "is not visible here")

#v0.13.13b D-1 (manual §3.7): two units of one bare pool may not each
#declare a same-named module variable — the bare read is ambiguous, so
#the merged-holder check reports the generic redefinition conflict.
add_test(NAME proj_module_var_cross_dup_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_module_var_cross_dup/proj_module_var_cross_dup.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_module_var_cross_dup.npkg)
set_tests_properties(proj_module_var_cross_dup_compile PROPERTIES
    PASS_REGULAR_EXPRESSION "conflicts with an existing definition")

#Spec section 5.2: project path segments may not use builtin namespace
#names (io here).
#Task 6: two search roots offering the same package is a build error
#naming both source paths (the reserved-name table's replacement).
add_test(NAME duplicate_package_path_compile
    COMMAND ncc build
        -I ${PROJECT_SOURCE_DIR}/tests/e2e/duplicate_package_path/roots/r1
        -I ${PROJECT_SOURCE_DIR}/tests/e2e/duplicate_package_path/roots/r2
        -p ${PROJECT_SOURCE_DIR}/tests/e2e/duplicate_package_path/duplicate_package_path.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/duplicate_package_path.ncu)
set_tests_properties(duplicate_package_path_compile PROPERTIES
    PASS_REGULAR_EXPRESSION "Duplicate package 'graphics'")

#Getting-started FAQ pin: without -o the .ncu lands in the process CWD,
#not beside the source (both halves asserted by the script, since ctest
#regexes cannot check the filesystem).
add_test(NAME ncc_no_o_output_cwd
    COMMAND ${CMAKE_COMMAND}
        -DNCC=$<TARGET_FILE:ncc>
        -DSOURCE=${PROJECT_SOURCE_DIR}/examples/hello.n
        -DCWD_DIR=${CMAKE_BINARY_DIR}/e2e_out/cwd_pin
        -P ${CMAKE_CURRENT_SOURCE_DIR}/ncc_no_o_output_cwd.cmake)

#v0.9.1 script mode (project-form fixtures; same ctest-only shape as the
#matrix above — the e2e runner gates only single-file and order.txt
#layouts). Three behaviors: two entry-carrying script units in one
#project fail backend entry disambiguation (the files sit in different
#directories so the merged-namespace frontend stays out of the way); a
#script importing a library runs it through the whole chain (lib
#pre-built to e2e_out per the library-unit contract — signatures inline
#from the source dir at compile time, code joins the closure at load
#time; the fixture self-checks twice(21)==42 and maps to 0/9 like
#libdemo_run, since ctest has no exact-exit-code property); a library
#unit carrying top-level statements is rejected at the consumer's
#compile (D14).
add_test(NAME proj_two_scripts_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_two_scripts/proj_two_scripts.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_two_scripts.npkg)
set_tests_properties(proj_two_scripts_compile PROPERTIES
    PASS_REGULAR_EXPRESSION "entry point is ambiguous")

add_test(NAME proj_imports_script_lib
    COMMAND ncc build
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_imports_script/lib.n
        #lib.ncu is the generic name the loader's module-name lookup
        #forces (bare `import lib` resolves <dir>/lib.ncu; a renamed
        #artifact breaks resolution). Sole producer in e2e_out today;
        #a future fixture importing a bare "lib" would share it.
        -o ${CMAKE_BINARY_DIR}/e2e_out/lib.ncu)

add_test(NAME proj_imports_script_compile
    COMMAND ncc build
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_imports_script/main.n
        -I ${PROJECT_SOURCE_DIR}/tests/e2e/proj_imports_script
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_imports_script.ncu)
set_tests_properties(proj_imports_script_compile PROPERTIES
    DEPENDS proj_imports_script_lib)

add_test(NAME proj_imports_script_run
    COMMAND nvm ${CMAKE_BINARY_DIR}/e2e_out/proj_imports_script.ncu)
set_tests_properties(proj_imports_script_run PROPERTIES
    DEPENDS proj_imports_script_compile)

add_test(NAME proj_imports_lib_stmts_compile
    COMMAND ncc build
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_imports_lib_stmts/main.n
        -I ${PROJECT_SOURCE_DIR}/tests/e2e/proj_imports_lib_stmts
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_imports_lib_stmts.ncu)
set_tests_properties(proj_imports_lib_stmts_compile PROPERTIES
    PASS_REGULAR_EXPRESSION "contains top-level statements")

#mnist_mlp: the v0.12.7 acceptance program — a three-unit project
#(main/data/layers composed through import) training a two-layer
#perceptron on a 2000-record MNIST subset. It runs from the project
#directory so its data/ paths resolve, self-checks (the loss fell and
#the 0.85 accuracy baseline held — measured 0.897) and exits 0 only on
#success: no output regex, the exit code is the gate.
add_test(NAME mnist_mlp_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/examples/mnist_mlp/mnist_mlp.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/mnist_mlp.npkg)
add_test(NAME mnist_mlp_run
    COMMAND nvm ${CMAKE_BINARY_DIR}/e2e_out/mnist_mlp.npkg)
set_tests_properties(mnist_mlp_run PROPERTIES
    DEPENDS mnist_mlp_compile
    WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/examples/mnist_mlp)

#Project-mode entries are fixture compiles/runs; the FAQ CWD pin runs a
#real compile too. Their watchdog caps derive from the reference rows
#like every other entry's (the derived-caps block at the top of this
#file).

#mnist_mlp_run is the heaviest routine entry: under the address-
#sanitizer tree the training run measures 165-192 s on this machine
#(minute-scale machine oscillation, not a regression band), which is
#what the per-config reference columns price -- each tree's watchdog cap
#follows its own measured seconds instead of one hand-picked family
#ceiling (the old shared 180 s produced false TIMEOUT flakes at the
#pre-commit sweep, hence the 2026-11-12 ruling for a 300 s hand ceiling;
#the table carries that margin now).

#regex_redos pins the D9 linear bound (v0.13.7), in two halves so each one is
#judged where it is meaningful:
#  regex_redos_{compile,run} — the correctness half, in every tree and config
#    (Debug, ASan, IDE). No wall-clock assertion inside the program: the same
#    wall-capped fixture in three trees is a bet on machine load, and the ASan
#    tree measures ~1.76x the Debug time on this workload (2026-11-14 idle
#    machine: Debug 171.9 s, ASan 302.7 s), so caps set from Debug readings
#    left ASan no headroom (2026-11-20: 47584 ms against the 45000 ms cap).
#    The derived caps are what settled that: each tree's watchdog cap comes
#    from its own reference column in tests/gate_time_reference.txt, so an
#    engine that went exponential again on these shapes still sits past its
#    tree's cap, while the inputs are a quarter of the perf half's so the
#    routine legs pay for correctness only.
#  regex_redos_perf_{compile,run} — the timed half, registered only when
#    NLANG_PERF_TESTS=ON, i.e. on the tree the release sweep builds. The
#    bounded-time claim belongs there: it is about a wall-clock budget, and the
#    routine legs (Debug, ASan, IDE) would each pay minutes for it while their
#    own speed is not what the claim measures. The ctest CONFIGS test property
#    looked like the cheaper way to say "Release only", but it does not filter
#    for this generator — measured 2026-11-20, `ctest -C Debug` ran the
#    CONFIGS-Release entry and took 221.42 s — so the entries are simply absent
#    unless asked for, and the run command names the configuration:
#      cmake -S . -B <tree> -DNLANG_PERF_TESTS=ON …
#      ctest --test-dir <tree> -C Release -R "^regex_redos_perf"
#    Its caps are calibrated on the Release readings (see the fixture header:
#    1203 ms worst shape, 3096 ms scan, caps ~6.5x above), so the whole entry is
#    bounded by ~52 s of asserted work; an engine that ignores those caps
#    entirely is still killed, because the entry's watchdog cap derives from
#    its Release-column reference seconds in tests/gate_time_reference.txt.
add_test(NAME regex_redos_compile
    COMMAND ncc build
        ${PROJECT_SOURCE_DIR}/tests/e2e/stdlib_regex_redos.n
        -o ${CMAKE_BINARY_DIR}/e2e_out/regex_redos.ncu)
add_test(NAME regex_redos_run
    COMMAND nvm ${CMAKE_BINARY_DIR}/e2e_out/regex_redos.ncu)
set_tests_properties(regex_redos_run PROPERTIES
    DEPENDS regex_redos_compile)
if(NLANG_PERF_TESTS)
    add_test(NAME regex_redos_perf_compile
        COMMAND ncc build
            ${PROJECT_SOURCE_DIR}/tests/e2e/stdlib_regex_redos_perf.n
            -o ${CMAKE_BINARY_DIR}/e2e_out/regex_redos_perf.ncu)
    add_test(NAME regex_redos_perf_run
        COMMAND nvm ${CMAKE_BINARY_DIR}/e2e_out/regex_redos_perf.ncu)
    set_tests_properties(regex_redos_perf_run PROPERTIES
        DEPENDS regex_redos_perf_compile)
endif()

#--- Docs-pipeline unit tests (pytest) ---------------------------------------
#The nlang-docs subproject's pytest suite pins the linkcheck and offline-
#search rules; run it from the repo root exactly like the manual gate in
#the README. The PYTHONPATH here is belt-and-suspenders parity with the
#build invocation — the tests also add the package's src/ to sys.path
#themselves, so the suite works without either.
#pytest is not a mkdocs dependency, so a missing pytest must not fail the
#configure -- but the skip must say so: a silently absent entry is
#indistinguishable from a green one.
#v0.16.27 deferred-settlement item 2: the gate stands on its own option —
#the suite never needed mkdocs, only python+pytest and the built tools.
if(NLANG_BUILD_DOCS OR NLANG_DOCS_TESTS)
    #The probe covers the suite's full collection-time import surface:
    #four modules import yaml at module scope (spec clauses/structure/
    #version, tree parity), so a pytest-only machine would register a
    #gate that dies in collection — a visible skip is the honest state.
    execute_process(
        COMMAND ${NLANG_DOCS_PYTHON} -c "import pytest, yaml"
        RESULT_VARIABLE NLANG_DOCS_PYTEST_PROBE
        OUTPUT_QUIET ERROR_QUIET)
    if(NLANG_DOCS_PYTEST_PROBE EQUAL 0)
        add_test(NAME nlang_docs_pytest
            COMMAND ${CMAKE_COMMAND} -E env
                PYTHONPATH=${NLANG_DOCS_DIR}/src
                #Snippet-audit tests compile+run for real; the env hands
                #them this tree's tools (tests skip loudly without them).
                NLANG_NCC=$<TARGET_FILE:ncc>
                NLANG_NVM=$<TARGET_FILE:nvm>
                ${NLANG_DOCS_PYTHON} -m pytest ${NLANG_DOCS_DIR}/tests -q
            WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
    else()
        message(STATUS "nlang_docs_pytest skipped: pytest/pyyaml are not "
            "importable via '${NLANG_DOCS_PYTHON}' (pip install pytest "
            "pyyaml to enable)")
    endif()
elseif(NOT NLANG_DOCS_TESTS)
    #The skip must say so: a silently absent gate is indistinguishable
    #from a green one (same discipline as the pytest probe above).
    message(STATUS "nlang_docs_pytest skipped: NLANG_DOCS_TESTS=OFF")
endif()

#--- gate.sh selftest (bash) -------------------------------------------------
#The write-directory lock is a shell mechanism, so its pin is a shell test.
#bash is not a build requirement, so a machine without it loses one gate
#entry -- but the skip must say so, exactly like the pytest block above
#reports a missing pytest instead of silently dropping the entry.
#A file named "bash" in PATH is not yet a bash that can run this script:
#PATH may resolve to WSL's bash, or to a shell without the digest tool the
#lock key needs. Probe it with the print mode, which takes no lock and
#writes no file, so asking at configure time is cheap and side-effect free.
find_program(BASH_PROGRAM bash)
if(BASH_PROGRAM)
    execute_process(
        COMMAND ${BASH_PROGRAM} ${PROJECT_SOURCE_DIR}/tools/gate.sh
                --print-write-dirs --build ${PROJECT_SOURCE_DIR}
        RESULT_VARIABLE NLANG_GATE_BASH_PROBE
        OUTPUT_VARIABLE NLANG_GATE_BASH_OUT
        ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
    #An absent sha256sum leaves the key empty ("key  path ..." with two
    #spaces), so a non-empty hex run is what proves the tool is there.
    #[0-9a-f]+ rather than {16}: CMake's MATCHES does not support bounded
    #repetition at all (measured on CMake 3.25.2 -- the {16} form never
    #matches), and the exact 16-hex shape is A7's assertion to make.
    if(NLANG_GATE_BASH_PROBE EQUAL 0
            AND NLANG_GATE_BASH_OUT MATCHES "^key [0-9a-f]+ path ")
        add_test(NAME nlang_gate_selftest
            COMMAND ${BASH_PROGRAM} ${PROJECT_SOURCE_DIR}/tools/gate_selftest.sh
            WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
    else()
        message(STATUS "nlang_gate_selftest skipped: '${BASH_PROGRAM}' cannot "
            "print a write-directory key (needs bash with sha256sum and "
            "cygpath or realpath)")
    endif()
else()
    message(STATUS "nlang_gate_selftest skipped: bash not found in PATH")
endif()

# gate_time_check selftest: hermetic corpus for the reference timing
# guards (tools/gate_time_check.py). Stdlib only, so plain Python3
# suffices -- registering it through the pytest probe would drop the
# entry wherever pytest is absent (build-dev registers zero pytest
# entries), and the corpus must run in every configured tree.
if(Python3_FOUND)
    add_test(NAME gate_time_check_selftest
        COMMAND ${PYTHON3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tools/gate_time_check_test.py
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
else()
    message(STATUS "gate_time_check_selftest skipped: Python3 not found")
endif()

# gate_freshness selftest: hermetic corpus for the batch freshness
# preflight (tools/gate_freshness.py), registered the same way as the
# timing corpus -- plain Python3, every configured tree, no pytest
# probe to depend on.
if(Python3_FOUND)
    add_test(NAME gate_freshness_selftest
        COMMAND ${PYTHON3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tools/gate_freshness_test.py
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
else()
    message(STATUS "gate_freshness_selftest skipped: Python3 not found")
endif()

# Split-point analysis selftest (tools/stdlib_module_graph_test.py): the
# corpus behind every future stdlib split -- it pins the region set and the
# cross-reference matrix of the split modules, so a stdlib edit that moves a
# class between modules fails here rather than silently changing the next
# split point. Registered as plain Python3 (stdlib only) like the two corpora
# above, so it runs in every configured tree instead of only the pytest-capable
# ones; the script's own GATE verdict line is the entry's judgement.
if(Python3_FOUND)
    add_test(NAME stdlib_module_graph_selftest
        COMMAND ${PYTHON3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tools/stdlib_module_graph_test.py
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
else()
    message(STATUS "stdlib_module_graph_selftest skipped: Python3 not found")
endif()

# Split census selftest (tools/stdlib_split_census_test.py): the migration
# surface counter every split wave runs before and after its corpus
# migration -- the two-zero completion criterion and the real-tree homes
# guard are the regression net for stale spellings shipping (the http
# wave's C1 class). Same plain-Python3 registration and GATE-line verdict
# as the graph selftest above.
if(Python3_FOUND)
    add_test(NAME stdlib_split_census_selftest
        COMMAND ${PYTHON3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tools/stdlib_split_census_test.py
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
else()
    message(STATUS "stdlib_split_census_selftest skipped: Python3 not found")
endif()

# Whole-tree stdlib layout verdict (tools/stdlib_module_layout.py --tree):
# the three tree invariants -- import-acyclicity between module files, the
# EFFECTIVE per-file size cap, and no same-package top-level namesake --
# as one gate-checkable exit code. The graph/census selftests above pin
# their engines on live modules; this entry runs the tree sweep itself, so
# a split that introduces a namesake or an import cycle fails in every
# configured tree instead of waiting for a hand-run of the tool.
if(Python3_FOUND)
    add_test(NAME stdlib_layout_tree
        COMMAND ${PYTHON3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tools/stdlib_module_layout.py --tree
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
else()
    message(STATUS "stdlib_layout_tree skipped: Python3 not found")
endif()

# Layering guard (tools/layering_guard.py): the library DAG's include/CMake
# face per docs/dev/library_layering_design.md section 6, green ever since
# the nlang_core split sealed the compiler/vm boundary (task 6 of
# docs/dev/library_layering_plan.md); the entry ran pinned WILL_FAIL while
# the split was in flight. The selftest entry judges the fixture corpus
# under tests/fixtures/layering and is green from the start. Stdlib only,
# like the gate_time_check selftest above.
if(Python3_FOUND)
    add_test(NAME layering_guard
        COMMAND ${PYTHON3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tools/layering_guard.py
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
    add_test(NAME layering_guard_selftest
        COMMAND ${PYTHON3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tools/layering_guard.py
            --selftest
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
else()
    message(STATUS "layering_guard skipped: Python3 not found")
endif()

# gate_tier.sh assembly smoke (tools/gate_tier_test.py): drives the leg
# dispatch against a stub gate.sh in a sandbox, so it needs bash but no
# build tree and no lock to wait on (the stub replaces gate.sh). The probe
# variables come from the gate selftest block above: a bash that cannot
# print a write-directory key is not one this script can drive either.
# No ENVIRONMENT property here: the test pins its own child environment
# (the machine scale stays off the suite configuration, D-4).
if(Python3_FOUND)
    if(BASH_PROGRAM AND NLANG_GATE_BASH_PROBE EQUAL 0
            AND NLANG_GATE_BASH_OUT MATCHES "^key [0-9a-f]+ path ")
        add_test(NAME gate_tier_smoke
            COMMAND ${PYTHON3_EXECUTABLE}
                ${PROJECT_SOURCE_DIR}/tools/gate_tier_test.py
            WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
    else()
        message(STATUS "gate_tier_smoke skipped: bash missing or unable to "
            "print a write-directory key (the gate selftest message above "
            "names the cause)")
    endif()
else()
    message(STATUS "gate_tier_smoke skipped: Python3 not found")
endif()

# Derived-caps selftest (tools/gate_time_selftest.sh): reconfigures a scratch
# stub project over a stub reference table with the real emit-cmake generator
# and audits every stub entry's TIMEOUT from `ctest --show-only=json-v1`, so
# nothing compiles and the audit is independent of this tree's build state.
# The fixture configures nested CMake runs, so it must drive the same
# cmake/ctest/python trio this configure resolved rather than whatever PATH a
# later ctest invocation carries: the three paths ride the test environment
# (through the merge helper, keeping the wrapper's scratch TMP/TEMP intact).
# The bash probe guard mirrors the gate selftest block: PATH may resolve
# "bash" to WSL's bash, which cannot exec the Windows-path cmake/ctest pair
# handed to it here any more than it can drive gate.sh.
if(BASH_PROGRAM AND Python3_FOUND
        AND NLANG_GATE_BASH_PROBE EQUAL 0
        AND NLANG_GATE_BASH_OUT MATCHES "^key [0-9a-f]+ path ")
    add_test(NAME nlang_gate_time_selftest
        COMMAND ${BASH_PROGRAM}
            ${PROJECT_SOURCE_DIR}/tools/gate_time_selftest.sh
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
    # The env-merge probe audits the registrations of THIS configure's
    # tree (D-12 item 2), so the tree path and its scratch root ride the
    # same channel as the toolchain trio: the probe's expectation is the
    # very string this configure stamped into every entry, not a guess.
    nlang_test_env(nlang_gate_time_selftest
        NLANG_GATE_CMAKE=${CMAKE_COMMAND}
        NLANG_GATE_CTEST=${CMAKE_CTEST_COMMAND}
        NLANG_GATE_PYTHON=${Python3_EXECUTABLE}
        NLANG_GATE_PROD_TREE=${CMAKE_BINARY_DIR}
        NLANG_GATE_SCRATCH_ROOT=${NLANG_TEST_SCRATCH_ROOT})
else()
    message(STATUS "nlang_gate_time_selftest skipped: bash or Python3 "
        "unavailable (the gate selftest messages above name the bash cause)")
endif()

# In-process VM tests resolve the stdlib native modules through the
# loader's build-tree fallback (NativeLibraryLoader walks up from the test
# exe to <build>/native/<config>, the single authoritative module output).
# No copies land in tests/<config> anymore; the fallback, not an exe-dir
# copy, is what satisfies native lookups the host never asked for.


# --- Embedding API tests (spec: 2026-10-08-nlang-embedded-host-api) ---
add_executable(test_embed
    test_embed/test_embed.cpp
)
#Marshalling.h is a src/embed internal header: the marshalling layer has
#no public-API observability without a VM, so this test reaches it
#directly (test_nculinker PRIVATE-includes src/vm the same way).
target_include_directories(test_embed
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/embed
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_embed
    PRIVATE
        nlang_embed
)
add_test(NAME embed_value_tests COMMAND test_embed)

#Embedding fixtures: real ncc output (build-time, mylib pattern). The
#value/hostfns/containers fixtures are pure computation; io_demo imports
#the stdlib io module and pulls in the nlang_stdlib_package edge below.
set(embed_fixture_dir ${CMAKE_BINARY_DIR}/embed_fixtures)
add_custom_target(nlang_embed_fixtures ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory ${embed_fixture_dir}
    COMMAND $<TARGET_FILE:ncc> build
        ${PROJECT_SOURCE_DIR}/tests/fixtures/embed/values_demo.n
        -o ${embed_fixture_dir}/values_demo.ncu
    COMMAND $<TARGET_FILE:ncc> build
        ${PROJECT_SOURCE_DIR}/tests/fixtures/embed/hostfns.n
        -o ${embed_fixture_dir}/hostfns.ncu
    #Library form of the host-function fixture (no main): importing
    #tests use it — Layer 6 forbids importing a main-defining module,
    #while the v1 load() entry contract keeps main() in hostfns.n.
    COMMAND $<TARGET_FILE:ncc> build
        ${PROJECT_SOURCE_DIR}/tests/fixtures/embed/hostfns_lib.n
        -o ${embed_fixture_dir}/hostfns_lib.ncu
    COMMAND $<TARGET_FILE:ncc> build
        ${PROJECT_SOURCE_DIR}/tests/fixtures/embed/containers_demo.n
        -o ${embed_fixture_dir}/containers_demo.ncu
    COMMAND $<TARGET_FILE:ncc> build
        ${PROJECT_SOURCE_DIR}/tests/fixtures/embed/io_demo.n
        -o ${embed_fixture_dir}/io_demo.ncu
    COMMAND $<TARGET_FILE:ncc> build
        ${PROJECT_SOURCE_DIR}/tests/fixtures/embed/math.n
        -o ${embed_fixture_dir}/math.ncu
    # v0.13.23 D-5: the catch-filter host-window fixture — guarded()'s
    # filter parks (thread.sleep), which a host call() window rejects.
    COMMAND $<TARGET_FILE:ncc> build
        ${PROJECT_SOURCE_DIR}/tests/fixtures/embed/filter_demo.n
        -o ${embed_fixture_dir}/filter_demo.ncu
    DEPENDS ncc
    VERBATIM)
#io_demo imports the stdlib io module: ncc resolves it against the
#build-tree stdlib copy, so the package must be packed before this
#target builds (fresh-tree targeted builds included).
add_dependencies(nlang_embed_fixtures nlang_stdlib_package)

add_executable(test_embed_vm
    test_embed/test_embed_vm.cpp
)
target_include_directories(test_embed_vm
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/vm
        ${PROJECT_SOURCE_DIR}/src/core
        ${PROJECT_SOURCE_DIR}/src/embed
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_embed_vm
    PRIVATE
        nlang_vm
        nlang_core
        nlang_runtime
        nlang_embed
)
target_compile_definitions(test_embed_vm
    PRIVATE EMBED_VALUES_NCU="${embed_fixture_dir}/values_demo.ncu")
add_dependencies(test_embed_vm nlang_embed_fixtures)
add_test(NAME embed_vm_tests COMMAND test_embed_vm)

add_executable(test_embed_api
    test_embed/test_embed_api.cpp
)
target_link_libraries(test_embed_api
    PRIVATE
        nlang_embed
)
target_compile_definitions(test_embed_api
    PRIVATE
        EMBED_VALUES_NCU="${embed_fixture_dir}/values_demo.ncu"
        EMBED_HOSTFNS_NCU="${embed_fixture_dir}/hostfns.ncu"
        EMBED_CONTAINERS_NCU="${embed_fixture_dir}/containers_demo.ncu"
        EMBED_IO_NCU="${embed_fixture_dir}/io_demo.ncu"
        EMBED_MATH_NCU="${embed_fixture_dir}/math.ncu"
        EMBED_FILTERDEMO_NCU="${embed_fixture_dir}/filter_demo.ncu"
        NLANG_TEST_STDLIB_DIR="${NLANG_TEST_STDLIB_DIR}")
add_dependencies(test_embed_api nlang_embed_fixtures)
add_test(NAME embed_api_tests COMMAND test_embed_api)

#Embedding source-entry tests (spec: 2026-10-15-embedding-source-entry).
#Deployed-stdlib fixture: one host-specified directory in the full
#deployment shape -- stdlib declaration sources + the per-domain stdlib
#packages + native DLLs -- so import discovery, closure loading and
#native resolution all resolve from addImportDir dirs (the ONE-list
#contract). No DLL copies land next to the test exes anymore (the copy
#target is gone), but the loader's build-tree fallback still rescues a
#load if the AddNativeSearchDir wiring regresses -- the wiring is
#exercised (the happy path proves host dirs resolve first), not
#absence-probed.
set(embed_deploy_dir ${CMAKE_BINARY_DIR}/embed_deploy)
#copy_directory never deletes: the monolithic package an older build
#left here outlives its removal from the stdlib dir, and in the loader's
#filename order it shadows the domain packages sorting after it (system,
#tensor, url, web). The build-tree target clears the same two files.
add_custom_target(nlang_embed_deploy ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory
                ${NLANG_TEST_STDLIB_DIR} ${embed_deploy_dir}
    COMMAND ${CMAKE_COMMAND} -E remove
                ${embed_deploy_dir}/stdlib.npkg
                ${embed_deploy_dir}/stdlib.nproj
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:nlang_io>
                $<TARGET_FILE:nlang_math>
                $<TARGET_FILE:nlang_fs>
                $<TARGET_FILE:nlang_system>
                $<TARGET_FILE:nlang_net>
                $<TARGET_FILE:nlang_gzip>
                ${embed_deploy_dir}
    DEPENDS nlang_stdlib_package nlang_io nlang_math nlang_fs nlang_system nlang_net nlang_gzip
    VERBATIM)

add_executable(test_embed_source
    test_embed/test_embed_source.cpp
)
target_include_directories(test_embed_source
    PRIVATE
        ${PROJECT_SOURCE_DIR}/src/embed
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(test_embed_source
    PRIVATE
        nlang_embed
)
target_compile_definitions(test_embed_source
    PRIVATE
        EMBED_DEPLOY_DIR="${embed_deploy_dir}"
        EMBED_FIXTURE_DIR="${embed_fixture_dir}"
        EMBED_FIXTURE_SRC_DIR="${PROJECT_SOURCE_DIR}/tests/fixtures/embed"
        EMBED_IO_NCU="${embed_fixture_dir}/io_demo.ncu")
add_dependencies(test_embed_source nlang_embed_fixtures nlang_embed_deploy)
add_test(NAME embed_source_tests COMMAND test_embed_source)

#Embedding example smoke: run a stdlib-importing script through
#examples/embed_host and assert the redirected output (Task 11).
if(Python3_FOUND)
    add_test(NAME embed_host_smoke
        COMMAND ${Python3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tests/e2e/run_embed_host.py
            $<TARGET_FILE:embed_host>
            $<TARGET_FILE:ncc>
            ${NLANG_TEST_STDLIB_DIR}
            $<TARGET_FILE:nlang_io>
            $<TARGET_FILE:nlang_system>
            $<TARGET_FILE:nlang_gzip>)
endif()


#Same-name same-arity type overloads across user units (the tensor
#elementwise shape in plain project code): the shadow-registered
#producer index single-selects each call's own record. The fixture
#self-checks all three overloads before printing 42.
add_test(NAME proj_user_overload_compile
    COMMAND ncc build -p
        ${PROJECT_SOURCE_DIR}/tests/e2e/proj_user_overload/proj_user_overload.nproj
        -o ${CMAKE_BINARY_DIR}/e2e_out/proj_user_overload.npkg)
add_test(NAME proj_user_overload_run
    COMMAND nvm ${CMAKE_BINARY_DIR}/e2e_out/proj_user_overload.npkg)
set_tests_properties(proj_user_overload_run PROPERTIES
    DEPENDS proj_user_overload_compile
    PASS_REGULAR_EXPRESSION "42")

add_executable(test_verification_goals verification/test_goals.cpp)
target_include_directories(test_verification_goals PRIVATE ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(test_verification_goals PRIVATE nlang_compiler nlang_core nlang_runtime nlang_langservice)
add_test(NAME verification_goals_tests COMMAND test_verification_goals
    ${CMAKE_CURRENT_SOURCE_DIR}/verification/goals.n ${PROJECT_BINARY_DIR}/stdlib)

add_executable(test_solver_protocol verification/solver_protocol.cpp)
add_executable(test_verification_solver verification/test_solver.cpp verification/test_audit.cpp)
target_include_directories(test_verification_solver PRIVATE
    ${PROJECT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/src/compiler/verification)
target_link_libraries(test_verification_solver PRIVATE
    nlang_compiler nlang_core nlang_runtime nlang_langservice)
add_dependencies(test_verification_solver test_solver_protocol)
if(Python3_FOUND)
    add_test(NAME verification_solver_tests COMMAND ${PYTHON3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/verification/check_solver.py
        $<TARGET_FILE:test_verification_solver> $<TARGET_FILE:test_solver_protocol>
        ${PROJECT_BINARY_DIR}/stdlib)
endif()

# ASan runtime provisioning (see the root CMakeLists): one sweep covers
# this directory's executable targets.
_nlang_sweep_asan_runtime("${CMAKE_CURRENT_SOURCE_DIR}")

# Native tensor kernel unit tests: the same object set that ships inside
# nlang_tensor.dll, driven tier-by-tier through NLANG_TENSOR_TIER ctest
# entries (scalar / sse2 / avx2 — the avx2 entry skips itself when the
# host CPU cannot execute the forced tier).
add_executable(test_native_tensor
    test_native_tensor/main.cpp
    test_native_tensor/TestVecMath.cpp
    test_native_tensor/TestMatMul.cpp
    test_native_tensor/TestElementwise.cpp
    test_native_tensor/TestReduce.cpp
    test_native_tensor/TestReduceStrided.cpp
    test_native_tensor/TestExtremeFolds.cpp
    test_native_tensor/TestStreamHandle.cpp
)
target_link_libraries(test_native_tensor PRIVATE nlang_tensor_kernels)
#backend_descriptor.h is the plugin-contract header the stream-handle
#encoding lives in (header-only: the unit rides its inline helpers).
target_include_directories(test_native_tensor PRIVATE
    ${PROJECT_SOURCE_DIR}/include
    ${PROJECT_SOURCE_DIR}/src/native/tensor
    ${PROJECT_SOURCE_DIR}/src/native/tensor_cuda)
add_test(NAME native_tensor_scalar COMMAND test_native_tensor)
nlang_test_env(native_tensor_scalar NLANG_TENSOR_TIER=scalar)
add_test(NAME native_tensor_sse2 COMMAND test_native_tensor)
nlang_test_env(native_tensor_sse2 NLANG_TENSOR_TIER=sse2)
add_test(NAME native_tensor_avx2 COMMAND test_native_tensor)
nlang_test_env(native_tensor_avx2 NLANG_TENSOR_TIER=avx2)

# fs native unit tests: the bridge from a <filesystem> timestamp to Unix epoch
# milliseconds (src/native/fs/FileTimeEpoch.h) that fs.modifiedTimeMs answers
# with. Both clock samples are injected, so the millisecond arithmetic is
# pinned to one right answer on any machine — the property an e2e corpus
# cannot pin, because a real file's timestamp granularity is not its own to
# control.
add_executable(test_native_fs
    test_native_fs/test_file_time_epoch.cpp
)
target_include_directories(test_native_fs PRIVATE
    ${PROJECT_SOURCE_DIR}/include
    ${PROJECT_SOURCE_DIR}/src/native/fs
)
add_test(NAME native_fs_tests COMMAND test_native_fs)

#--- e2e runner unit tests (pytest) ------------------------------------------
#The runner's environment-gating logic (env_gates.txt parse + the pure
#skip decision): pure python, probes injected, no subprocesses.
execute_process(
    COMMAND ${NLANG_DOCS_PYTHON} -c "import pytest"
    RESULT_VARIABLE NLANG_RUNNER_PYTEST_PROBE
    OUTPUT_QUIET ERROR_QUIET)
if(NLANG_RUNNER_PYTEST_PROBE EQUAL 0)
    add_test(NAME e2e_runner_env_gate
        COMMAND ${NLANG_DOCS_PYTHON} -m pytest
            ${PROJECT_SOURCE_DIR}/tests/e2e/test_runner_env_gate.py -q
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/tests/e2e)
else()
    message(STATUS "e2e_runner_env_gate skipped: pytest is not importable "
        "via '${NLANG_DOCS_PYTHON}' (pip install pytest to enable)")
endif()

#The runner's scratch namespace (NLANG_E2E_SCRATCH_TAG): the path geometry
#that keeps concurrent shards out of each other's scratch dirs, plus the
#teardown containment check (one real subprocess per tagged run).
if(NLANG_RUNNER_PYTEST_PROBE EQUAL 0)
    add_test(NAME e2e_runner_scratch_isolation
        COMMAND ${NLANG_DOCS_PYTHON} -m pytest
            ${PROJECT_SOURCE_DIR}/tests/e2e/test_runner_scratch_isolation.py -q
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/tests/e2e)
else()
    message(STATUS "e2e_runner_scratch_isolation skipped: pytest is not "
        "importable via '${NLANG_DOCS_PYTHON}' (pip install pytest to enable)")
endif()

#The runner's per-entry timing rows: a TIME row after every PASS/FAIL
#verdict line plus the --record-out MEASURE rows (the gate-time reference
#recorder's only e2e input). One real runner subprocess over stub .cmd
#tools laid out like a build root pins the row shapes end to end.
if(NLANG_RUNNER_PYTEST_PROBE EQUAL 0)
    add_test(NAME e2e_runner_timing_gate
        COMMAND ${NLANG_DOCS_PYTHON} -m pytest
            ${PROJECT_SOURCE_DIR}/tests/e2e/test_runner_timing_gate.py -q
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/tests/e2e)
else()
    message(STATUS "e2e_runner_timing_gate skipped: pytest is not "
        "importable via '${NLANG_DOCS_PYTHON}' (pip install pytest to enable)")
endif()

#The runner's stale-artifact refusal, package half: the generated
#projects name the package set, and a missing or stale package refuses
#the run by name. In-process over placeholder files (the guard only
#stats the tools) with stamps pinned -- no runner subprocess, no sleeping.
if(NLANG_RUNNER_PYTEST_PROBE EQUAL 0)
    add_test(NAME e2e_runner_package_guard
        COMMAND ${NLANG_DOCS_PYTHON} -m pytest
            ${PROJECT_SOURCE_DIR}/tests/e2e/test_runner_package_guard.py -q
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/tests/e2e)
else()
    message(STATUS "e2e_runner_package_guard skipped: pytest is not "
        "importable via '${NLANG_DOCS_PYTHON}' (pip install pytest to enable)")
endif()

#Roadmap test-debt closure: three tool self-test corpora that ran only
#by hand register as ctest entries (the manifest entry is part of the
#completion definition — the 0.14.8 orphan-corpora lesson). Each is a
#plain python corpus over stub fixtures: no build state, no bash.
if(Python3_FOUND)
    add_test(NAME tier_coverage_check_selftest
        COMMAND ${PYTHON3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tools/tier_coverage_check_test.py
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/tools)
    add_test(NAME e2e_shard_selftest
        COMMAND ${PYTHON3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tools/e2e_shard_test.py
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/tools)
    add_test(NAME test_impact_selftest
        COMMAND ${PYTHON3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tools/test_impact_test.py
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/tools)
    add_test(NAME source_size_guard_selftest
        COMMAND ${PYTHON3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tools/source_size_guard/check_source_size_test.py
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/tools/source_size_guard)
    #Orphan-corpus guard (same lesson, third recurrence at the 0.14.19
    #split pins): every tests/e2e corpus must ride the manifest or an
    #explicit ctest-channel exemption, or it silently never runs.
    add_test(NAME e2e_registration_check
        COMMAND ${PYTHON3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tools/e2e_registration_check.py
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/tools)
    add_test(NAME e2e_registration_check_selftest
        COMMAND ${PYTHON3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tools/e2e_registration_check.py
            --selftest
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/tools)
endif()

#The runner's stale-artifact refusal, tool half: the input set is the
#sources the repository declares as its own, so a git-ignored generated
#file (the shared in-source parser dir, re-emitted by whichever tree was
#built last) cannot condemn a tool that does not consume it, while a human
#edit -- tracked or not yet added -- still must. One scratch repository
#per case; skipped cases are the ones git answers for.
if(NLANG_RUNNER_PYTEST_PROBE EQUAL 0)
    add_test(NAME e2e_runner_stale_tool_inputs
        COMMAND ${NLANG_DOCS_PYTHON} -m pytest
            ${PROJECT_SOURCE_DIR}/tests/e2e/test_runner_stale_tool_inputs.py -q
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/tests/e2e)
else()
    message(STATUS "e2e_runner_stale_tool_inputs skipped: pytest is not "
        "importable via '${NLANG_DOCS_PYTHON}' (pip install pytest to enable)")
endif()

#What the runner records when a compile leaves no artifact: the compiler's
#exit code and the head of its stderr on the "compilation failed" verdict
#line -- the verdict line is the only record a gate leg keeps, and without
#them a rejected source and a compiler that died are indistinguishable --
#plus one verdict per entry when a compile is killed at its derived cap.
#Driven in-process over stub .cmd tools, so the text that has to reach the
#log is the stub compiler's own, not the fixture's.
if(NLANG_RUNNER_PYTEST_PROBE EQUAL 0)
    add_test(NAME e2e_runner_failure_detail
        COMMAND ${NLANG_DOCS_PYTHON} -m pytest
            ${PROJECT_SOURCE_DIR}/tests/e2e/test_runner_failure_detail.py -q
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/tests/e2e)
else()
    message(STATUS "e2e_runner_failure_detail skipped: pytest is not "
        "importable via '${NLANG_DOCS_PYTHON}' (pip install pytest to enable)")
endif()

#v0.15.2 contract checker (offline arm): the ordinary-build name/type
#checks over @requires/@ensures/@assert sources — ncc compile/reject
#over the valid program and the 27 invalid shapes, no solver anywhere.
#The Z3-dependent arms (check.py/check_runtime.py) stay manual: a gate
#leg must not require a solver install. Wired as a ctest entry so a
#regression that silently accepts an invalid contract shape reddens a
#gate (the C1 final-review Low-5 gap).
if(Python3_FOUND)
    add_test(NAME contracts_checker_offline
        COMMAND ${Python3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tests/verification/check_contracts.py
            $<TARGET_FILE:ncc>
            $<TARGET_FILE:nvm>
            $<TARGET_FILE:ndisasm>
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/tests/verification)
endif()

#v0.16.20 verification checks registered as ctest entries (plan
#docs/dev/verification/v01620_gate_plan.md). run_check.py supplies the
#script's own argv and locates Z3 (NLANG_Z3, the interpreter's
#dir/Scripts/bin, PATH); a miss exits 77 and SKIP_RETURN_CODE marks the
#entry skipped, never passed. Each entry names one script; the tools it
#needs are passed explicitly so the gate's build step supplies them.
if(Python3_FOUND)
    function(nlang_verification_check name script)
        cmake_parse_arguments(VC "" "NCC;NVM;NLANG_IO;STDLIB" "" ${ARGN})
        set(command ${Python3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tests/verification/run_check.py ${script})
        if(VC_NCC)
            list(APPEND command --ncc "${VC_NCC}")
        endif()
        if(VC_NVM)
            list(APPEND command --nvm "${VC_NVM}")
        endif()
        if(VC_NLANG_IO)
            list(APPEND command --nlang-io "${VC_NLANG_IO}")
        endif()
        if(VC_STDLIB)
            list(APPEND command --stdlib "${VC_STDLIB}")
        endif()
        add_test(NAME ${name} COMMAND ${command})
        set_tests_properties(${name} PROPERTIES
            SKIP_RETURN_CODE 77
            WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
    endfunction()

    nlang_verification_check(verification_check_tests check.py)
    nlang_verification_check(verification_arrays_tests check_arrays.py
        NCC $<TARGET_FILE:ncc> NVM $<TARGET_FILE:nvm>)
    nlang_verification_check(verification_cli_tests check_cli.py
        NCC $<TARGET_FILE:ncc>)
    nlang_verification_check(verification_boundaries_tests check_boundaries.py
        NCC $<TARGET_FILE:ncc> NVM $<TARGET_FILE:nvm>)
    nlang_verification_check(verification_classes_tests check_classes.py
        NCC $<TARGET_FILE:ncc>)
    nlang_verification_check(verification_shared_arrays_tests check_shared_arrays.py
        NCC $<TARGET_FILE:ncc>)
    nlang_verification_check(verification_audit_tests check_audit.py
        NCC $<TARGET_FILE:ncc> NVM $<TARGET_FILE:nvm>)
    nlang_verification_check(verification_io_host_tests check_io_host.py
        NCC $<TARGET_FILE:ncc> NVM $<TARGET_FILE:nvm>
        NLANG_IO $<TARGET_FILE:nlang_io> STDLIB ${PROJECT_BINARY_DIR}/stdlib)
    nlang_verification_check(verification_loops_tests check_loops.py
        NCC $<TARGET_FILE:ncc>)
    nlang_verification_check(verification_mutex_tests check_mutex.py
        NCC $<TARGET_FILE:ncc>)
    nlang_verification_check(verification_callbacks_tests check_callbacks.py
        NCC $<TARGET_FILE:ncc>)
    nlang_verification_check(verification_preview_tests check_preview.py
        NCC $<TARGET_FILE:ncc>)
    nlang_verification_check(verification_pilot_tests check_pilot.py
        NCC $<TARGET_FILE:ncc> NVM $<TARGET_FILE:nvm>)
    nlang_verification_check(verification_exits_tests check_exits.py
        NCC $<TARGET_FILE:ncc>)
    nlang_verification_check(verification_reports_tests check_reports.py
        NCC $<TARGET_FILE:ncc> NVM $<TARGET_FILE:nvm>)
    nlang_verification_check(verification_runtime_tests check_runtime.py
        NCC $<TARGET_FILE:ncc> NVM $<TARGET_FILE:nvm>)
    nlang_verification_check(verification_impact_tests check_impact.py
        NCC $<TARGET_FILE:ncc>)
    nlang_verification_check(verification_differential_tests check_differential.py
        NCC $<TARGET_FILE:ncc> NVM $<TARGET_FILE:nvm>)
    nlang_verification_check(verification_interfaces_tests check_interfaces.py
        NCC $<TARGET_FILE:ncc>)
    nlang_verification_check(verification_project_tests check_project.py
        NCC $<TARGET_FILE:ncc>)
    nlang_verification_check(verification_counterexample_tests check_counterexample.py
        NCC $<TARGET_FILE:ncc> NVM $<TARGET_FILE:nvm>)
    nlang_verification_check(verification_effects_tests check_effects.py
        NCC $<TARGET_FILE:ncc>)
    nlang_verification_check(verification_acceptance_tests check_acceptance.py
        NCC $<TARGET_FILE:ncc> NVM $<TARGET_FILE:nvm>)
endif()
