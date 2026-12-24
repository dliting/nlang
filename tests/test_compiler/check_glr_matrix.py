"""Compare GLR acceptance with the pre-migration expression matrix."""
from pathlib import Path
import subprocess
import sys
import tempfile

HEADS = ["a", "a.b", "f()", "a.f()", "(a)", "(f)(b)", "(a+b)", "a as T",
         "a as lib.T", "a as Box<int>", "a as lib.Box<int>",
         "a as Box<Box<int>>", "a as List<List<int>>", "Box<T>.foo()",
         "Box<T>(a)", "x[0]", "a.b.c", "a as A.B.C"]

SUFFIXES = [" + b", " - b", " & b", " < b", " >> 1", " >> 1 + c",
            " < b >> 1", " * 2", " > x", "(b)", "[0]", ".foo()", ".x",
            " as A.B", " == b", " && b", " > b < c", " < b > c",
            " >> 2 >> 1", " >>= 1"]

EXTRA = ["Box<Box<int>> a; int main(){ return 8 >> 1; }",
         "Box<Box<Box<int>>> a; int main(){ return 8 >> 1; }",
         "Box<List<Box<int>>> a; int main(){ return 8 >> 1; }",
         "List<Box<Box<int>>> a; int main(){ return 8 >> 1; }",
         "Box<lib.Type<int>> a; int main(){ return 8 >> 1; }",
         "Box<Pair<Box<int>,Box<int>>> a; int main(){ return 8 >> 1; }",
         "List<List<int>> a; int main(){ return 8 >> 1; }",
         "int main(){ a<b> c; return 0; }",
         "int main(){ a<b>c = d; return 0; }",
         "int main(){ x >>= 1; return 0; }",
         "int main(){ a[b] >>= 1; return 0; }",
         "int main(){ x.y >>= 1; return 0; }",
         "int main(){ Box<T> item = Box<T>(); return 0; }",
         "int main(){ a.b(c); return 0; }",
         "int main(){ a.b.c(d); return 0; }",
         "int main(){ a.b(c)(d); return 0; }",
         "int main(){ a.b.c<d>(e); return 0; }",
         "int main(){ a & b = x; return 0; }",
         "int main(){ int&[] x; return 0; }",
         "int main(){ T y = (a) + b; return 0; }"]


def cases():
    for template in ("int main(){{ return {}; }}",
                     "int main(){{ func<int,int> f = (x) -> {}; return 0; }}"):
        for head in HEADS:
            for suffix in SUFFIXES:
                # After a named cast target, '<' opens type arguments.
                incomplete = head in ("a as T", "a as lib.T", "a as A.B.C") and suffix in (" < b", " < b > c")
                yield template.format(head + suffix), not incomplete and suffix != " >>= 1"
    for extra in EXTRA:
        yield extra, "int&[]" not in extra


def main(tool):
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        expected = {}
        for i, (source, ok) in enumerate(cases()):
            name = f"c{i:04}.n"
            (root / name).write_text(source + "\n", encoding="utf-8")
            expected[name] = ok
        if len(expected) != 740:
            raise ValueError("incomplete parser matrix")
        run = subprocess.run([tool, "--snapshot", "."], cwd=root, stdout=subprocess.PIPE,
                             check=True, timeout=120, encoding="utf-8", errors="replace")
        for row in run.stdout.splitlines():
            file, result = row.split("\t", 1)
            name = Path(file).name
            if name not in expected:
                raise ValueError(f"unexpected or duplicate snapshot: {file}")
            if result[:1] != str(int(expected.pop(name))):
                raise ValueError(f"unexpected parse for {name}: {(root / name).read_text()}")
        if expected:
            raise ValueError(f"missing snapshots: {list(expected)[:5]}")
    print("740 GLR cases matched")


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve(strict=True))
