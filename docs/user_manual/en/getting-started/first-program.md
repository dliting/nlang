# Your First Program in Five Minutes

```nlang
import io;

int main() {
    io.printLine("hello, NLang");
    return 0;
}
```

`main` is the entry function and its return value is the process exit
code; `io.printLine` writes one line of text to standard output.

### Path A: in nide

1. Start nide and choose File → New → New File..., type the code above,
   and save it as `hello.n`. (Alternatively File → Open → Open Project...
   and pick `examples/hello_project/hello_project.nproj`.)
2. Choose Build → Build Project; compiler diagnostics appear on the
   Compile Output page of the output window.
3. Choose Run → Start (Ctrl+F5); the program output appears on the
   Terminal page and should show `hello, NLang`.

A project is optional: a standalone `.n` file opened via File → Open
builds and runs too. nide places its build output under
`%TEMP%\nlang-nide\`, and a run after the source changes rebuilds
automatically.

### Path B: the command line

Run in the directory that holds the source (installer users use
`bin\ncc`, `bin\nvm`):

    ncc build hello.n -o hello.ncu    # compile
    nvm hello.ncu                     # run, exit code 0

- `.ncu` is the compiled bytecode unit image, executed directly by nvm —
  deployment does not need to carry the sources; the libraries it
  references (the standard library, for one) are located automatically
  by the toolchain along the search path at run time.
- The process exit code is `main`'s return value: view it with
  `echo %ERRORLEVEL%` in cmd or `$LASTEXITCODE` in PowerShell.
- `ncc hello.n` compiles and immediately executes in one step; without
  `-o` the `.ncu` is written to the current working directory (see the
  [FAQ](faq.md)).

Want to skip the `main()` boilerplate? nlang runs top-level statements
directly — one line is enough (installer users: `bin\nlang`):

    nlang -c "import io; io.printLine(\"hello, NLang\");"

The full script-mode semantics are on the [nlang](../cli-tools/nlang.md)
page.
