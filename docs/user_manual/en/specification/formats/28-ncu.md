# 28. The `.ncu` Unit Image

A *unit image* is the compiled artifact of one package: `ncc`
writes it, and the loader of every tool reads it back (§3.9.3).
This chapter fixes the image byte layout — the container, the
record tables, the type descriptors, the default values and the
import slots — and the validation a loader performs before an
image runs. §28.1 sets the scope and the format version; §28.2
fixes the container; §28.3–§28.7 define the records; §28.8
states the loading contract.

## 28.1 Scope and Version

**Format version.** This chapter describes format version
**2.36**, recorded in the header as major `2`, minor `36`
(§28.2). A conforming loader accepts exactly this version and
rejects every other: an older image with a "recompile"
diagnostic, a newer image with an "upgrade the toolchain"
diagnostic (§28.8). There is no migration and no partial
acceptance. A format change bumps the version and replaces this
chapter wholesale; the specification describes only the current
version.

**What this chapter fixes.** The container layout (§28.2), the
template table (§28.2.1), the type-descriptor pool (§28.2.2),
the function records (§28.3), the type
records (§28.4), the type descriptors (§28.5), the default values
and default expressions (§28.6), the import slots (§28.7) and the
loading contract (§28.8).

**What it does not fix.** The encoding of the instructions
inside a function's bytecode array: the array is an opaque byte
string here. It is pinned to the same format version — a 2.36
image carries the instruction set of the 2.36 toolchain — but
the opcode values and instruction forms are not part of this
specification. Position metadata is part of it: the only source
positions an image carries are the line table of §28.3, never
instructions inside the array. The native calling convention is
§30.4; the archive that packs images is chapter 29.

**Determinism.** Compiling the same source program twice with
the same `ncc` produces byte-identical images: the writer
records no timestamps, and every table follows declaration
order.

## 28.2 Container Layout

**Conventions.** Every integer is written little-endian, least
significant byte first, in two's-complement form. A
*length-prefixed string* is its byte count followed by exactly
that many bytes; there is no terminator, and the image imposes
no text encoding on the bytes. The width tables below use `u8`,
`u16` and `u32` for unsigned integers of 1, 2 and 4 bytes,
`i16` for a signed 2-byte value, and `f32` and `f64` for the
IEEE 754 binary32 and binary64 encodings (§4.2).

**Header.** The image begins with:

| Field | Width | Content |
|---|---|---|
| magic | 8 bytes | `NLANGCU` followed by a zero byte |
| version major | u16 | `2` |
| version minor | u16 | `35` |
| module path | u16 length + bytes | the package path of the unit (§3.9.1) |
| name | u32 length + bytes | the unit name: the same string as the module path in every image the current toolchain writes |
| entry key | u16 length + bytes | the qualified key (§3.6) of the entry function (§9.3); empty for a library image (§3.9.1) |

**Sections.** The header is followed by fifteen sections in a
fixed order. Each section is a u32 entry count followed by that
many records:

| # | Section | Record |
|---|---|---|
| 1 | string constants | u32 length + bytes |
| 2 | template table | §28.2.1 |
| 3 | type-descriptor pool | §28.2.2 |
| 4 | functions | §28.3 |
| 5 | structs | §28.4 |
| 6 | classes | §28.4 |
| 7 | interfaces | §28.4 |
| 8 | array types | §28.4 |
| 9 | enums | §28.4 |
| 10 | static slots | §28.4 |
| 11 | function imports | §28.7 |
| 12 | class imports | §28.7 |
| 13 | struct imports | §28.7 |
| 14 | enum imports | §28.7 |
| 15 | static-slot imports | §28.7 |

**Names.** Every function, class, struct, interface and
enumeration is recorded under its qualified key
`<package>.<name>`, where `<package>` is the header's module
path (§3.6, §3.9.3). Artifact lookup follows one rule for both
single-segment and dotted module paths (§3.9.2), so an image
carries exactly the module path of the module it provides,
single-segment or dotted.

**String constants.** The pool holds the unit's string
literals; the bytecode and the default values of §28.6
reference it by index.

### 28.2.1 The Template Table

The template table records the generic-instantiation descriptors
the unit registers (§4.12.9), one row each:

