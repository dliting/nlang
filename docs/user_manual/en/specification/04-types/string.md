# 4.3 String

`string` is a primitive type whose value is an immutable sequence
of bytes holding text in the Unicode Transformation Format (UTF-8).
No operation modifies a string value in place.

The value domain of `string` excludes null: null is the empty
reference of the reference types, not a string value. Writing the
null literal in a string-typed position — initialization,
assignment, argument passing, return, comparison, case label,
concatenation — is a compile error. The empty string is written
`""`, and the named constant `string.EMPTY` (§17) names it too.

Two string values compare by content: `==` holds exactly when both
sides denote the same byte sequence. The ordering operators
compare the UTF-8 bytes, which is also code point order.

`length()` returns the number of bytes; `charCount()` returns the
number of code points. The string methods are defined in
§17.2.

*Informative:* `string` is a primitive, but unlike the scalar
types (integers, floats, `bool`, `char`) it is an **immutable
object** referenced by a handle. The sections below cover the
string type end to end: what it is, its memory semantics, how to
build and compare them, and escape sequences and interpolation
inside literals.

### Value semantics

String is a **value type** in the type system: assignment, parameter
passing, and return copy the handle, and `==` compares **content**, not
identity. The object behind the handle is immutable, so sharing a handle is
harmless — two names to the same string can never diverge. (Contrast with
`class`, a reference type: see [Class](class.md) and
§4.1.)

### Encoding and length

String literals are stored as their Unicode Transformation Format (UTF-8) byte sequence in the module string
constant table. `string.length()` returns the **byte count**, not the Unicode
code-point count — `"héllo".length()` is 6 (5 code points, but `é` is 2 bytes
in UTF-8); the code-point count is `charCount()`. Byte access and code-point
access are two different paths over the same string — see "The char bridge"
below. `io.printLine` writes the raw bytes verbatim to standard output, so the
console sees UTF-8; the full representation chain (source file, compiled
char, console) is on [Primitives](primitives.md) "Representation: from
source to console".

### Memory semantics

*Informative:* strings are **immutable objects** at run time: concatenation and substring
extraction produce new content, and an existing object's content never
changes. A string variable holds a handle (a reference) to its string object;
the handle is an internal representation only — the language surface is
value copy semantics throughout.

- **Constants live as long as the execution**: string literals from the
  source are created as immortal objects when the module starts executing
  and are never collected during the run.
- **Short-string interning**: runtime strings up to 40 bytes are interned by
  content — identical content shares one object. `==` still compares content;
  the semantics are unchanged.
- **O(1) appends**: `s = s + x` first records a concatenation node and
  flattens it into real content on first read, so appending in a loop never
  copies the whole string step by step.
- **Bounded memory**: unreferenced string objects are reclaimed by the
  garbage collector, so long-running programs (prompt-building loops and
  similar) do not grow memory without bound.

### Building strings

- **Concatenation**: `string + string` and `string + scalar primitive` (the
  scalar is coerced — see [Type Casts](casts.md) "Primitive → string coercion"; a char concatenates as its UTF-8 encoding, so `"x" + 'y'` is
  `"xy"`). `string - string` and the other arithmetic forms are compile
  errors.
- **Interpolation**: `${expression}` inside a literal — see below.
- **Escape sequences**: see below.
- **Explicit construction from a primitive**: a scalar primitive's
  `.toString()` / the primitive → string coercion — see
  [Type Casts](casts.md).

### Comparison

`==` / `!=` compare **content**. Relational ordering (`<`, `>`, `<=`, `>=`)
uses C `strcmp`-style byte-by-byte comparison (e.g. `"Z" < "a"` is true because
`'Z'` (90) < `'a'` (97)). Because strings are UTF-8 and UTF-8 byte order
equals code-point order, ordering is also correct for text beyond the American Standard Code for Information Interchange (ASCII):
`"é" > "z"` is true. Mixed string/non-string comparison is a compile error,
the null literal included — `s == null` is a compile error. The
full comparison rules are on [Operators](../05-expressions/operators.md) "Comparison".

### Escape sequences

Inside double-quoted literals:

| Escape          | Produces                                              |
|-----------------|------------------------------------------------------|
| `\n` `\r` `\t`  | newline, carriage return (CR), tab                   |
| `\\` `\"` `\'`  | backslash, double quote, apostrophe                   |
| `\0` `\a` `\b` `\f` `\v` | NUL, bell, backspace, form feed, vertical tab |
| `\uXXXX`          | the UTF-8 encoding of that code point (4 hex digits) |

