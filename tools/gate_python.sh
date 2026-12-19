#!/usr/bin/env bash
# gate_python.sh — the py313 interpreter the gate scripts run their Python
# helpers with. Sourced, not executed: defines one resolver, gate_python.
#
# Why not a hard pin: the pin was a machine-specific absolute path, and a
# machine whose conda lives in the per-user default (~/.conda/envs) got
# rc=127 on every tier leg and on the stub doors that copied the pin
# (gate_tier_smoke "dispatch broken", gate_selftest a10/a20 — the batch
# died in the preflight before any leg was dispatched). Resolution order:
#   1. NLANG_GATE_PYTHON — the caller's explicit override
#   2. D:/dev/miniconda3/envs/py313/python.exe — the dev-tools install
#   3. ~/.conda/envs/py313/python.exe — conda's per-user default envs dir
# The PATH python on Windows is the store stub that exits silently
# (rc=49, no output) — never a candidate.

# Resolve the interpreter path and print it; non-zero when nothing
# resolves (the caller fails loudly on the empty result instead of
# guessing). The printed path is always Windows form: the stub .bat
# doors embed it, and cmd.exe cannot execute an MSYS /c/... path (it
# prints its GBK not-found text, which then kills every utf-8 capture
# downstream). Windows form is equally fine for the bash callers.
gate_python() {
	local resolved=""
	if [ -n "${NLANG_GATE_PYTHON:-}" ] && [ -x "$NLANG_GATE_PYTHON" ]; then
		resolved="$NLANG_GATE_PYTHON"
	else
		local cand
		for cand in "D:/dev/miniconda3/envs/py313/python.exe" \
			"$HOME/.conda/envs/py313/python.exe"; do
			if [ -x "$cand" ]; then
				resolved="$cand"
				break
			fi
		done
	fi
	[ -n "$resolved" ] || return 1
	if command -v cygpath >/dev/null 2>&1; then
		resolved="$(cygpath -w "$resolved")"
	fi
	printf '%s\n' "$resolved"
	return 0
}
