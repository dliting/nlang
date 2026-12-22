/*---
    Per-analysis call graph state. Function addresses never cross sessions.
---*/
#pragma once
#include <nlang/compiler/Solver.h>
#include <unordered_map>

namespace nlang::verification {
struct CallSession {
    const SolverOptions& options;
    Limits limits;
    CallReport result;
    enum class Visit { Active, Failed, Verified };
    std::unordered_map<const SnFunction*, Visit> visits;
    bool Check(const SnFunction& fn);
};

ProofPlan GeneratePlan(const SnFunction&, Limits, CallSession*);
} // namespace nlang::verification
