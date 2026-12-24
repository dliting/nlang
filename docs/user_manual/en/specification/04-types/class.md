# 4.8 Classes

## 4.8.1 Declaration and reference semantics

A class is a reference type declared with `class` (§2.4). A value
of a class type is a reference to an instance of the class, or
`null`. The default value is `null`. A class lives on the heap and
is reached through its reference; it carries fields, constructors
and methods, and a single inheritance line.

```nlang
class Node {
    public int value;
    public Node next;

    public Node(int v) {
        this.value = v;
    }

    public int getValue() {
        return this.value;
    }
}

class SpecialNode : Node {
    public int extra;
}
```

A class has single inheritance: at most one parent class, named in
the declaration (§4.8.5). Every class is ultimately rooted at
`Object` (§4.11).

Class values follow reference semantics throughout the language:

- **Assignment** (`obj2 = obj1`) copies the reference; both
  variables then denote the same object.
- **Parameter passing** passes the reference: the callee can modify
  the object's fields and the caller sees the changes.
- **Return value** returns the reference; no copy is made.
- **As a struct field**: the struct stores the reference, and a
  struct copy shallow-copies it (§4.7.4).

## 4.8.2 Access modifiers

A member with no written access modifier is `private`: class
members default to private, interface members default to public
(§4.9.2). The access modifiers govern the members of a class:

- `public` — reachable wherever the class itself is visible;
- `private` — reachable only inside the methods of the declaring
  class;
- `protected` — reachable inside the declaring class and inside
  the bodies of its subclasses, by unqualified name or through the base
  type name; nowhere else.

The same rules hold across module boundaries: of an imported class
only its `public` members are reachable, except `protected`
members inside a subclass body (§4.8.11). A constructor that is
not `public` cannot be called from outside the class.

The modifiers also govern top-level declarations (§2.2), with the
opposite default: a top-level class, struct, interface, enum or
function written without a modifier is `public`. A `private`
top-level declaration is reachable only inside the unit that
declares it, so an importer's qualified name never finds it. A
`protected` top-level declaration is reachable from the modules of
its owning package: cut the module's dotted path at its first
segment — two modules share a package when those segments match.
`net.tcp` and `net.udp` share package `net`, `web.form` and
`web.form.body` share package `web`, and the cross-branch pair
`web.session` and `web.form.multipart` shares it too; `net` and
`network.x` share only a string prefix and are not one package.
Outside the owning package a `protected` top-level declaration is
unreachable on both the qualified and the unqualified path
(§3.9.3); a same-package sibling still reaches it through the
usual channel — the qualified spelling after an exact or wildcard
import of the owner, the bare name after an exact import or from a
same-directory unit (§3.3).

*Informative:* the diagnostics name the offending member, for
instance `constructor of class "C" is not accessible`. A qualified
spelling of a non-public type outside its package reports
`Type 'Vault' is not a member of package 'lib'.`, a call of a
non-public function from outside its package reports
`The function "hiddenHelper" does not exist or is not accessible.`,
and a bare name that opened its visibility channel but fails the
package rule gets the explanation naming the member and its
package — `Function 'familyHelper' lives in module 'xlib' but is
not public there; only modules of package 'xlib' may use it
unqualified.`

## 4.8.3 Fields and field initializers

A field may carry an initializer (§2.4). An instance field's
initializer must be a single literal of any type — unary negation
allowed — or a single member reference that folds at compile time:
a `static const` member or an enum member, spelled bare, qualified
by its type name, or module-qualified through an `import`; the
referenced member must be accessible where the initializer is
written. The fold replaces the reference with the member's literal
value, so the default carries no runtime read. A compound
expression built on such a reference — `Sizes.PAGE + 1`, say —
stays a constant-expression error, and an instance field or
`this` may not be referenced at all. A static field's initializer
instead runs at first use and may be a runtime expression, a
lambda included (see "Lazy initialization" below). The default is
injected into every constructor of the class before the body runs,
base class first: a constructor that calls `super(...)` receives
the injection just after that call, one without `super(...)` at
the top of its body; with a field default present, `super(...)`
must be the first statement of the constructor. A class with no
declared constructor gets a synthesized `public` zero-argument
constructor carrying the defaults. A `native` or body-less
constructor cannot carry field defaults.

