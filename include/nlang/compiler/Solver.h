/*---
    Optional single-function verification with an external solver.
---*/
#pragma once
#include <nlang/compiler/Verification.h>
#include <chrono>
#include <filesystem>
namespace nlang::verification {
struct SolverOptions {
    std::filesystem::path executable;
    std::chrono::milliseconds timeout{5000};
};
enum class Status { Feasible, Contradictory, Proved, Counterexample, Unreachable,
                    Unsupported, Unknown, ToolError };
struct Value { TermId id; std::string decimal; };
struct Outcome {
    Status status;
    std::string detail;
    std::vector<Value> values;
    std::optional<std::string> exact, machine;
};
struct Report {
    Outcome entry;
    std::vector<Outcome> goals;
    std::vector<Outcome> ranges;
};
struct FunctionReport {
    std::string name;
    ProofPlan plan;
    Report report;
};
//The single spelling of a verification target: the enclosing class chain plus
// the full signature, so same-name overloads are distinct targets. Every
// consumer (policy files, --defer, the dependency index, report keys) uses it.
NLANG_COMPILER_API std::string TargetKey(const SnFunction&);
struct CallReport {
    std::vector<FunctionReport> functions;
    bool complete = false;
};
NLANG_COMPILER_API CallReport VerifyCalls(const SnFunction&, const SolverOptions&, Limits = {});

//POSIX callers must leave the solver child waitable and not reap it externally.
NLANG_COMPILER_API Report Verify(const ProofPlan&, const SolverOptions&);
}