| Field | Width | Content |
|---|---|---|
| canonical spelling | u16 length + bytes | the instantiation's canonical spelling: the template's spelling followed by its type arguments, e.g. `List<int>` or `demo.Box<int>` (§4.12.9); empty for a composition record row |
| composition | u16 length + bytes | the composition record behind the spelling; empty for a static row |

An empty record means the spelling is the whole fact — the row
describes an instantiation whose arguments are known at compile
time. A non-empty record leaves the spelling empty, and the
canonical spelling is composed at runtime from the record (forms
containing a type parameter, §4.12.9). The record is a tag
stream:

| Tag | Content |
|---|---|
| `0` template head | u16 length + bytes: the template's spelling — with its owning package path prefixed for a declared template, bare for a built-in container (§4.12.9) |
| `1` constant argument | u16 length + bytes: the complete argument spelling |
| `2` receiver argument | u8: the argument index in the receiver's descriptor |
| `3` array wrapper | a u8 rank (§4.10) + one child argument encoding |
| `4` nested instantiation | a u16 length + child composition record bytes (a complete stream led by a template head) |

Rows are self-describing by their leading tag: a row from a
construction site or an instantiation `typeName` leads with the
template head; a row from a non-instantiation operand (such as
`T[]`) is a single argument encoding (tags `1`–`4`). The two
shapes cannot alias, and byte-identical rows still merge.
Linking merges the rows of all units; objects constructed across
units carry their instantiation information as usual (§4.12.8,
§4.12.9).

A spelling is validated where its row is interned: a dotted
head — the template's own, or that of a nested instantiation — must
name a package the image knows: its own module path, a merged unit's
path or an import slot's target. Each type argument and each nested
template name must then resolve to an entry of the linked tables,
except the names this format spells without a table row: a scalar
keyword, `string`, `func` and `void`. The outermost template name is not
resolved; only its package head is checked. A spelling that fails
one of these checks, that is not a name followed by a type-argument
list, or that does not rebuild to the string it was interned under,
means a corrupt image: the run aborts with a `corrupt descriptor
spelling` diagnostic instead of landing on the same-named row of
another package (§4.12.9).

### 28.2.2 The Type-Descriptor Pool

The type-descriptor pool holds type shapes addressed by index
from the bytecode; the first consumer is the target signature of
an `as func` cast (§4.5). One descriptor per row:

| Field | Width | Content |
|---|---|---|
| descriptor | u16 length + descriptor | a type descriptor (§28.5); a count of `0` is the not-serializable default — a row is never empty in practice, the writer registers real signatures only |

The writer registers rows by serialized bytes: two shapes that
serialize identically occupy one row, and the instructions
referencing them share it. The loader validates every row as a
descriptor surface (§28.8).

## 28.3 Function Records

The function section holds one record per function, method and
constructor of the unit, in registration order. Each record:

| Field | Width | Content |
|---|---|---|
| name | u32 length + bytes | the qualified key (§3.6) |
| frame size | u16 | the frame size in bytes, eight bytes per slot: parameters (the receiver included), locals and scratch (§9.2) |
| parameter count | u16 | the formal count, including the implicit receiver slot of a method or constructor (§4.8.7) |
| return kind | u16 | the type-kind code of the return type (§28.5); `0xFE` for `void` |
| intrinsic id | u16 | `0xFFFF` for an ordinary function; otherwise an engine-internal identifier of a built-in intrinsic |
| native flag | u8 | `1` for a body-less `native` declaration (§7.5) |
| static flag | u8 | `1` for a static member (§4.8.8) |
| instance-method flag | u8 | `1` for a non-static member of a class, struct or enum (instance methods and constructors, §4.8.7); its frame carries the slot-0 receiver, and the native call bridge locates the receiver handle through it (§30.5) |
| abstract flag | u8 | `1` for a body-less abstract method declaration (§4.8.10); the record then carries the signature only, so consumer stubs see the obligation |
| generic flag | u8 | `1` for a generic record; a generic record then also carries a u16 type-parameter count, that many length-prefixed type-parameter names, and the type-parameter constraint block (§28.4). A free function's record carries the constraints its own declaration spells; a member function's type parameters belong to the owner's declaration, so its block is a lone `0` byte (§4.12.3) |
| constraint block | u8 + entries | after the names, the declared constraints — one conjunction list per type parameter (§4.12.12): a u8 entry count (`0` = the declaration constrains nothing; otherwise it equals the type-parameter count, and a mismatching count is a corrupt image), then per parameter a u8 conjunction count followed by that many constraint records: a u8 category — `1` nominal, followed by a length-prefixed type descriptor naming the class or interface target; `2` family, followed by a u8 family byte — `0` `number`, `1` `ordered`. A `0` category is meaningless (an unconstrained parameter writes the empty list) and is a corrupt image. The consumer's stub rebuild replays the declared constraints, so an imported template's arguments are re-judged at the consumer's own instantiation throat |
| method-own table | u8 + u16 + names + block | a method's own type parameters (§4.12.13): a u8 gate flag (`1` = the record declares its own type parameters; a wild flag is a corrupt image), then a u16 count with that many length-prefixed parameter names, then the own constraint block — the same shape as the row's block above, all-or-none against the own count |
| lambda flag | u8 | `1` for a function synthesized from a lambda expression; `toString` renders such a closure as `"lambda"` off this flag (§7.4), not off the synthetic name shape |
| default count | u16 | followed by that many default value records (§28.6) |
| bytecode size | u32 | followed by that many instruction bytes |
| line table | u32 count + per entry two u32 | the function's source positions (§28.3 "Line table") |
| try block count | u16 | followed by one variable-shape row per entry (§28.3 "Try blocks") |
| deferred block count | u16 | followed by two u32 values per entry (§28.3 "Deferred blocks") |
| local count | u16 | followed by one local descriptor per entry |
| source file | u32 length + bytes | the source path the function was compiled from |
| parameter descriptor count | u16 | followed by one parameter descriptor per entry |
| return descriptor | u16 length + descriptor | the return type descriptor (§28.5); present only when the return kind is not `0xFE` |
| handle mask size | u32 | followed by that many mask bytes |
| declared access | u8 | the record's trailing field: the declared access of this function, method or constructor (§4.8.2) — `1` `private`, `2` `protected`, `3` `public`. A free function's access rides nowhere else, while a member's access also appears in its owner's access tables (§28.4) |

**Defaults.** The default count is one entry per written
formal: for a free function it equals the parameter count; for
a method or constructor it is one less, because the receiver
carries no default (§7.2).

**Bytecode.** The instruction array is opaque here (§28.1) and
carries no position instructions. A
`native` record carries an empty array: the declaration is
body-less by contract (§7.5).

**Line table.** The field right after the bytecode array is the
line table: a u32 record count, then per record a u32 `pc` and a
u32 `line`. Records are sorted by `pc`, and equal `pc` values are
allowed. A record with a nonzero `line` marks the first
instruction of a statement, so source positions exist only where
this table says they do. A `line` `0` record marks the start of a
synthesized interval that owns no source statement — a
`finally`-clause trampoline, a handler, a deferred tail copy.
Readers treat equal-`pc` records as one position: the position's
line is the last nonzero line among them, and a position with no
nonzero record has no line of its own. The section is always
present; a module compiled with `--no-debug-info` carries count
`0`, and its functions then have no source positions. Line numbers
are full u32 values: an image keeps exact line numbers past 65535.

**Try blocks.** Each entry is one variable-shape row: three u16
values — the start and end bytecode offsets of the protected
range and the handler entry offset — then a u16 count of type
arms followed by that many u16 class-table indices (the caught
(the caught type and its alternatives, §8.2), then the same count of u16
instantiation-descriptor row indices, one per arm — `0xFFFF` marks an arm
whose caught type is not a generic instantiation (§8.2); a reader rejects
the image when the two counts disagree — the frame byte offset of the
local that receives the exception (u16), and the catch filter's
trampoline entry offset (u16; `0` = no filter).

**Deferred blocks.** Each entry is two u32 values: the start and
end bytecode offsets of one `defer` block's tail copy (§8.2). The
unwinding search matches the pc ranges a throw crosses against
these regions to find the deferred calls to run.

**Local descriptors.** Each entry is the frame byte offset
(u16), the byte size (u16), a parameter flag (u8, `1` for a
formal or the receiver), the declared type's kind code (u8,
§28.5), the bytecode offset at which the local becomes visible
(u16; `0` for entry — parameters and the receiver), and the
name (u32 length + bytes).

**Parameter descriptors.** One per written formal — a method's
receiver is not described: a flags byte (bit `1` set marks a `&`
formal, bit `2` a `const` formal; the other bits carry no meaning,
§7.2, §4.7.9) followed by a length-prefixed type descriptor (§28.5).

