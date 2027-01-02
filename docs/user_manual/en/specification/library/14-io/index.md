# 14. The io Package and Streams

The `io` package provides console output, console input and
whole-file content transfer. The stream classes `ByteStream`
and `FileStream` provide binary serialization of values,
structs and class graphs. §14.1 fixes the package form and the
argument admission rule that governs every package call;
§14.2–§14.4 define the io functions; §14.5 defines the generic
input/output (IO) facilities that native-backed libraries build
on; the stream classes (§14.6) and the byte-level encoding of
stream values (§14.7) are defined on their own pages, and
§14.8 defines the Base64 codecs.

## 14.1 Package Form

`io` is a standard library package (§3.9.4): `import io;` brings
it into scope and every function is called by its fully qualified
name (`io.printLine(s)`). The package name is single-segment
(§3.3). Its declarations are the standard library's `.n`
source; the output trio, the input functions and the file
functions are `native` functions (§7.5), and the typed readers
are NLang source wrappers over `readToken` and the string
conversion methods (§17.2).

**Argument admission.** A call to a package function binds each
argument against the declared formal type (§7.3); the implicit
conversion to `string` of §4.4 does not apply to package
arguments. A `string` formal of a package function accepts only
a `string` argument; any other type is a compile-time error. A
call to a user-declared function keeps the §4.4 relation:
`emit(42)` compiles where `emit` declares a `string` parameter,
but `io.writeFile(42, "x")` does not.

The exception is the output trio `io.printLine`, `io.write` and
`io.eprintLine` (§14.2). The trio additionally accepts every value
§4.4 converts to `string`: scalar primitives, enumerations,
arrays, class values, structs and function values, each rendered
as §5.3 fixes (an enumeration by its member name, a struct by its
fields per §4.7.7). An interface or `Object` value is rejected for
the same reasons §4.4 gives: an interface value has no member
beyond its own declaration (§4.9) and so no `toString`
to call, and an `Object` value reaches text only through its own
`.toString()` call (§4.11.2) or the unboxing of §5.5 — the trio
performs neither step on the caller's behalf. A `null` argument
is rejected: it would print as `0`. The exception is keyed to
these three names under the `io` package path; a user package
that shadows `io` inherits it on exactly those names.

## 14.2 Console Output

- `io.printLine(s)` writes the text of `s` to standard output,
  followed by a newline.
- `io.write(s)` writes the text of `s` to standard output with
  no trailing newline.
- `io.eprintLine(s)` writes the text of `s` to standard error,
  followed by a newline.

Each function takes one argument under the trio admission of
§14.1 — printing several values takes several calls — and a
non-string argument is rendered as text by §5.3 and §11.2
before it is written. `io.write` is the prompt shape:
`io.write("Name: ")` leaves the cursor on the line, so a typed
reply lands after the prompt; `io.eprintLine` mirrors `io.printLine` on
standard error, keeping diagnostics separable from normal
output. The destination is the host's output channel; the
effect of a failed host write is *unspecified*. Inside a debug
session the two streams merge into the session's single output
view.

## 14.3 Console Input

The input functions read the program's standard input through
one shared cursor: line reads, token reads and code point reads
interleave over the same position, and the cursor advances by
exactly what a call consumes. Each input function is a blocking
native function: it declares a blocking section (§10.1), so the
calling context parks and the carrier lock is released while
the call waits.

- `io.hasInput()` returns `true` when input remains to be read
  and `false` at end of input. It never raises. With no input
  channel it returns `true` until a read raises `IOException`.
  The answer is exact for a redirected file or pipe; on a
  console it reports only the input the host has already
  buffered, and in a debug session only the buffered lines.
- `io.readLine()` returns the next line without its terminator;
  a trailing carriage return is stripped. At end of input it
  returns `""`: an empty line and the end of input are not
  distinguishable by the result, and `hasInput()` separates
  them. With no input channel it raises `IOException` (§8.3).
- `io.readToken()` returns the next whitespace-delimited token,
  skipping whitespace across lines. At end of input it raises
  `IOException`; with no input channel likewise.
