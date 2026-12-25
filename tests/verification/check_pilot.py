"""Exercise the engineering pilot report and reject unexplained outcomes."""
from copy import deepcopy
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from verification_pilot import PROJECTS, SCHEMA, validate

PROJECT_NAMES = ("class_basic", "array_initlist", "stdlib_io", "hello_project", "libdemo")


def digest(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


class PilotTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory(dir=ROOT / "temp")
        cls.addClassCleanup(cls.work.cleanup)
        cls.output = Path(cls.work.name) / "pilot.json"
        cls.paths = {"ncc": ncc, "nvm": nvm, "z3": z3}
        cls.originals = {name: {dest: digest(ROOT / path)
                                for dest, path in spec["origin"].items()}
                         for name, spec in PROJECTS.items()}
        cls.command = [sys.executable, ROOT / "tools/verification_pilot.py",
                       "--ncc", ncc, "--nvm", nvm, "--z3", z3, "--output", cls.output]
        run = subprocess.run(cls.command, capture_output=True, text=True, timeout=300)
        assert run.returncode == 0, (run.returncode, run.stdout[-2000:], run.stderr[-2000:])
        cls.report = json.loads(cls.output.read_text(encoding="utf8"))

    def goals(self, project, control=False):
        item = self.report["projects"][project]
        return item["control"]["goals"] if control else item["goals"]

    def goal(self, project, identifier, control=False):
        return next(g for g in self.goals(project, control) if g["id"] == identifier)

    def test_expected(self):
        report = self.report
        self.assertTrue(report["ok"])
        self.assertEqual(report["schema"], SCHEMA)
        self.assertEqual(report["exit"], 0)
        self.assertEqual(tuple(sorted(report["projects"])), tuple(sorted(PROJECT_NAMES)))
        totals = report["totals"]
        self.assertEqual(totals["projects"], 5)
        self.assertEqual(totals["goals"], 10)
        self.assertEqual(totals["verified"], 5)
        self.assertEqual(totals["observed"], 2)
        self.assertEqual(totals["unsupported"], 3)
        self.assertEqual(totals["failed"], 0)
        self.assertEqual(totals["undecided"], 0)
        self.assertEqual(totals["control_goals"], 7)
        self.assertEqual(totals["control_mismatches"], 0)
        expected = {
            ("class_basic", "entry_exit"): ("runtime", "Observed"),
            ("class_basic", "bounded_sum"): ("proof", "Verified"),
            ("array_initlist", "entry_exit"): ("runtime", "Observed"),
            ("array_initlist", "first_read"): ("proof", "Verified"),
            ("stdlib_io", "read_int"): ("proof", "Unsupported"),
            ("stdlib_io", "has_input"): ("proof", "Unsupported"),
            ("hello_project", "entry_return"): ("proof", "Verified"),
            ("hello_project", "fixed_call"): ("proof", "Verified"),
            ("libdemo", "fixed_call"): ("proof", "Verified"),
            ("libdemo", "entry_return"): ("proof", "Unsupported"),
        }
        for (project, identifier), (kind, status) in expected.items():
            item = self.goal(project, identifier)
            self.assertEqual((item["kind"], item["status"]), (kind, status), item)
            self.assertIsInstance(item["elapsed_ms"], (int, float))
        for project in PROJECT_NAMES:
            item = self.report["projects"][project]
            self.assertTrue(item["diffs"], project)
            self.assertTrue(all("---" in text and "+++" in text for text in item["diffs"].values()))

    def test_controls(self):
        failed = {
            "class_basic": ["bounded_sum_bad"],
            "array_initlist": ["first_read_bad"],
            "hello_project": ["entry_return_bad", "fixed_call_bad"],
            "libdemo": ["fixed_call_bad"],
        }
        for project, identifiers in failed.items():
            for identifier in identifiers:
                self.assertEqual(self.goal(project, identifier, True)["status"], "Failed")
        for identifier in ("read_int_bad", "has_input_bad"):
            self.assertEqual(self.goal("stdlib_io", identifier, True)["status"], "Unsupported")
        for project in PROJECT_NAMES:
            positive = {(item["target"], item["property"]) for item in self.goals(project)}
            for item in self.goals(project, True):
                self.assertIn((item["target"], item["property"]), positive, (project, item))

    def test_originals_unchanged(self):
        for name, spec in PROJECTS.items():
            for dest, path in spec["origin"].items():
                self.assertEqual(digest(ROOT / path), self.originals[name][dest])

    def test_clean_validation(self):
        result = validate(self.report, self.paths)
        self.assertEqual(result, {"errors": [], "blocked": []})

    def test_changed(self):
        cases = [
            ("blocked", lambda r: self.set_goal(r, "class_basic", "bounded_sum", actual="Failed")),
            ("blocked", lambda r: self.set_goal(r, "class_basic", "bounded_sum", actual="Undecided")),
            ("errors", lambda r: self.set_goal(r, "class_basic", "bounded_sum", actual="Missing")),
            ("errors", lambda r: self.set_goal(r, "class_basic", "bounded_sum", actual="Unsupported")),
            ("errors", lambda r: self.set_goal(r, "class_basic", "entry_exit", actual="Mismatch")),
            ("errors", lambda r: self.set_goal(r, "class_basic", "bounded_sum_bad", True, actual="Verified")),
            ("errors", lambda r: r["projects"]["class_basic"]["origin"].update({"entry.n": "0" * 64})),
            ("errors", lambda r: r["projects"]["class_basic"]["runs"][0].update({"error": "boom"})),
            ("errors", lambda r: r["projects"]["hello_project"]["runs"][0].update(
                {"analysis_error": "boom"})),
            ("errors", lambda r: r["projects"]["class_basic"]["runs"][1].update(
                {"assumptionCount": 1})),
            ("errors", lambda r: r["tools"]["ncc"].update({"sha256": "0" * 64})),
            ("errors", lambda r: r["stdlib"].update({next(iter(r["stdlib"])): "0" * 64})),
            ("errors", lambda r: r["stdlib_source"].update({"matches": False})),
            ("errors", lambda r: r["platform"].append("x")),
            ("errors", lambda r: r["budget"].update({"solver_ms": 1})),
            ("errors", lambda r: r["checkout"].update({"commit": "0" * 40})),
            ("errors", lambda r: r["projects"].pop("libdemo")),
            ("errors", lambda r: r["projects"]["hello_project"]["goals"].pop()),
            ("errors", lambda r: r["totals"].update({"verified": 0})),
            ("errors", lambda r: r.update({"ok": False})),
        ]
        for kind, mutate in cases:
            other = deepcopy(self.report)
            mutate(other)
            result = validate(other, self.paths)
            self.assertTrue(result[kind], (kind, result))

    def set_goal(self, report, project, identifier, control=False, actual=None):
        goals = report["projects"][project]["control"]["goals"] if control else report["projects"][project]["goals"]
        item = next(g for g in goals if g["id"] == identifier)
        item["actual"] = item["status"] = actual
        return report

    def test_no_overwrite(self):
        existing = self.output.read_bytes()
        run = subprocess.run(self.command, capture_output=True, timeout=10)
        self.assertNotEqual(run.returncode, 0)
        self.assertEqual(existing, self.output.read_bytes())


if __name__ == "__main__":
    ncc, nvm, z3 = sys.argv[1:]
    unittest.main(argv=sys.argv[:1])