**Handle mask.** The field before the declared access byte tells
the garbage collector which frame slots to trace (§9.2). It covers the slots from
the first local — index equal to the parameter count — through
the last frame slot. Each slot carries a 2-bit code: `0` holds
no root, `1` a string handle, `2` a heap index (a class, struct
or array instance), `3` either; four slots share one byte, the
lowest-numbered slot in the two least significant bits. The
size is the band slot count divided by four, rounded up; a
record with an empty band — a `native` or intrinsic record —
writes size `0`.

## 28.4 Type Records

**Access bytes.** A member's declared access is one byte: `0`
default, `1` `private`, `2` `protected`, `3` `public` (§4.8.2). The
type-level access byte of a class, struct, interface or enum record, and
the declared access byte of a function record (§28.3), never carry `0`:
the writer resolves the default level at registration, and a loader
takes `0` or a value above `3` in one of them as a corrupt image
(§28.8).

**Structs.** One record per struct, in declaration order:

| Field | Width | Content |
|---|---|---|
| name | u32 length + bytes | the qualified key (§3.6) |
| field count | u16 | |
| const marker | u8 | `1` for a const struct (§4.8.12), `0` otherwise |
| field names | u32 length + bytes each | declaration order |
| field kinds | u16 each | the field type's kind code (§28.5) |
| field struct indices | u16 each | the struct-table index for a struct-typed field; `0xFFFF` otherwise |
| field class indices | u16 each | the class-table index for a class-typed field; `0xFFFF` otherwise |
| field descriptors | u16 length + descriptor each | §28.5 |
| constructor count | u16 | followed by that many u16 function-table indices, declaration order |
| field default count | u16 | equals the field count; followed by one default value record per field (§28.6) |
| constructor access | u8 each | |
| struct access | u8 | the declared access of the struct type itself (§4.8.2) |
| cell layout table | u16 each + u8 each | v2.36: the row's per-field storage layout — the field count's cell offsets (u16 each, in field order), then the field count's cell widths (u8 each, field order). Offsets must run-sum the widths; the row's total cells are the width sum, and a table that drifts from that derivation is a corrupt image (§28.8) |
| template declaration tail | u8 + u16 + names + block | v2.36: the generic-struct declaration face (§4.12.14), the class-record shape: a u8 template flag (`1` marks the template declaration) followed, for a template struct, by a u16 type-parameter count and that many length-prefixed parameter names, then the constraint block — the function-record shape (§28.3). A non-template row writes flag `0` and the zero count |

A field default of *no default* (§28.6) leaves the field at
its type's zero value; the others are applied at every
allocation (§4.7.2). A template declaration row carries
placeholder fields (the type-parameter kind, §28.5) with its
layout marked by the declaration tail; the allocations use the
instantiation rows synthesized at the instantiation points
(§4.12.14). A consumer's own instantiation points synthesize
closed rows the same way, and they ride this table as ordinary
own entries named by the instantiation's canonical spelling —
linking merges them with the template unit's rows of the same
arguments by name (§4.12.8).

**Classes.** One record per class, in declaration order:

| Field | Width | Content |
|---|---|---|
| name | u32 length + bytes | the qualified key (§3.6) |
| field count | u16 | the fields this class declares |
| super index | i16 | the class-table index of the superclass; `-1` for none |
| base edge | u8 + descriptor | the generic-base edge: a u8 presence flag — `1` when the base is a generic instantiation, followed by one length-prefixed type descriptor (§28.5) recording it; plain inheritance carries the flag byte `0` only. The erased super index stays the runtime chain; the edge lets a consumer rebuild the declared inheritance shape across units (§4.8.5) |
| const marker | u8 | `1` for a const class (§4.8.12), `0` otherwise |
| field names | u32 length + bytes each | |
| field kinds | u16 each | |
| field struct indices | u16 each | |
| field class indices | u16 each | |
| field descriptors | u16 length + descriptor each | |
| field access | u8 each | |
| method count | u16 | followed by that many u16 function-table indices: every member this class declares, static and instance, declaration order |
| method access | u8 each | |
| method virtual flags | u8 each | `1` for a `virtual` method (§4.8.9) |
| constructor count | u16 | followed by that many u16 function-table indices |
| constructor access | u8 each | |
| static field count | u16 | each entry: a u32-length name, a length-prefixed type descriptor, an access byte, a const flag (`1` = `const`), and a u16 slot index into the static slot table — `0xFFFF` marks a compile-time-folded constant, which carries its folded value as a default value record (§28.6) instead |
| static-initializer index | u16 | the function-table index of the class's static initializer (§4.8.8); `0xFFFF` = none |
| generic declaration tail | u8 + u16 + names | a u8 template flag (`1` marks the template declaration) followed, for a template class, by a u16 type-parameter count and that many u32-length-prefixed type-parameter names (§4.12.3) |
| constraint block | u8 + entries | the template class's constraint block, the function-record shape (§28.3) — one conjunction list per type parameter |
| class access | u8 | the declared access of the class type itself (§4.8.2) |
| implements edges | u16 + descriptors | the implements tail: a u16 count followed by one length-prefixed type descriptor per edge (§28.5). A bare edge is the interface kind with the interfaces-table row of the implemented interface; an instantiated edge is the interface-instantiation leaf, its argument positions carrying the type-parameter leaf where the clause names the class's own parameters. The consumer rebuilds the implements list from them, so the contract check and `as` casts survive the unit boundary (§4.12.8). `0` edges = the class implements nothing |
| prelude-mirror marker | u8 | `1` marks a row that mirrors a prelude member's declared record riding this image — the prelude units are library translation units that never generate, so their declared records ride every project image — not a declaration of this unit. The consumer's stub builder skips mirror rows (its own prelude injection is the same declaration); the row stays in the table because the runtime and the linker need one row per image (§3.9.4) |

The field list carries only the fields this class declares:
the full instance layout is derived at load time by walking the
superclass chain base-first (§4.8.5). Constructors also appear
in the method list; the constructor table selects them.

**Type-parameter constraint block.** The three template row
kinds — the class, interface and function records — all carry
the same constraint block after their type-parameter name
lists. The block opens with a u8 entry count: `0` means the
row carries no constraints of its own; any other count must
equal the record's type-parameter count (a partial block is
rejected as a corrupt image), entry i constraining parameter i
in declaration order. Each entry opens with a u8 category
byte: `0` unconstrained, `1` nominal, `2` kind-family. A
nominal entry is followed by a length-prefixed type descriptor
(§28.5) naming the constraint target — a class-table or
interface-table row, and that index joins the bounds pass of
§28.8 like the implements edges. A kind-family entry is
followed by a u8 family value: `0` = the `number` family,
`1` = the `ordered` family (§1.4).

**Interfaces.** One record per interface, in declaration order:

| Field | Width | Content |
|---|---|---|
| name | u16 length + bytes | the qualified key (§3.6) |
| static method count | u16 | followed by that many u16 function-table indices |
| constant count | u16 | each entry: a u16-length name, a length-prefixed type descriptor, a default value record (§28.6), and a u16 slot index into the static slot table — `0xFFFF` marks a compile-time-folded constant (the value record carries it), anything else is a runtime-initialized constant (§4.9.3) |
| signature count | u16 | each entry: a u16-length name, a u16 parameter count, per formal a flags byte (the parameter-descriptor flag encoding of §28.3) and a length-prefixed type descriptor, a length-prefixed return descriptor, and a u16 default count followed by that many default value records |
| static-initializer index | u16 | the function-table index of the interface's static initializer; `0xFFFF` = none |
| generic declaration tail | u8 + u16 + names | the generic-interface template marker, the class-record shape: a u8 template flag (`1` marks the template declaration) followed, for template interfaces, by a u16 type-parameter count and that many length-prefixed type-parameter names (§4.12.11) |
| constraint block | u8 + entries | the template interface's constraint block, the function-record shape (§28.3) — one conjunction list per type parameter |
| interface access | u8 | the declared access of the interface type itself (§4.8.2), the record's trailing field; its members stay implicitly public, so this byte gates the type name alone |

Interface constants are scalar or string (§4.9.3); their default
value record carries the folded initializer. Instance-method
signatures let a consumer resolve calls on an imported
interface-typed receiver and check the `implements` contract
across the package border (§4.9.1). The return descriptor is
always present: `void` is the `0xFE` kind byte. Interface
members are implicitly public and non-virtual, so no member access or
virtual bytes are recorded; the type's own access byte is still the
record's trailing field.

