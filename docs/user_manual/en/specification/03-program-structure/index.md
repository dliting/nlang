# 3. Program Structure and Name Resolution

## 3.1 Compilation Units

A program is compiled from one or more `.n` source files. Each file
is one compilation unit (§0.4). Imports may add library units from
source or declaration stubs from compiled unit images (§3.9). All
units of one compilation — the project's own sources and the library
declarations resolved through the search path — join one program
scope: every top-level declaration enters one namespace tree, and
declarations in different units see each other under the rules of
§3.6.

The body of a compilation unit is ordered (§2.2): first the import
list, then the using directives, then the top-level members. An
`import` or `using` directive after the first top-level member is a
syntax error.

The top-level members are:

- type declarations: `enum`, `struct`, `class` and `interface`
  (chapter 4);
- top-level functions, bare or modifier-led (§2.2, chapter 7);
- module variables (§2.2);
- top-level statements (§3.2).

A variable declaration written at file scope declares a *module
variable*: one slot owned by the compilation unit, following the
`TopModuleVar` grammar (§2.2). Within its declaring unit it is read
and written by unqualified name like a local variable (§3.6); the
`static` modifier is accepted and redundant, and `const` gives the
same constant constraint as a local const (§6.1). A module variable
may share its name with a visible type declaration: a value position
binds the variable, while a type position — and a called
construction `T()` — binds the type (§3.6).

Module variables are initialized lazily under the same protocol as
a class's static fields (§4.8.8): the first use of any module
variable of the unit triggers the unit's initialization, which
stores the initializers in declaration order, exactly once; a
throwing initializer and the retry after it behave as §4.8.8
describes, and a read that reaches a module variable through a call
while its initialization is still running raises
`InitializationException` (§8.3) at the reading site. An
initializer may not directly read a module variable declared later
in the same unit — its slot has no stored value yet — and that
reference is a compile-time error.

## 3.2 Program Entry Points

The top-level statements of a compilation unit form its *script
body*. When the unit is compiled as part of a program, the compiler
synthesizes an entry function `int main()` whose body is the script
body in source order; the unit's declarations keep their program
scope as usual. The synthesized entry is an ordinary zero-parameter
function returning `int`. Top-level members — type declarations,
functions, module variables — are not statements and do not join
the script body: a unit that contains declarations only has no
script body and supplies no entry.

- It is a compile-time error if a compilation unit contains both a
  script body and an explicit `main()` function: the script body
  would be unreachable inside a second entry, so neither form is
  silently dropped.
- It is a compile-time error if an imported unit contains top-level
  statements: an imported unit contributes declarations only, and
  its statements would otherwise run at an unpredictable point.

A build has at most one entry function. If several units of one
build each supply an entry — an explicit `main()` or a script body —
it is a compile-time error. A build whose units supply no entry
produces a library package with no entry record (§3.9).

Execution of a program begins by calling its entry function; the
value the entry returns becomes the process exit status
(chapter 9).

## 3.3 Import Directives

An import directive names a *module path*: a dotted name denoting one
module, whether supplied by the project, a library source file, a loose
`.ncu` image, or a library-package member (§3.9). The grammar is §2.2;
the two forms are:

```nlang
import utils.helper;      // one module
import utils.*;           // wildcard: the whole subtree
```

An import has two effects for the importing compilation unit:

- the imported unit's declarations join the program scope (§3.1);
- the named path is *opened* in the unit's *import gate*, which
  governs qualified access to that path's members (§3.6).

A project unit automatically opens the paths of all project units
in the same directory; no import is needed for qualified access to
them. A library unit inlined through the search path opens nothing
automatically: it sees only what it imports explicitly.

The wildcard form `import p.*;` opens `p` and every module path
below `p`, recursively. The candidates are the union of project
units, source-library units and library-package members. For a flat
module set the wildcard is equivalent to the exact `import p;`; a
library with submodules opens them all in one stroke. It is a
compile-time error if the wildcard matches no unit (`No modules
matched import '<path>.*'. Check the project Sources list or -I
import path.`). A module path may also name a segment with a
reserved word: after `import` and after each `.` of a path, a
reserved word reads as a segment name, so `import web.static;`
opens the `static` submodule of `web`.

An import of a path that none of those source or artifact forms
supplies is a compile-time error. Importing the same path more than
once, from one unit or several, is idempotent.

## 3.4 Using Directives

A using directive follows the import list and precedes the
top-level members (§3.1). The grammar is §2.2; the two forms are:

```nlang
using Buffer = FileStream;   // alias form
using utils;                 // scope-opening form
```

The alias form `using Name = Type;` binds `Name` as another name
for the named type throughout the compilation unit. Chapter 4
defines type aliases and their expansion. It is a compile-time
error if an alias name is declared twice in one compilation unit,
or collides with a top-level declaration of that unit, a built-in
type name, a built-in class name or a library package name in the
library index. An alias may share its name with a declaration of
another compilation unit: the alias is expanded within its own
unit before the units are merged.

The scope-opening form `using Name;` names a package: if `Name`
resolves to a non-package or resolves to nothing, it is a
compile-time error.

*Informative:* in the current implementation no unqualified identifier
denotes a package — packages are reachable only through import
paths and qualified names — so the scope-opening form is always
rejected today. The grammar keeps the form for a future proposal
that gives package names an unqualified spelling.

## 3.5 Scopes

A *scope* is the region of a program in which a name denotes its
declaration. NLang has three kinds of scope:

- the *program scope*: the top-level members of every compilation
  unit of the build (§3.1);
- the *function scope* of each function: its parameters and the
  declarations of its body's outermost block;
- the *block scope* of each braced paragraph (§2.5): the
  declarations written directly in it.

