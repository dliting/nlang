"""check_ncu_determinism.py -- .ncu byte-reproducibility + version floor.

Two contracts of the artifact wire:

1. Determinism: the same ncc compiling the same source must produce
   byte-identical .ncu output on every run. Regression net for the
   class-field access shadowing bug (2026-09-25): SnClassField declared
   an uninitialized derived-class m_access member that Access()
   returned, and the backend serialized it into the class table's
   fieldAccess bytes — so two runs of the same compiler emitted
   different bytes for the same program. The fixture covers bare and
   explicit access modifiers, inheritance, structs, methods and several
   field types so every per-class serialized vector reaches the wire.

2. Version floor (v0.13.23 Task 11): artifacts from the pre-bump v2.33
   line — which carried the deferredBlocks/filterPc/typeIndices record
   changes without a format bump — must be refused by the loader floor,
   both as a bare .ncu and as a .npkg member (the member checksum is
   re-stamped after the patch, so the refusal below the floor proves
   the version gate, not the checksum gate). The floor constant is read
   from CompiledModule.h (the single source, verify_package.py
   precedent) so a bump cannot silently leave this arm behind.

Usage: check_ncu_determinism.py <ncc.exe> <nvm.exe>
Exit 0 = all arms pass; exit 1 = any failure (every failure is listed).
"""
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

COMPILE_RUNS = 3
COMPILE_TIMEOUT = 60  # seconds per compile
RUN_TIMEOUT = 60      # seconds per run

# The last .ncu minor before the v0.13.23 wire changes (v2.33: template
# constraint rows). deferredBlocks (Task 4/5), filterPc (Task 6) and
# typeIndices (Task 7) all landed while the header still read 33, so a
# v2.33 image misparses those records; the format bump must put the
# floor above 33 and the loader must refuse such images.
PRE_V234_MINOR = 33
# .ncu header: magic[8] + major(u16) + minor(u16) -- the minor lives at
# offset 10 (test_nculoader.cpp PatchMinorVersion layout).
NCU_MINOR_OFFSET = 10
NCU_MAGIC = b'NLANGCU\x00'
NPKG_MAGIC = b'NLANGPKG'
HEADER_PATH = Path(__file__).resolve().parents[1] / 'include' / 'nlang' / \
    'core' / 'CompiledModule.h'

FIXTURE = """\
class DetBare { int a; }
class DetPrivate { private int a; }
class DetPublic { public int a; }
class DetProtected { protected int a; }
class DetDerived : DetPrivate { int b; }
struct DetPoint { int x; int y; }
class DetMixed {
    int a;
    int b;
    float f;
    string s;
    int sum() { return a + b; }
}
int main() { return 0; }
"""

PROJ_SOURCE = """\
class ProjPoint { int x; int y; }
int main() { return 0; }
"""


def parse_header_minor():
    """Current NCU_FORMAT_MINOR from the header (single source)."""
    text = HEADER_PATH.read_text(encoding='utf-8')
    m = re.search(r'NCU_FORMAT_MINOR\s*=\s*(\d+)', text)
    if not m:
        sys.exit(f'NCU_FORMAT_MINOR not found in {HEADER_PATH}')
    return int(m.group(1))


