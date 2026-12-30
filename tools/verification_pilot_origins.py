"""Repository-origin helpers shared by the verification pilot.

Split from verification_pilot.py to keep that script under the size
guard; both files live in tools/, so the repository root resolution is
unchanged.
"""
import difflib
import hashlib
from pathlib import Path


def digest_text(text):
    return hashlib.sha256(text.encode("utf8")).hexdigest()


def digest_file(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def origin_paths(spec):
    root = Path(__file__).resolve().parents[1]
    return {dest: root / path for dest, path in spec["origin"].items()}


def read_origin(spec):
    return {dest: path.read_text(encoding="utf8") for dest, path in origin_paths(spec).items()}


def origin_hashes(spec):
    return {dest: digest_file(path) for dest, path in origin_paths(spec).items()}


def diff_text(before, after, name):
    return "".join(difflib.unified_diff(before.splitlines(True), after.splitlines(True),
                                        fromfile="a/" + name, tofile="b/" + name))

