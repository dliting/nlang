# Installation and Layout

Two distribution forms, identical content:

- **NSIS installer** (`NLang-<version>-win64.exe`): installs to
  `C:\Program Files\NLang` by default and creates Start Menu shortcuts;
- **portable zip** (`NLang-<version>-win64.zip`): unpack and use — the
  directory layout matches the installer's.

Layout of the installation root:

| Directory/file | Contents |
|---|---|
| `bin\` | nlang.exe, ncc.exe, nvm.exe, ndisasm.exe, ndb.exe, nide.exe, embed_host.exe (the C++ embedding example host), the Qt runtime, and the standard library's native DLLs (`nlang_io.dll`, `nlang_net.dll`, ...) |
| `stdlib\` | standard-library declarations: `lang.n` and `containers.n` for the two embedded preset modules, plus one `.n` source for every runtime library unit, dotted submodules included (a submodule's source sits in a subdirectory of the same name under `stdlib\`, e.g. `http\client.n`, `web\form.n`); thirteen compiled domain packages (`concurrent.npkg`, `io.npkg`, `math.npkg`, `fs.npkg`, `tensor.npkg`, `net.npkg`, `http.npkg`, `url.npkg`, `system.npkg`, `gzip.npkg`, `regex.npkg`, `json.npkg`, `web.npkg`) provide those runtime units |
| `examples\` | all example programs, including the multi-file project `hello_project` |
| `docs\site\` | this help site — exactly what nide's embedded help window loads |
| `LICENSE`, `README.md`, `README.zh-CN.md`, `CHANGELOG.md`, `CHANGELOG.zh-CN.md` | license, project description, and release log, each in English and Chinese |

Two things to note:

- `C:\Program Files` is read-only for regular users, while a project
  build writes its `.npkg` next to the project file — before opening an
  example in nide, copy `examples\` to a writable directory (standalone
  `.n` files build into a per-user temp area, so they never write into
  the installed folder).
- The executables link the MSVC runtime dynamically and require the
  [VC++ Redistributable for Visual Studio 2015-2022](https://aka.ms/vs/17/release/vc_redist.x64.exe)
  (machines with Visual Studio 2022 installed usually have it).
