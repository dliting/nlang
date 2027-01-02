# 4.12 Generics

## 4.12.1 Generic classes and instantiation

A class declared with *type parameters* — `class Box<T> { ... }`,
`class Pair<K, V> { ... }` — is a *generic class*. Using one
supplies *type arguments* in angle brackets after the name:
`Box<int>`, `Pair<string, int>`. The standard library's containers
are generic classes: `List<T>`, `Dict<K, V>` and `Set<T>` are
prelude names, visible without an import (§4.12.6); `Channel<T>` (package
`concurrent`) and `Future<T>` (package `thread`) are used the same
way.

Each instantiation is a distinct type (§4.1): `List<int>` and
`List<string>` are different, mutually incompatible types, and so
are `Dict<string, int>` and `Dict<string, long>`. Calls are checked
against the substituted signature: with `nums` declared
`List<int>`, `nums.add("wrong")` is a compile-time error.

An instantiation can also serve as a base class: `class Sub : Box<int>`
pins the base to one concrete instantiation, and `class Wrap<T> : Box<T>`
lets it follow the class's own type parameters — inherited members appear
under the substituted arguments; the rules are in §4.8.5.

A generic instance is an ordinary class instance: a reference-type
value, default `null`, assignable to `Object` (§4.8, §4.11).

*Informative:* a generic class compiles once as one template row,
and every instantiation shares it. Container elements are stored
uniformly as references, and scalar primitive elements are boxed on
insertion (§4.11.3); the garbage collection traces container
elements as additional roots.

## 4.12.2 Declaring a generic class

Type parameters are declared in angle brackets after the class name
(§2.4) and name ordinary types everywhere a type may appear: field,
parameter, return and local types. Members carry bodies like any
other class — methods and constructors compile once against the
type parameters. Every method of a generic class must be `native`
or have a body. A member name must not repeat a type parameter
name. Every type-parameter table declares at most 127 type
parameters (§4.12.13); the limit covers each table of a class, an
interface, a method, and a free function alike.

```nlang
class Pair<K, V> {
    public K key;
    public V value;
    public Pair(K k, V v) {
        this.key = k;
        this.value = v;
    }
    V get() { return this.value; }
}
```

A field whose type is a bare type parameter cannot carry an
initializer: in the declaring context the type parameter has no
concrete kind, so the initializer cannot be checked against the
instantiation; a constructor may assign it. A field of a concrete
type may carry an initializer like any field (§4.8.3). Likewise a
formal whose type is a bare type parameter cannot carry a default
value (§7.2). A type-parameter field that is never assigned reads
as the default value of the type argument it was instantiated with —
the same table `default(T)` uses (§3.2): `0` for an integer
argument, `""` for a `string` argument, its underlying zero for an
enum argument, a zero record (a private copy with each field at its
own default) for a struct argument, and `null` for class, interface
and array arguments.

A type parameter may be an array element type in a type position —
`T[]` is a legal field type — but array creation over a type
parameter is rejected: the element kind is not known until the
instantiation (§4.10.2).

A type parameter's formals may carry the `&` and `const` markers: a
`T&` formal takes its semantics from the argument kind of each
instantiation (§4.7.9). Bound to a by-slot-copy kind — scalars,
`string`, enums, structs — it is a true alias: writes through the
formal land in the caller. Bound to an identity kind — class,
interface, array — the `&` is an equivalent notation (§4.7.9):
assigning the formal as a whole rewrites the local formal alone,
while member access through it still acts on the caller's object.
The instantiation point therefore warns per non-`const` `T&` formal
that binds an identity kind
(`the T& formal of "set" binds an identity type; writes through it reach only the local formal.`).
A
`const T&` formal is read-only (§7.2): no write can fork, and the
identity binding carries no warning either. `T&` formals of generic
free functions follow the same rules (§4.12.10).

The equality operators are legal on type-parameter operands: `==`
and `!=` apply to `T` and `T`, `T` and `null` (both directions), and
the method body reads the instantiation information carried by the
receiver object at runtime, dispatching on the kind the
instantiation was made with — scalars compare by inline value,
`string` by content, structs by field value, classes and arrays by
identity, enums by inline value. The `null` side performs a
reference-domain null test against the resolved kind (the value of a
scalar argument is never `null`). Concatenation and printing convert
by the argument kind the same way: `"v=" + item` and `item + "!"`
in both orders fold the `T` value through its actual kind's string
form (scalar rendering, the string itself, a struct's `<struct>`, a
class's virtual `toString`, an enum's numeric value, an array's
format walk) into the result, and `print` does the same directly.
The other kind-dependent operators — relational and arithmetic —
remain compile-time rejections, reporting `operator '...' cannot be
applied to a type parameter: the operand kind is not known until the
instantiation.` A cast recovers a concrete kind: when the
instantiation is known, `item as string == "a"` compares by content
again. Storing, passing and returning a `T` value are
kind-independent and stay legal.

All of these dispatches happen inside a method or constructor body —
an instance body reads the instantiation information from the
receiver object (`this`). A `static` body has no receiver; its
instantiation context comes from the call site instead. A call
through the bare class name infers the type arguments from the
actuals — every type parameter needs a supplying actual — and a call
through an explicit instantiation spelling fixes them outright:
`Pair<int, string>.sig()`. With the context in place, equality,
concatenation, printing, `as` casts and `typeName` on `T` work in
`static` bodies exactly as in instance bodies (§4.12.9).