`\uXXXX` covers 4-hex-digit Basic Multilingual Plane (BMP) code points only. **Adjacent surrogate-range
escapes combine into one code point**: `"\ud83d\ude00"` is U+1F600 😀
(as in Java); a surrogate-range escape appearing alone is a compile error.
char literals support the same `\uXXXX` form but **never accept the
surrogate range** (char excludes surrogate code points — see
[Primitives](primitives.md)).

Any other escape (e.g. `\q`, `\x`) is a compile error — escapes never pass
through as literal backslash pairs. A backslash before the interpolation
opener is not an escape either: `\${` reports `is not a supported
escape`, because a literal dollar is written `$$`. Escapes compose with
interpolation: `"${name}\n"` interpolates then appends a newline.

### String interpolation

```nlang
string name = "world";
string s = "Hello ${name}!";   // "Hello world!"
```

NLang supports `${expression}` interpolation inside double-quoted string
literals — the expression's value is rendered via the same coercion paths
as primitive → string and collection `toString()` (see [Type Casts](casts.md)).
Interpolation is rewritten at compile time into an equivalent string
concatenation — its semantics are exactly those of the handwritten
concatenation.

**Syntax constraints**:

- The content of `${...}` is an ordinary expression: member access,
  calls, arithmetic/comparison, and generic calls are accepted
  (`${obj.field}`, `${f(x)}`, `${a + b}`). A named argument, an `out`
  argument or an initializer is rejected.
- String and char literals, comments and nested interpolation are
  supported inside `${...}` (the lexer tracks the interpolation scope).
- `${expression}` is resolved in the enclosing scope; an undefined name
  produces the usual compile error.
- Empty `${}`, an unterminated `${`, and an expression that fails to
  parse produce a compile-time error.

**Dollar escape**: `$$` produces a literal `$` in the resulting string.
`$${name}` produces the literal text `${name}` (no interpolation). A lone `$`
not followed by `$` or `{` is preserved as a literal `$`.

```nlang
string name = "x";
string a = "$${name}";  // literal "${name}"
string b = "price: $";  // literal "price: $"
string c = "$$100";     // literal "$100"
```

**Conversion by type**: the identifier's type determines the coercion
applied at interpolation:

| Identifier type | Interpolated result    |
|-----------------|------------------------|
| scalar primitives (integer family, `float`/`double`, `bool`, `char`) | same rendering as concatenation |
| `string`          | none                   |
| `enum`            | the enum member name   |
| `Array`           | array content format (e.g. `"[1, 2]"`) |
| `List` / `Dict`   | calls `toString()` (collection content format) |
| `class`           | calls `toString()` (default: `ClassName@<heap position>`) |

### The char bridge

A string is a UTF-8 **byte string**; a char is one Unicode scalar value
(see [Primitives](primitives.md)). The bridge between them:

- **Byte access**: `s[i]` returns byte i as a `ubyte`; a negative
  offset counts from the end of the byte sequence, so `s[-1]` is
  the last byte (out of range
  throws the runtime error `string index out of range`).
- **Code-point iteration**: `foreach (char c in s)` binds each complete
  code point to `c` (UTF-8 decoding advances — multi-byte characters are
  never split) — see [Foreach](../06-statements/loops.md).
- **Code-point access**: `s.charAt(i)` returns the code point starting at
  byte i (a `char`); out of range or an invalid sequence throws a runtime
  error.
- **Counting**: `s.charCount()` returns the code-point count (contrast
  `s.length()`, bytes).
- **Parsing and construction**: `"65".toChar()` strictly parses a decimal
  code point as a `char`; in `"x" + 'y'` the char joins the string as its
  UTF-8 encoding.

### Null and the empty string

null is not in the value domain of `string`: `string s = null;`,
`s == null`, and passing null to a `string` parameter are compile
errors. The empty string is `""`, named by the constant
`string.EMPTY` (§17). An uninitialized string variable (the local
or field default) is the empty string. A native implementation
(a host callback or a native binding) that returns `string` must
hand back a real string: a null handle across the boundary is a
host-level run-time error (§7.5, §8.1). Byte access to the empty
string — `s[i]` — is a catchable run-time error, and it is
reported as a null reference, not as an out-of-range error: the
empty string carries no bytes and shares the null reference's
representation (chapter 8). `charAt` on the empty string reports
its ordinary out-of-range error instead; `length`, `indexOf` and
the rest work normally. See
[Class](class.md) for the class null semantics.

### String methods

The standard library provides string methods (substring, search, case,
splitting, `toInt`/`toFloat`, …). See [string methods](../library/17-string-methods.md).
