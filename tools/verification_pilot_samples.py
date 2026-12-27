"""Fixed sample catalog for the verification pilot (split from verification_pilot.py in v0.16.27, the source-size debt): the
repository samples' source literals, their good/bad contract variants as
lambdas, and the PROJECTS catalog naming every run and goal. Pure data and
closures with no imports — the pilot re-exports PROJECTS for its callers.
"""

CLASS_BOUNDED = """
@requires(0 <= x && x <= 100 && 0 <= y && y <= 100)
@ensures(result == x + y)
int boundedSum(int x, int y) { return x + y; }
"""
CLASS_BOUNDED_BAD = CLASS_BOUNDED.replace("@ensures(result == x + y)",
                                          "@ensures(result == x + y + 1)")

ARRAY_FIRST = """
@ensures(result == 0 || result == 1)
int firstRead(int[] a) {
    if (a != null && a.length() > 0 && a[0] == a[0]) { return 1; }
    return 0;
}
"""
ARRAY_FIRST_BAD = ARRAY_FIRST.replace("result == 0 || result == 1", "result == 0")

IO_READ_INT = "import io;\n@ensures(result >= 0)\nint readProbe() { return io.readInt(); }\n"
IO_READ_INT_BAD = IO_READ_INT.replace("result >= 0", "result == 1")
IO_HAS_INPUT = "import io;\n@ensures(result == 0)\nint hasProbe() { bool ready = io.hasInput(); return 0; }\n"
IO_HAS_INPUT_BAD = IO_HAS_INPUT.replace("result == 0", "result == 1")

HELLO_MAIN = "@requires(true)\n@ensures(result == 0)\n"
HELLO_UTILS = ("@requires(0 <= a && a <= 1000 && 0 <= b && b <= 1000)\n"
               "@ensures(result == a + b)\n")
HELLO_UTILS_BAD = HELLO_UTILS.replace("result == a + b", "result == a + b + 1")
HELLO_CHECK = "\n@ensures(result == 42)\nint check() { return addBoth(40, 2); }\n"

LIB_SQUARE = "@requires(x == 6)\n@ensures(result == 36)\n"
LIB_SQUARE_BAD = LIB_SQUARE.replace("result == 36", "result == 35")
LIB_CHECK = "\n@ensures(result == 36)\nint check() { return square(6); }\n"
LIB_MAIN = "@requires(true)\n@ensures(result == 0)\n"


def hello_utils(text):
    return HELLO_UTILS + text.strip() + "\n" + HELLO_CHECK


def hello_utils_bad(text):
    return HELLO_UTILS_BAD + text.strip() + "\n" + HELLO_CHECK


def lib_square(text):
    return LIB_SQUARE + text.strip() + "\n" + LIB_CHECK


def lib_square_bad(text):
    return LIB_SQUARE_BAD + text.strip() + "\n" + LIB_CHECK

