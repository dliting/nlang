---
name: nlang-verification
description: Entry point for NLang verification (ncc --verify). Read before writing contracts, loop invariants, or touching anything verification reports.
---

# NLang verification — entry point

This file is an index. Every rule lives in the manual; nothing here
overrides or extends it.

## Read first

- Verification guide — how to write contracts and loop invariants, how
  to read a report, boundaries and known limits:
  `docs/user_manual/zh/getting-started/verification-guide.md`
  (English mirror: `docs/user_manual/en/getting-started/verification-guide.md`)
- Command reference, report fields, and what a verification conclusion
  may be trusted to depend on:
  `docs/user_manual/zh/cli-tools/ncc.md` (English mirror:
  `docs/user_manual/en/cli-tools/ncc.md`, section "Trust boundary")

## Prohibitions

Each prohibition has a pinned rejection case in `tests/verification/`;
the tool refuses the behavior, not just the skill text.

1. Never weaken or delete an existing contract to turn the report
   green. Rejection case: `check_review.py` — a weakened or removed
   clause is reported as a specification change and blocks the gate.
2. Never change the verification target list to route around a
   protected property. Rejection case: `check_agent_rules.py` — a
   target whose named function vanished reports `MissingTarget` and
   blocks the gate.
3. Never treat 「未能检查完」 (incomplete) as passing. Rejection case:
   `check_exits.py` — an unfinished check exits 2, never 0.
4. Never declare the code correct while a counterexample stands.
   Rejection case: `check_repair.py` — the run stays red with a repair
   task until the defect is fixed.
