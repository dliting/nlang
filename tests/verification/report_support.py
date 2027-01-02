"""Expose the production grouped report reader to standalone verification tests."""
from pathlib import Path
import shutil
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from verification_report import report_checks

def copy_tool(source, destination):
    """Copy an executable with the DLLs beside it.

    An isolated copy is used to pin a tool's own search directory (for
    example, an ncc without the installed stdlib). An instrumented
    build keeps its runtime DLLs beside the executable, so copying the
    executable alone produces a copy that cannot start — the sanitizer
    runtime is missing. Copy every sibling DLL too; a plain build has
    none and copies nothing extra.
    """
    source = Path(source)
    destination = Path(destination)
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, destination)
    shutil.copymode(source, destination)
    for dll in source.parent.glob("*.dll"):
        shutil.copyfile(dll, destination.parent / dll.name)
    return destination