A declaration is visible from its declaration statement to the end
of the enclosing scope; referring to a local name before its
declaration is a compile-time error. A local declaration statement
`T x = e;` binds `x` at the statement and evaluates `e` at that
point in statement order (chapter 6).

This order constraint governs function- and block-local names.
Program-scope members carry no order: a type, a function and a
module variable are visible wherever §3.6 admits them, whatever
line each declaration occupies. The only order rule that reaches a
module variable is §3.1's: an initializer may not directly read a
module variable declared later in the same unit, and that reference
is a compile-time error.

Within one function, storage is bound to the name, not to the
declaration: a block that redeclares a name already declared in an
enclosing or preceding sibling block reuses the same storage, and a
write through the inner declaration is observable through the outer
name after the inner block ends. Redeclaring a name with a
different type is accepted; the value observable through the outer
name afterwards is unspecified (§0.4).

*Informative:* block scoping constrains visibility only. A future
proposal may give each block its own storage; until then, the
sharing rule above is observable behavior.

## 3.6 Name Lookup

A *unqualified identifier* is an identifier written without a qualifying
path. In value position, an unqualified identifier resolves by a walk from
the innermost scope outwards: the enclosing blocks, then the
function scope, then the program scope. The first binding found
wins; §3.7 governs when an inner binding shadows an outer one.

At program scope, visibility depends on what the name denotes:

- a *top-level function* is visible by unqualified name only if it is a built-in
  function or it is declared by a unit in the same directory as the
  referring unit. A function declared in another directory is not
  unqualified-visible; the diagnostic names the module that declares it.
  Visibility admits the name to lookup, not the function to the caller:
  a foreign unit's declared access still gates the use (§7.1, §4.8.2) — a
  `private` foreign function is denied on the unqualified and the
  qualified path alike, with the standard not-found diagnostic; a
  `protected` foreign function is denied to a caller outside its
  owning package — the qualified path reports the standard not-found
  diagnostic, and a bare name that opened its visibility channel gets
  the explanation naming the member and its package (§4.8.2) — while a
  module of the owning package reaches it through an opened channel
  (§7.1).
- a *module variable* is visible by unqualified name under exactly
  the same conditions as a top-level function of the same declaring
  unit: the rule above governs its visibility and the foreign
  declared-access denial alike. Qualified name `p.x` names it through
  the import gate like any other member of `p` (§3.3), and a foreign
  `private` module variable reads — like a foreign `private` type —
  as not a member of that package. Where a visible type declaration
  shares the name, a value position binds the variable while a type
  position — and a called construction `T()` — binds the type
  (§3.1).
- a *type* (class, struct, enum or interface) declared at top level
  is visible program-wide, whatever directory its unit lives in. In a
  build of several units, a bare type position binds the referring
  unit's own same-named declaration outright; among foreign
  candidates the admitted ones compete (§3.9.3), several admitted
  candidates diagnose an ambiguity naming every owner's package,
  and a foreign type whose declared access denies this unit (§4.8.2) is no
  candidate at all — the lookup reports it as unresolvable.
- if the walk finds no binding, an unqualified identifier may still resolve
  to a built-in class name; §4.11, §4.12, §8.3 and chapter 10
  enumerate the built-in classes.

In type position, the same walk runs restricted to type bindings: a
value binding does not hide a type binding.

A *qualified name* `p.m` reaches the members of the module or
package `p` only through the import gate of the referring
compilation unit (§3.3): the path `p` must be opened, by an
explicit import or by the same-directory rule. Member lookup inside
`p` does not continue into outer scopes. Longer chains resolve
segment by segment: when a segment after an open module path names a
type, the segments beyond it resolve inside that type — a static method, a static field or an
enum member, at any depth — so `p.K.m` and deeper chains such as
`p.E.v.method()` name the same member as the bare type-name
spelling (§4.8.8), a library path behaving exactly like a project
path. Each member's declared
access (§4.8.2) applies on top of the gate: a foreign `private`
member never resolves — a type reads as not a member of that
package, a function as the standard not-found diagnostic; a
foreign `protected` class member resolves only inside the body of
a subclass; and a `protected` top-level declaration resolves for
the modules of its owning package — the first segment of the
module path decides package membership — staying unresolved
outside it (§4.8.2, §3.9.3). §3.9 defines module
naming, path resolution and the gate in full.

Overload selection among same-named functions is defined in
chapter 7.

## 3.7 Shadowing and Redeclaration

An inner binding shadows an outer binding of the same name: within
the inner scope's visibility region, the unqualified name denotes the
inner declaration. Shadowing changes visibility only; storage
follows §3.5.

- A local declaration may shadow a top-level function name.
- It is a compile-time error if a local declaration reuses a name
  that denotes a type visible at the declaration point.
- Two top-level declarations of the same kind and name in one unqualified-name
  pool conflict and are a compile-time error, except that
  top-level functions may overload: same name, different parameter
  lists (chapter 7). A module variable that shares its name with a
  top-level function in its unqualified-name pool conflicts too:
  the same unqualified name could not answer both the value
  position and the call position.
  The *unqualified-name pool* of a unit is the set of units
  whose top-level functions it sees by unqualified name (§3.6).
- The same function name or the same type name in different unqualified-name
  pools is accepted: the declarations keep separate identities
  under their qualified paths (§3.9). A function name and a
  type name that collide anywhere in the program conflict,
  whatever pools they live in.
- Within a generic declaration, a type parameter shadows a visible
  outer type declaration of the same name (class, interface, struct,
  or enum): bare type positions inside that declaration's body bind
  the type parameter, the same discipline as a formal shadowing a
  same-named outer variable (§4.12.2). A type parameter names no
  value — value positions (functions, fields, enum members) are
  unaffected by this shadowing.