PROJECTS = {
    "class_basic": {
        "origin": {"entry.n": "examples/class_basic.n"},
        "runs": [
            {"id": "runtime", "kind": "runtime", "entry": "entry.n", "sources": ["entry.n"],
             "expected_exit": 3,
             "goals": [{"id": "entry_exit", "kind": "runtime", "target": "entry.n",
                        "property": "exit", "expected": "Observed"}]},
            {"id": "proof", "kind": "verify", "entry": "entry.n", "sources": ["entry.n"],
             "modify": {"entry.n": lambda text: text + CLASS_BOUNDED},
             "goals": [{"id": "bounded_sum", "kind": "proof", "target": "boundedSum",
                        "property": "normal_return", "expected": "Verified"}]},
            {"id": "control", "kind": "verify", "entry": "entry.n", "sources": ["entry.n"],
             "control": True, "modify": {"entry.n": lambda text: text + CLASS_BOUNDED_BAD},
             "goals": [{"id": "bounded_sum_bad", "kind": "proof", "target": "boundedSum",
                        "property": "normal_return", "expected": "Failed"}]},
        ],
    },
    "array_initlist": {
        "origin": {"entry.n": "examples/array_initlist.n"},
        "runs": [
            {"id": "runtime", "kind": "runtime", "entry": "entry.n", "sources": ["entry.n"],
             "expected_exit": 8,
             "goals": [{"id": "entry_exit", "kind": "runtime", "target": "entry.n",
                        "property": "exit", "expected": "Observed"}]},
            {"id": "proof", "kind": "verify", "entry": "entry.n", "sources": ["entry.n"],
             "modify": {"entry.n": lambda text: text + ARRAY_FIRST},
             "goals": [{"id": "first_read", "kind": "proof", "target": "firstRead",
                        "property": "normal_return", "expected": "Verified"}]},
            {"id": "control", "kind": "verify", "entry": "entry.n", "sources": ["entry.n"],
             "control": True, "modify": {"entry.n": lambda text: text + ARRAY_FIRST_BAD},
             "goals": [{"id": "first_read_bad", "kind": "proof", "target": "firstRead",
                        "property": "normal_return", "expected": "Failed"}]},
        ],
    },
    "stdlib_io": {
        "origin": {"io.n": "stdlib/io.n"},
        "runs": [
            {"id": "read_int", "kind": "verify", "entry": "entry.n", "sources": [],
             "add": {"entry.n": IO_READ_INT},
             "goals": [{"id": "read_int", "kind": "proof", "target": "readProbe",
                        "property": "entry", "expected": "Unsupported"}]},
            {"id": "has_input", "kind": "verify", "entry": "entry.n", "sources": [],
             "add": {"entry.n": IO_HAS_INPUT},
             "goals": [{"id": "has_input", "kind": "proof", "target": "hasProbe",
                        "property": "entry", "expected": "Unsupported"}]},
            {"id": "read_int_control", "kind": "verify", "entry": "entry.n", "sources": [],
             "control": True, "add": {"entry.n": IO_READ_INT_BAD},
             "goals": [{"id": "read_int_bad", "kind": "proof", "target": "readProbe",
                        "property": "entry", "expected": "Unsupported"}]},
            {"id": "has_input_control", "kind": "verify", "entry": "entry.n", "sources": [],
             "control": True, "add": {"entry.n": IO_HAS_INPUT_BAD},
             "goals": [{"id": "has_input_bad", "kind": "proof", "target": "hasProbe",
                        "property": "entry", "expected": "Unsupported"}]},
        ],
    },
    "hello_project": {
        "origin": {"main.n": "examples/hello_project/main.n",
                   "utils.n": "examples/hello_project/utils.n"},
        "runs": [
            {"id": "proof", "kind": "verify", "entry": "main.n", "deps": ["utils.n"],
             "sources": ["main.n", "utils.n"],
             "modify": {"main.n": lambda text: HELLO_MAIN + text, "utils.n": hello_utils},
             "goals": [
                 {"id": "entry_return", "kind": "proof", "target": "main",
                  "property": "normal_return", "expected": "Verified"},
                 {"id": "fixed_call", "kind": "proof", "target": "check",
                  "property": "normal_return", "expected": "Verified"}]},
            {"id": "control", "kind": "verify", "entry": "main.n", "deps": ["utils.n"],
             "sources": ["main.n", "utils.n"], "control": True,
             "modify": {"main.n": lambda text: HELLO_MAIN + text, "utils.n": hello_utils_bad},
             "goals": [
                 {"id": "entry_return_bad", "kind": "proof", "target": "main",
                  "property": "normal_return", "expected": "Failed"},
                 {"id": "fixed_call_bad", "kind": "proof", "target": "check",
                  "property": "normal_return", "expected": "Failed"}]},
        ],
    },
    "libdemo": {
        "origin": {"main.n": "examples/libdemo/main.n", "mylib.n": "examples/libdemo/mylib.n"},
        "runs": [
            {"id": "proof_call", "kind": "verify", "entry": "mylib.n", "sources": ["mylib.n"],
             "modify": {"mylib.n": lib_square},
             "goals": [{"id": "fixed_call", "kind": "proof", "target": "check",
                        "property": "normal_return", "expected": "Verified"}]},
            {"id": "proof_entry", "kind": "verify", "entry": "main.n", "deps": ["mylib.n"],
             "sources": ["main.n", "mylib.n"],
             "modify": {"main.n": lambda text: LIB_MAIN + text},
             "goals": [{"id": "entry_return", "kind": "proof", "target": "main",
                        "property": "normal_return", "expected": "Unsupported"}]},
            {"id": "control", "kind": "verify", "entry": "mylib.n", "sources": ["mylib.n"],
             "control": True, "modify": {"mylib.n": lib_square_bad},
             "goals": [{"id": "fixed_call_bad", "kind": "proof", "target": "check",
                        "property": "normal_return", "expected": "Failed"}]},
        ],
    },
}