```nlang
class Sizes {
    public static const int PAGE = 4096;
}

class Cfg {
    public int x = 5;
    public string s = "hi";
    public float f = -1.5;
    public int page = Sizes.PAGE;   // folds to 4096
}
```

Because the synthesized constructor carries the defaults, both
`Cfg()` and the brace form `Cfg{}` apply them.

## 4.8.4 Instance creation

A constructor call `C(args)` allocates the object and runs the
selected constructor (§5.8); `C()` for a class with no declared
constructor allocates and zero-initializes the fields. Inside the
class body the class's own name still denotes a constructor call.
A constructor-call argument position carries the declared type of
its formal, so a function reference or a lambda can be written
directly in the argument, without binding it to a `func` local
first (§7.4).

```nlang
Node a = Node(42);        // constructor call: heap-allocates and runs the ctor
Node b(42);               // direct-init declaration, equivalent to the line above
Node c;                   // declaration only: c is null
```

The anchored brace form `C{field: value, ...}` fills fields by
name after construction; the class must have a parameterless
constructor, explicit or synthesized — `Node` above, whose
constructor takes `Node(int v)`, does not qualify. The
declaration-site forms work on every declarator of a
comma-separated list; the declarator shapes are §3.8.

## 4.8.5 Inheritance and instance layout

The base of a class is given by `: Base`, and inheritance is
single: one base class, no multiple class inheritance. A class may
implement any number of interfaces, `implements I1, I2` (§4.9.1).
A class without an explicit base implicitly extends `Object`;
spelling `Object` as the base explicitly is equivalent to the
implicit derivation (§4.11).

The base can be a generic instantiation, in two forms: *closed* —
`class Sub : Box<int>`, the type arguments pinned at the
declaration; *open* — `class Wrap<T> : Box<T>`, the base
instantiated from the class's own type parameters, so the base of
`Wrap<Dog>` is `Box<Dog>`. Inherited members appear under the
substituted arguments: the `value` field `Wrap<Dog>` inherits from
`Box<Dog>` has type `Dog`; `super(...)` calls the substituted
base's constructor (§4.8.6), and the upcast `w as Box<Dog>`
resolves against the substituted base (§4.5). The derivation
survives across modules (§4.8.11). The base position takes no bare
template name — `class Sub : Box` is rejected by the general
generic-use rule (§4.12) — and a base argument that refers back to
the owning template — `class Wrap<T> : Box<Wrap<T>>` — forms an
instantiation cycle, rejected at compile time too.

