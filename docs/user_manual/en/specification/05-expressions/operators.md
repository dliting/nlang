# 5.10 Operators

The normative rules are §5.1–§5.3.

### Arithmetic

```nlang
a + b    a - b    a * b    a / b    a % b
```

Integer division truncates toward zero. Division/modulo by zero throws a
runtime error — this includes floating-point division by zero, which
throws rather than producing IEEE 754 ±inf/NaN (NLang diverges from
C/C++/Java here). `%` on floating-point operands takes the fmod remainder
(`7.5 % 2.0` = 1.5).

**Integer overflow** wraps silently in two's complement (C-style):
`INT_MAX + 1 == INT_MIN`. There is no SafeInt-style checking.

**Numeric promotion**: integer operands narrower than int are first
promoted to int; the result type is then the smallest type that can
implicitly receive both operands:

- `int + int` → `int`; `byte + byte` → `int`
- `int + uint` → `long`; `long + uint` → `long`
- mixing `int`/`long` with `ulong` → compile error (unify the sign domain
  explicitly first)
- `int + float` / `float + int` → `float` (symmetric); any `double`
  operand → `double`

So `1 + 2.5 == 2.5 + 1 == 3.5` (symmetric). The result type is the
promoted type; assigning back to a narrower type requires an explicit
`as` (constant fit excepted). bool and char take no part in arithmetic.
The complete promotion and conversion rules are on
[Types](../04-types/index.md).

`string + string` is concatenation; `"x" + 'y'` (char
implicitly converts to string) and `+` with a scalar operand concatenate
the same way. `string - string` and the other arithmetic forms are
compile errors. See [String](../04-types/string.md).

A type-parameter value inside a generic class's method body
concatenates the same way: `"v=" + item` and `item + "!"` in both
orders convert by the argument's kind and fold into the result
(§4.12.9).

### Array arithmetic

When one or both operands of `+`, `-`, `*`, `/` is a numeric
array (int, long, float, double elements), the operator lowers
to the [tensor](../library/19-tensor.md) package's kernels —
`a + b` is `tensor.kernel.add(a, b)` with right-aligned
broadcasting; `2 * x`, `x - 1` and `1 - x` ride the scalar
arms (`1 - x` lowers to the reversed arm
`tensor.kernel.rsubScalar`, since `-` has no commute); `-a`
is `tensor.kernel.neg`. Both array operands must carry the
same element kind — no silent widening between arrays; the
scalar side converts by the ordinary rules. The operators are
spellings of `tensor.kernel.*` calls: an import inside the
package (`import tensor;`, `import tensor.kernel;` or a
package wildcard) must be present, and a missing import is
diagnosed as such.
Compound assignment on arrays (`a += b`) is rejected — use
the plain assignment with the operator form. `string + ...
` keeps its concatenation reading, and array identity
comparison (`==`/`!=`) is unchanged. See
[Tensor](../library/19-tensor.md) §19.5.1.

### Shift

```nlang
a << b    a >> b
```

Bitwise left and right shift. **The left operand decides the result
type** (the Java/C# rule): integer left operands narrower than int are
promoted unarily to int (`byte << 2` is an `int`). The count (right
operand) follows the ordinary implicit-conversion rule into the result
type (the [Types](../04-types/index.md) table): an int count works
on int and long result types but not on uint or ulong, a long count only on
long, and a constant count that fits the result type works on any integer
result. Anything else is a compile error naming both the result type and
the count's type (`1 << longCount`). enum
members use their int32 underlying type directly
(`Color.Green << 1 == 2`). float, double, bool, char, and string
operands are compile errors (`operator '<<' requires integer operands`);
a null operand reports `null is not a valid shift operand`.

`>>` on a signed type is an arithmetic shift (sign-extending,
`-8 >> 1 == -4`); on an unsigned type it is logical (zero-fill). `<<`
wraps in two's complement (`1 << 31` on int is `INT_MIN`). The count
must lie in `[0, bit width)` — a negative count or one that reaches the
type's width throws a runtime error (the division-by-zero family),
neither C undefined behavior nor Java mask wrapping.

Precedence sits between relational and additive: addition binds tighter
than shift (`1 << 2 + 3` is `1 << 5`), shift tighter than relational
(`1 << 2 < 8` compares `4 < 8`).

**Compound forms** `<<=` / `>>=` store back into the left value's
declared type — no unilateral promotion to int
(`byte b <<= 2` stays byte, so `1 <<= 7` wraps to -128 in the signed
byte type) — and store implicitly like the `+=` family does. The count
follows the binary form's admission rules (ordinary implicit conversion
into the result type, a constant count admitted whenever its value fits,
the `[0, bit width)` runtime check),
so `b <<= 200` is a compile error and a negative variable count throws
the named runtime error. Supported left values are the
compound-assignment family (locals, fields, subscript elements); see
[Compound Assignment](../06-statements/index.md).

Inside a generic argument list a `>>` still closes the nested type
(`List<List<int>>`); only at expression depth does it act as the shift
operator, so the two never conflict.

### Bitwise

```nlang
a & b    a ^ b    a | b    ~a
```