```nlang
class Pair<K, V> {
    public static string sig() {
        return typeName(K) + "," + typeName(V);
    }
    public static K firstOf(K k, V v) {
        return k;
    }
}
int main() {
    if (Pair<int, string>.sig() == "int,string"
            && Pair.firstOf(4, "x") == 4) {   // firstOf infers K, V from the actuals
        return 2;
    }
    return 1;
}
```

A call that leaves a type parameter without a supplying actual is a
compile-time error naming the fix (`cannot infer type argument for
"K, V" in "Pair.eq(...)"; spell the instantiation: Pair<K, V>(...)`).
A function of a generic class references as a `func` value through
the instantiation spelling (`func<int> f = Box<int>.tag;`) or, when
the signature alone mentions every parameter, through the bare name
with the expected type supplying the arguments (`func<int> f =
Box.pick;`, the rules of §7.4) — the value denotes that one
instantiation (§4.12.9). A constrained parameter keeps its gate on
this channel too: a violated binding is refused at the reference
exactly as at a call.

*Informative:* a default argument on a generic member carries into
instantiations only in constant-expression shapes — a literal, an
operator tree over constants, or a reference to a constant, formal,
field or enum member. Any other shape, a call expression or a cast,
is not carried: a call through an instantiation that omits such an
argument reports the argument missing.

## 4.12.3 Construction

A generic instance is created by a constructor call written with the
bare template name against a declared target type:

```nlang
class Box<T> {
    T value;
    public Box(T v) { this.value = v; }
    public T get() { return this.value; }
}

int main() {
    Box<int> b = Box(7);    // the instantiation comes from the declared type
    return b.get();
}
```

The bare name alone carries no type arguments: the instantiation is
read from the declared target — the declaration being initialized,
the assignment target or the parameter type. A bare-name
constructor call with no declared target is a compile-time error
(`generic class "Box" cannot be constructed by bare name`). A
generic class with no declared constructor takes the zero-argument
form the same way: `Cell<char> cc = Cell();`.

The explicit instantiation spelling constructs without a declared
target — the spelled type arguments fix the instantiation at the
call: `Box<int> b = Box<int>(7);`. A qualified target constructs
the imported template the same way (`boxlib.Box<int>(5)`,
§4.12.8). Both forms share one construction path; the constructed
object carries its instantiation information the same way
(§4.12.9).

The containers also construct through the initializer forms:
`List<int> nums = {};` and `List<int> seed = List();` are
equivalent, and the bracket literal `[1, 2, 3]` fills a list from a
literal (see [Collection
Initializers](../05-expressions/initializers.md)).

## 4.12.4 Nesting and recursive references

A type argument may itself be an instantiation: `Box<Box<int>>`,
`List<List<int>>`, `Dict<string, List<int>>`. Inside a
type-argument list `>>` splits into two `>` tokens; outside one it
remains the right-shift operator (chapter 5).

A generic class may refer to itself with the same type arguments —
`class Node<T> { public Node<T> next; }` — and two generic classes
may refer to each other the same way. A field type that nests a
fresh instantiation of the class being declared is rejected:
`class A<T> { public A<A<T>> next; }` reports the
instantiation-depth error.

*Informative:* instantiations nest at most 16 levels deep;
exceeding the limit reports `The generic instantiation depth
exceeds the limit of 16 nested instantiations.`

## 4.12.5 Type arguments

A type argument may be a scalar primitive, `string`, an enumeration,
a class type, an interface type, a struct type, an array type, a
function type, or another generic instantiation. A `void` type
argument is a compile-time error
(§7.4). A type argument carries no `&` marker: `List<int&>` is a
syntax error — references cannot be stored as elements (§4.7.9) —
and a function type with a `&` formal is refused in the argument
position alike — `Caster<func<int, int&>>` is a compile-time error
(`a type argument of "Caster" cannot contain a reference
parameter.`). The `&` spelling appears only in a function type
declared directly (§7.4).

Function type arguments are admitted too: a function value is one
heap handle, exactly like a class value — assignment, argument
passing, and field stores move the reference (§4.4). A struct type
argument is admitted alike — constructor formals, local binds, and
`foreach` loop variables each establish a fresh record copied
from the source, while field stores and field-to-field moves update
records in place per §4.7.4, so the field's value slot holds one
private copy. The built-in containers accept struct type
arguments alike (a struct key in a `Dict` or a `Set` compares by
field value, §12.2, §12.3).

An array type argument — `List<int[]>` — stores the array values as
raw references; the primitive-boxing rule does not apply to them.
The bracket spelling and the generic spelling are the same type
(§4.10.1), so `List<Array<int>>` and `List<int[]>` are one type
written two ways. Elements pulled out with `get` or subscript keep
their array type,
so `foreach (int[] row in grid)` iterates them directly (chapter
6). `indexOf` and `contains` compare array elements by handle
identity. A jagged type argument (`List<int[][]>`) is rejected like
any jagged declaration (§4.10.1) — and so is the same jagged shape
in generic clothes: `Array<Array<int>>` is `int[][]` and is a
compile-time error wherever the type is written. An unannotated
`Array<T>` is a plain type argument: `List<Array<T>>` inside a
generic class declares a list of arrays of the type parameter.

