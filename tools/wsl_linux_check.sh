#!/usr/bin/env bash
# wsl_linux_check.sh -- the Linux/WSL verification leg in T0 shape:
# configure (Debug, tests on, docs off) -> full build -> full ctest ->
# full cpu e2e. One leg, four verdict lines, non-zero exit on any red.
#
# Runs inside the WSL distro; the canonical Windows-side invocation is:
#   WSL_UTF8=1 wsl.exe -d Ubuntu-24.04 -- bash -lc 'bash <repo>/tools/wsl_linux_check.sh; echo RC=$? > <repo>/wsl_check.rc'
# (the exit code lands in a FILE: wsl.exe wraps three shells deep and
#  pipes/$? lose it — the caller reads wsl_check.rc, never $?)
# (repo tools scripts carry no exec bit, matching the 100644 house style)
#
# bash -lc caveat: the interactive guard at the top of ~/.bashrc returns
# before the conda block, so nothing under /opt/miniconda3 is on PATH
# here. Every interpreter is therefore addressed by absolute path; the
# overrides below exist for machines whose layout differs.
#   NLANG_WSL_CMAKE     cmake binary     (default /usr/bin/cmake)
#   NLANG_WSL_PYTHON    gate interpreter (default /opt/miniconda3/envs/nlang/bin/python)
#   NLANG_WSL_BUILD     build directory  (default <repo>/build-dbg)
#   NLANG_WSL_CUDA_ROOT CUDA toolkit root (default /usr/local/cuda-12.3)
# The backend env var NLANG_E2E_TENSOR_BACKEND rides through to the e2e
# runner unchanged (default cpu). When the CUDA toolkit exists, a fifth
# leg builds the device plugin, probes the GPU and runs the cuda
# double-run corpus; a missing toolkit or device is a SKIP, not a FAIL.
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
    tools/e2e_shard.py run \
    --ncc "$build_dir/src/tools/ncc/ncc" \
    --nvm "$build_dir/src/tools/nvm/nvm" \
    --ndb "$build_dir/src/tools/ndb/ndb" \
    --shards 4 --config=Debug --timeout=120 \
    --work-dir "$build_dir/e2e_shards") >"$log_dir/wsl_e2e.log" 2>&1
