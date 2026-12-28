"""Exercise the audit CLI and reject missing, stale or corrupted observations."""
from copy import deepcopy
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from verification_audit import compare, validate_case


class AuditTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory(dir=ROOT / "temp")
        cls.addClassCleanup(cls.work.cleanup)
        cls.output = Path(cls.work.name) / "baseline.json"
        cls.command = [sys.executable, ROOT / "tools/verification_audit.py", "--ncc", ncc,
                       "--nvm", nvm, "--z3", z3, "--output", cls.output]
        subprocess.run(cls.command, check=True, timeout=300)
        cls.baseline = json.loads(cls.output.read_text(encoding="utf8"))

    def test_expected(self):
        cases = self.baseline["cases"]
        self.assertTrue(self.baseline["ok"])
        self.assertGreaterEqual(len(cases), 10)
        self.assertEqual(cases["assert-true"]["runtime"]["exit"], 0)
        self.assertEqual(cases["assert-false"]["runtime"]["exit"], 0)
        self.assertEqual(cases["assert-false"]["report"]["gate"], "blocked")
        self.assertFalse(compare(self.baseline, self.baseline, False))
        self.assertEqual(len(self.baseline["tools"]["ncc"]["sha256"]), 64)

    def test_changed(self):
        for action in (
            lambda r: r["cases"].pop("assert-false"),
            lambda r: r["cases"]["assert-true"]["report"]["functions"][0]["checks"].clear(),
            lambda r: r["cases"]["yield"]["report"]["assumptions"].clear(),
            lambda r: r["cases"]["assert-true"]["report"]["functions"][0]["checks"][-1].update(status="Failed"),
            lambda r: r["cases"]["assert-true"]["runtime"].update(exit=1),
            lambda r: r["cases"]["assert-true"]["files"].update({"entry.n": "changed"}),
            lambda r: r["cases"]["assert-true"]["report"]["summary"]["effects"].clear(),
            lambda r: r["tools"]["z3"].update(sha256="0" * 64),
            lambda r: r.update(ok=False),
        ):
            other = deepcopy(self.baseline)
            action(other)
            self.assertTrue(compare(self.baseline, other, True))
        other = deepcopy(self.baseline)
        other["tools"]["ncc"]["sha256"] = "0" * 64
        self.assertTrue(compare(self.baseline, other, False))
        self.assertFalse(compare(self.baseline, other, True))

    def test_order_and_witness(self):
        other = deepcopy(self.baseline)
        case = other["cases"]["point-overflow"]["report"]
        case["summary"]["effects"].reverse()
        case["functions"][0]["checks"].reverse()
        for check in case["functions"][0]["checks"]:
            check["values"] = {}
        self.assertFalse(compare(self.baseline, other, False))

    def test_missing_obligation(self):
        item = deepcopy(self.baseline["cases"]["assert-true"])
        item["report"]["functions"][0]["checks"].pop()
        with self.assertRaises(ValueError):
            validate_case(item)

    def test_no_overwrite(self):
        existing = self.output.read_bytes()
        run = subprocess.run(self.command, capture_output=True, timeout=10)
        self.assertNotEqual(run.returncode, 0)
        self.assertEqual(existing, self.output.read_bytes())


if __name__ == "__main__":
    ncc, nvm, z3 = sys.argv[1:]
    unittest.main(argv=sys.argv[:1])
