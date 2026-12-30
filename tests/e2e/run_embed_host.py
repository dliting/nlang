#!/usr/bin/env python3
"""Smoke test for examples/embed_host (embedding API e2e).

Usage (ctest passes the host, compiler, package dir and every native DLL):
    python run_embed_host.py <embed_host.exe> <ncc.exe> <stdlib_dir> <native_dll> [...]

Compiles a small stdlib-importing script, runs it through the embed_host
example host in a temp dir, and asserts the redirected output prefix and
the reported exit code. The temp dir carries the run-time closure: the
example exe and the native DLLs side by side (the native loader only
searches the exe dir) and every stdlib package from <stdlib_dir> (the
one-package-per-domain library) next to the .ncu (a link-time search
dir). Paths are absolute with forward slashes (Windows subprocess
discipline).
"""

import glob
import os
import shutil
import subprocess
import sys
import tempfile

#Windows status for "a DLL the image needs could not be located at launch".
DLL_NOT_FOUND_STATUS = 0xC0000135
#An ASan-instrumented image loads its sanitizer runtime from the exe
#directory at process launch, so a relocated host has to carry it as well.
ASAN_RUNTIME = 'clang_rt.asan_dynamic-x86_64.dll'

DEMO_SOURCE = (
    "import io;\n"
    "\n"
    "int main() {\n"
    "    io.printLine(\"hello from the embedded runtime\");\n"
    "    io.eprintLine(\"a diagnostic on the error channel\");\n"
    "    return 0;\n"
    "}\n"
)


def main():
    if len(sys.argv) < 5:
        print(__doc__)
        return 2
    embed_host, ncc, stdlib_dir = (
        os.path.abspath(a).replace('\\', '/') for a in sys.argv[1:4])
    native_dlls = [os.path.abspath(a).replace('\\', '/')
                   for a in sys.argv[4:]]
    packages = sorted(glob.glob(os.path.join(stdlib_dir, '*.npkg')))
    if not packages:
        print('no stdlib package (*.npkg) under %s' % stdlib_dir)
        return 2

    #ignore_cleanup_errors: the run itself is fully asserted below; the
    #only cleanup failure ever seen is Windows defender briefly holding
    #the just-executed embed_host.exe image, an environmental race the
    #Python docs prescribe this flag for. A scratch leftover is harmless.
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        src = os.path.join(tmp, 'embed_demo.n')
        with open(src, 'w', encoding='utf-8', newline='\n') as f:
            f.write(DEMO_SOURCE)
        ncu = os.path.join(tmp, 'embed_demo.ncu')
        for package in packages:
            shutil.copyfile(package,
                            os.path.join(tmp, os.path.basename(package)))

        compiled = subprocess.run(
            [ncc, 'build', src, '-o', ncu],
            capture_output=True, text=True, timeout=60)
        if compiled.returncode != 0:
            print('ncc failed:\n' + compiled.stdout + compiled.stderr)
            return 1

        #embed_host.exe is self-contained except for the native modules
        #and, in an ASan tree, the sanitizer runtime the build ships beside
        #it: once the host lives in the scratch dir, that dir is the exe
        #directory the loader searches, so the runtime moves with it.
        #Keep the host's real name (embed_host on Linux, embed_host.exe
        #on Windows) and preserve its executable bit — copyfile would
        #strip it, so the relocated host would be PermissionError.
        host_name = os.path.basename(embed_host)
        host_exe = os.path.join(tmp, host_name)
        shutil.copy(embed_host, host_exe)
        for dll in native_dlls:
            shutil.copyfile(dll, os.path.join(tmp, os.path.basename(dll)))
        asan_runtime = os.path.join(
            os.path.dirname(embed_host), ASAN_RUNTIME)
        if os.path.exists(asan_runtime):
            shutil.copyfile(asan_runtime, os.path.join(tmp, ASAN_RUNTIME))

        ran = subprocess.run(
            [host_exe, ncu], capture_output=True, text=True, timeout=60)

    failures = []
    if ran.returncode == DLL_NOT_FOUND_STATUS:
        #The process never started, so there is no output to explain it.
        #Name the closure rule instead of leaving a bare status code.
        failures.append(
            'exit code %d (want 0): a DLL the host needs at launch is not '
            'in the scratch dir beside it (an ASan tree needs %s there too)'
            % (ran.returncode, ASAN_RUNTIME))
    elif ran.returncode != 0:
        failures.append('exit code %d (want 0)' % ran.returncode)
    if '[nlang] hello from the embedded runtime' not in ran.stdout:
        failures.append('stdout missing the redirected prefix: %r' % ran.stdout)
    if 'exit code: 0' not in ran.stdout:
        failures.append('stdout missing the reported exit code: %r' % ran.stdout)
    if '[nlang-err] a diagnostic on the error channel' not in ran.stderr:
        failures.append('stderr missing the error channel prefix: %r' % ran.stderr)
    if failures:
        print('embed_host smoke FAILED:')
        for f in failures:
            print('  - ' + f)
        return 1
    print('embed_host smoke passed')
    return 0


if __name__ == '__main__':
    sys.exit(main())