An instantiation works as an element type in both array forms: the
declaration-site form — `List<int> arr[2];` — and the creation form
in an expression — `List<int>[2]` creates an array of two
`List<int>` elements, at any rank (`List<int>[1, 2]` creates a
rank-2 array), with a qualified imported head working alike
(`lib.Box<int>[2]`, §4.10.2). A type
alias may name an instantiation (§3.4): after `using IL =
List<int>;`, `IL` works as a type and as a construction target.

## 4.12.6 Built-in containers List, Dict and Set

`List<T>` is a growable, ordered, index-addressable collection of
elements of type `T`, `Dict<K, V>` is an associative array mapping
keys of type `K` to values of type `V`, and `Set<T>` is a
collection of distinct elements — element equality follows the
`Dict` key rule (§12.2); it is written as source code in the
prelude package and its methods forward to a `Dict` key table
(§12.3). All three are prelude
names, visible without an import (§3.9.4), and ordinary generic
classes: each instantiation is a distinct type (§4.12.1),
construction follows §4.12.3, and type arguments follow §4.12.5.

The method surface — every method with its signature, effect and
failure behavior, the kind-aware matching of elements and keys, the
insertion order of `Dict` keys, and the `Object` instantiation that
mixes value types — is defined in [chapter 12
Collections](../library/12-collections.md).

## 4.12.7 Subscript sugar

`li[i]` on a `List` and `d[k]` on a `Dict` are sugar over the
`get`/`set` methods, and a subscript assignment is sugar over
`set`:

```nlang
List<int> li = {};
li.add(2);
li.add(5);
int v = li[1];          // == li.get(1)   -> 5
li[0] = 9;              // == li.set(0, 9)

Dict<string, int> d = {};
d["a"] = 3;             // == d.set("a", 3)
int x = d["a"];         // == d.get("a")  -> 3
```

Out-of-range reads and writes and missing dict keys raise exactly
as the method forms do (§12). Because the compiler peels the
element type off the container type, subscripts compose with the
rest of the language:

```nlang
List<List<int>> m = ...;
m[0][1] = 47;           // chained subscript write

List<Point> pts = ...;
pts[0].x = 9;           // member write through a subscript receiver

List<int> arr[2];       // array of instantiations (declaration form)
arr[0] = {};
arr[0].add(1);
arr[0][1];              // container subscript through an array element
```

Compound subscript assignment (`li[0] += 1`) follows the same
policy as arrays (chapter 5, §4.10.5).

## 4.12.8 Generics across compile units

A generic class declared in one compile unit is fully usable from
another: after `import boxlib;`, `Box<int>` names an instantiation
of the imported template, and construction, member calls and type
checking work exactly as within one unit.

```nlang
import boxlib;
int main() {
    Box<int> bi = Box(3);
    return bi.get();
}
```

```nlang boxlib.n
class Box<T> {
    T value;
    public Box(T v) { this.value = v; }
    public T get() { return this.value; }
}
```

An imported function carries its true formal and return types
recursively — instantiations, array types and nested arrays
included — so a call site in the importing unit checks the same
types as a call in the declaring unit. A signature may itself name
an instantiation: a function whose parameter, return or field type
is `Box<int>` (or an interface instantiation, §4.12.11) carries the
instantiation across the unit boundary, and the consumer checks
against the instantiated types exactly as the declaring unit does.
A generic free function is fully usable across units as well: the
imported signature carries its type parameters, and inference,
forwarding and `typeName` dispatch at the consumer's call sites
work exactly as in the declaring unit (§4.12.10).

The **qualified spelling** names the imported template directly:
after `import boxlib;`, `boxlib.Box<int>` works in every type
position — field, parameter, return and local types, `as` cast
targets, the `implements` clause — and in the expression positions
that name a type: construction (`boxlib.Box<int>(5)`), a static
member access on an instantiation (`boxlib.Box<int>.tag()`), and a
generic function call with spelled type arguments
(`boxlib.identity<int>(7)`, §4.12.10). The import is still
required: a qualified spelling naming a module the file does not
import is a compile error that names the module and the import
remedy, not a resolution failure (`Module 'boxlib' is not
imported. Add 'import boxlib;' at the top of this file before
using type 'Box'.`). A consumer may also declare its own template
of the same name: the bare spelling `Box<int>` then binds the
consumer's own template, the qualified spelling names the imported
one, and the two are distinct types — a value of one does not
convert to the other (nominal identity, §4.12.9).

The `implements` clause crosses the unit boundary with the class:
a class declared in one unit that implements an interface — plain
or instantiated (§4.12.11) — carries the edge in its compiled
record, so a consumer holding an instance of the imported class
casts it to the imported interface with `as` and dispatches through
the interface value exactly as in the declaring unit (§4.9.4).

*Informative:* a unit also carries a template table — one row per
instantiation the unit registers (canonical spelling and
composition record). Linking merges the rows of all units; objects
constructed across units carry their instantiation information as
usual (§4.12.9), and equality, casting and `typeName` behave
identically across units.

*Informative:* all instantiations of one template share a single
compiled row; per-object state lives in the instances. A bound
method reference to a template member works: `func<int> f = b.get;`
(§7.4). Instantiations are not transparent at runtime: every object
constructed from an instantiation carries a piece of *instantiation
information* — the template name and the kind and canonical spelling
of each argument — read by equality dispatch, casts and `typeName`
(§4.12.2, §4.12.9).

## 4.12.9 Runtime type information and type parameters

