# Crash Course: Functions and Modules

This page tours functions and modules through runnable snippets; each section's prose gives the actual output and exit code, ending with a link into the language specification.

### Functions

```nlang
import io;

void divmod(int a, int b, int& q, int& r) {
    q = a / b;
    r = a - q * b;
}

int add(int a, int b = 10) {
    return a + b;
}

int main() {
    int q = 0;
    int r = 0;
    divmod(17, 5, q, r);            // q=3, r=2
    io.printLine("17 = 5*" + q + " + " + r);
    if (add(q) == 13 && r == 2)     // b defaults to 10
        return 13;
    return 1;
}
```

Output `17 = 5*3 + 2`, exit code 13. Reference parameters let one call
bring back several results; parameters can carry default values (named
arguments are supported too); functions can be overloaded, recurse, and
return `void`.

See also: [Specification / Functions](../specification/07-functions/index.md).

### Function values

```nlang
import io;

using Op = func<int, int>;

int doubleIt(int x) { return x * 2; }
int apply(Op f, int x) { return f(x); }

int main() {
    int a = apply(doubleIt, 21);   // 42 — free function reference
    if (a == 42)
        return 42;
    return 1;
}
```

Output: none; exit code 42. A function can be passed around as a value:
the `func` keyword (`func<Ret, Args...>`) names a function type, and a
free function or a bound method (`c.foo`) binds to it. Function values
are stored in variables, fields, and collections (`List<func<int, int>>`,
`func<int, int>[]`).

See also: [Specification / Function Values and Delegates](../specification/07-functions/function-values.md).

### Native functions

`calc.n`:

```nlang calc.n
native int natAdd(int a, int b);          // no body — the host implements it

int quad(int x) { return natAdd(x, x); }  // a NLang function can wrap a native
```

Output: none — this snippet shows the declaration side only (it must
compile; actually calling the native needs a host-side implementation).
A `native` function has no body — the host process supplies the
implementation: a free native is keyed `<package>.<name>`, and the
command-line tools locate `nlang_<segment>.dll` on the search path —
`segment` being the part of `<package>` before the first dot (§7.5)
— while an embedding host registers implementations by name.
The standard library's `io.printLine` is exactly such a native (declared
`native void printLine(string)` in `stdlib/io.n`, implemented in
`nlang_io.dll`). The call goes straight to the built-in implementation without a
function call on the NLang side (no call-stack entry); NLang-side wrappers like `quad` are ordinary functions.

See also: [Specification / Functions](../specification/07-functions/index.md).

### Modules

Multiple `.n` files in a project form modules by relative path: files in
the same directory see each other naturally; other directories (or
external `.ncu`/`.npkg` modules) require an explicit `import` and
module-path-qualified calls.

`main.n`:

```nlang modules/main.n
import io;
import utils.helper;

int main() {
    io.printLine(twice(21));            // same-directory helper.n: unqualified call, no import
    io.printLine(utils.helper.answer());// subdirectory: module-path-qualified after import
    if (utils.helper.answer() == 42)
        return 42;
    return 1;
}
```

`helper.n` (same directory as main.n):

```nlang modules/helper.n
int twice(int x) { return x * 2; }
```

`utils/helper.n` (module path `utils.helper`):

```nlang modules/utils/helper.n
int answer() { return 42; }
```

The project file `modules.nproj` lists the three sources under
`Sources`:

```xml
<?xml version="1.0" encoding="UTF-8"?>
<Project name="modules">
  <Sources>
    <File path="main.n"/>
    <File path="helper.n"/>
    <File path="utils/helper.n"/>
  </Sources>
</Project>
```

Build and run (the artifact is a `.npkg` program archive):

    ncc build -p modules.nproj -o modules.npkg
    nvm modules.npkg                # output 42, 42; exit code 42

The full project-file reference is on the [ncc](../cli-tools/ncc.md)
page. The standard library packages (`io`/`math`/`fs`/`thread`/
`concurrent`) also require an `import`
before use — that is the `import io;` at the top of every snippet on
this page that calls `io.printLine`; omitting it produces the compile error
`Package 'io' is not imported`.

`import` also supports recursive wildcards: `import utils.*;` imports
`utils/` and all of its nested subdirectories in one go (calls still
spell out the fully qualified `utils.helper.f()`). Repeated imports —
and any mix of wildcard and exact imports — are idempotent with union
semantics.

For the complete visibility matrix (who needs an import, which call
forms are allowed) and all six error messages, see the [Import
Declaration](../specification/03-program-structure/declarations.md#import-declaration) section
of the Specification.

See also: [Specification / Declarations](../specification/03-program-structure/declarations.md),
[Library Conventions](../specification/library/11-conventions.md).
