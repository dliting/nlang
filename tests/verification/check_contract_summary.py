"""Exercise the v2.37 contract-summary pack roundtrip end to end.

A contracted library builds to an artifact; a consumer verifies against
the pack alone (the source hidden) and must take the trusted-face path:
the attached requires checked, the ensures assumed, no body needed.
The legs mirror the manual smoke that landed the T4 fixes: source-inline
parity, the pack face, a violated requires, a payload flip (fingerprint
mismatch degrades the summary, the call turns unknown), and framing
damage (the image refuses — never a guessed verdict).
"""
from report_support import report_checks
import json
from pathlib import Path
import subprocess
import sys
import tempfile

LIB = """@requires(x >= 0)
@ensures(result <= x)
public int shield(int x) {
    if (x > 100) {
        return 100;
    }
    return x;
}
"""


def consumer(call):
    return ("import lib;\n"
            "@ensures(result == 0)\n"
            "int main() {\n"
            "    int r = %s;\n"
            "    if (r > 5) {\n"
            "        return 1;\n"
            "    }\n"
            "    return 0;\n"
            "}\n" % call)


def main():
    ncc, solver = [Path(arg).resolve() for arg in sys.argv[1:]]
    repo = Path(__file__).resolve().parents[2]
    with tempfile.TemporaryDirectory(dir=repo / "temp") as tmp:
        base = Path(tmp)
        lib_source = base / "lib.n"
        pack = base / "lib.ncu"
        consumer_source = base / "consumer.n"

        def build_pack():
            lib_source.write_text(LIB, encoding="utf8")
            # The compiler anchors import discovery on the process cwd,
            # so every invocation runs in the workspace directory.
            subprocess.run([ncc, "build", lib_source.name, "-o", pack.name],
                           check=True, capture_output=True, timeout=60,
                           cwd=base)

        def check(program, gate, want, hide_source):
            # hide_source makes the pack the only import resolution by
            # removing the producer source; keeping it exercises the
            # source-inline parity face and always rebuilds first.
            if hide_source:
                lib_source.unlink(missing_ok=True)
            else:
                build_pack()
            consumer_source.write_text(program, encoding="utf8")
            run = subprocess.run([ncc, "--verify", "--format=json", "--z3",
                                  solver, consumer_source.name],
                                 capture_output=True, timeout=90, cwd=base)
            report = json.loads(run.stdout)
            assert report["gate"] == gate, report
            checks = report_checks(report)
            # Each want is (property, verdict, message-needle); a None
            # property matches any obligation.
            for property_, verdict, needle in want:
                assert any((property_ is None or c["property"] == property_)
                           and c["status"] == verdict
                           and needle in c["message"]
                           for c in checks), \
                    (property_, verdict, needle, report)
            return checks

        trusted = [("call_precondition", "Verified", ""),
                   (None, "Unreachable", "")]
        violated = [("call_precondition", "Failed", "")]
        blocked_call = [(None, "Unsupported",
                         "direct call to a local function")]

        # Parity: with the source beside the consumer both faces verify.
        build_pack()
        check(consumer("lib.shield(5)"), "passed", trusted, hide_source=False)
        check(consumer("lib.shield(-1)"), "blocked", violated,
              hide_source=False)

        # Pack alone: the trusted face proves the same obligations.
        check(consumer("lib.shield(5)"), "passed", trusted, hide_source=True)
        check(consumer("lib.shield(-1)"), "blocked", violated,
              hide_source=True)

        # 改契约: a flipped byte inside the summary payload breaks the
        # fingerprint — the summary degrades to no-summary and the call
        # becomes unknown, never a guessed verdict.
        build_pack()
        data = bytearray(pack.read_bytes())
        needle = b"int shield(int x)"
        at = data.find(needle)
        assert at > 0, "summary signature text not found in the pack"
        data[at + 4] = ord("t")
        pack.write_bytes(bytes(data))
        check(consumer("lib.shield(5)"), "blocked", blocked_call,
              hide_source=True)

        # 手工损坏: framing damage refuses the image outright.
        build_pack()
        data = bytearray(pack.read_bytes())
        data[8] ^= 0xFF
        pack.write_bytes(bytes(data))
        lib_source.unlink()
        consumer_source.write_text(consumer("lib.shield(5)"), encoding="utf8")
        run = subprocess.run([ncc, "--verify", "--format=json", "--z3",
                              solver, consumer_source.name],
                             capture_output=True, timeout=90, cwd=base)
        assert run.returncode != 0, run.stdout
        assert b"Failed to load module 'lib'" in run.stderr, run.stderr
        report = json.loads(run.stdout)
        assert report["gate"] == "blocked", report
        assert any(c["status"] == "Error" for c in report_checks(report)), report
    print("contract summary pack roundtrip checks passed")


if __name__ == "__main__":
    main()