`typeName` takes a type expression and returns its canonical
spelling as a string. Spellings of concrete types fold at compile
time — `typeName(int)` is `"int"`, `typeName(int[,])` is
`"int[,]"` (rank in brackets), and the built-in containers
`List`, `Dict` and `Set` keep their bare names:
`typeName(List<List<int>>)` is `"List<List<int>>"`, and
`typeName(Set<int>)` is `"Set<int>"`. A user unit's generic template spells with
its owning package path prefixed (§3.9.3): in a unit compiled
from `demo.n`, `typeName(Box<int>)` is `"demo.Box<int>"`, and the
same-named template imported from package `alib` spells
`"alib.Box<int>"` — two packages declaring a same-named template
produce two distinct spellings, across `typeName`, casts and
equality alike. Forms containing
a type parameter resolve at runtime through the receiver's
instantiation information:

```nlang
class Box<T> {
    public T value;
    public Box(T v) { this.value = v; }
}
class Hold<T> {
    public string showArg() { return typeName(T); }        // "int" / "demo.Box<int>"
    public string showInner() { return typeName(Box<T>); } // "demo.Box<int>"
    public string showArray() { return typeName(T[]); }    // "int[]" / "demo.Box<int>[]"
}
```

A bare `T` reads the receiver's argument spelling; a `T` nested
inside an argument (`Box<T>`, `T[]`) composes level by level over
the same argument, and an array over a type parameter appends the
element spelling in a bracket pair. In a `static` body the runtime
forms read the call site's instantiation context — filled by the
bare-name inference or the explicit spelling of the call (§4.12.2) —
so `typeName(T)` works there exactly as in instance bodies.
`typeName` is a reserved word (§2.4).

Constructing an instantiation whose arguments involve the type
parameter inside a method body — `List<T> items = {};` — shares one
construction path with concrete instantiations: the object's
instantiation information is composed at the construction point from
the record (`T` taken from the receiver's argument, arrays wrap the
element composition record, nesting recurses), and the object's equality,
casting and `typeName` behavior then matches an instance written
with the concrete type.

An `as` cast whose target is a type parameter — `o as T` —
dispatches on the kind of the receiver's argument into the existing
cast runtimes: boxed scalars and `string` unbox, structs row-check,
classes walk the superclass chain and compare the argument's own
instantiation, interfaces walk the implements rows along the class
chain and compare the interface edge's arguments, functions compare
signatures position by position, arrays go by element type, enums by
the integer
value. A mismatched target raises a catchable `InvalidCastException`
whose message names the target spelling; a `null` operand passes
through. Casts distinguish instantiations: an instance of
`Box<int>` does not cast to `Box<string>`, even though both share
the same template. Casts with a known instantiation (`item as
string`) are outside this section and follow the normal cast rules
of §5.

The type position of `catch` does not accept generic instantiations
— including the type parameter itself: `catch (Box<int> e)` is a
compile-time error (`catch on a generic instantiation type ...
cannot tell instantiations apart`). Exception dispatch matches along
template rows and cannot tell apart different instantiations of one
template; accepting the spelling would promise a distinction the
runtime cannot make (§8.3).

*A compensation pattern:* a generic class cannot declare static
fields — its members belong to the one erased implementation every
instantiation shares — so per-instantiation state that must outlive
instances lives in a non-generic helper class holding a dictionary
keyed by spelling, with the generic class passing `typeName(T)` as
the key. Behavior that only reads the instantiation needs no helper:
`static` methods dispatch on the call site's context (§4.12.2), and
instance methods on the receiver:

```nlang
class TypeCounter {
    private static Dict<string, int> counts = {};
    public static void bump(string key) {
        if (counts.containsKey(key)) { counts.set(key, counts.get(key) + 1); }
        else { counts.set(key, 1); }
    }
    public static int count(string key) {
        if (counts.containsKey(key)) { return counts.get(key); }
        return 0;
    }
}
class Holder<T> {
    public void note(T item) {
        TypeCounter.bump(typeName(T));   // one key per instantiation
    }
}
```

The key is the canonical spelling `typeName(T)` produces, so
`Holder<int>` and `Holder<Box<int>>` each take their own slot.

## 4.12.10 Generic free functions

A top-level function may be generic too: type parameters are
declared in angle brackets after the function name and name ordinary
types everywhere in the signature and body — parameter, return and
local types. The body compiles once and is shared by every call,
like a generic class's members.

```nlang
T pick<T>(T a, T b) { return a; }
string tag<T>(T v) { return typeName(T); }

int main() {
    if (pick(3, 7) == 3                     // T = int
            && pick("a", "b") == "a"        // T = string
            && tag(9) == "int") {           // typeName reads the call site
        return 1;
    }
    return 0;
}
```

A call may spell the type arguments: `pick<int>(3, 7)` binds `T`
from the spelling outright. The spelled count must match the
declaration — `wide<int, string>(7)` against `T wide<T>(T v)`
reports `The generic function "wide" expects 1 type argument(s),
but got 2.` A non-generic function under the same shape says so
directly (`The function "twice" is not generic: it takes no type
arguments.`), and a `func` value of the same name cannot take them
at all — the spelling means the generic function
(`The func value "f" cannot take type arguments: ...`). The spelling
is all-or-nothing: a call either spells every type argument at the
declared arity or spells none and infers them all from the actuals
(`pick(3, 7)` with no spelling infers `T = int`, the default form).

