# NLang

**English** | [中文](README.zh-CN.md)

NLang is a type-safe language for embedding and automation —
with a small C++ host API, native bindings and in-process debug hooks — and a
testbed for AI-friendly language features. It ships its own compiler, bytecode
VM, debugger and IDE, and is developed as an open teaching/research project.

![NLang IDE (nide)](docs/images/nide-overview-en.png)

The NLang IDE: solution tree on the left (projects plus standalone `.n`
files), editor in the middle, build and execution output below. The UI
language defaults to the system locale and can be pinned to Chinese or
English in Tools → Options (applied on restart).

## Quick Start

The fastest way to deploy and learn NLang is the prebuilt Windows release —
no toolchain, no build:

1. **Download** the installer `NLang-<version>-win64.exe` (or the portable
   `NLang-<version>-win64.zip`) from the
   [releases page](https://github.com/dliting/nlang/releases).
2. **Install** — run the installer (defaults to `C:\Program Files\NLang`, adds
   a Start Menu entry for the IDE; expect a UAC prompt). No installation
   preferred? Unzip the portable archive to any writable folder and run
   `bin\nide.exe`. On Linux, unpack the portable tarball to any writable
   folder and run `bin/nide` (the Qt 5.15 runtime the package was built
   against must be present — see the Linux development setup below).
3. **Read the manual** — launch **NLang IDE** and open its **Help menu**: the
   complete documentation site ships in the package and works fully offline.
   The *Getting Started* chapters walk the language, the CLI and the IDE one
   topic per page, with runnable example programs.
4. **Run something** — open the bundled `examples/` in the IDE and press Run
   (copy them to a writable folder first — project builds write their `.npkg`
   next to the project file, and the installed folder is read-only; standalone
   `.n` files build into a per-user temp area). `examples/README.md` indexes
   every example. The concurrency tour starts at `examples/conc_spawn_join.n`.

   Prefer a terminal one-liner? Run
   `bin\nlang -c "import io; io.printLine(\"hello\");"` —
   no `main()` boilerplate, no artifacts left behind.

The executables link the MSVC runtime dynamically — install the
[VC++ Redistributable](https://aka.ms/vs/17/release/vc_redist.x64.exe) if
Visual Studio 2022 is not on the machine.

Building from source instead? The rest of this page covers that.

## Function contracts

Use `@requires` and `@ensures` before a function signature and `@assert(condition);` in a block. Ordinary builds check names and types without proving conditions, emitting checks or requiring Z3. Use `assert` for a runtime check.

Tool authors can use `nlang::verification::Generate` from `<nlang/compiler/Verification.h>` to inspect proof obligations for a resolved function.

Tool authors can pass a Z3 executable path to `nlang::verification::Verify` in `<nlang/compiler/Solver.h>` to check one function. Ordinary builds do not require Z3.

Tool authors can use `nlang::verification::VerifyCalls` for acyclic direct calls between scalar functions.

Use `CaptureBaseline` to retain an accepted function contract and `AuditContracts` to check a new contract against it and independent examples.

Run `ncc --verify main.n` to check function contracts and assertions. Use `--strict --policy checks.xml --format=json` to check protected targets in CI.

Use `--assume-nvm-boundaries` to model NVM suspension points and loop back edges. Local scalar copies keep their values, while receiver fields require fresh proofs. See the [ncc manual](docs/user_manual/en/cli-tools/ncc.md) for assumptions.

In the NLang editor, right-click to fold contracts or open a verification report.

In NIDE, place the cursor on a parameter or its use. F12 jumps to its declaration, Shift+F12 lists references, and F2 renames it. The current file must pass parsing and semantic checks on its own.

## Build Dependencies

| Dependency | Version | Required | Notes |
|------------|---------|----------|-------|
| CMake | 3.16+ | Yes | Build system |
| C++ Compiler | C++17 | Yes | MSVC 19.44+ / GCC 9+ / Clang 10+ |
| Flex | 2.6+ | Yes (dev) | Lexer generator. Windows: [win_flex_bison](https://github.com/lexxmark/winflexbison) |
| Bison | 3.0+ | Yes (dev) | Parser generator. Windows: [win_flex_bison](https://github.com/lexxmark/winflexbison) |
| Python3 | 3.13+ | Optional | Build scripts. Conda `py313` env recommended on Windows |
| Qt5 | 5.15+ | IDE only | Core, Gui, Widgets, WebEngineWidgets modules |
| LLVM | 15+ | Optional | Code generation backend (`-DNLANG_ENABLE_LLVM=ON`) |

### Windows Development Setup

1. Install Visual Studio 2022 with C++17 support
2. Download [win_flex_bison](https://github.com/lexxmark/winflexbison) and place
   `flex.exe` and `bison.exe` in a known directory (e.g. `C:\dev\win_flex_bison\`)
3. Configure with explicit Flex/Bison paths:
   ```bash
   cmake -B build -DFLEX_EXE="C:/dev/win_flex_bison/flex.exe" \
                  -DBISON_EXE="C:/dev/win_flex_bison/bison.exe"
   ```
4. Python3 is used by build scripts and — with the default
   `NLANG_BUILD_DOCS=ON` — by the mkdocs docs site (`pip install -r
   tools/docs-requirements.txt`, interpreter selectable via
   `-DNLANG_DOCS_PYTHON=<path>`; docs off with `-DNLANG_BUILD_DOCS=OFF`).
   `-DPYTHON3_EXECUTABLE=<path>` overrides the build-script interpreter.

### Linux Development Setup

1. Install the toolchain: `build-essential` (GCC), `flex`, `bison`,
   and a Qt 5.15 install with the `Core`, `Gui`, `Widgets` and
   `WebEngineWidgets` modules — either the distro's `qtbase5-dev` +
   `qtwebengine5-dev` packages or a prefix-installed Qt pointed at via
   `-DCMAKE_PREFIX_PATH`.
2. CMake must be 3.24+ (the GNU linker arm of the static-library link
   group needs `$<LINK_GROUP:RESCAN>`; Ubuntu 22.04's bundled 3.22 is
   too old — use a newer CMake, e.g. under `/opt/cmake`).
3. Configure with the Qt prefix (skip `-DCMAKE_PREFIX_PATH` when the
   distro packages are discoverable):
   ```bash
   cmake -B build -DCMAKE_PREFIX_PATH=/opt/qt/5.15 \
                  -DNLANG_BUILD_IDE=ON -DNLANG_BUILD_TESTS=ON
   ```
   CUDA builds additionally pass `-DNLANG_CUDA_ROOT` and
   `-DNLANG_CUDA_ARCH` (see the multi-GPU design notes).
4. Headless hosts run the widget tests with the offscreen QPA (set
   automatically for ctest on Linux); fontconfig must be present for
   text rendering.

## Building

```bash
cmake -B build
cmake --build build
```

### Build Options

| Option | Default | Description |
|--------|---------|-------------|
| `-DNLANG_ENABLE_LLVM` | OFF | Enable LLVM code generation backend |
| `-DNLANG_BUILD_IDE` | OFF | Build the Qt5 IDE (nide) |
| `-DNLANG_BUILD_TESTS` | OFF | Build unit tests |
| `-DNLANG_BUILD_DOCS` | ON | Build the mkdocs documentation site |
| `-DNLANG_DOCS_PYTHON` | `python` | Interpreter running mkdocs (see `tools/docs-requirements.txt`) |
| `-DFLEX_EXE` | auto | Path to flex executable |
| `-DBISON_EXE` | auto | Path to bison executable |
| `-DPYTHON3_EXECUTABLE` | auto | Python3 path for build scripts |

### Known Flex/Bison Issues on Windows

- **`unistd.h` inclusion**: Flex 2.6 `%option nounistd` does not prevent
  `<unistd.h>` inclusion in generated header files. We handle this with
  `YY_NO_UNISTD_H` compile definition in CMakeLists.txt.
- **`INT8_MIN` macro redefinition**: Flex generates `INT8_MIN/MAX` macros
  in a non-C99 fallback branch. MSVC's `<stdint.h>` also defines them,
  causing C4005 warnings. We handle this with `%top{ #include <stdint.h> }`
  in `nlang.l`, which includes `<stdint.h>` before flex's definitions,
  so the `#ifndef` guards skip the conflicting macros.

## Command-line Tools

```text
nlang <script.n> [-I <dir>...]                    Run a script directly
nlang -c "<statements>" [-I <dir>...]             Run inline statements
```

nlang runs NLang the way a python interpreter does: top-level statements
are wrapped in a synthesized `main()`, the exit code is the top-level
`return`, and no artifact is left on disk
(`docs/user_manual/en/cli-tools/nlang.md` has the full semantics).

```text
ncc <source.n> [-o out.ncu] [-I <dir>...]         Compile and execute
ncc build <source.n> [-o out.ncu] [-I <dir>...]   Compile only
ncc -p <project.nproj> [-o out.npkg] [-I ...]     Compile and execute a project
ncc build -p <project.nproj> [-o out.npkg]        Compile a project
ncc run <program.ncu|.npkg>                       Execute only
```

Single-source builds produce a `.ncu` unit image; project builds pack a
`.npkg` program archive (one member per source unit plus an entry record).
Artifacts do not embed library code: at load time the executor discovers the
whole import closure along the search path and links it into one runtime
module (the standard library ships with the toolchain as domain packages,
`io.npkg` among them).

```text
npkg install -p <project.nproj> [--registry <dir>]...  Resolve and install dependencies
npkg publish <file.npkg> --registry <dir>             Publish a versioned package
npkg list -p <project.nproj>                           List the locked packages
```

npkg manages versioned third-party packages: a project declares its
dependencies in the `.nproj`, `npkg install` resolves the closure from
directory registries into a per-project store and writes `nlang.lock`, and
`ncc`/`nvm` consume the lock through the `project packages` search layer
(`docs/user_manual/en/cli-tools/npkg.md` has the full semantics).

### Debugging

```text
ndb <program.ncu|.npkg>   Debug a compiled program (initial stop at the
                          first statement, like gdb `start`)
```

Commands: `b <file.n:LINE | LINE | funcName>` set a breakpoint (a bare
`LINE` resolves in the current frame's file; function names are
package-qualified, e.g. `utils.addBoth`), `i b` list breakpoints,
`d <id>` delete, `c` continue, `s`/`n`/`f` step into/over/out, `bt`
backtrace, `frame <n>` select a frame, `info locals`, `p <name>` print
one local, `l [line]` source window, `x` disassembly of the selected
frame, `threads` list all contexts, `t <id>` switch the debug focus,
`catch on|off` break on throw (default off), `q` quit — stdin EOF
behaves like `q`. When the program finishes, ndb prints
`Program exited with code N.` and exits with that same code.

For embedding, `ndb --machine <program.ncu|.npkg>` exposes the same session
over a tab-separated line protocol on stdin/stdout — the nide debugger
is built on it. The engine-side layering is described in
`docs/user_manual/en/vm-architecture/debugging.md`.

All command-line tools report their version with `--version`
(e.g. `ncc (NLang) <version>`). The IDE shows it in Help → About, and the
documentation site in its footer.

Multi-source projects are described by a `.nproj` XML file (see
`examples/hello_project/`):

```xml
<?xml version="1.0" encoding="UTF-8"?>
<Project name="hello_project">
  <Sources>
    <File path="main.n"/>
    <File path="utils.n"/>
  </Sources>
</Project>
```

`name` is the output module name (defaults to the file stem), `outputDir`
optionally redirects the `.npkg` (relative to the project file), and `File`
paths are relative to the project file's directory.

## Modules and Imports

Cross-file references are explicit: an `import` declares which modules a
file may call, and the compiler rejects anything else (same-directory
files are the one exception — they see each other implicitly). Three
import sources share one syntax:

| Source | Module path | Example |
|---|---|---|
| Project file | dotted path relative to the `.nproj` | `utils/helper.n` → `import utils.helper;` |
| External module | file stem (single segment): a `.ncu` file, or a `.npkg` exposing exactly one module | `lib.ncu` → `import lib;` |
| Standard library package | `io` / `math` / `fs` / `thread` / `concurrent` / `tensor` / `net` / `system` / `url` / `http` / `gzip` / `regex` / `json` / `web` (shipped with the toolchain) | `import io;` |

| Reference | Import needed? | Call form |
|---|---|---|
| Same file | no | bare |
| Same directory, other files | no (implicit) | bare or qualified |
| Cross-directory, same project | **yes** | qualified only (`utils.helper.f()`) |
| External module | **yes** | qualified only (`lib.f()`) |
| Standard library package | **yes** | qualified (`io.printLine`) |

This matrix covers root-level functions. Members of a namespace shared
across directories are the one v1 exception — unreachable from another
directory in any form (see the Declarations chapter, Import Declaration).

A wildcard import is a recursive prefix match: `import utils.*;` reaches
`utils/` and every nested subdirectory (`utils.helper`, `utils.sub.x`).
Calls still use the full path — there is no `from m import *` form.
Duplicate and overlapping imports are idempotent.

An unimported reference fails with a pointed diagnostic, e.g.
`Module 'utils.helper' is not imported. Add 'import utils.helper;' (or 'import utils.*;') at the top of this file.`
Full semantics — resolution order, reserved path segments, single-file
mode — are in the Declarations chapter
(`docs/user_manual/en/specification/03-program-structure/declarations.md`, Import Declaration).

Compiled units use a versioned binary format, currently v2.23 (import
slots and per-unit module paths — the load-time linking model). The
loader enforces a compatibility floor: after a floor bump, older
`.ncu` files are rejected as outdated and must be recompiled with the
matching `ncc`. The format history (what each version added or changed)
is in `CHANGELOG.md`.

## Standard Library

`math`, `io`, `fs`, `thread`, `concurrent`, `tensor`, `net`, `system`,
`url`, `http`, `gzip`, `regex`, `json` and `web` are the standard fourteen packages — sources
shipped with the toolchain (`stdlib/*.n`),
provided at run time by thirteen domain packages (`io.npkg`, ...) —
`thread` and `concurrent` share `concurrent.npkg` — through the same
mechanism as any library package; their qualified calls still need an
explicit `import`
(`thread` carries the virtual-thread spawn and suspension primitives;
`concurrent` adds `WaitGroup` on top of the kernel
concurrency primitives). Strings carry built-in
methods:

```nlang
import io;
import math;
import fs;

int main() {
    io.printLine(math.sqrt(2.0));                     // 1.4142135623730951 (double precision)
    string s = "hello world".substring(0, 5);     // "hello" (byte offsets)
    List<string> words = "a,b,c".split(",");      // 3 elements
    fs.makeDirs("out");
    io.writeFile(fs.join("out", "greet.txt"), s);
    if (!fs.exists("out/greet.txt")) return 1;
    return words.length();
}
```

Full details — parameter type policy, exception mapping, byte semantics,
deterministic PRNG — are in the standard-library part of the specification
(`docs/user_manual/en/specification/index.md`); runnable copies of the example
live in `examples/stdlib_*.n`.

New to NLang? The `docs/user_manual/en/getting-started/` chapters walk the language, the
CLI and the IDE one topic per page (they are also reachable from the nide
Help menu); `examples/README.md` indexes every runnable example.

## Embedding

Host C++ programs link the `nlang_embed` library and drive the engine in
process through `nlang::Interpreter`: load a `.ncu`/`.npkg`, run `main`,
call module functions by name, exchange typed values (containers and
objects included), register `native` host functions, and redirect
`io.printLine`/`io.eprintLine` to host callbacks. Scripts can also run straight
from source: `runSource`/`runFile` compile and execute ad-hoc scripts
in-process (no `main()` boilerplate), and `runScript` wraps the whole
flow for one-shot use. Script threads' shared-store operations are
protected by domain locks; an `Interpreter` uses a single carrier
by default, and a host embedding at the `VmExecutor` layer can opt into
parallel carriers with `SetCarrierThreadCount` (blocking native calls
park and release their locks, and pure-compute segments and object
field access overlap without locks).
A minimal host ships in `examples/embed_host/`; the full chapter is
`docs/user_manual/en/libraries/embedding-api.md`.

## IDE (nide)

```bash
cmake -B build-ide -DNLANG_BUILD_IDE=ON \
    -DCMAKE_PREFIX_PATH=<path-to-qt5.15>
cmake --build build-ide --config Release
```

The build output in `build-ide/src/tools/nide/Release/` is a runnable
layout: the Qt runtime DLLs, the `platforms/` plugin directory, and the
`ncc`/`nvm`/`ndb` tools are copied next to `nide.exe` (the IDE invokes
them from its own directory), so that folder can be copied elsewhere
as-is.
The UI language defaults to the system locale and can be pinned to
Chinese or English in Tools → Options (applied on restart); untranslated
strings fall back to their authored text.

Files created through File → New File... join the selected project in
the solution tree (or the solution's sole project); files rename in
place via F2 or the tree/tab context menus (an open dirty editor is
saved to the old path first), the splitter layout persists across
sessions, and File → Recent remembers recent solutions, projects, and
files.

Standalone `.n` files opened through File → Open (no project needed)
appear in a “Standalone Files” tree group and can be built and run
directly:
the module lands under `%TEMP%\nlang-nide\`, and Run auto-rebuilds it
when the source changed. The Help menu shows the bundled documentation
site (`docs/site`) in an embedded viewer inside the IDE.

nide also ships a built-in debugger (driving `ndb --machine` under the
hood; a walkthrough lives in `docs/user_manual/en/getting-started/debugging.md`). F5
starts a debug session — the program runs to the first breakpoint or to
completion — and Shift+F5 stops it at any time: the stop is a hard
termination, so an infinite loop or a stuck native call never blocks the
IDE. Breakpoints toggle with F9 or a gutter click (a gutter dot starts
hollow and turns filled once the live session confirms the line is in
the compiled module), persist across sessions and follow file renames.
While paused, the Debug page in the output area shows the context
tree (one row per debug context — the main program and every spawned
thread — with its id, state, and current location; clicking a row
focuses that context: the call stack, the locals, and the next step
commands all address it), the focused context's call stack (click a
frame to jump there and refresh locals), the frame's locals, and a
Break on exceptions switch that breaks at every throw site.

| Action | Shortcut |
|------|--------|
| Start Debugging (continue) | F5 |
| Run → Start (without debugging) | Ctrl+F5 |
| Stop Debugging | Shift+F5 |
| Toggle breakpoint | F9 |
| Step Over | F10 |
| Step Into | F11 |
| Step Out | Shift+F11 |

`ctest -C Release -R nide_deploy_check` verifies the self-containment: it copies
the layout to a scratch directory, pins Qt's search paths to it via
`qt.conf`, and runs the IDE test suite from there.

## Documentation Site

The bilingual user manual (`docs/user_manual/zh/` and `docs/user_manual/en/`, one mkdocs config
per tree, both inheriting `mkdocs.base.yml` -- all three sit in `docs/`) is rendered into a static
site by the CMake target `nlang_docs` (on by default,
`-DNLANG_BUILD_DOCS=OFF` to skip), merged under `<build>/docs/site/{zh,en}`
behind a language-picking landing page (`docs/site/index.html`); the
IDE's Help menu opens pages in the tree matching its language setting.
Toolchain versions are pinned in
`tools/docs-requirements.txt` (`pip install -r tools/docs-requirements.txt`,
then configure with `-DNLANG_DOCS_PYTHON=<interpreter>`).

The pipeline lives in `tools/nlang-docs/`, a self-contained package that is
not installed — run it straight from the source tree via `PYTHONPATH`
(env-prefix syntax as in Git Bash; on PowerShell/cmd use the
`cmake -E env PYTHONPATH=... <python> ...` idiom the CMake recipe itself
uses):

```bash
# Iteration preview (plain mkdocs live-reload server; pick a tree)
PYTHONPATH=tools/nlang-docs/src python -m nlang_docs serve --config docs/mkdocs.zh.yml

# What the CMake target runs per tree (for BOTH mkdocs.zh.yml and
# mkdocs.en.yml): mkdocs build --strict, the offline-search inlining and
# the snippet audit -- the site audit is deferred until both trees are
# built (they cross-link each other), then `check` runs once per tree
PYTHONPATH=tools/nlang-docs/src python -m nlang_docs build \
    --config docs/mkdocs.zh.yml --site-dir build/docs/site/zh \
    --defer-site-audit \
    --ncc build/src/tools/ncc/Release/ncc.exe \
    --nvm build/src/tools/nvm/Release/nvm.exe

# Audit one tree of an already-generated site (also reused by
# packaging verification)
PYTHONPATH=tools/nlang-docs/src python -m nlang_docs check \
    --site-dir build/docs/site/zh --config docs/mkdocs.zh.yml

# Audit one page's ```nlang snippets standalone (compile + run + exit code)
PYTHONPATH=tools/nlang-docs/src python -m nlang_docs snippets \
    --doc docs/user_manual/zh/getting-started/first-program.md --ncc <ncc> --nvm <nvm>
```

`build` chains four stages: the mkdocs build, offline search inlining, the
site audit, and — when `--ncc`/`--nvm` are known, which the CMake target
always passes — a snippet audit that compiles and runs every ```nlang
program in the getting-started guide and compares the process exit code
against the one the snippet promises, so a language change that breaks a
documented example fails the docs build.

The site must render fully offline, straight from `file://`: URLs stay flat
(`use_directory_urls: false`), webfonts are disabled, nothing loads from a
CDN, and the build inlines the search index into
`search/search_index.js` itself (mkdocs-material's offline plugin would do
it, but it injects a CDN polyfill from unpkg, so the pipeline hand-rolls
the inlining — see `tools/nlang-docs/src/nlang_docs/offline_search.py`).
The `check` audit enforces that shape: internal
links must resolve to existing `.html` files, `#fragments` must exist,
directory-form links are rejected, the set of built pages must equal
the `nav` of the per-tree config passed via `--config` (missing and
unreachable pages both fail), and no `script[src]`/`link[href]` may
reference http(s) — the site must load with no network at all. Unit
tests: `pytest tools/nlang-docs/tests` (also wired into ctest as
`nlang_docs_pytest`).

## Packaging (Windows)

Release packages are produced with CPack from the IDE build tree (it contains
all tools; a tools-only tree cannot ship `nide`):

```bash
cmake -B build-ide -DNLANG_BUILD_IDE=ON \
    -DFLEX_EXE=<flex> -DBISON_EXE=<bison> \
    -DCMAKE_PREFIX_PATH=<path-to-qt5.15> \
    [-DNLANG_NSIS_MAKENSIS=C:/path/to/makensis.exe]
cmake --build build-ide --config Release
cd build-ide && cpack -C Release -B ../release
```

This produces `release/NLang-<version>-win64.zip` (portable) and
`release/NLang-<version>-win64.exe` (NSIS installer; requires NSIS 3.03+ —
either on `PATH` or passed via `-DNLANG_NSIS_MAKENSIS`). Both contain the
same layout: `bin/` with `nide`, `ncc`, `nvm`, `ndisasm`, `ndb`, `npkg`, the Qt runtime
and the native stdlib libraries, `stdlib/` with the declarations and the
compiled domain packages (`io.npkg`, `math.npkg`, ...), plus `examples/`,
the generated documentation site (`docs/site/`), `LICENSE`, `CHANGELOG.md`
and `README.md`. The installer defaults to
`C:\Program Files\NLang` and adds a Start Menu shortcut for the IDE.

Notes:

- The installer defaults to `C:\Program Files\NLang`, which standard users
  cannot write to. Copy `examples/` to a writable folder before opening them
  in the IDE — project builds write their `.npkg` next to the project file
  (standalone `.n` files build into a per-user temp area, but editing the
  examples still wants a writable copy).
- The executables link the MSVC runtime dynamically; targets need the
  [VC++ Redistributable for Visual Studio](https://aka.ms/vs/17/release/vc_redist.x64.exe)
  (already present on machines with Visual Studio 2022).
- `python tests/packaging/verify_package.py` checks a built package:
  extracts the zip, asserts the layout, scans the shipped prose with the
  public-text guard (no references to private predecessor codebases — the
  same pattern source as the `nlang_docs_pytest` gate), audits the packaged
  docs site with the `nlang_docs check` pipeline, and smoke-tests the
  packaged toolchain by compiling and running `examples/hello.n` with it.

## Project Structure

```
include/nlang/runtime/     - Runtime public headers
include/nlang/compiler/    - Compiler public headers
include/nlang/vm/          - VM public headers (.ncu/.npkg format constants)
src/runtime/               - Runtime implementation
src/compiler/              - Compiler implementation (grammar, generated, builder)
src/vm/                    - VM backend implementation
src/tools/ncc/             - Command-line compiler
src/tools/nvm/             - VM runner
src/tools/npkg/            - Package manager
src/tools/ndisasm/         - Bytecode disassembler
src/tools/ndb/             - Debugger
src/tools/nide/            - Qt5 IDE
src/3rdparty/tinyxml2/     - Vendored tinyxml2 10.1.0 (.nproj parsing)
```

## License

MIT