**Array types.** One record per distinct array type the unit
uses: the element kind (u8, §28.5), the element type index
(u16), and the rank (u8, §4.10). The element type index points
into the owning table for the element's kind: a struct element
names a struct-table row, a class element a class-table row, an
interface element an interface-table row, and a function element
a type-descriptor-pool row (§28.2.2) that carries the element's
function-signature descriptor; a primitive element has no named
row and the index is `0xFFFF`.

**Enums.** The enum section is four tables in parallel, one
row per enumeration, in declaration order. First the member
values: a u32 count followed by each value name (u32 length +
bytes). Then the qualified keys: one per enumeration (u16
length + bytes), no separate count. Then the member methods: a
u32 count followed by, per method, a u16 function-table index
and an access byte (§4.6.2). Finally the type access bytes: one
u8 per enumeration, the declared access of the enum type itself
(§4.8.2), parallel to the names.

**Static slots.** One record per runtime-addressed static the
unit declares — mutable class statics, runtime-initialized
interface constants, and static locals (§4.8.8);
compile-time-folded constants occupy no slot. Bytecode
addresses a slot by its index into this table:

| Field | Width | Content |
|---|---|---|
| name | u32 length + bytes | the member name |
| owner key | u32 length + bytes | the qualified key of the owning class or interface |
| owner kind | u8 | `0` class owner, `1` interface owner |
| runtime-const flag | u8 | `1` for a runtime-initialized constant |
| initializer flag | u8 | `1` when a static-initializer function assigns the slot |
| type | u16 length + descriptor | §28.5 |

## 28.5 Type Descriptors

A *type descriptor* is the recursive encoding of one declared
type. Descriptors appear as field descriptors, parameter
descriptors, return descriptors, static-slot types, interface
constant types, interface instance-method signatures, the class
record's implements edges and base edge, and as rows of the
type-descriptor pool (§28.2.2, §28.3, §28.4). On the
wire a descriptor is a u16 byte count followed by that many
descriptor bytes; a count of `0` records
a type not expressible in this grammar, and a consumer
rebuilding a stub for such a member degrades to an `int`
placeholder.

The descriptor bytes are a kind code followed by a payload:

| Kind | Type | Payload |
|---|---|---|
| `0` | `int` | none |
| `1` | `float` | none |
| `2` | `string` | none |
| `3` | a struct | u16 struct-table index |
| `4` | a class | u16 class-table index |
| `5` | an array | one nested element descriptor, then a rank byte (§4.10) |
| `6` | a boxed primitive | none (§4.11) |
| `7` | a function value | a parameter count byte, then count+1 nested descriptors: the parameters, then the return type (`0xFE` for `void`); each descriptor is followed by a u8 qualifier flags byte (bit `1` set marks a `&` argument, §7.2, §7.4) |
| `8` | `List` | one nested element descriptor (§4.12) |
| `9` | `Dict` | two nested descriptors: the key type, then the value type (§4.12) |
| `10`–`19` | `byte` `ubyte` `short` `ushort` `uint` `long` `ulong` `double` `bool` `char` | none |
| `20` | a type parameter | u8 ordinal: the parameter's declared position; the consumer names the leaf from the owning record's type-parameter names (§4.12.3) |
| `25` | an interface | u16 interface-table index |
| `27` | a generic class instantiation | u16 class-table index of the template row, a u8 argument count, a u16 length-prefixed head spelling, then that many nested argument descriptors (§4.12) |
| `28` | a generic interface instantiation | u16 interface-table index of the template row, a u8 argument count, a u16 length-prefixed head spelling, then that many nested argument descriptors (§4.12.11) |
| `29` | an enumeration | u16 enum-table row index (§4.6) |
| `30` | a generic struct instantiation | u16 struct-table index of the template row, a u8 argument count, a u16 length-prefixed head spelling, then that many nested argument descriptors (§4.12.14) |
| `0xFB` | not serializable | none |
| `0xFE` | `void` | none |