The inference is exact match: two actuals supplying one type
parameter with different kinds do not reconcile (`conflicting type
arguments for T: "Int32" vs "String" (inference is exact match; pass
arguments of one type).`). Any type an argument can have can supply
a parameter — scalar primitives, `string`, enums, classes,
interfaces, structs, array types and nested instantiations: with
both `rows` and `cols` declared `int[]`, `pick(rows, cols)` infers
`T = int[]`.

A lambda argument joins the inference in a second stage. A `func`
formal over type parameters — `func<T, T>` — cannot type its lambda
actual until the type parameters are known, so the call first binds
the type variables from the non-lambda actuals (or the spelled
arguments), substitutes them into the formal, and only then checks
the lambda against the resulting expected function type: with
`T runTwice<T>(func<T, T> g, T v)`, the call
`runTwice((x) -> x + 1, 20)` binds `T = int` from the `20` and
types the lambda under `func<int, int>`. A type variable every
source fails to bind — every actual is a lambda and nothing is
spelled — reports the named fix, not a cascade of lambda errors
(`cannot infer the type argument T for the function "runTwice":
a deferred argument binds it only through its formal; pass a
non-deferred argument or spell the type arguments explicitly.`).

A type parameter that only the return type mentions infers from the
call's expected type: with `List<T> makeList<T>()`, the call
`List<int> xs = makeList();` binds `T = int` from the assignment
target. A result discarded outright leaves no inference source — the
call reports `cannot infer type argument for T: T appears only in
the return type; assign the result to a typed target.` A formal
whose type is a bare type parameter carries no default value, as in
§4.12.2.

Inside the body, type parameters behave exactly as in a `static`
member body (§4.12.2): the instantiation context comes from the call
site, and equality, concatenation, printing, `as` casts and
`typeName` on `T` dispatch on the kind the call was inferred with.
The compile-time rejections are the same — relational and arithmetic
operators on `T` report the type-parameter error, while storing,
passing and returning a `T` value stay legal.

A generic function may call other generic functions, forwarding its
own type parameters; recursion is allowed, and a `T`-typed result
composes as an actual of an outer inference:

```nlang
T head<T>(T a, T b) { return a; }
T twice<T>(T v) { return head(v, v); }    // twice forwards T to head
string label<T>(T v) { return typeName(T); }
// label(twice(9)) == "int": the inner call infers first, the outer
// composes over its result
```

A generic free function references as a `func` value when a
function type is expected (`func<int, int> h = twice;`): the type
arguments are inferred from the expected function type like a
generic class's functions (§4.12.2), a family constraint gates the
binding like the call site, and the value denotes that one
instantiation (§7.4). Across
compile units, an imported generic free function is fully usable
from the importing unit: inference, forwarding and `typeName`
dispatch work through the imported signature exactly as within one
unit, and the module-qualified call accepts the spelled type
arguments — `lib.identity<int>(7)` — under the same rules (§4.12.8).

## 4.12.11 Generic interfaces

An interface may declare type parameters the way a generic class
does (§4.12.2): the parameters are spelled in angle brackets after
the interface name and name ordinary types in member signatures.
Instance members stay abstract signatures (§4.9.2) and may use the
type parameters in parameter and return types; static methods carry
bodies and compile once against the parameters, like a generic
class's members.

```nlang
interface Pair<T, U> {
    public T first(T a, U b);
    public U second(T a, U b);
    public static T echo(T v) { return v; }
}
```

A class implements a generic interface with an instantiation: the
type arguments are spelled at the `implements` clause and fix the
contract the class must satisfy — every instance signature is
checked against the substituted types.

```nlang
class Both implements Pair<int, string> {
    public int first(int a, string b) { return a; }
    public string second(int a, string b) { return b; }
}
```

Each instantiation is a distinct interface type (§4.12.1): one
class may implement `Pair<int, string>` and `Pair<string, int>`
side by side, and a value of one instantiation does not convert to
another. The argument count must match the declaration — spelling
`implements Pair<int, string>` against `interface Pair<T>` reports
`The generic interface "Pair" expects 1 type argument(s).` A class
that omits a member reports the ordinary contract diagnostic with
the substituted signature (§4.9.1).

An instantiation is itself a type, usable in every type position:
`Wrapper<int>` works as a field, parameter, return or local type,
and a value of that type dispatches through the ordinary interface
model (§4.9.4). The bare template name is not a type — the same
spelling rule as a generic class, with the diagnostic naming the
interface family: `The interface "Wrapper" is a generic
declaration; provide type arguments (like Wrapper<int>) at every
use.` Across compile units the implements clause accepts the
qualified instantiation — `class Impl implements lib.Pair<int,
string>` — and the imported edge travels with an imported class
(§4.12.8).

Values and dispatch follow the ordinary interface model: an
instance call through an interface-typed value dispatches by name
into the implementing class's records (§4.9.4), and `T`-typed
positions move values by the kinds the instantiation fixed —
scalar arguments store through the reference model exactly as
container elements do (§4.12.1).

A static member is called through an instantiation spelling, which
fixes the instantiation at the call site the way a generic class's
static call does (§4.12.2):

```nlang
Pair<int, string>.echo(7)     // T = int,    returns 7
Pair<string, int>.echo("z")   // T = string, returns "z"
```

The static face keeps its ordinary rules: constants take concrete
types only — a constant cannot have a type parameter as its type,
because no value domain exists before the instantiation — and a
`T`-typed formal carries no default value (§4.12.2). Across
compile units the imported template is usable exactly as within
one unit (§4.12.8): after `import lib;`, `Pipe<int>.echo(21)`
calls the imported interface's static with the call site's
instantiation.

