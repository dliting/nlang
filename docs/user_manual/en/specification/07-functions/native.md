# 7.5 Native Functions

A declaration whose flags include `native` and whose body is `;`
(§2.2, §2.4) has no body: the host supplies the implementation at
run time. A native function otherwise behaves as an ordinary
function: default arguments are filled at the call site before
dispatch (§7.2), including across module boundaries.

A free native function is keyed by `<package>.<name>`, where
`<package>` is the module path of the declaring unit (§3.9)
and `<name>` is its name. A class-member native keeps its bare
name; for an instance method the receiver is the first host
argument. On the first call the host loads the implementation for
the package; the loader searches for `nlang_<first-segment>.dll`
on the host search path — the segment before the first dot of the
declaring module path — one rule for single-segment and dotted
packages alike. A native function
has no reference parameters (§7.2).

If the host cannot find the implementation, the call raises a
host-level run-time error (§7.1). The host is responsible for
matching the declared signature: a mismatch between the declaration
and the host implementation is not a type error and yields
unspecified results (§0.4). One mismatch is specified: a native
declared to return `string` must hand back a live string handle —
the null handle, or an invalid handle that does not denote a live
string object, raises a host-level run-time error (§7.1) —
`string` has no null value (§4.3). The calling convention is §30.4.

### A native declaration

*Informative:* a `native` declaration has **no body** — the
implementation is provided by the embedding host at run time:

```nlang
native int natAdd(int a, int b);
native float natFAdd(float a, float b);
native void natPing();

int main() {
    return natAdd(20, 22);  // 42 — dispatched to the host
}
```

### How the call resolves

*Informative:* the declaration compiles to a function record that
carries only its signature (no bytecode). At the call site the VM
first consults the host-registered native table; on a miss for the
fully qualified key, the loader locates `nlang_<first-segment>.dll`
on the search path and lets it register (the load triggers lazily,
on the first call); only a further miss throws. On a hit the native is
invoked directly with the caller's staged argument cells.

- The value layout — one eight-byte cell per argument, the receiver
  slot of a method, and the return cell — is §30.4 (see also
  [Stack Frame Layout](../../vm-architecture/stack-frame-layout.md)).
- Resolution failures throw at the call site — never silent garbage: a
  missing `nlang_<first-segment>.dll` reports `cannot find native
  module 'nlang_<first-segment>.dll' for package '<first-segment>'`
  (the package the message names is that first segment; followed by
  the searched directories); a loaded module that never registers the
  name reports `native function not registered: <key>` — for a
  qualified declaration the key is the full name, e.g.
  `net.tcp._tcpBind`.
- Default parameters work (filled at the call site before dispatch),
  including across module imports (defaults are serialized into the
  module file alongside the native flag).

### Restrictions

*Informative:*

- A `native` declaration **must not have a body** — compile error.
  The host owns the implementation.
- **No `&` formals** — the host receives arguments by value (one value
  cell per argument, §30.4); the aliasing writes of a reference formal
  cannot cross into the host
  (`native function "f" cannot have reference parameters; the host receives values.`).
  A `&` return is not restricted — the builtin
  containers' `get` is `native T&`.
- Keys of free natives are **fully qualified** (`<package>.<name>`):
  same-named natives in different packages are unrelated, and one package
  plus name is a single table entry. The host registration is responsible
  for matching the declared signature; a mismatch (e.g. declaring
  `native string` over an int native) yields garbage output, not a type
  error.
- **The host library is named by the first segment** —
  a native member's host dynamic-link library (DLL) is named by the
  segment before the first dot of the declaring module path
  (`nlang_<first-segment>.dll`), and loading follows exactly that
  rule; a dotted module is the same case as a single-segment one.
- Cross-module: a module importing a `.ncu` containing natives calls
  them through the same table (the native flag survives the module merge).
- Class-member `native` methods work: dispatch reaches the native through
  the normal method path, with the receiver riding in the first argument
  cell followed by the declared parameters — mirroring the bytecode
  calling convention (§30.4).
- String/struct/class argument marshalling beyond the single-slot value
  cell is not supported.

### Test hosts

*Informative:* the `ncc`, `nvm` and `ndb` binaries are test hosts —
they register a small set of test natives (`natAdd`, `natConst`,
`natFAdd`, `natPing`) keyed to specific package names; a same-named
declaration in your own project resolves through the
`nlang_<your package>.dll` lookup and never hits them. A production
embedder's host registers none of these test names; calling an
unregistered name against such a host gets
`native function not registered` at run time.