def fnv1a64(data):
    """FNV-1a 64 (the loader's member checksum, NcuChecksum)."""
    h = 14695981039346656037
    for b in data:
        h ^= b
        h = (h * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def patch_ncu_minor(image, minor):
    """Return a copy of the .ncu image with the minor version field
    (offset 10) rewritten."""
    patched = bytearray(image)
    patched[NCU_MINOR_OFFSET:NCU_MINOR_OFFSET + 2] = struct.pack(
        '<H', minor)
    return bytes(patched)


def patch_npkg_members(image, minor):
    """Stamp every embedded .ncu member of the .npkg with `minor` and
    re-stamp its table checksum (extraction verifies the checksum
    before LoadFromBytes sees the version). Returns (image, count)."""
    buf = bytearray(image)
    assert bytes(buf[:8]) == NPKG_MAGIC, 'not a .npkg image'
    pos = 12                              # magic + major + minor
    (nameLen,) = struct.unpack_from('<H', buf, pos)
    pos += 2 + nameLen
    pos += 4 + 2 + 16                     # flags, algo, 2 signature u64
    (memberCount,) = struct.unpack_from('<I', buf, pos)
    pos += 4
    if buf[pos] == 0:                     # entry-record marker
        pos += 1
    else:                                 # two len-prefixed strings
        for _ in range(2):
            (sLen,) = struct.unpack_from('<H', buf, pos)
            pos += 2 + sLen
    patched = 0
    for _ in range(memberCount):          # member rows (format minor 1)
        (pathLen,) = struct.unpack_from('<H', buf, pos)
        rowStart = pos + 2 + pathLen + 1  # past key + kind byte
        offset, length = struct.unpack_from('<QQ', buf, rowStart)
        blob = bytes(buf[offset:offset + length])
        if blob[:8] != NCU_MAGIC:         # native members ride raw files
            pos = rowStart + 24
            continue
        patched_blob = patch_ncu_minor(blob, minor)
        buf[offset:offset + length] = patched_blob
        struct.pack_into('<Q', buf, rowStart + 16,
                         fnv1a64(patched_blob))
        patched += 1
        pos = rowStart + 24
    return bytes(buf), patched


def run_tool(exe, args, expect_rc, needles, label, failures):
    result = subprocess.run([str(exe)] + args, capture_output=True,
                            text=True, timeout=RUN_TIMEOUT)
    if result.returncode != expect_rc:
        failures.append(f'{label}: exit {result.returncode} (expected '
                        f'{expect_rc}); stderr:\n{result.stderr}')
        return
    for needle in needles:
        if needle not in result.stderr:
            failures.append(f'{label}: stderr lacks {needle!r}; '
                            f'stderr:\n{result.stderr}')


def main():
    if len(sys.argv) != 3:
        sys.exit('usage: check_ncu_determinism.py <ncc> <nvm>')
    ncc = Path(sys.argv[1]).resolve()
    nvm = Path(sys.argv[2]).resolve()
    for exe in (ncc, nvm):
        if not exe.is_file():
            sys.exit(f'tool not found: {exe}')

    failures = []
    currentMinor = parse_header_minor()
    if currentMinor <= PRE_V234_MINOR:
        failures.append(
            f'format floor not raised: NCU_FORMAT_MINOR is '
            f'{currentMinor}, but the v2.33-era wire records '
            f'(deferredBlocks/filterPc/typeIndices) require the floor '
            f'above {PRE_V234_MINOR}')

    outputs = []
    with tempfile.TemporaryDirectory() as raw_dir:
        work = Path(raw_dir)
        src = work / 'det_fixture.n'
        src.write_text(FIXTURE, encoding='utf-8')
        #Same stem in separate directories: ncc derives the module name
        #from the output stem, so differing stems would legitimately
        #differ in the embedded module-name bytes.
        for i in range(COMPILE_RUNS):
            out_dir = work / f'run{i}'
            out_dir.mkdir()
            out = out_dir / 'det_fixture.ncu'
            result = subprocess.run(
                [str(ncc), 'build', str(src), '-o', str(out)],
                capture_output=True, text=True, timeout=COMPILE_TIMEOUT)
            if result.returncode != 0:
                sys.exit(f'fixture compile failed:\n{result.stderr}')
            outputs.append(out.read_bytes())

        if not all(b == outputs[0] for b in outputs):
            sizes = [len(b) for b in outputs]
            failures.append(
                'ncu determinism FAILED: same source and compiler '
                f'produced differing bytes across {COMPILE_RUNS} runs '
                f'(sizes {sizes})')

        # Floor arm 1: a bare .ncu stamped v2.<PRE_V234_MINOR> must be
        # refused as outdated (the loader floor message wording).
        outdated = patch_ncu_minor(outputs[0], PRE_V234_MINOR)
        oldNcu = work / 'old_minor.ncu'
        oldNcu.write_bytes(outdated)
        run_tool(nvm, [str(oldNcu)], 1,
                 ['outdated', 'recompile with current ncc'],
                 f'floor arm (.ncu stamped v2.{PRE_V234_MINOR})',
                 failures)

        # Floor arm 2: the same stamp inside a .npkg member (members
        # keep their own headers; extraction verifies the re-stamped
        # checksum first, so a pass here proves the version gate).
        proj = work / 'proj_fixture.nproj'
        proj.write_text(
            '<?xml version="1.0" encoding="UTF-8"?>\n'
            '<Project name="proj_fixture">\n'
            '  <Sources>\n    <File path="proj_main.n"/>\n'
            '  </Sources>\n</Project>\n', encoding='utf-8')
        (work / 'proj_main.n').write_text(PROJ_SOURCE, encoding='utf-8')
        npkg = work / 'proj_fixture.npkg'
        result = subprocess.run(
            [str(ncc), 'build', '-p', str(proj), '-o', str(npkg)],
            capture_output=True, text=True, timeout=COMPILE_TIMEOUT,
            cwd=str(work))
        if result.returncode != 0:
            sys.exit(f'project fixture compile failed:\n{result.stderr}')
        stamped, memberCount = patch_npkg_members(npkg.read_bytes(),
                                                  PRE_V234_MINOR)
        if memberCount == 0:
            failures.append('floor arm (.npkg): no .ncu member found '
                            'to stamp')
        oldNpkg = work / 'old_minor.npkg'
        oldNpkg.write_bytes(stamped)
        run_tool(nvm, [str(oldNpkg)], 1,
                 ['outdated', 'recompile with current ncc'],
                 f'floor arm (.npkg member stamped v2.{PRE_V234_MINOR})',
                 failures)

    if failures:
        for f in failures:
            print(f'FAIL: {f}', file=sys.stderr)
        sys.exit(1)
    print('ncu determinism: OK')
    print(f'ncu version floor (v2.{currentMinor}): OK — v2.'
          f'{PRE_V234_MINOR} artifacts refused as outdated')


if __name__ == '__main__':
    main()