## 4.12.12 Type-parameter constraints

A type parameter may declare a constraint after its name, inside the
angle brackets of the generic declarations — a class (§4.12.2), an
interface (§4.12.11), a generic free function (§4.12.10), a method's
own parameters (§4.12.13) or a generic struct (§4.12.14). Each
parameter carries a conjunction list — one or more constraints joined
by `&` (below) — and every parameter may carry its own:

```nlang
class Sum<T: number> {
    public T a;
    public T b;
    public Sum(T x, T y) { a = x; b = y; }
    public T add() { return a + b; }
}
interface Measurer<T: number> { public T scale(T v); }
T pick<T: Pred>(T x, T y) { return x; }
```

A constraint is either a family keyword — `number` or `ordered`, both
reserved words (§1.4) — or the name of a class or an interface. A
family constraint admits only argument kinds of the family and
unlocks the family's operators on the parameter inside the body; a
nominal constraint admits every argument that reaches the named
class or interface and unlocks member access on the parameter.

**Conjunctions.** The constraint position takes a list — `T: Pred &
number` conjoins constraints with `&`. A comma cannot separate them
(it is the parameter separator inside the angle brackets), and `+`
is an arithmetic token, so `&` carries the conjunction. Family and
nominal constraints compose freely, and several nominal constraints
mean the argument must reach every target, each through its own
walk. A repeated constraint folds in the same form — `T: number &
number` is one check. Every constraint in the list is judged where
the argument becomes concrete, and each unsatisfied constraint
reports its own rejection at that site; an unsatisfiable
conjunction — two nominal targets no argument reaches at once, say
— is a legal declaration that simply accepts no argument.

**Family constraints.** `number` admits the ten numeric scalar kinds
— `byte`, `ubyte`, `short`, `ushort`, `int`, `uint`, `long`,
`ulong`, `float` and `double`. `ordered` admits those ten plus
`char`, `string` and the enumeration kinds — an enum orders by its
underlying integer value. No other kind enters either family:
`bool`, a struct, a class, an interface, an array and a function
type are refused by both, an enumeration is refused by `number`
alone, and the verdict names every party:

`the type argument "string" does not satisfy the constraint "number" of the type parameter "T" of "Sum".`

The check runs where the argument becomes concrete — the
instantiation of a class or interface (§4.12.1) and the call-site
inference of a free function (§4.12.10). The refusal anchors at that
site and appends the constraint's declaration position: the verdict
gains `(the constraint is declared at <file>:<line>)`. Inside the body,
`number`
unlocks `+`, `-`, `*`, `/`, `%` and unary `-`, together with the
bitwise face `&`, `|`, `^` and unary `~`; both family keywords
unlock the four relational arms `<`, `<=`, `>` and `>=` — the
numeric kinds order, so a `number` parameter carries the same
relational face an `ordered` one does. All of it applies to the
`T op T` shape: two
operands of the same constrained parameter — and to the mixed
shape of one constrained parameter against a numeric literal,
either order.

The result of `T op T` is `T` — the body compiles once for every
instantiation, so the parameter itself is the only result type the
shared body can name, and `T s = a + b;` type-checks. Each
instantiation then computes in its argument's own kind. The wide
kinds behave exactly like the concrete form — `Sum<int>(7, 3).add()`
is 10, `Sum<uint>(5, 1).neg()` is 4294967291 (unsigned unary minus
is modular, as it is on `uint` directly), and division by zero
raises the same catchable exception. The narrow kinds — `byte`,
`ubyte`, `short`, `ushort` — fold in the argument's own domain,
where the same expression written on the concrete kind promotes to
`int`: `Sum<byte>(100, 28).add()` is -128, and the signed-minimum
÷ −1 point wraps alike — `Sum<byte>(-128, -1).div()` is -128, not
the mathematical 128. Narrow-domain arithmetic that must not wrap
instantiates with `int`.

Only shapes within one parameter unlock. A numeric literal mixes
with a `number`-constrained parameter in either order — `a + 1`
and `1 + a` compile, and the relational arm follows the same
ruling (`a < 3` compiles like `a + 1`) — and the instantiation
kind validates the
literal where the operation runs: a literal outside the kind's
domain (a fractional literal against `int`, a value past `byte`'s
range) raises `DomainException` (§8.3) before the operation reads
it. Bitwise operations compile for every `number` instantiation; a
`float` or `double` instantiation has no bitwise row, and the
operation raises a catchable `Exception` at runtime — the family
defines the closed face, the instantiation picks the kinds. A
non-literal concrete operand keeps the type-parameter refusal of
§4.12.2, and so do cross-parameter forms (`k + v` in
`class Mix<K: number, V: number>`): one operator binds one
parameter. An operator outside the family's face reports the
constraint wording — `operator "<<" is not available for the type
parameter "T" under its constraint.` (the shifts sit outside every
family: `number` promises numeric kinds, not every integer-only
operator) — and `ordered` does not unlock `+`: the family promises
the relational face, and `+` has no one meaning across it
(addition for numbers, concatenation for strings). Concatenation keeps its existing channel (§4.12.2):
`"" + a + b` folds the `T` values through the instantiation's
string form as it always did. The equality channel is likewise
untouched — `==` and `!=` dispatch on the instantiation kind for
every parameter, constrained or not.

The families nest: `number` sits inside `ordered`, so a
`number`-constrained parameter satisfies an `ordered`-constrained
argument position (open positions below); the reverse never holds —
`char` and `string` are ordered but not numbers.

