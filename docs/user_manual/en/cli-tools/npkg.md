# npkg — The Package Manager

npkg manages third-party libraries: it publishes versioned packages to registries, resolves a project's dependency closure, copies the packages into a local store, and writes the lock. Resolution happens only at install. The compiler and the run time never resolve anything; they consume the lock. Change the declared dependencies, install again, and the lock follows.

## The model

- **A package.** A `.npkg` archive plus a name and a three-segment version `X.Y.Z`. When a `.nproj` declares a `version` attribute, ncc embeds an **identity manifest** into the archive: the `package.manifest` member, holding the name, the version and the dependency table. The archive itself is the identity authority. Publishing, registry slots and install checks all read the embedded manifest; the file name you typed is not consulted.
- **A registry.** A directory tree is the whole catalog; there is no service process. A package lives at `<registry>/<name>/<version>/<name>-<version>.npkg`. `--registry` may be given repeatedly and is searched in order; the `NLANG_REGISTRY` environment variable (`;` on Windows, `:` on POSIX) comes after all flags. The first registry holding a name@version wins.
- **Versions are immutable.** Once a slot is taken, publishing the same name and version again is refused. To replace, delete the old file first; there is no `--force`.
- **The store.** install copies every resolved package to `packages/<name>/<version>/<name>-<version>.npkg` beside the `.nproj`. Compilation and runs take dependencies from the store.
- **The lock.** `nlang.lock` sits beside the `.nproj` and records, per package, the version, the checksum and the origin registry, plus a hash of the project's dependency block. The lock is ncc's input, not a suggestion.

## Declaring dependencies

Dependencies are declared in the `.nproj`, with the range on the `range` attribute:

```xml
<?xml version="1.0" encoding="UTF-8"?>
<Project name="app" version="1.0.0">
  <Sources><File path="main.n"/></Sources>
  <Dependencies>
    <Dep name="libfoo" range="^1.0.0"/>
    <Dep name="libbar" range="1.3.0"/>
  </Dependencies>
</Project>
```

Ranges have three spellings. `*` accepts any version. `^X.Y.Z` is the compatible caret, following npm's rule: `^1.2.3` accepts everything in `1.x` from `1.2.3` on, `^0.2.3` accepts `0.2.x` only, and `^0.0.3` accepts exactly itself. A bare `X.Y.Z` pins that exact version. All three segments are non-negative and carry no leading zeros.

## Commands

| Command | Behavior |
|---|---|
| `npkg install -p <project.nproj> [--registry <dir>]...` | Resolves the closure, fills the store, writes the lock |
| `npkg publish <file.npkg> --registry <dir>` | Places the archive into its registry slot |
| `npkg list -p <project.nproj>` | Lists the installed packages from the lock |
| `npkg --version` | Prints the tool version |

Every failure goes to stderr with exit code 1; npkg has no "success with warnings" shape.

### install

```text
npkg install -p app.nproj --registry E:\registries\team
```

Resolution is a deterministic greedy pass: all range constraints on one name are combined and the highest version satisfying all of them is taken; an exact pin only narrows. Top-level packages enter first, each package's embedded manifest brings in its transitive dependencies, breadth-first to a fixed point, and cycles converge on their own. One name never holds two versions; the lock has exactly one row per name. The output is one line per package:

```text
libfoo 1.0.0 (E:\registries\team) direct
libbar 1.0.0 (E:\registries\team) transitive
```

`direct` marks a package the project declares at top level; `transitive` marks one pulled in by another package. Repeating install is idempotent: the closure resolves again, store files whose bytes already agree are skipped, and the lock rewrites identical content.

Every failure is named. Dependencies declared without any registry report the missing registries and mention `--registry` and `NLANG_REGISTRY`. Two requirers whose ranges cannot share a version report the conflict, naming every requirer with its range. An archive whose embedded manifest disagrees with its registry slot reports the mismatch, naming both identities. A package no registry offers lists every registry searched.

### publish

```text
npkg publish libfoo.npkg --registry E:\registries\team
```

An archive without a `package.manifest` member is refused. That is the build of a `.nproj` without a declared `version`, and the error sends you back to declare one. Identity is read from the embedded manifest, and the slot is derived from it. A library others can install first needs an identity.

### list

```text
npkg list -p app.nproj
```

Reads the lock only, no project load. Each row prints `name version checksum origin`. A missing lock is an error pointing at install.

## Workflows

The library author goes once around, then the consumer.

Library author: declare `version` and dependencies in the `.nproj`. A project with declared dependencies needs a lock before it compiles, so install its own dependencies first, then build, then publish:

```text
npkg install -p libfoo.nproj --registry <reg>
ncc build -p libfoo.nproj -o libfoo.npkg
npkg publish libfoo.npkg --registry <reg>
```

Consumer: declare the dependency in the `.nproj`, install, then build and run:

```text
npkg install -p app.nproj --registry <reg>
ncc -p app.nproj
```

After editing the dependency block, compiling directly is refused by ncc with the error pointing at npkg install. Deleting a store file is caught the same way, named by file. The details of project mode and lock validation live under [ncc](ncc.md). Hand the artifact to nvm with the lock to run it out of process — see [nvm](nvm.md) on `--lock`.
