# 3.8 Declarations

The normative rules for import directives, using directives and
scopes are §3.3–§3.5.

Type declarations — `enum`, `struct`, `class`, `interface` — each live on their
own page: [Enum](../04-types/enum.md), [Struct](../04-types/struct.md),
[Class](../04-types/class.md),
[Interface](../04-types/interface.md). This section covers the remaining
declarations: imports, variables, and type aliases.

### Import Declaration

```nlang
import io;                 // standard-library module
import lib;                // source, lib.ncu, or a library-package member
import utils.helper;       // dotted module path
import utils.*;            // recursive wildcard
```

An `import` declares which modules this **file** may reference — the
import set belongs to the translation unit and never leaks to other
files. The provider forms share one syntax:

| Source | Module path | Example |
|---|---|---|
| Project or library source | dotted path relative to the project or search root: directory path + file stem | `utils/helper.n` → `utils.helper`; root `lib.n` → `lib` |
| Compiled library | a loose `.ncu` whose file name is the full module path, or an identically named member in any library `.npkg`; the archive file name is irrelevant | `utils.helper.ncu` or member `utils.helper` → `utils.helper` |
| Standard library | the same source-or-package rule, with its directory on the default search path | `io.n` or member `io` → `io` |

Visibility:

| Reference | Import needed? | Call form |
|---|---|---|
| Same file | no | unqualified |
| Same directory, other project files | no (implicit) | unqualified **or** qualified |
| Cross-directory, same project, exact import | **yes** (`import utils.helper;`) | unqualified **or** qualified: `f()` / `utils.helper.f()` |
| Cross-directory, same project, wildcard | **yes** (`import utils.*;`) | qualified only: `utils.helper.f()` |
| External module | **yes** (`import lib;`) | unqualified **or** qualified: `f()` / `lib.f()` |
| Standard library `io`/`math`/`fs`/`thread`/`concurrent` | **yes** (`import io;`) | unqualified **or** qualified: `printLine(...)` / `io.printLine(...)` |

- Unqualified-name resolution covers the own file, same-directory files, and
  every module this file imports by its exact path: after
  `import lib;` the unqualified `f()` and the qualified `lib.f()` are both
  admissible. A wildcard import contributes no unqualified names for free
  functions — it admits qualified calls only; type names are not bound by
  that limit, once a module is loaded its types are reachable by their
  unqualified names (§3.9.3). Ownerless symbols (root built-ins such as the
  `Exception` class family, native host bindings) stay globally
  unqualified-visible.
- Wildcard `import utils.*;` is a **recursive prefix match** in module
  path space: every available path equal to `utils` or starting with
  `utils.` joins the import surface (`utils`, `utils.helper`,
  `utils.sub.x`, ...). It only abbreviates the import list — calls still
  write the full path. Source units and library-package members
  contribute to the same union.
- `import utils;` matches the root module `utils`; to reach modules
  beneath `utils/`, use the full path or a wildcard.
- Duplicate imports are idempotent; exact + wildcard overlap takes the
  union; importing the own module path or a same-directory file is a
  harmless redundancy.
- Resolution considers source across the whole search path first. With
  no source match, it searches loose `.ncu` images and library-package
  member tables in directory order. Source therefore wins even when an
  artifact appears in an earlier directory; within the artifact arm the
  first directory wins.
- Two source units resolving to the same dotted module path are a compile
  error naming both paths. Two library packages in the winning artifact
  directory that carry the same member are likewise an error naming both
  archives. A program package with an entry record is executable, not a
  compile-time import provider.