verdict e2e $?
tail -2 "$log_dir/wsl_e2e.log"
if [ "$worst" -ne 0 ] && [ -d "$build_dir/e2e_shards" ]; then
    #The tool's console carries the rc lines and the GATE; the leg
    #logs hold the per-entry story (Results counts, failure names,
    #startup guards). On a red e2e leg surface them here so the
    #caller sees the cause without fishing the work dir.
    grep -hE "^Results:|^Failures:|^  \S+: " \
        "$build_dir/e2e_shards"/*.log 2>/dev/null | head -40
fi

# --- optional cuda leg ----------------------------------------------------
#Runs only when a CUDA toolkit exists (NLANG_WSL_CUDA_ROOT, default
#/usr/local/cuda-12.3): plugin build + device probe + the cuda
#double-run corpus, mirroring tools/gate_cuda_tree.sh semantics. An
#absent toolkit or a dead device backend is a SKIP, not a FAIL — the
#leg stays honest on machines without the hardware.
cuda_root="${NLANG_WSL_CUDA_ROOT:-/usr/local/cuda-12.3}"
if [ ! -x "$cuda_root/bin/nvcc" ]; then
    echo "GATE wsl-cuda: SKIP (no CUDA toolkit at $cuda_root)"
    #The cache var is sticky by design: a toolkit that vanished (upgrade,
    #removal) must not leave the shared tree building against a dead nvcc
    #path. Purge a NON-EMPTY cached value so the next run starts clean;
    #the empty entry that every configure re-creates is harmless (the
    #plugin target simply skips) and must not keep triggering purges.
    if grep -q '^NLANG_CUDA_ROOT:PATH=.' "$build_dir/CMakeCache.txt" 2>/dev/null; then
        "$cmake_bin" -S "$root" -B "$build_dir" -UNLANG_CUDA_ROOT \
            >"$log_dir/wsl_cuda_purge.log" 2>&1 \
            || echo "wsl-cuda: cache purge failed; wipe $build_dir manually"
    fi
else
    "$cmake_bin" -S "$root" -B "$build_dir" \
        -DNLANG_CUDA_ROOT="$cuda_root" \
        >"$log_dir/wsl_cuda_configure.log" 2>&1
    cuda_cfg_rc=$?
    if [ "$cuda_cfg_rc" -ne 0 ]; then
        echo "GATE wsl-cuda: FAIL (configure rc=$cuda_cfg_rc)"
        tail -8 "$log_dir/wsl_cuda_configure.log"
        worst=1
    else
        "$cmake_bin" --build "$build_dir" \
            >"$log_dir/wsl_cuda_build.log" 2>&1
        cuda_build_rc=$?
        if [ "$cuda_build_rc" -ne 0 ]; then
            echo "GATE wsl-cuda: FAIL (build rc=$cuda_build_rc)"
            tail -8 "$log_dir/wsl_cuda_build.log"
            worst=1
        else
            probe_src="$log_dir/_wsl_cuda_probe.n"
            cat > "$probe_src" << 'EOF'
import io;
import tensor;

int main() {
    float[] a = float[4];
    if (tensor.backend() != "cuda") return 1;
    if (tensor.sum(a) != 0) return 1;
    return 0;
}
EOF
            probe_ncu="${probe_src%.n}.ncu"
            rm -f "$probe_ncu"
            ( cd "$log_dir" && "$build_dir/src/tools/ncc/ncc" build \
                "$(basename "$probe_src")" \
                >"$log_dir/wsl_cuda_probe_compile.log" 2>&1 )
            #A dead device is a SKIP (the leg stays honest on machines
            #without the hardware), but a failed compile is a FAIL: it
            #means the cuda-enabled build broke the compiler.
            if [ ! -f "$probe_ncu" ]; then
                echo "GATE wsl-cuda: FAIL (probe did not compile)"
                tail -8 "$log_dir/wsl_cuda_probe_compile.log"
                worst=1
            else
                ( cd "$log_dir" && NLANG_TENSOR_BACKEND=cuda \
                    "$build_dir/src/tools/nvm/nvm" "$(basename "$probe_ncu")" \
                    >"$log_dir/wsl_cuda_probe.log" 2>&1 )
                probe_rc=$?
                if [ "$probe_rc" -ne 0 ]; then
                    echo "GATE wsl-cuda: SKIP (no working cuda device backend: rc=$probe_rc)"
                    tail -2 "$log_dir/wsl_cuda_probe.log"
                else
                    ( cd "$root" && NLANG_E2E_TENSOR_BACKEND=cuda \
                        NLANG_E2E_MANIFEST="$root/tools/e2e_cuda_double_run.txt" \
                        "$python_bin" -I tests/e2e/run_e2e_tests.py \
                        "$build_dir/src/tools/ncc/ncc" \
                        "$build_dir/src/tools/nvm/nvm" \
                        "$build_dir/src/tools/ndb/ndb" \
                        --config=Debug --timeout=120 ) \
                        >"$log_dir/wsl_cuda_e2e.log" 2>&1
                    cuda_e2e_rc=$?
                    if [ "$cuda_e2e_rc" -eq 0 ]; then
                        echo "GATE wsl-cuda: PASS"
                        grep -E "Results" "$log_dir/wsl_cuda_e2e.log" | tail -1
                    else
                        echo "GATE wsl-cuda: FAIL rc=$cuda_e2e_rc"
                        grep -E "^FAIL" "$log_dir/wsl_cuda_e2e.log" | head -8
                        worst=1
                    fi
                fi
            fi
        fi
    fi
fi

exit "$worst"
