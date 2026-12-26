# 29. The `.npkg` Package Archive

A *package archive* is the distribution form of a build: it packs
the build's members — a unit image of chapter 28 for each package
of the build (§3.9.1), plus the native host libraries the build
ships, plus (as of format 1.2) an optional *identity manifest*
member. A unit member is named by its package path; a native
member by its file name; a manifest member by its reserved key
(§29.3). A program archive carries an
*entry record*; a library archive omits one, as the standard
library's thirteen domain packages do (§3.9.4). §29.1 sets the
scope and the format version; §29.2 fixes the container; §29.3
defines the entry record and the member identity; §29.4 fixes the
member checksums; §29.5 states the reading and consumption
contract.

## 29.1 Scope and Version

**Format version.** This chapter describes format version
**1.2**, recorded in the header as major `1`, minor `2`
(§29.2). The reader accepts major `1` with a minor not above
its own — a newer reader reads an older minor, never the
reverse — and rejects every other version (§29.5). An archive
whose minor exceeds the reader's own is rejected loudly with the
version named in the diagnostic; an old tool meeting a 1.2
archive therefore fails naming the version instead of silently
misreading it. A format
change bumps the version and replaces this chapter wholesale;
the specification describes only the current version.

**What this chapter fixes.** The container layout (§29.2), the
entry record and member identity (§29.3), the member checksums
(§29.4) and the reading contract (§29.5).

**What it does not fix.** The unit image stored inside each
member — chapter 28 — and the link-closure semantics that
consume the extracted images (§3.9.3).

**Determinism.** Packing the same set of members twice
produces byte-identical archives: members are sorted by name, the
manifest member's bytes are themselves deterministic (§29.3),
and the header records no timestamps.

## 29.2 Container Layout

**Conventions.** As §28.2: little-endian two's-complement
integers and length-prefixed byte strings; the width notation
`u8`, `u16`, `u32` and `u64` is the same.

**Header.** The archive begins with:

| Field | Width | Content |
|---|---|---|
| magic | 8 bytes | `NLANGPKG` |
| version major | u16 | `1` |
| version minor | u16 | `2` |
| package name | u16 length + bytes | the artifact name recorded by the build (the output module name); it names the archive in diagnostics |
| flags | u32 | written `0`; no flag is defined and the reader ignores the field |
| signature algorithm | u16 | `0` = unsigned; the signature block is reserved |
| signature offset | u64 | `0` |
| signature length | u64 | `0` |
| member count | u32 | |
| entry | — | a zero byte marks a library (no entry record); otherwise the entry record: a u16 length and the entry unit's package path, then a u16 length and the entry function's name (§29.3) |

**Member table.** Immediately after the header, one entry per
member, in ascending byte-wise order of the member's name:

| Field | Width | Content |
|---|---|---|
| module path | u16 length + bytes | the member's name: the package path of the unit a unit member holds (§3.9.1), the file name of a native member, or the reserved manifest key `package.manifest` (§29.3) |
| kind | u8 | `0` = a unit image; `1` = a native host library; `2` = an identity manifest (1.2) |
| offset | u64 | the absolute file offset of the member's image bytes |
| length | u64 | the image byte count |
| checksum | u64 | §29.4 |

**Blobs.** The writer lays the member images out after the
table in table order, each beginning at its recorded offset; a
reader follows the recorded offsets and does not require the
images to be adjacent. A unit member's bytes are a complete unit
image (chapter 28); a native member's bytes are the library file
exactly as the build shipped it.

## 29.3 Entry Record and Member Identity

**Entry record.** A program archive names its entry: the entry
unit's package path and the entry function's name (`main`
today, §3.2, §9.3). A library archive carries the zero marker
instead. Within the archive, only the entry-owning member image
keeps a non-empty entry key (§28.2); the archive's entry record
is the authoritative entry.

**Member identity.** One member per name: the packer rejects a
duplicate name. A unit member's name is the package path of the
unit it holds, so a reference to a package path resolves to
exactly one member. A native member's name is its library file
name — the name the host platform maps the library under — and
no import resolves to it (§29.5).

**The identity manifest member (1.2).** A build whose `.nproj`
declares a `version` attribute carries one extra member in the
archive: the key is fixed as `package.manifest`, the kind is
`2`, and the image is text in the Extensible Markup Language (XML),
encoded as Unicode Transformation Format (UTF-8):

```xml
<Manifest name="libfoo" version="1.0.0">
    <Dependencies>
        <Dep name="libbar" range="^1.0.0"/>
    </Dependencies>
</Manifest>
```

Dependency rows are sorted by the byte order of their names; an
empty dependency list omits the `<Dependencies>` block entirely;
lines end with a line feed. The manifest member is embedded
**iff the version is declared** — an archive from an unversioned
project does not have one (§29.5). `package.manifest` is a
reserved key: the packer assigns it to no unit, and a source
whose package path happens to equal `package.manifest` fails the
build as a duplicate name. That failure is the versioned case: the
manifest member is the key's occupant, and an archive without one
leaves the key unoccupied, so such a source packs without error
in an unversioned build.

The manifest member is the identity authority of the package
manager (npkg's publish, registry and install checks): the
archive's self-declared name and version are read from it, and
the registry slot is derived from it. It takes no part in import
resolution — no `import` resolves to it, and the compiler never
reads its bytes.

## 29.4 Member Checksums

A member's checksum is a 64-bit hash of its exact image bytes,
computed by the FNV-1a recurrence: start from the offset basis
14695981039346656037; for each byte, XOR the byte into the hash
and multiply by the prime 1099511628211 (2^40 + 435), all
modulo 2^64. The checksum detects accidental corruption; it is
not a security primitive — the reserved signature block of
§29.2 is the place for one. Extraction verifies it, and a
mismatch is an error naming the archive and the member (§29.5).

## 29.5 Reading and Consumption

A reader validates the container before using it:

- **magic.** Header bytes other than the magic → reject.
- **truncation.** A header or member-table entry that runs
  past the end of the file → reject.
- **version.** A major other than `1`, or a minor above the
  reader's own → reject.
- **member bounds.** A member whose recorded offset or length
  does not lie within the file → reject, naming the member.

Extraction of a member verifies its checksum (§29.4); a module
path that is not a member of the archive is an error.

At compile time, an import resolves against a package's unit
members exactly as §3.9.2 describes: a module path takes the
member of that name, and a wildcard takes the union of matching
members. Native members and the manifest member answer no
import — the former's name is a file name, the latter's is a
reserved key, neither is a module path, and the compiler never
reads their bytes.

A reader that meets a kind value above the kinds it knows
rejects the archive naming the member: a same-minor upgrade can
only add kinds, and adding a kind is a minor bump (§29.1), so
this failure only occurs on hand-built archives. The package
manager reads the manifest member to check identity; a reader
that does not know the manifest member treats it as an ordinary
member, and the unit and native members are consumed
unaffected.

At run time, the loader takes unit member images by module path
as the import closure demands them (§3.9.3). The operating
system cannot map a library straight out of an archive, so
opening a package also extracts each native member to a
per-package directory under the per-user package cache (the
`NLANG_PKG_CACHE_ROOT` environment variable relocates the
root), and the load appends that directory to the native search
path (§7.5) — a loose library beside the executable or on an
earlier layer still outranks the packed copy. A cached copy
whose bytes already match the member is left alone; one that
differs is replaced. A package whose declarations stay outside
a program's closure is therefore extracted but never loaded.