- Imported library code does not enter the consumer's unit image: the
  image records import references, and the loader relocates each module
  at run time along the same search path (the mechanism is in
  [Command-line Tools / ncc](../../cli-tools/ncc.md), "Artifacts and
  load-time linking").

*Informative:* diagnostics (examples):

```
Module 'utils.helper' is not imported. Add 'import utils.helper;' (or 'import utils.*;') at the top of this file.
Package 'io' is not imported. Add 'import io;' at the top of this file.
Module 'utils.helper' not found. Check the project Sources list or -I import path.
String import is removed. Use 'import <module>;' with an identifier path.
Function 'add' is not visible here. It lives in module 'utils.helper'. Add an explicit import ('import utils.helper;') or qualify the call ('utils.helper.add').
ambiguous call to function "dup": module 'alpha.dup' and module 'beta.dup' both match with equal distance; qualify the call with the module path.
"Int32 dup()" conflicts with an existing definition of the same name.
```

### Variable Declaration

```nlang
int x = 5;
float y = 3.14;
string s = "hello";
Color c = Color.Red;       // enum
Point pt;                   // struct (field defaults, or zero)
Node n = Node(7);        // class (heap-allocated)
Node n2;                    // class (null)
```

Struct variables take their field defaults — zero when no initializer, the
declared default when one is. Class variables default to null.

Construction uses assignment initialization: `Foo f = Foo(args);`; zero
arguments use `Foo f = Foo();`. The
C++-style `Foo f(args);` / `Foo f();` declaration form is retired and
reports `direct initialization is retired; write 'T name = T(args);'.`
The same spelling reports the retirement instead of a bare syntax error
at module scope, in a function body, and inside a struct body
(`struct S { Vec p(base.x); }`) or a class body
(`class C { Vec p(base.x); }`).
The bodyless function-declaration spelling keeps the `func` marker
(`func Foo f();`).

A declaration may list several declarators separated by commas, and
every declarator may use any of the first declarator's forms — plain,
`= value`, `= {…}` initializer, `[n]` sized, `[n] = [...]` sized with
entries:

```nlang
int a, b = 5;               // a is 0, b is 5
int xs[3], ys[2];           // two arrays of different lengths
Vec v = Vec(2), w = Vec();  // both constructed by assignment
List<int> l, m = {1, 2};    // m gets the brace initializer
int p[3], q;                // p is an int array, q is a plain int
```

Each declarator's type is the head type plus its own brackets: in
`int a[3], b;` the `b` is a plain `int`, not an array. A head type that
is itself an array (`int[] a, b;`) makes every declarator an array.

A name introduced by any declaration — variable, parameter, field, or
loop variable — must not reuse a visible type name: with `class Counter`
in scope, `int Counter = 5;` reports
`"Counter" names a type; it cannot be used as a variable name.`

### Default Values

A declaration without an initializer gets the type's default value (no
compiler warning is issued):

| Type | Default |
|---|---|
| the 8 integer types (`byte`, `ubyte`, `short`, `ushort`, `int`, `uint`, `long`, `ulong`) | 0 |
| `float`, `double` | 0 |
| `bool` | false |
| `char` | code point 0 |
| `string` | the empty string `""` |
| enum | underlying int value 0 |
| struct | every field's default (zero when no initializer) |
| class, interface, `Object` | null |
| arrays, `List`, `Dict` | null |
| `func` | null |

Reference types default to null: `== null` tests it directly, and using
the value without a null check — calling a method, accessing a member,
indexing, taking the length — raises a `null reference error` with a
backtrace at run time. `string` defaults to the empty string `""`,
usable directly (`.length()` is 0); null is not in the value domain of
`string` (see [String](../../specification/04-types/string.md)). An enum's default is the underlying
int value 0: with auto-incremented members that is exactly the first member —
after `Color c;`, `c == Color.Red` holds; an enum with explicitly
assigned non-zero values may default to 0, which lands on no member.

The type-specific declaration forms and their semantics
are on each type's page: [Enum](../04-types/enum.md), [Struct](../04-types/struct.md),
[Class](../04-types/class.md), [Interface](../04-types/interface.md).

### The default(T) Expression