- `io.readChar()` returns the next non-whitespace code point,
  decoded from the input's Unicode Transformation Format
  (UTF-8) bytes; leading whitespace is skipped, as for
  `readToken`. It yields literal characters — input `x` yields
  `'x'` — deliberately unlike the numeric parse of `toChar`
  (§17.2), where `"120"` yields `'x'`. At end of input it
  raises `IOException`; with no input channel likewise. A byte
  sequence that is not valid UTF-8 raises `Exception` (§8.3),
  not `IOException`.
- `io.readInt()`, `io.readLong()`, `io.readFloat()`,
  `io.readDouble()` and `io.readBool()` read the next token and
  convert it with the matching string method (§17.2): end of
  input raises `IOException` (from `readToken`), with no input
  channel likewise, and a malformed token fails exactly as that
  string method fails.

Mixed reads follow the C++ `cin >>` and `getline` combination:
a token read consumes up to the token's end, and the following
`readLine()` returns the remainder of that line (leading
whitespace included); only when the line is exhausted does it
take the next one. For input `"10 20\n30\n"`: `readInt()`
yields 10, `readInt()` yields 20, `readLine()` yields `""`
(the empty remainder), `readLine()` yields `"30"`, and the
next read returns `""` (end of input).

```nlang
while (io.hasInput()) {
    string line = io.readLine();
    io.printLine(line);
}
```

> Implementation note. When the program blocks for input and
> both standard input and standard output are consoles, the
> host prints a `"> "` prompt before waiting — the read-eval-print
> loop (REPL) convention of Python and sqlite3, for a direct
> `nvm` run and for `ncc`'s in-process run alike; the nide
> debug terminal draws the same token itself in line mode. The
> prompt is not part of the language, and both streams stay
> byte-exact whenever either end is a pipe or a redirection.

## 14.4 File Content IO

- `io.readFile(path)` returns the whole content of the file at
  `path` as a `string` of bytes (§4.3). It raises `IOException`
  (§8.3) when the file cannot be opened, its size cannot be
  determined, the size exceeds 16 MiB, or the read fails
  partway.
- `io.writeFile(path, content)` creates the file or truncates
  an existing one and writes `content`; `io.appendFile(path,
  content)` creates the file when needed and appends `content`.
  Both raise `IOException` when the file cannot be opened or
  written.

`path` is a host path in the platform's native form; the io
package defines no path syntax of its own (the `fs` package of
chapter 16 does). The content is bytes: the io functions
impose no text encoding on what they read or write.

## 14.5 Generic IO Facilities

Three functions round out the package as infrastructure for
native-backed libraries rather than everyday user tools: ordinary
programs reach the same behavior through the blocking calls of the
`net` package (chapter 21) or the stream classes of §14.6, and
rarely call these directly.

- `io.parkForIo(fd, events, deadlineMs)` parks the calling virtual
  thread until the descriptor `fd` is ready (`events`: `1` read,
  `2` write) or the absolute deadline `deadlineMs` is reached
  (`deadlineMs <= 0` means no deadline); `fd < 0` is a pure timed
  wakeup, and `fd < 0` with no deadline returns immediately —
  nothing can wake such a park, so the call does not wait. The
  call returns after the wake — the caller re-checks its condition
  and may park again. This is the parking primitive
  the `net` package's blocking methods are built on (§21.1), and
  it is generic: a native library holding a descriptor parks
  through the same call, and future pipe and process plumbing
  will too.
- `io.toBytes(s)` returns the raw Unicode Transformation Format
  (UTF-8) bytes of `s` as a `byte[]` array; `io.fromBytes(data)`
  decodes a `byte[]` array back to a `string`. The conversions
  bypass the string method surface (§17.2) and carry no length
  prefix or terminator; a NUL byte is ordinary content on both
  sides, because a `string` carries its own length and round-trips
  through the pair unaltered — the byte-level bridge for socket and
  stream payloads.

*Informative:* `toBytes` and `fromBytes` moved here from the
`net` package — byte conversion is not network-specific.