*Informative:* the object's memory layout is `[typeId,
ancestor_fields..., parent_fields..., own_fields...]`. The type ID
in the first slot records the object's actual class, and virtual
dispatch selects the implementation through it at run time
(§4.8.9).

## 4.8.6 Constructors and super()

A constructor is a member declared with no return type (§2.4),
named after the class. Constructors are optional and may overload
(§7.3). Ancestors' constructors are not invoked automatically:
without an explicit `super(...)`, inherited fields keep their
default values.

`super(args);` inside a constructor invokes the direct parent's
constructor on the same object; it is valid only in a constructor
of a class with a parent, takes positional arguments only (§7.2),
and its argument list must match one parent constructor. For a
parent in the built-in Exception family, the parent constructor is
`Exception(string message, Exception cause = null)` — both
`super(msg)` and `super(msg, cause)` work (§8.3). `super()`
against a parent with no constructor is a legal no-op; arguments
in that case are a compile-time error.

```nlang
class Base {
    public int v;
    public Base(int x) { this.v = x; }
}
class Kid : Base {
    public Kid(int x) {
        super(x * 2);        // calls Base(int)
    }
}
```

*Informative:* `super(...)` may appear at any statement position of
the constructor body except when the class carries a field
default, which pins it to the first statement (§4.8.3). Named
arguments are not accepted on `super(...)`.

## 4.8.7 Name resolution and this

Inside a method or constructor, an unqualified identifier that denotes a
field of the enclosing class — including an inherited field — is
an implicit `this.field` access; a local or parameter of the same
name shadows the field (§3.7). The implicit form works for reads,
assignments, compound assignments and default-parameter
expressions.

## 4.8.8 Static members

A `static` method belongs to the class rather than to an instance:
it is called through the type name, has no `this`, and a unqualified call
to it inside the class denotes it directly. A static method and an
instance member may share a name when their parameter lists
differ; an exact same-signature collision is a compile-time error.
Statics take no part in virtual dispatch (§4.8.9); a subclass
inherits its parent's statics. A class declared in a package may also
be reached through its module-qualified name: once the package's path
is open (§3.3), `p.K.member` names the same member as the bare
`K.member` — the rule holds for static methods, static fields and
enum members alike (§3.6).

```nlang
class Util {
    public static int twice(int x) { return x * 2; }
    public static int quad(int x) { return twice(twice(x)); }  // unqualified call inside the class
    public int inst() { return 1; }
}
class Base {
    public static int bid() { return 7; }
}
class Sub : Base {
    public int pad;
}
int main() {
    return Util.twice(21) + Util.quad(2) + Sub.bid();  // 42 + 8 + 7
}
```

*Informative:* the two call shapes are kept apart: calling a static
through an object is rejected (`must be called through the type
name`), and calling an instance method through the type name is
rejected too (`must be called through a receiver object`). The retired direct-initialization spelling inside a class body (`class C { Vec p(base.x); }`) reports the retirement message instead of a bare syntax error. An instance field follows the same receiver rule in both spellings: `Box.v` and `lib.Box.v` report `the instance field "v" must be accessed through a receiver object`, while a static field is read through the type name. Using
`this` in a static method is a compile error (`this is not
available in a static method`).

### Static fields

A `static` field has one storage slot on the class itself instead
of one per instance: every read and write — from any method, from
any instance, and through the type name — addresses that single
slot. A static field is declared like an instance field with the
`static` flag (§2.4), and an initializer is optional; a
declaration without one starts at the type's default value.

```nlang
class Counter {
    public static int total;          // defaults to 0
    public int serial;
    public Counter() {
        Counter.total = Counter.total + 1;
        this.serial = Counter.total;  // shared state, read per instance
    }
}
```

Access through the type name (`Counter.total`) is the universal
form, visible wherever the class is. Inside the class an unqualified name
denotes the static field directly, like any member. Access through
an object is rejected the same way a static method call on a receiver
is. A struct has no static members at all — the
flag on a struct field is a compile-time error — and a generic
class cannot declare static fields, because its members belong to
the one erased implementation shared by every instantiation.

An inherited static field stays owned by the class that declares
it: `Sub.total` and `Base.total` name the same slot, and the
initializer — if any — belongs to the declaring class.

A static field of a struct type follows the struct value model
(§4.7.4): storing a value into the slot deep-copies the record,
so the slot owns an independent copy — a later change to the
stored source never shows through — and a member write through
the slot (`Registry.anchor.x = 5`) mutates the slot's own record.
A declaration without an initializer starts at the struct's zero
value, every field at its default, nested structs included
(§4.7.2).

### Static constants

A `static const` field adds immutability to a static field:
assignment outside the initializer is a compile-time error, and
the declaration requires an initializer. Its initializer takes one
of two channels:

- a constant-foldable expression (a literal, arithmetic over
  literals, ...) folds at compile time into the declared constant
  — no storage and no run-time code exist for it;
- any other expression initializes the slot lazily like a static
  field's initializer (below), with the same exactly-once
  guarantee, and every later read is read-only.

A `static const` of a struct type always takes the lazy channel:
a struct value cannot fold, so the initializer builds the record
once at first use, and the value semantics are the static field's
— reading the constant into a variable deep-copies it (§4.7.4).

### Lazy initialization

A static field (or non-folded static constant) with an initializer
is initialized *lazily*: nothing runs at program start, and the
first use of any static member of the class triggers the class's
initializer, which runs each initializer once. *First use* means a
read or write of any static member, a call of a static method, or
the construction of an instance — including construction through
`super(...)` from a subclass. When several contexts reach the
first use at the same time, one runs the initializer and the
others wait; the value each of them then observes is the stored
one.

```nlang
class Config {
    public static int size = compute();   // runs on first use of Config
    public static int compute() { return 40; }
}
int main() {
    return Config.size;                   // initializer runs here, once
}
```

The initializer's stores are published by the initializer itself;
if it throws, the exception — the thrown object, or an
`InitializationException` (§8.3) wrapping it when the failure
escapes through the initialization protocol — propagates to the
first-use site, and the class's initialization state resets: the
next use runs the initializer again. *Retry repeats side effects:*
an initializer that partially succeeded before throwing runs from
its start on the retry, so observable effects can happen twice. A
plain counter field without an initializer survives the retry at
its stored value, which is the usual way to detect a repeated
attempt.

A read of an initializer-bearing static field from inside the very
initialization it awaits — directly, or around a cycle of two
classes whose initializers reference each other — cannot see the
value before the initializer stores it. That read raises
`InitializationException` (§8.3) at the reading site, and it is
catchable like every exception; the cycle `A`'s initializer reads
`B.b` while `B`'s reads `A.a` surfaces this way at the deeper
read.

Module variables (§3.1) ride this whole protocol: a compilation
unit behaves as a class owning its module variables, and the first
use of any module variable of the unit triggers that class's
initialization.

## 4.8.9 Virtual methods, overriding and abstract methods

The `virtual` flag marks a method for dynamic dispatch. A call
through a class reference selects the implementation by walking the
class hierarchy from the object's runtime class upwards: the
most-derived method whose **name and parameter types** match the call
wins. A call to a non-virtual method binds to the statically declared
type and never dispatches dynamically: a subclass method that shares a
non-virtual ancestor method's name shadows it for calls through the
subclass type, while a call through the ancestor type still runs
the ancestor implementation.

```nlang
class Animal {
    public virtual int sound() {
        return 0;
    }
}
class Dog : Animal {
    public override int sound() {
        return 1;
    }
}
```

A method that replaces an inherited virtual method, an inherited
abstract method or an implemented interface method must be marked
`override`. The marker is required: omitting it is a compile-time
error, and `override` without such a target is also an error. An
overridden method stays open to further overriding; `virtual` and
`override` together are redundant and rejected. The override must
match the inherited parameter types, parameter count and return type
exactly.

```nlang
class Puppy : Dog {
    public override int sound() {
        return 2;
    }
    public int sound(string mood) {   // a different signature: an overload
        return 3;
    }
}
```

Virtual slots are keyed by name plus parameter types, so same-name
methods with different parameter lists are independent overloads and
need no `override`. Interface implementation follows the same rule: a
method implementing an interface member carries `override`, and one
same-signature method may satisfy several interfaces (§4.9.1). The
`Object` protocol methods are virtual and follow the same rule
(§4.11.2). `override` is not written on interface declarations.

*Informative:* the call site passes the statically bound signature to
the runtime, which walks the class chain for the nearest matching
record. A signature mismatch is therefore reported at the declaration
rather than silently misreading argument bits.

### Abstract methods and abstract classes

A method declaration with no body — the parameter list followed by
a semicolon — declares an *abstract method*: a signature that names
a dispatch slot without providing an implementation. There is no
`abstract` keyword; the missing body is the declaration. An abstract
method is virtual by implication: it participates in dynamic
dispatch like any virtual method, and the method that supplies the
implementation in a subclass follows the override rules above (same
signature).

```nlang
class Shape {
    public virtual int area();   // abstract: no body
}
class Rect : Shape {
    int m_w;
    int m_h;
    public Rect(int w, int h) { m_w = w; m_h = h; }
    public override int area() { return m_w * m_h; }
}
```

A class that declares an abstract method — or inherits one without
implementing it — is an *abstract class*. Instantiating one is a
compile-time error that names the first unmet obligation:

```text
Cannot instantiate the abstract class "Shape": the abstract
method "area" has no implementation.
```

Only a derived class that supplies an implementation for every
abstract obligation instantiates. A further derived class may leave
the method abstract again, which keeps the whole chain abstract.
Interface members are abstract signatures by definition (§4.9.2),
and an interface obligation may be satisfied by an abstract method
inherited from an ancestor — the class stays abstract until a
concrete implementation appears, and cannot be instantiated in the
meantime.

Two member shapes cannot be abstract. A constructor is an
allocation step, not a dispatch target, so the bodyless constructor
spelling is a compile-time error (`The constructor of "Rect" cannot
be abstract`). A `static` method has no dispatch slot and rejects
the abstract declaration (`The static method "lookup" cannot be
abstract`). A `native` declaration is record-only and is never
abstract.

## 4.8.10 Identity, equality and null

Two class references compare by identity: `==` holds exactly when
both denote the same instance or both are `null`. The method
`equals` is a separate, opt-in operation (§4.11.2); overriding it
does not change `==`, and value equality requires an explicit
`equals` call.

It is a run-time error if a member is accessed or a method is
called through a `null` reference; the error is raised as a
`NullPointerException` (chapter 8).

*Informative:* `null` is heap index 0. An uncaught
`NullPointerException` terminates the program with exit code 101
(chapter 9). A `string` handle reads `null` as the empty string
instead (§4.3).

## 4.8.11 Classes across modules

An imported module's classes are full types: after `import lib;`
the `public` instance fields of `lib.B` are readable and writable,
its `public` instance methods callable (inherited members, default
arguments and overloads included), and virtual calls dispatch
dynamically exactly as within one unit.

```nlang
import lib;
class D : lib.B {
    public override int f(int x) { return x + 10; }   // overrides lib.B.f
}
int main() {
    D d = D();
    return d.f(3);
}
```

```nlang lib.n
class B {
    public virtual int f(int x) { return x; }
}
```

`class D : lib.B` extends an imported base class and
`class C implements lib.I` implements an imported interface; the
override and `implements` contracts are enforced across the module
boundary exactly as within a unit. Abstract declarations cross the
boundary too: a base class in `lib` may declare abstract methods,
and a subclass in the importing unit must implement them under the
same contract (§4.8.9). Visibility is the same rule
everywhere: only `public` members of an imported class are
reachable, `protected` members are reachable inside a subclass
body, and a non-`public` constructor cannot be called across the
boundary (§4.8.2).

## 4.8.12 Const Classes and Const Structs

`const class` and `const struct` declare type-level immutable
aggregates: the bindings of all instance fields are read-only
after construction.

```nlang
const class Note {
    public string text;
    public Note(string t) { text = t; }   // writable inside the ctor
}
const struct Vec {
    int x;
    int y;
}
```

- The writable window is the field-declaring type's own
  constructor body plus its field initializers: field defaults
  are injected at construction time as usual (§4.8.3). A write
  anywhere else — a method body, another class, another module —
  is a compile-time error naming the field and its owner. A
  subclass constructor must not rewrite inherited fields;
  supplements ride `super(...)` (§4.8.6).
- The marker does not freeze variable bindings: `Note n = a;
  n = b;` is legal — type-level const and a `const` local
  (binding-level, §6.1) are different things. `static` members
  are unaffected.
- Inheritance is sealed in both directions: a const class can
  only be extended by another const class — in `class D : B`, a
  const `B` with a non-const `D` is a compile-time error, and a
  const subclass of a plain base is rejected the same way (the
  root `Object` is exempt: it declares no fields, §4.11).
  Structs have no inheritance and are each sealed on their own
  (§4.7). The const marker rides the type record of the compiled
  module (§28.4), so writes to an imported const aggregate are
  rejected on the consumer side too (§4.8.11).
- A member read of a `List` or `Dict` field of a const aggregate
  is rewritten to a shallow copy — the built-in `copy()` (§12.1,
  §12.2): callers get a snapshot, and mutating the copy never
  touches the aggregate. Two reads yield distinct copies, so
  comparing them with `==` is meaningless. `string` fields (like
  `Exception.message`, §8.3) are immutable by themselves and are
  simply read-only.
- The field type surface is constrained, checked at declaration
  so the seal cannot be pierced: a field cannot be an array, a
  non-const class type or an interface type — a mutable handle
  would pierce the seal, and an interface reference may be backed
  by a mutable implementor — and the element types of `List` and
  `Dict` fields must be immutable-faced as well. The legal
  surface is primitives, `string`, enumerations, const classes
  and const structs, element-compliant containers, and `func`
  types. The built-in `Exception` family is entirely const
  (§8.3), which is what makes the self-referential `Exception
  cause` field legal.

*Informative:* the sealed-write diagnostic names the field and
its owner, for instance `The field "text" is immutable: it
belongs to the const class "Note" and only that class's
constructors may write it.`