`default` followed by one type in parentheses produces that type's
default value from the table above: `default(int)` is `0`,
`default(string)` is `""`, `default(List<int>)` is `null`, and
`default(Pt)` (a struct) is a zero record — a private copy with
every field at its default, equal in value to an uninitialized
local of the same struct. For a concrete type the value is fixed
at compile time and behaves exactly like a zero-initialized
declaration.

A type parameter may appear in the parentheses too — inside a
generic method body or a generic class body, `default(T)` reads
the type argument the instantiation bound, and produces that kind's
default at run time: a zero record inside `Box<Pt>`, `0` inside
`Box<int>`, `null` inside a reference-kind instantiation. Class
type parameters and method-own type parameters (§4.12.13) read the
same table.

### Type Aliases

`using Name = Type;` declares a **type alias** — a shorthand for any
type expression, usable everywhere a type is expected:

```nlang
using Grid = Dict<string, List<int[]>>;
using Ints = int[];
using BinOp = func<int, int>;

Grid g;                  // identical to the full type
List<Grid> lg;           // inside generic arguments
int apply(BinOp f) { ... }   // parameters and returns
```

**Semantics:**
- Aliases expand **before name resolution**: each use site is replaced
  by the type it names, so behavior is identical to writing the full
  type out.
- Scope is the **translation unit** — the same alias name may map to
  different types in different modules of one program.
- The right-hand side may **forward-reference** types declared later in
  the file (same as writing the type directly).
- An alias may reference **another alias**, but only one declared
  **earlier in the file** (textual order); a forward alias reference is
  a compile error.
- An alias name must not collide with classes, functions, other
  aliases, built-in type names (`List`, `Dict`, `func`, `int`, ...),
  prelude-declared names (`Object`, the
  exception family, `String`, `Array`, ...), or an indexed library package
  name (`math`, `io`, `fs`, `thread`, `concurrent`, or a third-party
  package found on the search path) in the same translation unit.
- The scope-opening form `using Foo;` (no `=`) is a different
  directive: it must name a package, and today every such directive
  is rejected — see §3.4.

**Restrictions:**
- The right-hand side must be a **type**: a **primitive type name**
  (`int`, `float`, `string`, etc.), a **class/struct/enum type name**
  (`using X = Counter;`), an **array type** (`int[]`), a **generic
  instantiation** (`List<int>`), or a **function type**
  (`func<int, int>`). **Member paths** (`using X = ns.Inner;`) are
  not supported — the declaration itself parses, but every use site
  fails to resolve.
- Aliases are type-position only; a value expression can never resolve
  to an alias.
- *Informative:* diagnostics anchored at a use site sometimes point at the `using` line
  (the expansion clone prefers the alias target's location).

### The Prelude Packages and Same-Name Priority

Every build automatically imports the two prelude packages, both
shipped with the toolchain: `lang` (`stdlib/lang.n`) declares the
exception family, the hierarchy root `Object`, and the declaration
holders `String` and `Array`; `containers` (`stdlib/containers.n`)
declares the base containers `List<T>`, `Dict<K,V>` and `Set<T>`.
All of them
are ordinary class declarations — constructor arity and method
surface are exactly what the files declare. See
[Library Conventions](../library/11-conventions.md).

A root-level declaration of the same name in your own code **shadows**
the prelude declaration — the innermost declaration wins in every
position (type references, constructor calls, member lookup):

```nlang
class Exception { }          // legal: shadows the prelude Exception

Exception e = Exception();   // resolves to YOUR class
```

The same-name rules are uniform:

- **Type positions and constructor calls** bind to the innermost
  declaration.
- **Variable names**: a variable cannot take the name of any type
  visible at that point. `int Exception = 1;` stays a compile error
  even under the shadow above — the name still resolves to a type.
- **Type aliases** cannot take a prelude-declared name
  (`using Exception = int;` is a compile error), shadow or not.

A declaration inside a package of your own (`alib.Object` in package
`alib`) does not shadow anything — only a root-level declaration does;
the qualified spelling `alib.Object` keeps both classes distinct.
