#!/usr/bin/env bash
# wsl_linux_check.sh -- the Linux/WSL verification leg in T0 shape:
# configure (Debug, tests on, docs off) -> full build -> full ctest ->
# full cpu e2e. One leg, four verdict lines, non-zero exit on any red.
#
# Runs inside the WSL distro; the canonical Windows-side invocation is:
#   WSL_UTF8=1 wsl.exe -d Ubuntu-22.04 -- bash -lc 'bash <repo>/tools/wsl_linux_check.sh'
# (repo tools scripts carry no exec bit, matching the 100644 house style)
#
# bash -lc caveat: the interactive guard at the top of ~/.bashrc returns
# before the conda block, so nothing under /opt/miniconda3 is on PATH
# here. Every interpreter is therefore addressed by absolute path; the
# overrides below exist for machines whose layout differs.
#   NLANG_WSL_CMAKE   cmake binary     (default /usr/bin/cmake)
#   NLANG_WSL_PYTHON  gate interpreter (default /opt/miniconda3/envs/nlang/bin/python)
#   NLANG_WSL_BUILD   build directory  (default <repo>/build-dbg)
# The backend env var NLANG_E2E_TENSOR_BACKEND rides through to the e2e
# runner unchanged (default cpu; the cuda plugin is not built here).
set -u

script_dir="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$script_dir/.." && pwd)"

cmake_bin="${NLANG_WSL_CMAKE:-/usr/bin/cmake}"
python_bin="${NLANG_WSL_PYTHON:-/opt/miniconda3/envs/nlang/bin/python}"
build_dir="${NLANG_WSL_BUILD:-$root/build-dbg}"
e2e_backend="${NLANG_E2E_TENSOR_BACKEND:-cpu}"
log_dir="$root/temp"
mkdir -p "$log_dir"
worst=0

verdict() {
    local leg="$1" rc="$2"
    if [ "$rc" -eq 0 ]; then
        echo "GATE wsl-$leg: PASS"
    else
        echo "GATE wsl-$leg: FAIL (rc=$rc)"
        worst=1
    fi
}

#Configure only when the build directory has no generator state yet; an
#existing tree keeps its cache (re-running this script is incremental).
#Flex/Bison are deliberately NOT pinned: PATH discovery works since the
#CMakeLists fix, so a missing tool keeps failing loudly at configure.
if [ ! -f "$build_dir/build.ninja" ]; then
    "$cmake_bin" -S "$root" -B "$build_dir" -G Ninja \
        -DCMAKE_BUILD_TYPE=Debug \
        -DNLANG_BUILD_TESTS=ON \
        -DNLANG_BUILD_DOCS=OFF \
        -DPython3_EXECUTABLE="$python_bin" \
        >"$log_dir/wsl_configure.log" 2>&1
    cfg_rc=$?
    verdict configure "$cfg_rc"
    if [ "$cfg_rc" -ne 0 ]; then
        tail -8 "$log_dir/wsl_configure.log"
        exit "$worst"
    fi
else
    echo "GATE wsl-configure: SKIP (existing build tree)"
fi

"$cmake_bin" --build "$build_dir" >"$log_dir/wsl_build.log" 2>&1
verdict build $?
if [ "$worst" -ne 0 ]; then
    tail -8 "$log_dir/wsl_build.log"
    exit "$worst"
fi

(cd "$build_dir" && ctest --output-on-failure) >"$log_dir/wsl_ctest.log" 2>&1
verdict ctest $?
grep -E "% tests passed" "$log_dir/wsl_ctest.log" | tail -1
if [ "$worst" -ne 0 ]; then
    grep "The following tests FAILED" -A 20 "$log_dir/wsl_ctest.log" | head -24
    exit "$worst"
fi

(cd "$root" && NLANG_E2E_TENSOR_BACKEND="$e2e_backend" "$python_bin" -I \
    tests/e2e/run_e2e_tests.py \
    "$build_dir/src/tools/ncc/ncc" \
    "$build_dir/src/tools/nvm/nvm" \
    "$build_dir/src/tools/ndb/ndb" \
    --config=Debug --timeout=120) >"$log_dir/wsl_e2e.log" 2>&1
verdict e2e $?
tail -2 "$log_dir/wsl_e2e.log"

exit "$worst"