**Instantiation head spellings.** The head spelling of kinds
`27`, `28` and `30` is the instantiated template's qualified
name: a declared template carries its owning package path as the
prefix and the built-in containers stay bare — the same spelling
convention as the template-table head token (§28.2.1). The
spelling is a required field, not an annotation: a generic
instantiation's table-row key is the erased bare name, and the
two keys do not derive from each other, so when a consumer
rebuilds a declared derivation across units or compares an
instantiation cast target, the spelling is the qualified key's
only channel on the wire (§4.8.5, §4.12.8). The writer refuses to
emit a row with an empty spelling; the loader rejects a
zero-length spelling as a corrupt image. The struct family (`30`)
anchors the template row because the consumer rebuilds the
instantiation spelling from it — the closed row's canonical
spelling is not a resolvable table name; storage bytes keep the
closed row (§4.12.14).

**Ceilings.** A descriptor nests at most 8 levels deep and
spans at most 4096 bytes; a parameter descriptor list carries
at most 256 entries. The writer records a container whose
descriptor would exceed the nesting or size ceiling as *not
serializable*; a reader rejects a descriptor that exceeds
either.

## 28.6 Default Values and Default Expressions

A *default value record* is a fixed-layout record: every
channel is always present, and the tag selects which one is
meaningful. It appears as a formal's default (§28.3), a struct
field's default (§28.4) and an interface constant's value
(§28.4).

| Field | Width |
|---|---|
| tag | u8 |
| int channel | u32 |
| float channel | f32 |
| string index | u32 |
| long channel | i64 |
| double channel | f64 |
| expression length | u16, followed by that many expression bytes |

| Tag | Meaning |
|---|---|
| `0xFE` | no default |
| `0xFD` | the `null` literal, for any reference type |
| `0` | an `int` in the int channel; also `bool` (`0` or `1`) and `char` (the code point) |
| `1` | a `float` in the float channel |
| `2` | a `string`: the string index names the producer's string-constant pool (§28.2); the import merge remaps it into the consumer's pool (§28.7) |
| `15` / `16` | a `long` or `ulong` in the long channel (the `ulong` bit pattern) |
| `17` | a `double` in the double channel |
| `0xFB` | a default expression: the expression bytes hold the tree below |
| `0xFC` | a default outside the expressible subset: a consumer that must materialize it reports an error |

Struct field defaults and interface constants carry only
foldable tags — never `0xFB` or `0xFC` (§4.7.2, §4.9.3).

**Default expressions.** A default outside the foldable subset
rides a small expression tree; each node begins with a tag
byte:

| Tag | Content |
|---|---|
| `0` `1` `15` `16` `17` | a scalar literal in the matching channel width: 4 bytes for `int` and `float`, 8 for `long`, `ulong` and `double` |
| `2` | a string: a u32 string-constant index (producer pool) |
| `0xFD` | `null` |
| `0x20` | a reference to an earlier formal of the same function: a u8 formal index (§7.2) |
| `0x21` | unary negation, then one child tree |
| `0x22` | a binary expression: an operator byte (`0` `+`, `1` `-`, `2` `*`, `3` `/`, `4` `%`, `5` `<<`, `6` `>>`, `7` `&`, `8` `|`, `9` `^`), then two child trees |
| `0x23` | a call: a u16 length and the callee's qualified key, a u32 parameter count, a u8 argument count, then that many child trees |
| `0x24` | unary bitwise complement `~`, then one child tree |
| `0x25` | a function value by name: u16 length + bytes, the qualified key of the referenced free function or static method (§7.4) |
| `0x26` | a qualified static field read: u16 length + bytes, the qualified key of the static field (§4.8.8) |

A default expression tree nests at most 16 levels and spans at
most 4096 bytes; the writer records a default whose expression
would exceed either ceiling as `0xFC`, and a reader rejects a
tree that exceeds either.

The qualified keys carried by `0x25` and `0x26` are confined to
keys under the producing unit's own package path — when the
referenced target is an imported or prelude one, the writer falls
back to `0xFC` and the consumer rejects the default as outside the
subset. A lambda default never rides this tree and is recorded as
`0xFC`: the compiler eliminates the only case that could cross the
boundary at the declaration site — an exported declaration carrying
a lambda default in a library unit (a unit with no `main` entry) is
a compile-time error, and the forms capturing `this` or an instance
member get their own diagnostic (§7.2).

## 28.7 Import Slots

A reference to a declaration of another package is recorded as
an *import slot* appended to the table it belongs to: the
table's own entries occupy indices `0..n-1` and its imports
occupy `n..n+m`, so a compile-time reference to an external
declaration is a table index above the own-entry count. The
five import sections follow the table order of §28.2.