**Nominal constraints.** A class or interface name in the constraint
position bounds the parameter: the target binds once per declaration,
and member expressions on the parameter resolve against the target —
a method call resolves against the target's declared signatures and
dispatches at runtime by name onto the argument's implementation, a
field access compiles against the target's flattened-layout offset.
The unlock follows the parameter through parameters, fields and
locals, in instance and `static` bodies alike:

```nlang
interface Pred {
    public int hit();
}
class Doc implements Pred {
    public override int hit() { return 7; }
}
class Wrap<T: Pred> {
    public T f;
    public Wrap(T v) { f = v; }
    public int call(T v) { return v.hit(); }
}
int main() {
    Wrap<Doc> w = Wrap<Doc>(Doc());
    if (w.call(Doc()) == 7) { return 2; }
    return 1;
}
```

An argument satisfies a nominal target by reaching it: a class
target accepts the target class and every class derived from it; an
interface target accepts every implementing class. An interface
argument satisfies the same interface target — `Caster<IPrint>`
under `T: IPrint` — but never enters a class-chain walk, so `T:
Base` refuses an interface argument. An instantiated target compares
by substitution: `T: Comparable<int>` wants an argument implementing
`Comparable<int>` and refuses one implementing
`Comparable<string>` (§4.12.11); the parameter may appear inside its
own target — `class Ord<T: Comparable<T>>` — and the argument then
implements the interface at its own type. `Object` names the class
root (§4.11.1): `T: Object` demands a class argument — scalars,
structs, arrays and `string` are all refused. A missed target names
the argument and the constraint, anchored at the instantiation and
appended with the constraint's declaration position:

`the type argument "Point" does not satisfy the constraint "demo.IPrint" of the type parameter "T" of "Wrap".`

**The constraint target.** The position names a class, an interface,
`number` or `ordered`; everything else is refused with a message
that names the fix. A type keyword — `T: int` — reports
`a type keyword cannot name a constraint; use "number"/"ordered" or a class or interface name.`
A struct or enum name, or another type parameter of the declaration,
reports `"Point" is not a class or an interface; a constraint names a class, an interface, or a family keyword.`
A bare generic declaration name rides the provide-type-arguments
family (§4.12.1) — `T: Box` against a generic `Box` reports
`The class "Box" is a generic declaration; provide type arguments (like Box<int>) at every use.`
— while the instantiated `T: Box<int>` is a legal constraint. The
builtin face classes (§4.10.4) cannot be named — `T: String` and
`T: Array<int>` both report `"String" is a builtin face class; it
cannot name a constraint.` — and an unresolved name takes the
ordinary not-found diagnostic. `Object` is the exception among the
builtin names: as the root of the class chain it names a real
bound — the class-argument constraint above.

