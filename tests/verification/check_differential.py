"""Test the independent NLang interpreter, replay and real toolchain discrepancies."""
from copy import deepcopy
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import verification_differential as diff


class DifferentialTests(unittest.TestCase):
    def test_machine(self):
        for x, op, expected in [
            (2147483647, ("add", 1), -2147483648),
            (-2147483648, ("sub", 1), 2147483647),
            (128, ("narrow", 0), -128),
            (-129, ("narrow", 0), 127),
            (0, ("short", 3), 0),
            (-4, ("short", 3), -4),
            (2, ("short", 3), 5),
            (1, ("loop", 3), 4),
            (2, ("for", 3), 5),
            (0, ("each", (1, -2, 4)), 3),
            (0, ("cleanup", 2), 3),
        ]:
            self.assertEqual(diff.interpret(x, [op])[-1], expected)

    def test_replay(self):
        for i in range(15):
            self.assertEqual(diff.generate(42, i), diff.generate(42, i))
        self.assertNotEqual(diff.generate(42, 14), diff.generate(43, 14))

    def test_shapes(self):
        #v0.16.34 sec1: array and reference shapes join the generator; the
        #oracle mirrors stores and the reference write-back exactly.
        self.assertTrue(any(any(k == "aset" for k, _ in ops)
                            for _, ops, _ in (diff.generate(42, i) for i in range(60))))
        self.assertTrue(any(any(k == "refset" for k, _ in ops)
                            for _, ops, _ in (diff.generate(42, i) for i in range(60))))
        # Array stores: oracle mirrors the cells, final value is the sum.
        self.assertEqual(diff.interpret(0, [("aset", (0, 5)), ("aset", (1, 7))])[-1], 12)
        self.assertEqual(diff.interpret(0, [("aset", (0, 5)), ("aset", (0, -2))])[-1], -2)
        source = diff.render(0, [("aset", (0, 5)), ("aset", (1, 7))], 12)
        self.assertIn("int[] a = int[2];", source)
        self.assertIn("a[0] = (5);", source)
        self.assertIn("a[1] = (7);", source)
        self.assertIn("probe()", source)
        # Reference write-back: set6 pins the final value, the oracle knows it.
        self.assertEqual(diff.interpret(5, [("add", 2), ("refset", 0), ("sub", 4)])[-1], 2)
        source = diff.render(5, [("refset", 0), ("add", 2)], 8)
        self.assertIn("int set6(int& x)", source)
        self.assertIn("set6(y);", source)
        self.assertIn("int probe()", source)
        #v0.16.34 sec3: loop forms join the generator. The for loop keeps
        #its counter in init/fini under the same annotations as while; the
        #foreach shape walks a bracket literal the enumeration expands.
        self.assertTrue(any(any(k == "for" for k, _ in ops)
                            for _, ops, _ in (diff.generate(42, i) for i in range(60))))
        self.assertTrue(any(any(k == "each" for k, _ in ops)
                            for _, ops, _ in (diff.generate(42, i) for i in range(60))))
        source = diff.render(5, [("for", 3)], 8)
        self.assertIn("@invariant(0 <= i0 && i0 <= (3))", source)
        self.assertIn("@decreases((3) - i0)", source)
        self.assertIn("for (i0 = 0; i0 < (3); i0 += 1)", source)
        source = diff.render(0, [("each", (1, -2, 4))], 3)
        self.assertIn("int[] a = [(1), (-2), (4)];", source)
        self.assertIn("foreach (int x in a)", source)
        self.assertIn("int probe()", source)

    def test_real_counterexample(self):
        item = diff.observe(paths, 5, [("add", 2)], False)
        self.assertEqual(item["outcome"], "match", item)
        report = deepcopy(item["report"])
        #v0.16.32 sec2 sweeps main(), which name-sorts before probe; the
        #mutations target probe's rows, and classify ignores main's.
        probe = next(f for f in report["functions"]
                     if f["function"] == "Int32 probe(Int32 x)")
        for check in probe["checks"]:
            if check["property"] == "normal_return":
                check["status"] = "Verified"
        report["gate"] = "passed"
        self.assertEqual(diff.classify(report, 0, False), "false-pass")
        ret = next(c for c in probe["checks"] if c["property"] == "normal_return")
        probe["checks"].append(deepcopy(ret))
        self.assertEqual(diff.classify(report, 0, True), "inconclusive")
        probe["checks"].pop()
        ret["status"] = "Unknown"
        self.assertEqual(diff.classify(report, 1, False), "inconclusive")
        probe["checks"].clear()
        self.assertEqual(diff.classify(report, 0, False), "inconclusive")

    def test_injected_fault(self):
        # Deliberately mistranslate addition only in this test. Every candidate
        # runs through ncc, Z3 and NVM, including the recheck and reduction.
        def faulty(ops):
            def emit(x, program, expected):
                return diff.render(x, program, expected).replace("y = y + ", "y = y - ")
            return diff.observe(paths, 3, ops, True, emit)

        ops = [("sub", 1), ("add", 1)]
        initial = faulty(ops)
        self.assertEqual(initial["outcome"], "runtime-mismatch", initial)
        reduced = diff.reduce_case(ops, initial["outcome"], faulty, 5)
        self.assertEqual(reduced["best"]["ops"], [("add", 1)])
        self.assertTrue(reduced["reproduced"])


if __name__ == "__main__":
    paths = dict(zip(("ncc", "nvm", "z3"), (Path(x).resolve() for x in sys.argv[1:]), strict=True))
    unittest.main(argv=sys.argv[:1])
