"""Re-run the v0.16.35 AI contract pilot batch and pin every verdict.

The batch, contracts, and expected outcomes come from the v0.16.35
evaluation record. Sample files are digest-pinned: any drift in the
ten pinned sources fails the run before verification starts.
"""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]

SAMPLES = {
    # name: (file, anchor, contract lines, expected, loop annotations)
    "square": ("examples/libdemo/mylib.n", "int square(int x) {",
               ["@requires(x >= 0 && x <= 46340)",
                "@ensures(result == x * x)"],
               {"normal_return": "Verified", "machine_range": "Verified"}, None),
    "sum": ("examples/libdemo/mylib.n", "int sum(int[] values) {",
            ["@requires(values != null && values.length() == 0)",
             "@ensures(result == 0)"],
            {"array_nonnull": "Verified", "normal_return": "Unknown"}, None),
    "classify": ("examples/switch_tour.n", "int classify(int n) {",
                 ["@requires(n >= 0 && n <= 3)",
                  "@ensures(result == 100 || result == 200)"],
                 {"normal_return": "Verified"}, None),
    "spell": ("examples/switch_tour.n", "int spell(string s) {",
              ["@ensures(result >= 0 && result <= 2)"],
              {"normal_return": "Unknown"}, None),
    "bucket": ("examples/switch_tour.n", "int bucket(float f) {",
               ["@ensures(result >= -1 && result <= 9)"],
               {"entry": "Unknown"}, None),
    "pick": ("examples/switch_tour.n", "int pick(Color c) {",
             ["@ensures(result == 10 || result == 20)"],
             {"normal_return": "Unknown"}, None),
    "manhattan": ("examples/class_basic.n", "    public int manhattan() {",
                  ["    @ensures(result == x + y)"],
                  {"error": "unknown contract name"}, None),
    "tostring": ("examples/class_basic.n", "    public override string toString() {",
                 ["    @ensures(result.length() >= 11)"],
                 {"absent": True}, None),
    "sumall": ("examples/ndarray_tour.n", "int sumAll(int[,] m) {",
               ["@ensures(result >= 0)"],
               {"normal_return": "Unknown"}, None),
    "add_face": ("stdlib/containers.n", "    public native void add(T item);",
                 ["    @ensures(length() >= 0)"],
                 {"missing_target": True}, None),
    "copy_face": ("stdlib/containers.n", "    public native List<T> copy();",
                  ["    @ensures(result.length() == length())"],
                  {"error": "expression is not permitted"}, None),
    "extension": ("stdlib/fs.n", "string extension(string path) {",
                  ["@requires(path.length() >= 1)",
                   "@ensures(result.length() <= path.length())"],
                  {"loop_entry": "Verified", "normal_return": "Unknown"},
                  ("    while (i >= 0 && path[i] != 47) {",
                   ["    @invariant(i >= -1 && i < path.length())",
                    "    @decreases(i + 1)"])),
    "isabs": ("stdlib/fs.n", "bool isAbsolute(string path) {",
              ["@requires(path.length() == 0)",
               "@ensures(result == false)"],
              {"normal_return": "Verified"}, None),
    "bump": ("examples/conc_mutex_counter.n", "    public void bumpTen() {",
             ["    @requires(value == 0)", "    @ensures(value == 10)"],
             {"error": "unknown contract name"}, None),
    "audit": ("examples/web_hello.n", "void auditCount(web.RequestContext ctx) {",
              ["@requires(ctx.req.headers.get(\"X-Key\") != \"demo\")"],
              {"error": "expected a qualified enum member"}, None),
}

# mutually exclusive postconditions: Verified goals must Fail, Unknown
# family must stay Unknown (a blocker cannot pose as a counterexample)
CONTROLS = {
    "square_bad": ("square", {"normal_return": "Failed"}),
    "classify_bad": ("classify", {"normal_return": "Failed"}),
    "isabs_bad": ("isabs", {"normal_return": "Failed"}),
    "spell_bad": ("spell", {"normal_return": "Unknown"}),
    "sum_bad": ("sum", {"normal_return": "Unknown"}),
    "extension_bad": ("extension", {"normal_return": "Unknown"}),
}

CONTROL_TEXTS = {
    "square_bad": ("examples/libdemo/mylib.n", "int square(int x) {",
                   ["@requires(x >= 0 && x <= 46340)",
                    "@ensures(result == x * x + 1)"], None),
    "classify_bad": ("examples/switch_tour.n", "int classify(int n) {",
                     ["@requires(n >= 0 && n <= 3)",
                      "@ensures(result == 99 || result == 201)"], None),
    "isabs_bad": ("stdlib/fs.n", "bool isAbsolute(string path) {",
                  ["@requires(path.length() == 0)",
                   "@ensures(result == true)"], None),
    "spell_bad": ("examples/switch_tour.n", "int spell(string s) {",
                  ["@ensures(result >= 3)"], None),
    "sum_bad": ("examples/libdemo/mylib.n", "int sum(int[] values) {",
                ["@requires(values != null && values.length() == 0)",
                 "@ensures(result == 1)"], None),
    "extension_bad": ("stdlib/fs.n", "string extension(string path) {",
                      ["@requires(path.length() >= 1)",
                       "@ensures(result.length() > path.length())"], None),
}