The binary bitwise operators `&` (and), `^` (exclusive or) and `|` (or)
require integer operands; enum member literals take part as their int32
underlying type while enum-typed variables are rejected (exactly how
`<<` treats them), and char, bool and float operands are compile errors
— convert with an explicit `as` to take part. The result type follows
the arithmetic family's symmetric promotion rules: `int & long` is long,
`byte & byte` is an `int`. Unlike shift, the bitwise operators carry no
"count" semantics — both operands promote on equal footing:
`-1 & 1099511627776` is legal, is long and keeps bit 40 (integer
literals have no type suffix; one beyond the int range automatically
takes the long carrier). The unary `~` (bitwise complement) applies the
same unary promotion to its operand: `byte`, `ubyte`, `short` and
`ushort` promote to `int`, while `int`, `uint`, `long` and `ulong` keep
themselves; `~5` is `-6`, in two's complement. Bitwise operations have
neither a runtime range check nor overflow.

Precedence: `~` sits with the other unary operators; `&`, `^` and `|`
bind looser than the equality comparisons and tighter than the logical
operators `&&` and `||` — `5 & 3 == 1` reads as `5 & (3 == 1)`, the C
family convention. The compound forms `&=`, `|=` and `^=` follow the
compound-assignment family's rules as a whole: store back into the left
value's declared type with an implicit narrowing, like `+=` and `<<=`;
see [Compound Assignment](../06-statements/index.md).

### Comparison

```nlang
a == b   a != b   a < b   a > b   a <= b   a >= b
```

Comparison results are always **`bool`** (`true` / `false`).

**Comparison operands are typed**:

- **Mixing string with non-string is a compile error** (`"a" < 5`,
  `5 == "a"`), the null literal included — `s == null` is a compile
  error (null is not a string value, §4.3). `c == null` compares a
  class/reference operand against the null sentinel by identity.
- **Numeric pairs** get the same symmetric promotion as arithmetic:
  `-2 < -1.5` promotes to double and is true; `1 == 1.0` is true. See
  [Primitive Types](../04-types/primitives.md).
- **char compares only with char** (`'a' < 'b'` is legal); comparing a
  char against a number goes through no implicit conversion — take the
  code point first with `c as int` (`a char value can only be compared
  with a char value`).
- **bool compares only with bool, and only for equality**: `true == true`
  is true, but ordering a bool is a compile error (`bool values cannot be
  ordered; only == and != are supported`), and so is comparing a bool
  with any other type (`a bool value can only be compared with a bool
  value`).
- **String equality** compares content; string relational order is a
  C `strcmp`-style byte-wise comparison (e.g. `"Z" < "a"` is true because
  `'Z'`(90) < `'a'`(97)). Since strings are stored in the Unicode Transformation Format (UTF-8) and UTF-8 byte order
  equals code-point order, the ordering is also correct for text beyond the
  American Standard Code for Information Interchange (ASCII): `"é" > "z"` is true. See [String](../04-types/string.md) "Comparison".
- **Class/reference equality** (`==`, `!=`) is identity (same heap
  object). For value comparison, use the `equals` method and override it in
  your own classes — `==` is unaffected by the override; see [Object and Boxing](../04-types/object.md)
  "Protocol methods" and [Class](../04-types/class.md)
  "Virtual methods and overriding".
- **Struct equality** (`==`, `!=`) compares by field value — two
  structs of the same type with equal fields are equal (nested struct
  fields recurse, `string` fields compare content, reference-shaped
  fields compare identity). Ordering a struct is a compile error
  (`struct values cannot be ordered; only == and != are supported`), and
  so is comparing one with a struct of another type, a scalar, or null
  — a struct is never null (`a struct value can only be compared with
  a struct value of the same type`). See [Struct](../04-types/struct.md).
- **Function equality** (`==`, `!=`) compares handle content: two
  references to the same function are equal; ordering is a compile
  error. See [First-Class Function Values](../../vm-architecture/first-class-function-values.md).
- **Type-parameter equality** (inside a generic class's method body,
  a `static` member body, or a generic function's body):
  `==`, `!=` apply to `T` operands — `T` with `T`, `T` with `null` in
  both directions — dispatching on the kind of the instantiation's
  argument: scalars by value, `string` by content, structs by field
  value, classes and arrays by identity, enums by inline value.
  Relational ordering (`<` and the rest) on a type parameter is a
  compile error. See [Generics](../04-types/generics.md) "Runtime
  type information and type parameters".
- **Arithmetic/concatenation with a null operand** is a compile error —
  null only has a value through the comparison-identity path above.

### Logical

```nlang
a && b   a || b   !a
```

Short-circuiting, C-style: `&&` evaluates `b` only when `a` is `true`;
`||` evaluates `b` only when `a` is `false`. The skipped operand has no
observable effect at all — no calls, no throws. The result is always
**`bool`** (never an original operand value). The operands of `&&`,
`||`, and `!` must be `bool` (`operator '&&' requires bool operands`) —
comparisons and predicates already produce bool. See
[Statements](../06-statements/index.md) "Condition typing".