**Open positions.** A template's own parameter may stand in for
another template's constrained argument — a base edge (`class Sub<T>
: Box<T>`), an implements clause (`class Impl<T> : Ord<T>`), a
forwarded call. The check runs at every template reference, and the
referencing declaration must prove the requirement with its own
constraint on that parameter — an unconstrained parameter satisfies
nothing. A family promise proves a family requirement when it sits
inside it (`number` proves `ordered`); a nominal promise proves a
nominal requirement through the same reach an argument walks (a
`Pred` promise proves a `Pred` requirement); no family promise
proves a nominal requirement, and no nominal promise proves a
family one. A missed proof names the owner's own parameter:

`the type parameter "T" of "Sub" does not satisfy the constraint "number" of the type parameter "T" of "Box".`

**Across compile units.** The declared constraints travel with the
template on the wire (§28.3, §28.4), and the consumer's stub rebuild
replays them, so an imported template's arguments are judged at the
consumer's own instantiation throat exactly as inside the producer
(§4.12.8).


## 4.12.13 Method-level type parameters

Member methods — instance and static — may declare their own type
parameters — written in angle brackets after the method name —
alongside the owning class's parameters: the class table provides
the instantiation context, the method table serves only that call's
signature and in-body type positions. A constructor never declares
its own: its type parameters are the owning class's. Each method
compiles once, shared by every instantiation and every call.

```nlang
class Cell<T> {
    public Cell() { }
    public T held;
    public R pick<R>(R a, R b) { return a; }
    public string tag<R>(R v) { return typeName(R); }
}
int main() {
    Cell<int> c = Cell<int>();
    c.held = 7;
    if (c.pick(3, 9) == 3                       // R = int, inferred
            && c.pick<string>("a", "b") == "a"  // spelled explicitly
            && c.tag(2.5) == "double") {        // R = double
        return 1;
    }
    return 0;
}
```

A non-generic class may declare generic methods just as well — the
method table does not require a generic owner; the two are
independent. Interface members do not carry method-level type
parameters — the `<R>` spelling on an interface member is a syntax
error; a generic operation written against an interface rides the
generic free function (§4.12.10).

**Two tables and names.** The method table and the class table are
two independent namespaces: a same name is a conflict — a method
must not declare a type parameter named like one of its class's
(`class Pair<K, V> { public K pick<K>(K x) ... }` is a duplicate
declaration). A method's own type parameter shadows every outer
same name inside its body; the class's parameters stay visible in
the method body and, unshadowed, read through the owning
instantiation.

**Inference and spelling.** A call infers the method's type
arguments from its actuals by default — `pick(3, 9)` infers
`R = int`; inference is exact match, and conflicting kinds report
the same diagnostic the free function does (§4.12.10). Spelling is
all-or-nothing: `c.pick<string>("a", "b")` spells every argument
the declaration takes, an arity mismatch reports
`The generic method "pick" expects 1 type argument(s), but got 2.`,
and spelling none leaves everything to inference. A non-generic
method under the same shape says so directly (`The method "plain"
is not generic: it takes no type arguments.`). `func` values
cannot carry method type arguments — method-own generics do not
enter the `func` reference channel (§7.4); the binding is rejected
with a named diagnostic.

**Call positions.** Instance methods are called on a value receiver
(`c.pick(3, 9)`) and on the `this` receiver (in a method body,
`this.pick<R>(x)` forwards the method's own parameter — the spelled
head resolves by the caller's lexical scope, so both the class's
and the method's own type parameters may be spelled). Static
methods are called through the bare class name (`Box.sm(7)`,
inferred) or through a spelled instantiation
(`Pair<int, string>.sm(7)`, `Tag<float>.echo<int>(5)` — the
receiver's instantiation fixes the class table, the method head
fixes the method table). A generic class's or interface's static
methods still require the class arguments pinned first
(§4.12.2, §4.12.11); an instantiated receiver does not relax
that. Across compile units the imported generic method is fully
usable at the consumer: inference, spelling and constraint checks
run through the imported signature, exactly as inside the producer
(§4.12.8).

**Constraints.** Method type parameters may each declare a
constraint (§4.12.12), checked wherever the method's type argument
becomes concrete — inferred actuals and spelled arguments pass the
same gate. At the declaration, the override, and the interface
implementation, the constraint shape must agree: an overriding
method's table matches the overridden method's arity and each
parameter's constraint.

**Overrides and interface implementation.** When a generic method
overrides a generic method both tables take part in the shape
comparison: same method arity, same class shape, same constraint
per method type parameter. A non-generic method cannot override a
generic one, nor the reverse. Implementing an interface method
requires the same method-table shape — a method with its own type
parameters does not substitute for an interface method without
them, nor the reverse.

**In-body semantics.** Inside the body, a method's own type
parameters behave exactly like class type parameters: once
inferred they dispatch equality, concatenation, printing, `as` and
`typeName` by the actual kind; relational and arithmetic operators
stay rejected on type parameters unless a family constraint is
declared (§4.12.12). A formal of a bare method type parameter
carries no default value (§7.2); `default(R)` reads the kind's
default from the same table as `default(T)` (§3.2). Methods have no
fields, so no field-level rule exists for the method table.

**Per-table cap.** Every type-parameter table — the class's, the
interface's, the struct's, the method's, the free function's — declares at most
127 type parameters: `The declaration "m" declares 128 type
parameters; at most 127 are supported ...`. The runtime carries each
table's ordinals in one byte: the top bit selects the frame
descriptor slot (the owning class's or the method's own), ordinals
0-126 are the table's usable range, and the top value stays the
no-ordinal marker.

## 4.12.14 Generic structs

A struct may declare type parameters like a class — `struct Pair<K,
V> { ... }` — with the same spelling, constraint (§4.12.12) and
argument rules. What differs is the runtime shape a value-type
template can have:

- **Synthesized rows.** A generic struct has no runtime shape of its
  own. Each instantiation — `Pair<int, string>` at a declaration, a
  field, an expression — synthesizes its own concrete struct row at
  the instantiation point: every field's kind substituted for the
  arguments, the storage layout computed for those kinds on the
  cell granularity of §4.7. Synthesized rows dedup by the
  instantiation's canonical spelling, so `Pair<int, string>` names
  one row everywhere — within a unit and, across a module border,
  wherever both sides spell the same arguments (§4.12.8).
- **Constructors.** The template's constructors are the
  instantiation's constructors. A constructor body compiles once and
  serves every synthesized layout: field access inside it resolves
  through the row's layout table at runtime, so one body works over
  the layouts that differ per instantiation. A synthesized row
  carries the template's constructor surface.
- **Closed arguments.** A struct instantiation's arguments must be
  closed. A type parameter cannot stand in a nested struct field's
  argument position — `struct Box<T> { Pair<T, int> pair; }` is
  rejected at the declaration (`cannot lay out the struct
  instantiation "Pair<T,int>": the argument of field "pair" is an
  open type parameter; instantiate through a closed instantiation
  instead.`) — because the layout of `Pair<T, int>` cannot be
  computed while `T` is open. The same holds one level out: a class body may not
  declare a field of `Box<U>` over its own parameter `U` — a field
  needs a closed row, and an open instantiation synthesizes none. A
  class field has no such restriction (`class Sub<T> { Wrap<T> f; }`
  compiles: a class field is one erased slot) — the asymmetry is the
  layout model's consequence, not an arbitrary rule.
- **Construction.** A generic struct is constructed through its
  instantiation spelling — `Pair<int, string>(1, "a")` — positional
  arguments only (§4.7.3). The bare template name does not
  construct; the diagnostic names the spelling fix, as with generic
  classes (§4.12.3).
- **Across units.** A consumer instantiating an imported template
  synthesizes its own closed rows, and identity rides the canonical
  spelling: the producer's and the consumer's rows of the same
  arguments merge into one (§4.12.8). The template row itself —
  parameter names and constraint lists — rides the image's
  declaration face, so a sourceless package stays instantiable
  (§28.4).