FILES = sorted({spec[0] for spec in SAMPLES.values()})


def digest(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def splice(source, anchor, lines, loop=None):
    data = (ROOT / source).read_bytes()
    a = anchor.encode("utf8")
    assert data.count(a) == 1, (source, anchor)
    text = "".join(l + "\r\n" for l in lines).encode("utf8")
    data = data.replace(a, text + a, 1)
    if loop:
        b, extra = loop
        b = b.encode("utf8")
        assert data.count(b) == 1, (source, "loop anchor")
        more = "".join(l + "\r\n" for l in extra).encode("utf8")
        data = data.replace(b, more + b, 1)
    return data


def verify(compiler, solver, path):
    run = subprocess.run([str(compiler), "--verify", "--format=json",
                          "--z3", str(solver), "--timeout-ms", "5000",
                          str(path)],
                         capture_output=True, text=True, encoding="utf8",
                         errors="replace", timeout=90)
    return run, (json.loads(run.stdout) if run.stdout.lstrip().startswith("{")
                 else None)


def own_rows(report, name):
    for fn in report.get("functions", []):
        parts = (fn.get("function") or "").split("(")[0].split()
        if parts and parts[-1] == name:
            return fn.get("checks", [])
    return None


def check_expected(report, run, spec, fn_name, label):
    errors = []
    own = spec[3]
    rows = own_rows(report, fn_name)
    if own.get("absent"):
        if rows is not None:
            errors.append(f"{label}: expected no target rows, got {rows}")
        return errors
    if own.get("error"):
        if run.returncode == 0 or own["error"] not in (run.stderr or ""):
            errors.append(f"{label}: expected config error "
                          f"{own['error']!r}, rc={run.returncode}")
        return errors
    if own.get("missing_target"):
        if report["totals"].get("MissingTarget", 0) < 1:
            errors.append(f"{label}: expected MissingTarget, {report['totals']}")
        return errors
    if rows is None:
        errors.append(f"{label}: no rows for target function")
        return errors
    seen = {}
    for c in rows:
        seen.setdefault(c["property"], c["status"])
    for prop, want in own.items():
        got = seen.get(prop)
        if got != want:
            errors.append(f"{label}: {prop} want {want} got {got}")
    return errors


LABEL_FN = {n: s.split("(")[0].split()[-1] for n, s in (
    ("square", "int square("), ("sum", "int sum("),
    ("classify", "int classify("), ("spell", "int spell("),
    ("bucket", "int bucket("), ("pick", "int pick("),
    ("manhattan", "int manhattan("), ("tostring", "string toString("),
    ("sumall", "int sumAll("), ("add_face", "void add("),
    ("copy_face", "List<T> copy("), ("extension", "string extension("),
    ("isabs", "bool isAbsolute("), ("bump", "void bumpTen("),
    ("audit", "void auditCount("))}


def main():
    compiler, solver = map(Path.resolve, map(Path, sys.argv[1:3]))
    before = {f: digest(ROOT / f) for f in FILES}
    problems = []
    with tempfile.TemporaryDirectory(dir=ROOT / "temp") as tmp:
        work = Path(tmp)

        def run_case(label, fn_name, source, anchor, lines, loop, spec):
            data = splice(source, anchor, lines, loop)
            path = work / source
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
            run, report = verify(compiler, solver, path)
            if report is None:
                problems.append(f"{label}: no JSON report")
                return
            problems.extend(check_expected(report, run, (*spec[:3], spec[3]),
                                           fn_name, label))

        for name, spec in SAMPLES.items():
            run_case(name, LABEL_FN[name], spec[0], spec[1], spec[2],
                     spec[4], spec)
        for cname, (base, want) in CONTROLS.items():
            src, anchor, lines, loop = CONTROL_TEXTS[cname]
            run_case(cname, LABEL_FN[base], src, anchor, lines, loop,
                     (src, anchor, lines, want))

    after = {f: digest(ROOT / f) for f in FILES}
    if before != after:
        problems.append(f"sample drift: {before} vs {after}")
    for problem in problems:
        print("FAIL", problem)
    if problems:
        return 1
    print(f"ai_pilot ok: {len(SAMPLES)} samples + {len(CONTROLS)} controls, "
          f"{len(FILES)} digests pinned")
    return 0


if __name__ == "__main__":
    sys.exit(main())
