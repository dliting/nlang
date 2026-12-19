# 4.5 Type Casts

The normative rules for cast expressions are §5.5; the implicit
conversion rules are §4.4.

There are two ways to convert a value between types: the explicit `as`
operator (scalar widening and narrowing, numeric↔char, unboxing, struct
unboxing, class downcast, interface target, function target, array
target), and implicit coercion to `string`. Which
conversions between scalar-family members are implicitly legal
(widening, range containment, integer→float) is decided by the
conversion matrix — see §4.4.

### Explicit cast (`as`)

```nlang
expr as TypeName
```

`as` is NLang's only explicit conversion form (there is no C-style
`(T)expr` prefix cast). *Informative:* a prefix form cannot be told
apart from a parenthesized expression reliably — the parser cannot
distinguish `(foo) + bar` from `(foo + bar)`; the keyword operator has
no such ambiguity, matching C#, TypeScript, and Kotlin. Eight classes of
conversion are supported:

- **Scalar conversions** (a narrowing or cross-sign pair truncates the
  bits, the C# unchecked equivalent): `d as int` (double→int), `d as
  float` (double→float), `l as int` (long→int), `s as ubyte` (reverse
  cross-sign). The other direction is legal too — `l as double`
  (long→double), `i as float` (int→float), `b as int` (ubyte→int)
  spells a widening the matrix already admits, for a program that wants
  to state the conversion instead of relying on it. An enumeration
  operand or target is the `int` it is at run time (§4.6), so `c as byte`
  and `c as double` are the `int` conversions they read as. Explicit
  means user-acknowledged: **no lossy-conversion warning is emitted**, in
  either direction.
- **Numeric ↔ char**: `c as int` reads the code point; `65 as char`
  constructs a char explicitly, validating the scalar value at run time
  (a surrogate or a value above U+10FFFF throws the runtime error
  `value is not a valid Unicode scalar value`).
- **Unboxing**: `o as int` / `o as long` / `o as string` — unwrap a boxed
  primitive; all 12 scalars can be unboxed, and an enumeration target
  reads its boxed value back through the same rule. A `null` receiver or
  a boxed value of another type raises a catchable `InvalidCastException`
  whose `message` reads `NLang VM: invalid unbox - expected X, got Y`
  (X/Y the target/actual, `null` when the receiver is `null`; §8.3).
- **Struct unboxing**: `o as Point` — verify the struct identity of the
  record inside the box, then copy the record out as a fresh copy
  (§4.11.3). A mismatched identity or a `null` operand raises a
  catchable `InvalidCastException` — a struct unbox has no null form;
  `null` has no struct identity to check.
- **Class downcast**: `o as SubClass` — verify the runtime class of `o` is
  `SubClass` or a subclass thereof; the target can be a generic
  instantiation, `o as Box<int>` verifying against the instantiated
  class, and the argument comparison recurses: a nested instantiation
  target (`o as Box<Box<int>>`) compares the nested heads argument by
  argument, and a cross-module instantiation edge matches against the
  qualified spellings carried on the wire (§4.12.8). A mismatch raises
  `InvalidCastException` — catchable with `catch`, its `message` reading
  `NLang VM: invalid cast - expected X, got Y` (X/Y the target/actual
  class leaf names); uncaught, the process exits with a non-zero code.
  `o as Object` is a
  no-op (allowed for symmetry); an upcast can be spelled with `as` too —
  `w as Box<Dog>` lifts a `Wrap<Dog>` instance explicitly to its
  substituted base (§4.8.5).
- **Interface target**: `o as Greeter` — read the interface handle back
  out of its `Object` slot: the run time walks the operand's class
  chain — its own implements row and every ancestor's — checking
  whether it implements the target interface; the target can be a
  generic instantiation — `o as Pred<int>` distinguishes by the
  interface edge's arguments, a `Pred<long>` that is not the same
  edge is rejected; a mismatch raises a catchable
  `InvalidCastException` otherwise; `null` passes through as `null`
  (§4.11.4).
- **Function target**: `o as func<int, int>` — compare the operand's
  function-record signature against the target position by position:
  the parameter count, the per-position `&` qualifier, and every
  formal and the return — leaf spellings compare leaf by leaf,
  instantiated heads (`func<Box<int>, Box<int>>`) compare their
  arguments recursively, cross-module alike through the wire-carried
  qualified spellings; a mismatch — or an operand
  that is no function value at all — raises a catchable
  `InvalidCastException`; `null` passes through as `null` (§4.11.4).
- **Array target**: `o as int[]` reads an array value back out of an
  `Object` (§4.11), and `a as int[,]` states the rank promise of a
  bracket-free `Array<T>` value explicitly — both run the same
  run-time check, which verifies the rank and the element type
  together. The element type may be a generic instantiation —
  `o as Box<int>[]`, `o as Box<int>[,]` — verifying against the
  instantiated element type, or a function type —
  `o as func<int, int>[]` compares the element signatures. A
  mismatch raises a catchable `InvalidCastException`
  (`array rank mismatch` with the expected and actual ranks, or
  `array element type mismatch`); `null` passes through as `null`.
  A mismatch between two bracket spellings — `x as int[,]` where
  `x` is `int[]` — is rejected at compile time: both sides have
  already promised their rank (§4.10.7); the jagged form `[][]` is
  rejected at every as-target (§4.10.1).

`as` covers the pairs the matrix does not admit, and it is also the
explicit spelling of a conversion between two scalar primitives that the
matrix admits implicitly — `l as double`, `i as float`, `b as int`
(§4.4). The operator is the warning-free form of those: the bare form of
the two lossy ones reports `implicit conversion from 'Long' to 'Double'
loses precision` (§4.4), and `as` is how the program says the loss is
intended.

What `as` still refuses is an implicit edge that reaches a non-scalar
type: `n as string` is a compile error (`` `as` cannot perform implicit
conversion `Int32` → `String` ``) — those conversions render text
(§4.4), they do not convert the value, and the only ways into `string`
through `as` stay the unboxing of a boxed string and the function-value
render of §5.5.

**Forbidden `as`**:

- `string → numeric`: `"5" as int` is a compile error (`` Invalid cast:
  `String as Int32` is not allowed ``) — use the standard library's
  `s.toInt()` / `s.toFloat()` / `s.toLong()` / `s.toDouble()` family (see
  [string methods](../library/17-string-methods.md)).
- `bool` to or from any numeric type: bool reaches `string` by coercion
  (the `"ok=" + true` example below) and `Object` by boxing (§4.11), but
  converts to and from no numeric type.
- An array operand with a non-array target is rejected outright
  (`ia as int`, `ia as Object` — "the cast operand is an array"):
  an array value reaches `Object` by plain assignment (§4.11.1),
  reaches `string` through `toString()`, and converts to no scalar
  type (see
  [Known Limitations](../reference/known-limitations.md) for the full array-value
  conversion rule).

The Object side of unboxing/downcasting is on
[Object and Boxing](object.md).

### Primitive → string coercion

When a scalar primitive (any of the 12) appears where a string is
expected, NLang automatically coerces it to its string form. Most common
in concatenation, but it also fires on direct assignment, field storage
and arguments of functions declared in your own code. **Package (library)
calls are the exception** — a library `string` parameter takes `string`
only (see [Library Conventions](../library/11-conventions.md)).

```nlang
string s1 = "x" + 5;       // "x5" — int coerced to "5"
string s2 = 5 + "x";       // "5x" — symmetric
string s3 = "x=" + 2.5;    // "x=2.5" — double shortest round-trip
string s4 = "x" + 'y';     // "xy" — char coerced to its UTF-8 encoding
string s5 = "ok=" + true;  // "ok=true" — bool coerced to true/false
string s6 = "n=" + 5000000000;   // "n=5000000000" — long printed directly
string s7 = "a" + 1 + "b" + 2.5 + "c";  // "a1b2.5c"
```

**Rendering rules**: bool → `true`/`false`; char → the Unicode Transformation Format (UTF-8) bytes of its
code point (1–4 bytes); the integer family prints in decimal as-is
(narrow integers and long/ulong alike); float and double use
**shortest round-trip** rendering — the shortest decimal representation
for which `parse(format(x)) == x` holds (`0.5` rather than `0.500000`;
`0.1` prints as `0.1`, not the internal binary approximation). print,
string methods, and interpolation share the same conversion point.

### Object.toString() protocol

All class instances inherit `string toString()` from `Object`. The default
implementation returns a `ClassName@<heap position>` form (e.g.
`"Point@7"`, `"Point@ff"`). User classes override it by declaring `string toString()
{ ... }` — dispatched by name, like `equals`/`getHashCode`. See
[Object and Boxing](object.md).

```nlang
class Point {
    public int x;
    public int y;
    string toString() { return "P(" + this.x + "," + this.y + ")"; }
}
```

Conversion table:

| Receiver          | `.toString()` result          | Overridable? |
|-------------------|-------------------------------|--------------|
| class (user override) | user-defined             | yes |
| class (no override) | `ClassName@<heap position>` form | no (Object built-in) |
| enum              | enum member name (e.g. `"Red"`) | no |
| all scalar primitives | same rendering as the →string coercion | no |
| string            | itself (identity)             | no |

**Implicit coercion**: `"x" + obj` automatically calls `obj.toString()`,
as in Java/C#. This applies to class, enum, and all scalar receivers.
struct receivers are **permanently excluded** — `"x" + structInstance`
is a compile error (struct is NLang's plain-data type; use class for
object semantics). See [Struct](struct.md).

**Enum name output**: `Color.Red.toString()` returns `"Red"` (not `"0"`).
The compiler embeds one name table per enum; the VM looks the member name
up by value with `OP_Enum_to_str`. A value beyond the table throws at run
time; a value skipped by explicit member numbering converts to the empty
string. See [Enum](enum.md).

**String identity**: `"hello".toString()` returns `"hello"` — the
compiler treats it as an identity — no conversion happens.

**Limitations**:
- No warning when implicit coercion happens (silent, like Java)
- `struct.toString()` / `"x" + structInstance` — permanently rejected
