"""Expose the production grouped report reader to standalone verification tests."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from verification_report import report_checks