Every entry:

| Field | Width | Content |
|---|---|---|
| module path | u16 length + bytes | the target package path (§3.9.1) |
| name | u16 length + bytes | the qualified key (§3.6); an unqualified name when the owner key is set |
| parameter count | u32 | the target's formal count; meaningful for function slots |

The function section adds:

| Field | Width | Content |
|---|---|---|
| owner key | u16 length + bytes | empty for a package-level function; otherwise the qualified key of the owning class or struct |
| static flag | u8 | part of the linkage identity: a static and an instance member of the same name and arity are distinct slots |
| owner kind | u8 | `0` package-level, `1` class member, `2` struct member |
| owner ordinal | u16 | the member's position in the owner's table: the constructor-table index for a constructor, otherwise the method-table position with constructor entries skipped; `0xFFFF` for a package-level function |

Overloaded members share a name and a parameter count, so the
owner ordinal single-selects the target. The loader binds each
slot by loading the target package and locating the member
(§3.9.3).

The static-slot import section (§28.2) uses the function
section's record shape with its own owner-kind domain: `0`
class owner, `1` interface owner — an external static slot
reference names the owning type, never a member position.

## 28.8 Loading and Validation

A loader reads the image strictly and rejects it whole: a
rejected image never runs in part. The rejection sites:

- **magic.** Header bytes other than the magic → reject.
- **truncation.** A stream that ends mid-record → reject.
- **version.** Below 2.36 → reject with a "recompile with the
  current compiler" diagnostic; above 2.36 → reject with an
  "upgrade the toolchain" diagnostic (§28.1).
- **access bytes.** A function-record or type-level access byte
  of `0` or above `3` → reject as a corrupt image (§28.4).
- **count and length caps.** Counts and lengths are bounded
  before allocation. Capped at 2^24: the unit name, the string
  constant count and each constant length, the array type
  count, the function, struct and class counts and their name
  and field-name lengths, the enumeration count, the enum
  value count and each value name length, and each import
  section count. Capped at 2^20: the interface count, the enum
  member-method count and each function's line-table entry count. Capped at 2^16: local names,
  source-file paths and handle-mask bytes. A larger value is
  rejected before allocation.
- **descriptor indices.** After the type tables are read, every
  table index carried by a type descriptor — the struct, class,
  interface and enum indices of the row-bearing kinds, and the
  template-row
  index of each generic-instantiation leaf against its own family's
  table — in function parameter and return descriptors, field
  descriptors, the class record's declared static field types,
  static-slot types, interface constant types,
  interface instance-method signatures, the class record's
  implements edges and base edge, the nominal targets inside
  the class, interface and function records' constraint
  blocks, and the rows of the
  type-descriptor pool — must address an existing table entry.
- **array type rows.** An array type row with a function element
  must carry an element type index addressing an existing
  type-descriptor-pool row: the `0xFFFF` sentinel, an index past
  the pool table, or an index naming a non-function row → reject
  as a corrupt image (§28.4).
- **constraint blocks.** A block whose entry count is neither
  `0` nor its row's parameter count, a conjunction record with
  the `0` category, a family byte above `1`, or a nominal target
  that reads as the not-serializable descriptor → reject as a
  at or beyond the function's bytecode size, or a record `pc`
  below the previous record's → reject as a corrupt image
  (§28.3). At link time the bytecode stride walk additionally
  rejects a record `pc` that does not begin an instruction.
  corrupt image (§28.3, §28.4).
- **struct cell layout.** A cell layout table whose offsets do
  not run-sum its widths → reject as a corrupt image; the row's
  total cells are the width sum (§28.4).
- **owner kind.** An import slot with an owner kind above `2` →
  reject.
- **import tails.** An import count larger than its table's own
  entry count → reject.
- **handle mask.** A mask byte count other than the band size
  of §28.3 — the frame slot count (the frame size divided by
  eight) minus the parameter count, one code per four slots
  rounded up; zero for an empty band — → reject.
- **access bytes.** A type-level access byte, or a function record's
  declared access byte, of `0` or above `3` → reject (§28.3, §28.4).
- **entry key.** An empty key means no entry (a library image);
  a non-empty key must name a function of the image, or the
  image is rejected.

A rejected image surfaces as a load-time error of the loading
tool (§3.9.3); the language defines no recovery.
