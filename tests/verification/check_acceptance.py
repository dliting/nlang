"""Exercise the acceptance benchmark and its default-switch decision."""
from copy import deepcopy
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from verification_acceptance import SCENARIOS, THRESHOLDS, decide, derive, validate

BASE = {"no_change_hit_rate": 1.0, "leaf_edit_latency_reduction": 0.95,
        "stale_success": False, "strict_available": True}


class AcceptanceTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory(dir=ROOT / "temp")
        cls.addClassCleanup(cls.work.cleanup)
        cls.output = Path(cls.work.name) / "acceptance.json"
        cls.paths = {"ncc": ncc, "nvm": nvm, "z3": z3}
        cls.command = [sys.executable, ROOT / "tools/verification_acceptance.py",
                       "--ncc", ncc, "--nvm", nvm, "--z3", z3,
                       "--iterations", "3", "--warmup", "1", "--output", cls.output]
        run = subprocess.run(cls.command, capture_output=True, text=True, timeout=300)
        assert run.returncode == 0, (run.returncode, run.stdout[-2000:], run.stderr[-2000:])
        cls.report = json.loads(cls.output.read_text(encoding="utf8"))

    def test_report(self):
        report = self.report
        self.assertTrue(report["ok"])
        self.assertEqual(report["exit"], 0)
        self.assertEqual(tuple(sorted(report["scenarios"])), tuple(sorted(SCENARIOS)))
        for name in SCENARIOS:
            item = report["scenarios"][name]
            self.assertGreaterEqual(item["iterations"], 1)
            self.assertGreater(item["median_ms"], 0)
            self.assertGreaterEqual(item["p95_ms"], item["median_ms"])
        for case in ("leaf_edit", "contract_edit"):
            self.assertIn(report["scenarios"][case]["affected"], report["scenarios"][case]["fresh"])
        metrics = report["metrics"]
        self.assertEqual(metrics, derive(report))
        self.assertEqual(metrics["no_change_hit_rate"], 1.0)
        self.assertFalse(metrics["stale_success"])
        self.assertTrue(report["scenarios"]["no_change"]["agree"])
        # v0.16.22: the position guard only binds the reused candidates, so
        # a leaf edit reuses every other target; only the edited f6 is fresh.
        reused = report["scenarios"]["leaf_edit"]["reused"]
        self.assertEqual(sorted(reused), sorted(set(reused)))
        self.assertIn(report["scenarios"]["leaf_edit"]["affected"], report["scenarios"]["leaf_edit"]["fresh"])
        self.assertNotIn(report["scenarios"]["leaf_edit"]["affected"], reused)
        self.assertEqual(len(reused), 12)
        self.assertEqual(report["scenarios"]["leaf_edit"]["state"], "complete")
        self.assertEqual(report["scenarios"]["contract_edit"]["reused"], [])
        self.assertEqual(report["scenarios"]["contract_edit"]["state"], "blocked")
        self.assertEqual(report["scenarios"]["tool_replace"]["reused"], [])
        self.assertTrue(report["strict"]["ok"])
        self.assertEqual(report["decision"], decide(metrics | {"strict_available": True}))

    def test_decision(self):
        self.assertEqual(decide(BASE)["preview_default"], "on")
        for key, value in (("no_change_hit_rate", 0.98),
                           ("leaf_edit_latency_reduction", 0.89),
                           ("stale_success", True),
                           ("strict_available", False)):
            metrics = dict(BASE)
            metrics[key] = value
            result = decide(metrics)
            self.assertEqual(result["preview_default"], "off", key)
            self.assertTrue(result["reasons"], key)
            self.assertEqual(result["thresholds"], THRESHOLDS)

    def test_clean_validation(self):
        self.assertEqual(validate(self.report, self.paths), {"errors": [], "blocked": []})

    def test_changed(self):
        cases = [
            ("errors", lambda r: r["scenarios"].pop("tool_replace")),
            ("errors", lambda r: r["scenarios"]["cold"].update({"median_ms": -1})),
            ("errors", lambda r: r["metrics"].update({"no_change_hit_rate": 0.5})),
            ("errors", lambda r: r["metrics"].update({"stale_success": True})),
            ("errors", lambda r: r["scenarios"]["tool_replace"].update({"reused": ["Int32 f0(Int32 x)"]})),
            ("errors", lambda r: r["scenarios"]["leaf_edit"].update({"reused": ["Int32 f6(Int32 x)"]})),
            ("errors", lambda r: r["scenarios"]["contract_edit"].update({"reused": ["Int32 f7(Int32 x)"]})),
            ("errors", lambda r: r["scenarios"]["contract_edit"].update({"state": "complete"})),
            ("errors", lambda r: r["scenarios"]["no_change"].update({"agree": False})),
            ("errors", lambda r: r["scenarios"]["cold"]["times_ms"].pop()),
            ("errors", lambda r: r["tools"]["ncc"].update({"sha256": "0" * 64})),
            ("errors", lambda r: r.update({"strict": {"gate": "blocked", "ok": False}})),
            ("errors", lambda r: r["decision"].update({"preview_default": "on"})),
            ("errors", lambda r: r.update({"ok": False})),
        ]
        for kind, mutate in cases:
            other = deepcopy(self.report)
            mutate(other)
            result = validate(other, self.paths)
            self.assertTrue(result[kind], (kind, result))

    def test_no_overwrite(self):
        existing = self.output.read_bytes()
        run = subprocess.run(self.command, capture_output=True, timeout=10)
        self.assertNotEqual(run.returncode, 0)
        self.assertEqual(existing, self.output.read_bytes())


if __name__ == "__main__":
    ncc, nvm, z3 = sys.argv[1:]
    unittest.main(argv=sys.argv[:1])
